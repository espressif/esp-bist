/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Host-native unit tests for the HP agent's deferred checkpoint send.
 *
 * The agent is compiled from src/bist exactly as it is on target; only the
 * transport, platform and audit adapters are replaced by stubs. The companion
 * is not involved — it has its own off-target suite in tests/unit/hd_companion.
 *
 * Checkpoint sending is deferred: bist_hd_checkpoint_reached() only marks a
 * pending sequence number. The agent worker sends it after accepting a
 * CHALLENGE. These tests start that worker on a host thread and inject
 * mailbox messages through the transport stubs.
 *
 * One scenario per process: the agent has file-scope static state (s_started,
 * s_ckpt_seq) that cannot be reset without a fresh process.
 */

#include "bist_hd_agent.h"
#include "bist_hd_audits.h"
#include "bist_hd_platform.h"
#include "bist_hd_protocol.h"
#include "bist_cpu_regs.h"
#include "bist_cpu_csr_regs.h"
#include "bist_ram.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

#define SENT_MAX 32

static bist_hd_msg_t g_sent[SENT_MAX];
static int g_sent_count;
static int g_send_result;

static int g_failures;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static pthread_t g_worker_tid;
static int g_worker_in_recv;
static bist_hd_msg_t g_inbox;
static int g_inbox_ready;
static uint16_t g_challenge_seq;

/* ----- test helpers ---------------------------------------------------- */

static void expect_true(int cond, const char *msg)
{
    if (!cond) {
        printf("FAIL: %s\n", msg);
        g_failures++;
    }
}

static void expect_eq_int(int got, int want, const char *msg)
{
    if (got != want) {
        printf("FAIL: %s (got %d, want %d)\n", msg, got, want);
        g_failures++;
    }
}

static void expect_eq_u32(uint32_t got, uint32_t want, const char *msg)
{
    if (got != want) {
        printf("FAIL: %s (got 0x%08x, want 0x%08x)\n", msg, got, want);
        g_failures++;
    }
}

/* ----- transport stubs ------------------------------------------------- */

int bist_hd_transport_init(void)
{
    return 0;
}

void bist_hd_transport_flush(void)
{
}

int bist_hd_transport_send(const bist_hd_msg_t *msg, int32_t timeout_ms)
{
    (void)timeout_ms;

    if (g_send_result != 0) {
        return g_send_result;
    }
    if (msg != NULL && g_sent_count < SENT_MAX) {
        g_sent[g_sent_count++] = *msg;
    }
    return 0;
}

int bist_hd_transport_recv(bist_hd_msg_t *msg, int32_t timeout_ms)
{
    (void)timeout_ms;

    pthread_mutex_lock(&g_mu);
    g_worker_in_recv = 1;
    pthread_cond_broadcast(&g_cv);
    while (!g_inbox_ready) {
        pthread_cond_wait(&g_cv, &g_mu);
    }
    *msg = g_inbox;
    g_inbox_ready = 0;
    g_worker_in_recv = 0;
    pthread_cond_broadcast(&g_cv);
    pthread_mutex_unlock(&g_mu);
    return 0;
}

/* ----- platform stubs -------------------------------------------------- */

int bist_hd_platform_init(void)
{
    return 0;
}

static void *worker_entry(void *arg)
{
    bist_hd_worker_fn_t fn = (bist_hd_worker_fn_t)arg;

    fn(NULL);
    return NULL;
}

int bist_hd_platform_start_worker(bist_hd_worker_fn_t fn, void *arg)
{
    (void)arg;

    if (pthread_create(&g_worker_tid, NULL, worker_entry, (void *)fn) != 0) {
        return -1;
    }
    return 0;
}

int bist_hd_platform_lp_status_push(uint32_t status)
{
    (void)status;
    return 0;
}

int bist_hd_platform_lp_status_pop(uint32_t *status_out, int32_t timeout_ms)
{
    (void)status_out;
    (void)timeout_ms;
    return -1;
}

uint32_t bist_hd_platform_time_ms(void)
{
    return 0;
}

void bist_hd_platform_sleep_ms(uint32_t ms)
{
    (void)ms;
}

static int g_irq_lock_depth;
static int g_preempt_lock_depth;
static int g_march_saw_locks_held;

uint32_t bist_hd_platform_irq_lock(void)
{
    g_irq_lock_depth++;
    return 0;
}

void bist_hd_platform_irq_unlock(uint32_t key)
{
    (void)key;
    g_irq_lock_depth--;
}

void bist_hd_platform_preempt_lock(void)
{
    g_preempt_lock_depth++;
}

void bist_hd_platform_preempt_unlock(void)
{
    g_preempt_lock_depth--;
}

static int g_lock_lp_protection_result = 0;
static int g_lock_lp_protection_calls;

int bist_hd_platform_lock_lp_protection(void)
{
    g_lock_lp_protection_calls++;
    return g_lock_lp_protection_result;
}

/* ----- core BIST stubs (invoked by bist_hd_audits.c) ------------------- */

static bist_esp_err_t g_cpu_regs_result = BIST_ESP_OK;
static bist_esp_err_t g_cpu_csr_result = BIST_ESP_OK;
static bist_esp_err_t g_ram_march_result = BIST_ESP_OK;
static int g_cpu_regs_calls;
static int g_cpu_csr_calls;
static int g_ram_march_calls;

bist_esp_err_t bist_cpu_regs_test(void)
{
    g_cpu_regs_calls++;
    return g_cpu_regs_result;
}

bist_esp_err_t bist_cpu_csr_regs_test(void)
{
    g_cpu_csr_calls++;
    return g_cpu_csr_result;
}

bist_esp_err_t bist_ram_test_march_a(void)
{
    g_ram_march_calls++;
    if (g_preempt_lock_depth > 0 && g_irq_lock_depth > 0) {
        g_march_saw_locks_held++;
    }
    return g_ram_march_result;
}

/* ----- worker mailbox helpers ------------------------------------------ */

static void wait_worker_idle(void)
{
    pthread_mutex_lock(&g_mu);
    while (!g_worker_in_recv || g_inbox_ready) {
        pthread_cond_wait(&g_cv, &g_mu);
    }
    pthread_mutex_unlock(&g_mu);
}

static void deliver(const bist_hd_msg_t *msg)
{
    pthread_mutex_lock(&g_mu);
    g_inbox = *msg;
    g_inbox_ready = 1;
    pthread_cond_broadcast(&g_cv);
    while (g_inbox_ready || !g_worker_in_recv) {
        pthread_cond_wait(&g_cv, &g_mu);
    }
    pthread_mutex_unlock(&g_mu);
}

static void deliver_challenge(void)
{
    bist_hd_msg_t chal = {0};

    chal.type = BIST_HD_MSG_CHALLENGE;
    chal.audit_id = BIST_HD_AUDIT_QA;
    chal.seq = ++g_challenge_seq;
    chal.payload = 0x12345678u;
    deliver(&chal);
}

static void deliver_diag_req(uint8_t audit_id)
{
    bist_hd_msg_t req = {0};

    req.type = BIST_HD_MSG_DIAG_REQ;
    req.audit_id = audit_id;
    req.seq = ++g_challenge_seq;
    req.payload = 0;
    req.deadline_ticks = 50000;
    deliver(&req);
}

static void deliver_lp_status(void)
{
    bist_hd_msg_t status = {0};

    status.type = BIST_HD_MSG_LP_STATUS;
    status.payload = BIST_HD_BIT_RUNTIME;
    deliver(&status);
}

static void agent_start(void)
{
    expect_eq_int(bist_hd_agent_start(), 0, "agent_start succeeds");
    wait_worker_idle();
}

/*
 * Return the index of the first message of 'type' in g_sent[], starting at
 * 'from'. Returns -1 when not found.
 */
static int find_sent_type(uint8_t type, int from)
{
    for (int i = from; i < g_sent_count; i++) {
        if (g_sent[i].type == type) {
            return i;
        }
    }
    return -1;
}

static int find_checkpoint(int from)
{
    return find_sent_type(BIST_HD_MSG_CHECKPOINT, from);
}

/* ----- scenarios ------------------------------------------------------- */

static void scenario_checkpoint_first_id(void)
{
    int idx;

    agent_start();
    expect_eq_int(bist_hd_checkpoint_reached(), 0, "first checkpoint call succeeds");
    expect_true(find_checkpoint(0) < 0, "checkpoint is not sent before a CHALLENGE");

    deliver_lp_status();
    expect_true(find_checkpoint(0) < 0, "LP_STATUS does not flush the pending checkpoint");

    deliver_challenge();

    idx = find_checkpoint(0);
    expect_true(idx >= 0, "a CHECKPOINT message was sent after CHALLENGE");
    if (idx >= 0) {
        expect_eq_u32(g_sent[idx].payload, 1u, "first checkpoint payload is 1");
        expect_eq_u32(g_sent[idx].audit_id, BIST_HD_AUDIT_CHECKPOINT,
                      "audit_id is CHECKPOINT");
    }
}

static void scenario_checkpoint_step_is_one(void)
{
    const int n = 5;
    uint32_t payloads[5];
    int count = 0;

    agent_start();

    for (int i = 0; i < n; i++) {
        expect_eq_int(bist_hd_checkpoint_reached(), 0, "checkpoint call succeeds");
        deliver_challenge();
    }

    for (int i = 0; i < g_sent_count && count < n; i++) {
        if (g_sent[i].type == BIST_HD_MSG_CHECKPOINT) {
            expect_eq_u32(g_sent[i].audit_id, BIST_HD_AUDIT_CHECKPOINT,
                          "audit_id is CHECKPOINT");
            payloads[count++] = g_sent[i].payload;
        }
    }

    expect_eq_int(count, n, "five CHECKPOINT messages captured");

    for (int i = 1; i < count; i++) {
        uint32_t step = payloads[i] - payloads[i - 1];
        expect_eq_u32(step, 1u, "step between consecutive payloads is 1");
    }
}

static void scenario_checkpoint_send_failure_consumes_id(void)
{
    uint32_t before_fail, after_fail;
    int idx;

    agent_start();

    expect_eq_int(bist_hd_checkpoint_reached(), 0, "first call succeeds");
    deliver_challenge();

    idx = find_checkpoint(0);
    expect_true(idx >= 0, "first CHECKPOINT captured");
    before_fail = (idx >= 0) ? g_sent[idx].payload : 0;

    /* Mark pending, then fail the worker's send on the next CHALLENGE. */
    expect_eq_int(bist_hd_checkpoint_reached(), 0, "second call succeeds (deferred)");
    g_send_result = -1;
    deliver_challenge();

    g_send_result = 0;
    expect_eq_int(bist_hd_checkpoint_reached(), 0, "third call succeeds");
    deliver_challenge();

    idx = find_checkpoint(idx + 1);
    expect_true(idx >= 0, "third CHECKPOINT captured");
    after_fail = (idx >= 0) ? g_sent[idx].payload : 0;

    /*
     * send_checkpoint() clears the pending ID before the transport call, so a
     * failed send still consumes it. The gap is 2:
     * before_fail → (before_fail+1 consumed by failure) → after_fail.
     */
    expect_eq_u32(after_fail - before_fail, 2u,
                  "failed send consumes an ID (gap of 2)");
}

static void scenario_diag_req_handled(void)
{
    bist_hd_audit_result_t result = {0};
    int idx;

    agent_start();
    deliver_diag_req(BIST_HD_AUDIT_CPU);

    expect_eq_int(g_cpu_regs_calls, 1, "DIAG_REQ dispatched to bist_cpu_regs_test");
    idx = find_sent_type(BIST_HD_MSG_DIAG_RSP, 0);
    expect_true(idx >= 0, "DIAG_RSP was sent");
    if (idx >= 0) {
        expect_eq_int(g_sent[idx].audit_id, BIST_HD_AUDIT_CPU, "audit_id is CPU");
        expect_eq_u32(g_sent[idx].payload, BIST_HD_STATUS_OK, "payload is STATUS_OK");
    }
    expect_eq_int(bist_hd_agent_audit_get(BIST_HD_AUDIT_CPU, &result), 0,
                  "audit_get CPU succeeds");
    expect_eq_int(result.valid, 1, "CPU audit context committed");
    expect_eq_u32(result.status, BIST_HD_STATUS_OK, "CPU audit status is OK");
}

static void scenario_diag_ram_audit(void)
{
    bist_hd_audit_result_t result = {0};
    int idx;

    agent_start();
    deliver_diag_req(BIST_HD_AUDIT_RAM);

    expect_eq_int(g_ram_march_calls, 1, "BIST_HD_AUDIT_RAM invoked bist_ram_test_march_a");
    expect_eq_int(g_march_saw_locks_held, 1, "march called with preempt+irq locks held");
    expect_eq_int(g_preempt_lock_depth, 0, "preempt_lock balanced after RAM audit");
    expect_eq_int(g_irq_lock_depth, 0, "irq_lock balanced after RAM audit");

    idx = find_sent_type(BIST_HD_MSG_DIAG_RSP, 0);
    expect_true(idx >= 0, "DIAG_RSP sent for RAM audit");
    if (idx >= 0) {
        expect_eq_int(g_sent[idx].audit_id, BIST_HD_AUDIT_RAM, "audit_id is RAM");
        expect_eq_u32(g_sent[idx].payload, BIST_HD_STATUS_OK, "RAM payload is STATUS_OK");
    }

    expect_eq_int(bist_hd_agent_audit_get(BIST_HD_AUDIT_RAM, &result), 0,
                  "audit_get RAM succeeds");
    expect_eq_int(result.valid, 1, "RAM audit context is valid");
    expect_eq_u32(result.status, BIST_HD_STATUS_OK, "RAM audit status is OK");

    /* Verify failure propagation and context commit when March-A fails. */
    g_ram_march_result = BIST_ESP_RAM_TEST_ERR;
    deliver_diag_req(BIST_HD_AUDIT_RAM);

    expect_eq_int(g_ram_march_calls, 2, "second BIST_HD_AUDIT_RAM invoked bist_ram_test_march_a");
    expect_eq_int(g_march_saw_locks_held, 2, "second march called with preempt+irq locks held");
    idx = find_sent_type(BIST_HD_MSG_DIAG_RSP, idx + 1);
    expect_true(idx >= 0, "second DIAG_RSP sent for RAM audit");
    if (idx >= 0) {
        expect_eq_u32(g_sent[idx].payload, BIST_HD_STATUS_FAIL, "RAM payload is STATUS_FAIL");
    }
    expect_eq_int(bist_hd_agent_audit_get(BIST_HD_AUDIT_RAM, &result), 0,
                  "audit_get RAM after failure succeeds");
    expect_eq_u32(result.status, BIST_HD_STATUS_FAIL, "RAM audit status updated to FAIL");
}

static void scenario_audit_ctx(void)
{
    bist_hd_audit_result_t result = {0};

    expect_eq_int(bist_hd_agent_audit_get(BIST_HD_AUDIT_CPU, &result), 0,
                  "get before any commit succeeds");
    expect_eq_int(result.valid, 0, "unread audit is not valid");
    expect_eq_int(bist_hd_agent_audit_get(BIST_HD_AUDIT_CPU, NULL), -1,
                  "NULL out is rejected");
    expect_eq_int(bist_hd_agent_audit_get(0xFFu, &result), -1,
                  "id outside the catalog is rejected");

    bist_hd_ctx_commit(BIST_HD_AUDIT_CPU, BIST_HD_STATUS_OK, 12u);
    expect_eq_int(bist_hd_agent_audit_get(BIST_HD_AUDIT_CPU, &result), 0,
                  "get after commit succeeds");
    expect_eq_int(result.valid, 1, "committed audit is valid");
    expect_eq_u32(result.status, BIST_HD_STATUS_OK, "status is OK");
    expect_eq_u32(result.duration_ms, 12u, "duration is the committed value");

    bist_hd_ctx_commit(BIST_HD_AUDIT_CPU, BIST_HD_STATUS_FAIL, 3u);
    expect_eq_int(bist_hd_agent_audit_get(BIST_HD_AUDIT_CPU, &result), 0,
                  "get after second commit succeeds");
    expect_eq_u32(result.status, BIST_HD_STATUS_FAIL, "status is the latest value");
    expect_eq_u32(result.duration_ms, 3u, "duration is the latest value");
}

static void scenario_lock_lp_protection(void)
{
    /* Denied lockdown aborts start before AGENT_READY or worker startup. */
    g_lock_lp_protection_result = -1;
    expect_eq_int(bist_hd_agent_start(), -1, "denied lockdown aborts agent_start");
    expect_eq_int(g_lock_lp_protection_calls, 1, "lockdown attempted once on failed start");
    expect_eq_int(g_sent_count, 0, "AGENT_READY withheld when lockdown fails");

    /* Succeeding lockdown starts the agent and sends AGENT_READY. */
    g_lock_lp_protection_result = 0;
    agent_start();
    expect_eq_int(g_lock_lp_protection_calls, 2, "lockdown applied on retry");
    expect_eq_int(g_sent_count, 1, "AGENT_READY sent after lockdown succeeds");
    if (g_sent_count > 0) {
        expect_eq_int(g_sent[0].type, BIST_HD_MSG_AGENT_READY, "first sent frame is AGENT_READY");
    }

    /* A subsequent start is a no-op and does not re-lock. */
    expect_eq_int(bist_hd_agent_start(), 0, "second agent_start is a no-op");
    expect_eq_int(g_lock_lp_protection_calls, 2, "lockdown not re-applied");
}

int main(int argc, char **argv)
{
    const char *scenario;

    if (argc != 2) {
        printf("usage: %s <scenario>\n", argv[0]);
        return 2;
    }
    scenario = argv[1];

    g_sent_count = 0;
    g_send_result = 0;
    g_challenge_seq = 0;

    if (strcmp(scenario, "checkpoint_first_id") == 0) {
        scenario_checkpoint_first_id();
    } else if (strcmp(scenario, "checkpoint_step_is_one") == 0) {
        scenario_checkpoint_step_is_one();
    } else if (strcmp(scenario, "checkpoint_send_failure_consumes_id") == 0) {
        scenario_checkpoint_send_failure_consumes_id();
    } else if (strcmp(scenario, "diag_req_handled") == 0) {
        scenario_diag_req_handled();
    } else if (strcmp(scenario, "diag_ram_audit") == 0) {
        scenario_diag_ram_audit();
    } else if (strcmp(scenario, "audit_ctx") == 0) {
        scenario_audit_ctx();
    } else if (strcmp(scenario, "lock_lp_protection") == 0) {
        scenario_lock_lp_protection();
    } else {
        printf("unknown scenario '%s'\n", scenario);
        return 2;
    }

    if (g_failures != 0) {
        printf("%s: %d failure(s)\n", scenario, g_failures);
        return 1;
    }
    printf("%s: ok\n", scenario);
    return 0;
}

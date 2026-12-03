/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * OS-neutral Host Diagnostic Agent state machine.
 * Transport and OS primitives come from platform adapters (IDF today).
 *
 * Handles LP_STATUS, Q&A CHALLENGE, CHECKPOINT reporting, and DIAG_REQ
 * catalog audit dispatch.
 * SAFE_STATE_NOTIFY may arrive on the wire; the companion owns safe
 * state (e.g. stops feeding LP WDT) regardless.
 */

#include "bist_hd_agent.h"

#include "bist_hd_audits.h"
#include "bist_hd_platform.h"
#include "bist_hd_protocol.h"
#include "bist_hd_transport.h"
#include "bist_log.h"

#include "bist_conf.h"

#ifdef CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP
static const char *TAG = "hd_agent";
#endif

static int s_started;
static int s_have_seq;
static uint16_t s_last_seq;
static bist_hd_audit_result_t s_audit[BIST_HD_AUDIT_COUNT];

#ifdef CONFIG_ESP_BIST_HD_AUDIT_CHECKPOINT
/*
 * Deferred checkpoint: the main loop sets s_ckpt_pending_seq via
 * bist_hd_checkpoint_reached(); the agent worker sends it just before
 * the CHALLENGE answer.  At that point the companion is blocked in its
 * recv loop waiting for the ANSWER, so the HP→LP send cannot collide
 * with a concurrent LP→HP send (which would stall on the shared
 * mailbox semaphore).
 */
static volatile uint32_t s_ckpt_pending_seq;

static void send_checkpoint(void)
{
    uint32_t seq = s_ckpt_pending_seq;
    if (seq == 0u) {
        return;
    }
    s_ckpt_pending_seq = 0u;

    bist_hd_msg_t ckpt = {0};
    ckpt.type = BIST_HD_MSG_CHECKPOINT;
    ckpt.audit_id = BIST_HD_AUDIT_CHECKPOINT;
    ckpt.payload = seq;
    (void)bist_hd_transport_send(&ckpt, 500);
}
#endif

static int accept_seq(uint16_t seq)
{
    if (s_have_seq && bist_hd_seq_is_stale(s_last_seq, seq)) {
        return 0;
    }
    s_last_seq = seq;
    s_have_seq = 1;
    return 1;
}

static void agent_worker(void *arg)
{
    (void)arg;

    while (1) {
        bist_hd_msg_t msg;
        int err = bist_hd_transport_recv(&msg, -1);
        if (err != 0) {
            bist_hd_platform_sleep_ms(1);
            continue;
        }

        if (msg.type == BIST_HD_MSG_LP_STATUS) {
            (void)bist_hd_platform_lp_status_push(msg.payload);
            continue;
        }

        if (msg.type == BIST_HD_MSG_CHALLENGE) {
            if (!accept_seq(msg.seq)) {
                continue;
            }
#ifdef CONFIG_ESP_BIST_HD_AUDIT_CHECKPOINT
            send_checkpoint();
#endif
            (void)bist_hd_audit_handle_challenge(&msg);
            continue;
        }

        if (msg.type == BIST_HD_MSG_DIAG_REQ) {
            if (!accept_seq(msg.seq)) {
                continue;
            }
            (void)bist_hd_audit_handle_diag(&msg);
            continue;
        }
    }
}

int bist_hd_agent_start(void)
{
    bist_hd_msg_t ready = {0};

    if (s_started) {
        return 0;
    }

    if (bist_hd_platform_init() != 0) {
        return -1;
    }
    if (bist_hd_transport_init() != 0) {
        return -1;
    }

    bist_hd_transport_flush();

#ifdef CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP
    /* Lock LP protection before sending AGENT_READY; withhold handshake on failure. */
    if (bist_hd_platform_lock_lp_protection() != 0) {
        ESP_LOGE(TAG, "LP protection lockdown failed");
        return -1;
    }
#endif

    ready.type = BIST_HD_MSG_AGENT_READY;
    if (bist_hd_transport_send(&ready, 10000) != 0) {
        return -1;
    }

    if (bist_hd_platform_start_worker(agent_worker, NULL) != 0) {
        return -1;
    }

    s_started = 1;
    return 0;
}

int bist_hd_agent_wait_lp_status(uint32_t *status_out, uint32_t expect_flag, int32_t timeout_ms)
{
    uint32_t start_ms;

    if (status_out == NULL) {
        return -1;
    }

    start_ms = bist_hd_platform_time_ms();

    for (;;) {
        uint32_t status = 0;
        int32_t wait_ms = timeout_ms;
        int err;

        if (timeout_ms >= 0) {
            uint32_t elapsed = bist_hd_platform_time_ms() - start_ms;
            if (elapsed >= (uint32_t)timeout_ms) {
                return -1;
            }
            wait_ms = (int32_t)((uint32_t)timeout_ms - elapsed);
        }

        err = bist_hd_platform_lp_status_pop(&status, wait_ms);
        if (err != 0) {
            return err;
        }
        if ((status & expect_flag) != 0u) {
            *status_out = status;
            return 0;
        }
    }
}

int bist_hd_checkpoint_reached(void)
{
#ifdef CONFIG_ESP_BIST_HD_AUDIT_CHECKPOINT
    static uint32_t s_ckpt_seq;
    s_ckpt_seq++;
    s_ckpt_pending_seq = s_ckpt_seq;
    return 0;
#else
    return -1;
#endif
}

void bist_hd_ctx_commit(uint8_t audit_id, uint32_t status, uint32_t duration_ms)
{
    bist_hd_audit_result_t *rec;
    uint32_t key;

    if (audit_id >= (uint8_t)BIST_HD_AUDIT_COUNT) {
        return;
    }

    key = bist_hd_platform_irq_lock();
    rec = &s_audit[audit_id];
    rec->valid = 1u;
    rec->status = status;
    rec->duration_ms = duration_ms;
    bist_hd_platform_irq_unlock(key);
}

int bist_hd_agent_audit_get(uint8_t audit_id, bist_hd_audit_result_t *out)
{
    uint32_t key;

    if (out == NULL || audit_id >= (uint8_t)BIST_HD_AUDIT_COUNT) {
        return -1;
    }

    key = bist_hd_platform_irq_lock();
    *out = s_audit[audit_id];
    bist_hd_platform_irq_unlock(key);
    return 0;
}

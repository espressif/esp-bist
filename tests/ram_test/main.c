#include "rom/ets_sys.h"
#include "bist_esp.h"
#include "bist_log.h"
#include "unity.h"

static const char *TAG = "ram_test";

void setUp(void) {}
void tearDown(void) {}

void test_BIST_ram_march_a(void)
{
    bist_esp_err_t ret = bist_ram_test_march_a();
    TEST_ASSERT_EQUAL(BIST_ESP_OK, ret);
}

void test_BIST_ram_march_x(void)
{
    bist_esp_err_t ret = bist_ram_test_march_x();
    TEST_ASSERT_EQUAL(BIST_ESP_OK, ret);
}

void test_BIST_ram_abraham(void)
{
    bist_ram_abraham_progress_t p;

    /* Boot-time .dram0.data initialization must be valid before any reset(). */
    TEST_ASSERT_EQUAL(BIST_ESP_OK, bist_ram_test_abraham_get_progress(&p));
    TEST_ASSERT_EQUAL_UINT32(0, p.pairs_completed);
    TEST_ASSERT_EQUAL_UINT32(0, p.cycles_completed);
    TEST_ASSERT_EQUAL_UINT32(0, p.next_pair_i);
    TEST_ASSERT_EQUAL_UINT32(1, p.next_pair_j);

    bist_ram_test_abraham_reset();
    bist_esp_err_t ret = bist_ram_test_abraham();
    TEST_ASSERT_EQUAL(BIST_ESP_OK, ret);
}

/*
 * abraham_full() is the only run that covers every partition pair, so the
 * coverage counters are checked here instead of in a second full pass (the
 * schedule is C(N,2) pairs, ~43k on an ESP32-P4 standalone image).
 * One complete cycle must advance pairs_completed to total_pairs, wrap the
 * schedule once, and land back on pair (0,1).
 */
void test_BIST_ram_abraham_full(void)
{
    bist_ram_abraham_progress_t p;

    bist_esp_err_t ret = bist_ram_test_abraham_full();
    TEST_ASSERT_EQUAL(BIST_ESP_OK, ret);

    TEST_ASSERT_EQUAL(BIST_ESP_OK, bist_ram_test_abraham_get_progress(&p));
    TEST_ASSERT_EQUAL_UINT32(p.total_pairs, p.pairs_completed);
    TEST_ASSERT_EQUAL_UINT32(1, p.cycles_completed);
    TEST_ASSERT_EQUAL_UINT32(0, p.next_pair_i);
    TEST_ASSERT_EQUAL_UINT32(1, p.next_pair_j);

    /* Diagnostic only: this build has no newlib stdio, so log through
     * ESP_LOGI (the same path the metrics app uses) instead of printf. */
    ESP_LOGI(TAG, "abraham_schedule partitions=%u pairs=%u partition_words=%u",
             (unsigned)p.num_partitions, (unsigned)p.total_pairs,
             (unsigned)p.partition_words);
}

/*
 * A single bist_ram_test_abraham() call walks one partition pair, so a full
 * coverage cycle of the tested span needs total_pairs calls. This checks the
 * schedule accounting used as IEC 60730 H.2.19.1 evidence. The application
 * must also show that a cycle completes within its fault-detection interval.
 */
void test_BIST_ram_abraham_progress(void)
{
    bist_ram_abraham_progress_t p;

    /* NULL is rejected with the RAM test error code. */
    TEST_ASSERT_EQUAL(BIST_ESP_RAM_TEST_ERR, bist_ram_test_abraham_get_progress(NULL));

    bist_ram_test_abraham_reset();
    TEST_ASSERT_EQUAL(BIST_ESP_OK, bist_ram_test_abraham_get_progress(&p));

    TEST_ASSERT_GREATER_THAN_UINT32(0, p.partition_words);
    TEST_ASSERT_GREATER_THAN_UINT32(0, p.num_partitions);
    TEST_ASSERT_GREATER_THAN_UINT32(0, p.total_pairs);
    TEST_ASSERT_EQUAL_UINT32(0, p.pairs_completed);
    TEST_ASSERT_EQUAL_UINT32(0, p.cycles_completed);
    TEST_ASSERT_EQUAL_UINT32(0, p.next_pair_i);
    TEST_ASSERT_EQUAL_UINT32(1, p.next_pair_j);

    /* Reported pair count matches C(N,2) for the span the linker produced. */
    if (p.num_partitions > 1) {
        TEST_ASSERT_EQUAL_UINT32((p.num_partitions * (p.num_partitions - 1)) / 2, p.total_pairs);
    } else {
        TEST_ASSERT_EQUAL_UINT32(1, p.total_pairs);
    }

    /* One call walks one pair, counts it, and advances the schedule. */
    TEST_ASSERT_EQUAL(BIST_ESP_OK, bist_ram_test_abraham());
    TEST_ASSERT_EQUAL(BIST_ESP_OK, bist_ram_test_abraham_get_progress(&p));
    TEST_ASSERT_EQUAL_UINT32(1, p.pairs_completed);
    TEST_ASSERT_EQUAL_UINT32(0, p.cycles_completed);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_BIST_ram_march_a);
    RUN_TEST(test_BIST_ram_march_x);
    RUN_TEST(test_BIST_ram_abraham);
    RUN_TEST(test_BIST_ram_abraham_full);
    RUN_TEST(test_BIST_ram_abraham_progress);
    return UNITY_END();
}

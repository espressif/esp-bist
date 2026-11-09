/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Host-native unit tests for bist_ram_schedule.h.
 *
 * The device-only ram_test app walks whatever span the linker produces, so on
 * a real image only a handful of pairs are ever executed (the full cycle is
 * C(N,2) calls, N ~ 290 on ESP32-P4 standalone). These host tests cover the
 * full traversal, the wrap and the index validation that the on-target test
 * cannot reach in bounded time.
 */

#include "bist_ram_schedule.h"

#include <stdint.h>
#include <stdio.h>

static int g_failures;

static void expect_u32(uint32_t got, uint32_t expected, const char *msg)
{
    if (got != expected) {
        printf("FAIL: %s: got %u, expected %u\n", msg, (unsigned)got, (unsigned)expected);
        g_failures++;
    }
}

static void expect_true(int cond, const char *msg)
{
    if (!cond) {
        printf("FAIL: %s\n", msg);
        g_failures++;
    }
}

static void test_partitions(void)
{
    expect_u32(bist_ram_abraham_partitions(0U, 512U), 0U, "0 words, 512-word partitions");
    expect_u32(bist_ram_abraham_partitions(1U, 512U), 1U, "1 word rounds up to one partition");
    expect_u32(bist_ram_abraham_partitions(512U, 512U), 1U, "exactly one partition");
    expect_u32(bist_ram_abraham_partitions(513U, 512U), 2U, "one word over spills into a second");
    expect_u32(bist_ram_abraham_partitions(150000U, 512U), 293U, "P4-sized span");
    expect_u32(bist_ram_abraham_partitions(4096U, 0U), 0U, "zero partition size is rejected");
    expect_u32(bist_ram_abraham_partitions(UINT32_MAX, UINT32_MAX), 1U,
               "ceiling division does not overflow");
}

static void test_pairs_total(void)
{
    /* A single-partition span still walks the whole span in one call. */
    expect_u32(bist_ram_abraham_pairs_total(0U), 0U, "empty span is rejected");
    expect_u32(bist_ram_abraham_pairs_total(1U), 1U, "1 partition reports one walk");
    expect_u32(bist_ram_abraham_pairs_total(2U), 1U, "C(2,2) = 1");
    expect_u32(bist_ram_abraham_pairs_total(3U), 3U, "C(3,2) = 3");
    expect_u32(bist_ram_abraham_pairs_total(4U), 6U, "C(4,2) = 6");
    expect_u32(bist_ram_abraham_pairs_total(293U), 42778U, "C(293,2) for the P4 standalone span");
}

static void test_pairs_total_wide(void)
{
    expect_u32(bist_ram_abraham_pairs_total(65537U), 2147516416U, "C(65537,2) survives 32-bit wrap");
    expect_u32(bist_ram_abraham_pairs_total(BIST_RAM_ABRAHAM_MAX_PARTITIONS),
               4294930221U, "largest representable pair count");
    expect_u32(bist_ram_abraham_pairs_total(BIST_RAM_ABRAHAM_MAX_PARTITIONS + 1U),
               0U, "pair count overflow is rejected");
    expect_u32(bist_ram_abraham_pairs_total(bist_ram_abraham_partitions(150000U, 1U)),
               0U, "P4-sized span rejects an overflowing one-word schedule");
}

static void test_pair_valid(void)
{
    expect_true(!bist_ram_abraham_pair_valid(0U, 1U, 0U), "empty span rejects pair");
    expect_true(bist_ram_abraham_pair_valid(0U, 1U, 1U), "single partition uses canonical pair");
    expect_true(!bist_ram_abraham_pair_valid(0xFFFFFFFFU, 0xFFFFFFFFU, 1U),
                "single partition rejects corrupted all-ones pair");

    expect_true(bist_ram_abraham_pair_valid(0U, 1U, 2U), "(0,1) valid for N=2");
    expect_true(!bist_ram_abraham_pair_valid(1U, 2U, 2U), "i must stay below N-1");
    expect_true(!bist_ram_abraham_pair_valid(0U, 2U, 2U), "j must stay below N");

    /* Equal or descending indices are never scheduled. */
    expect_true(!bist_ram_abraham_pair_valid(1U, 1U, 4U), "i == j rejected");
    expect_true(!bist_ram_abraham_pair_valid(2U, 1U, 4U), "j < i rejected");

    /* Corrupted all-ones or all-zero pair indices. */
    expect_true(!bist_ram_abraham_pair_valid(0xFFFFFFFFU, 0xFFFFFFFFU, 4U),
                "all-ones corrupted pair rejected");
    expect_true(!bist_ram_abraham_pair_valid(0U, 0U, 4U), "all-zero corrupted pair rejected");
}

/*
 * Walk one full cycle and check that every C(N,2) pair appears exactly once,
 * in ascending order, and that the schedule wraps exactly at the end.
 */
static void test_full_cycle(uint32_t partitions)
{
    uint32_t i = 0U;
    uint32_t j = 1U;
    uint32_t total = bist_ram_abraham_pairs_total(partitions);
    uint32_t seen = 0U;
    uint32_t prev_i = 0U;
    uint32_t prev_j = 0U;
    int wrapped_early = 0;
    int out_of_order = 0;
    uint32_t expected_i = 0U;
    uint32_t expected_j = 1U;

    for (uint32_t n = 0U; n < total; n++) {
        if (!bist_ram_abraham_pair_valid(i, j, partitions)) {
            printf("FAIL: N=%u step %u yielded invalid pair (%u,%u)\n",
                   (unsigned)partitions, (unsigned)n, (unsigned)i, (unsigned)j);
            g_failures++;
            return;
        }
        /* Lexicographic order: the walk must not revisit or skip entries. */
        int ordered = (n == 0U) || (i > prev_i) || (i == prev_i && j > prev_j);
        if (!ordered) {
            out_of_order = 1;
        }
        if (i != expected_i || j != expected_j) {
            printf("FAIL: N=%u step %u pair (%u,%u) != expected (%u,%u)\n",
                   (unsigned)partitions, (unsigned)n,
                   (unsigned)i, (unsigned)j, (unsigned)expected_i, (unsigned)expected_j);
            g_failures++;
            return;
        }
        prev_i = i;
        prev_j = j;
        seen++;

        if (bist_ram_abraham_pair_advance(&i, &j, partitions) && n + 1U != total) {
            wrapped_early = 1;
        }

        expected_j++;
        if (expected_j >= partitions) {
            expected_i++;
            expected_j = expected_i + 1U;
        }
        if (expected_i >= partitions - 1U) {
            expected_i = 0U;
            expected_j = 1U;
        }
    }

    expect_u32(seen, total, "every scheduled pair is walked exactly once");
    expect_true(!out_of_order, "pairs ascend lexicographically");
    expect_true(!wrapped_early, "schedule wraps only after the final pair");
    expect_u32(i, 0U, "schedule returns to i=0 after a full cycle");
    expect_u32(j, 1U, "schedule returns to j=1 after a full cycle");
}

static void test_cycles(void)
{
    for (uint32_t partitions = 2U; partitions <= 8U; partitions++) {
        test_full_cycle(partitions);
    }
    test_full_cycle(64U);
}

static void test_single_partition_static(void)
{
    uint32_t i = 7U;
    uint32_t j = 9U;

    /* A single-partition span never advances and never reports a wrap. */
    expect_true(!bist_ram_abraham_pair_advance(&i, &j, 0U), "N=0 does not wrap");
    expect_true(!bist_ram_abraham_pair_advance(&i, &j, 1U), "N=1 does not wrap");
    expect_u32(i, 7U, "N=1 leaves i untouched");
    expect_u32(j, 9U, "N=1 leaves j untouched");
}

/* Reproduces the schedule a caller sees across successive single-pair calls. */
static void test_incremental_wrap(void)
{
    const uint32_t partitions = 4U; /* C(4,2) = 6 */
    uint32_t i = 0U;
    uint32_t j = 1U;
    uint32_t cycles = 0U;
    uint32_t pairs = 0U;

    for (uint32_t call = 0U; call < 13U; call++) {
        if (!bist_ram_abraham_pair_valid(i, j, partitions)) {
            printf("FAIL: incremental step %u invalid pair (%u,%u)\n",
                   (unsigned)call, (unsigned)i, (unsigned)j);
            g_failures++;
            return;
        }
        if (bist_ram_abraham_pair_advance(&i, &j, partitions)) {
            cycles++;
        }
        pairs++;
    }

    expect_u32(pairs, 13U, "pair counter advances once per call");
    expect_u32(cycles, 2U, "two full cycles complete in 12 calls, so 13 calls wrap twice");
    expect_u32(i, 0U, "13 calls land on the second pair of the third cycle");
    expect_u32(j, 2U, "13 calls land on (0,2)");
}

int main(void)
{
    test_partitions();
    test_pairs_total();
    test_pairs_total_wide();
    test_pair_valid();
    test_cycles();
    test_single_partition_static();
    test_incremental_wrap();

    if (g_failures != 0) {
        printf("%d failure(s)\n", g_failures);
        return 1;
    }
    printf("All bist_ram_schedule tests passed\n");
    return 0;
}

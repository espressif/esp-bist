/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * This file is part of Espressif's BIST (Built-In Self Test) Library.
 *
 * BIST library is free software: you can redistribute it and/or modify it under the terms of the GNU Lesser General Public License
 * as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version.
 *
 * BIST library is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
 * warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License along with BIST library. If not, see
 * <https://www.gnu.org/licenses/lgpl-3.0.html>.
 */

/**
 * @file bist_ram_schedule.h
 * @brief Abraham time-division pair schedule arithmetic.
 *
 * Header-only, integer-only helpers describing which partition pair the
 * time-division Abraham test executes on each call, and when a full coverage
 * cycle completes. Kept free of target headers so the same code path runs in
 * the firmware and in the host unit test (see tests/unit/ram_schedule).
 *
 * The schedule enumerates every unordered pair (i, j) with i < j over the
 * N partitions of the tested span, which is C(N, 2) pairs. One pair is tested
 * per call, so a full coverage cycle needs C(N, 2) calls.
 */

#pragma once

#include <stdint.h>

/* Largest N for which C(N, 2) fits in uint32_t. */
#define BIST_RAM_ABRAHAM_MAX_PARTITIONS 92682U

/**
 * @brief Number of partitions the tested span is divided into.
 *
 * @param words            Span size in 32-bit words.
 * @param partition_words  Partition size in 32-bit words (must be non-zero).
 * @return Ceiling of words / partition_words, or 0 if partition_words is 0.
 */
static inline uint32_t bist_ram_abraham_partitions(uint32_t words, uint32_t partition_words)
{
    if (partition_words == 0U) {
        return 0U;
    }
    return (words / partition_words) + ((words % partition_words) != 0U);
}

/**
 * @brief Number of partition pairs in one full coverage cycle.
 *
 * C(N, 2) for N >= 2. A single-partition span is reported as one pair because
 * that one call still walks the whole span (with an unused second partition).
 *
 * @param partitions Number of partitions.
 * @return Pair count, or 0 if the span is empty or the count exceeds uint32_t.
 */
static inline uint32_t bist_ram_abraham_pairs_total(uint32_t partitions)
{
    if (partitions == 0U || partitions > BIST_RAM_ABRAHAM_MAX_PARTITIONS) {
        return 0U;
    }
    if (partitions == 1U) {
        return 1U;
    }
    return (uint32_t)(((uint64_t)partitions * (uint64_t)(partitions - 1U)) / 2U);
}

/**
 * @brief Check that a (i, j) pair index is inside the schedule.
 *
 * For a single-partition span (partitions == 1), the canonical schedule entry
 * is (0, 1). For partitions >= 2, requires i < j < partitions.
 *
 * @param i          First partition index.
 * @param j          Second partition index (must be greater than i).
 * @param partitions Number of partitions.
 * @return 1 if the pair is a valid schedule entry, else 0.
 */
static inline int bist_ram_abraham_pair_valid(uint32_t i, uint32_t j, uint32_t partitions)
{
    if (partitions == 0U || partitions > BIST_RAM_ABRAHAM_MAX_PARTITIONS) {
        return 0;
    }
    if (partitions == 1U) {
        return i == 0U && j == 1U;
    }
    return (i < partitions - 1U) && (j < partitions) && (j > i);
}

/**
 * @brief Advance the pair index to the next entry of the schedule.
 *
 * Walks (0,1), (0,2), ... (0,N-1), (1,2), ... (N-2,N-1) and then wraps back
 * to (0,1).
 *
 * @param i          In/out first partition index.
 * @param j          In/out second partition index.
 * @param partitions Number of partitions.
 * @return 1 if the schedule wrapped (a full cycle just completed), else 0.
 */
static inline int bist_ram_abraham_pair_advance(uint32_t *i, uint32_t *j, uint32_t partitions)
{
    if (partitions <= 1U) {
        return 0;
    }

    (*j)++;
    if (*j >= partitions) {
        (*i)++;
        *j = *i + 1U;
    }
    if (*i >= partitions - 1U) {
        *i = 0U;
        *j = 1U;
        return 1;
    }
    return 0;
}

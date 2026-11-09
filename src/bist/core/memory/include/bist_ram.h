/*
 * Copyright (c) 2024 Espressif Systems (Shanghai) Co., Ltd.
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
 * @file bist_ram.h
 * @brief RAM integrity testing using March algorithms
 *
 * Implements March A and March X for Class B RAM faults. When
 * CONFIG_ESP_BIST_RAM_ABRAHAM_TEST is set (standalone Class C only), also
 * implements the Abraham algorithm. Tests are non-destructive: original RAM
 * content is backed up and restored.
 *
 * - March A: 3-step algorithm (Write 0, Read 0/Write 1, Read 1)
 * - March X: 5-step algorithm with alternating ascending and descending passes
 * - Abraham: 10-element (30 operations per cell) algorithm per IEC 60730-1
 *   Annex H H.2.19.1, using time-division over partition pairs for inter-word
 *   coupling fault coverage without requiring a full-RAM backup buffer.
 *   Compiled only for the standalone image.
 */

#pragma once

#include <stdint.h>
#include <stddef.h>
#include "bist_esp_types.h"
#ifndef __ZEPHYR__
#include "bist_conf.h"
#endif

/**
 * @brief Test RAM integrity using March A algorithm
 *
 * Executes 3-step March A algorithm:
 * 1. Write 0 to all cells (ascending)
 * 2. Read 0, write 1 (ascending)
 * 3. Read 1 from all cells (ascending)
 *
 * Backs up original RAM content before test and restores after.
 * Test region defined by linker symbols _bist_ram_test_start/_end
 * (or _bist_hp_ram_start/_end when host RAM audit is active).
 *
 * @return BIST_ESP_OK if RAM passes test
 * @return BIST_ESP_RAM_TEST_ERR if mismatch detected
 */
bist_esp_err_t bist_ram_test_march_a(void);

/**
 * @brief Test RAM integrity using March X algorithm
 *
 * Executes 5-step March X algorithm:
 * 1. Write 0 to all cells (ascending)
 * 2. Read 0, write 1 (ascending)
 * 3. Read 1, write 0 (descending)
 * 4. Read 0, write 1 (ascending)
 * 5. Read 1, write 0 (descending)
 *
 * More comprehensive than March A. Backs up and restores RAM content.
 * Test region defined by linker symbols _bist_ram_test_start/_end
 * (or _bist_hp_ram_start/_end when host RAM audit is active).
 *
 * @return BIST_ESP_OK if RAM passes test
 * @return BIST_ESP_RAM_TEST_ERR if mismatch detected
 */
bist_esp_err_t bist_ram_test_march_x(void);

#if defined(CONFIG_ESP_BIST_RAM_ABRAHAM_TEST)
/**
 * @brief Test RAM integrity using Abraham algorithm (one time-division period)
 *
 * Executes the IEC 60730-1 Annex H H.2.19.1 Abraham algorithm on one pair of
 * RAM partitions, then advances the internal pair index after a successful call.
 * The algorithm uses 10 march elements (30 operations per cell) to detect:
 *   - Stuck-At Faults (SAF)
 *   - Transition Faults (TF)
 *   - Inter-word Coupling Faults (CF) in the tested pair
 *   - Address Decoder Faults (AF)
 *
 * After all C(N,2) pairs have been tested (one per call), the schedule wraps.
 * Backs up and restores RAM content for both partitions under test.
 * Test region defined by linker symbols _bist_ram_test_start/_end
 * (or _bist_hp_ram_start/_end when host RAM audit is active).
 *
 * @return BIST_ESP_OK if RAM passes test
 * @return BIST_ESP_RAM_TEST_ERR if RAM pattern mismatch is detected, the RAM
 *         span is invalid, or the progress state is corrupted
 */
bist_esp_err_t bist_ram_test_abraham(void);

/**
 * @brief Reset Abraham time-division pair schedule to the first pair
 *
 * Resets the internal pair index to (0, 1), clears pairs_completed and
 * cycles_completed, and writes the progress integrity magic word.
 * Call once at startup or before beginning a new full coverage cycle.
 */
void bist_ram_test_abraham_reset(void);

/**
 * @brief Abraham time-division schedule and coverage progress.
 *
 * @see bist_ram_test_abraham_get_progress()
 */
typedef struct {
    uint32_t partition_words;  /**< Partition size in 32-bit words. */
    uint32_t num_partitions;   /**< Partitions in the tested span. */
    uint32_t total_pairs;      /**< Pairs in one full cycle: C(num_partitions, 2). */
    uint32_t next_pair_i;      /**< First index of the next scheduled pair. */
    uint32_t next_pair_j;      /**< Second index of the next scheduled pair. */
    uint32_t pairs_completed;  /**< Successful pair walks since the last reset. */
    uint32_t cycles_completed; /**< Full C(N,2) cycles completed since the last reset. */
} bist_ram_abraham_progress_t;

/**
 * @brief Read the Abraham time-division schedule and coverage progress.
 *
 * A single call to bist_ram_test_abraham() tests one partition pair, so a
 * complete coverage cycle of the tested span needs @c total_pairs calls.
 * An application that calls the test once per main loop can use this to
 * verify that a cycle completes within its fault detection time and that no
 * partition pair is skipped.
 *
 * @param out Destination for the progress snapshot; must not be NULL.
 *
 * @return BIST_ESP_OK on success
 * @return BIST_ESP_RAM_TEST_ERR if out is NULL, the RAM span is invalid,
 *         or the progress state is corrupted
 */
bist_esp_err_t bist_ram_test_abraham_get_progress(bist_ram_abraham_progress_t *out);

/**
 * @brief Run Abraham algorithm over all partition pairs (full coverage)
 *
 * Resets the pair schedule and runs the Abraham sequence for every C(N,2)
 * partition pair. Suitable for post-boot thorough RAM verification.
 * Returns on the first failure encountered.
 *
 * @return BIST_ESP_OK if all pairs pass
 * @return BIST_ESP_RAM_TEST_ERR if any pair fails, the RAM span is invalid,
 *         or the progress state is corrupted
 */
bist_esp_err_t bist_ram_test_abraham_full(void);
#endif /* CONFIG_ESP_BIST_RAM_ABRAHAM_TEST */

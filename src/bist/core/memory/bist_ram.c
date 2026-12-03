/*
 * Copyright (c) 2024 Espressif Systems (Shanghai) Co., Ltd.
 *
 * This file is part of Espressif's BIST (Built-In Self Test) Library.
 *
 * BIST library is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version.
 *
 * BIST library is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
 * warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along with BIST library. If not, see
 * <https://www.gnu.org/licenses/>.
 */

#include <stdbool.h>
#include "bist_ram.h"
#include "bist_irq_lock.h"
#ifdef CONFIG_ESP_BIST_RAM_ABRAHAM_TEST
#include "bist_ram_schedule.h"
#endif

#if defined(CONFIG_ESP_BIST_MEMORY_RAM_TEST) || \
    (defined(CONFIG_ESP_BIST_HD_AUDIT_RAM) && !defined(IS_ULP_COCPU))

/*
 * March A is the same loop everywhere. Standalone and the companion march
 * _bist_ram_test_start/_end with CONFIG_ESP_BIST_RAM_PARTITION_SIZE.
 * The host marches the live HP span with CONFIG_ESP_BIST_HD_RAM_PARTITION_SIZE,
 * so a shared HP/LP configuration can keep a small LP partition.
 */
#if defined(CONFIG_ESP_BIST_HD_AUDIT_RAM) && !defined(IS_ULP_COCPU)
#define BIST_ESP_RAM_BACKUP_CHUNK_SIZE CONFIG_ESP_BIST_HD_RAM_PARTITION_SIZE
extern uint32_t _bist_hp_ram_start;
extern uint32_t _bist_hp_ram_end;
#define BIST_RAM_SPAN_START _bist_hp_ram_start
#define BIST_RAM_SPAN_END   _bist_hp_ram_end
#else
#define BIST_ESP_RAM_BACKUP_CHUNK_SIZE CONFIG_ESP_BIST_RAM_PARTITION_SIZE
extern uint32_t _bist_ram_test_start;
extern uint32_t _bist_ram_test_end;
#define BIST_RAM_SPAN_START _bist_ram_test_start
#define BIST_RAM_SPAN_END   _bist_ram_test_end
#endif

_Static_assert(BIST_ESP_RAM_BACKUP_CHUNK_SIZE >= 1 &&
               BIST_ESP_RAM_BACKUP_CHUNK_SIZE <= 1024,
               "RAM partition size must be between 1 and 1024 words");

#define MARCH_STACK_SIZE 256

/*
 * Size is computed from the boundary symbols to avoid GP-relative relocation
 * overflow on RV32 LP with a large under-test region (GPREL is ±2KiB).
 */
static uint32_t bist_ram_test_words(void)
{
    return ((uint32_t)&BIST_RAM_SPAN_END - (uint32_t)&BIST_RAM_SPAN_START) / 4u;
}

/* March A/X store one partition. Standalone Abraham stores a second
 * partition in the same buffer so a pair can be restored after the walk. */
#ifdef CONFIG_ESP_BIST_RAM_ABRAHAM_TEST
#define BIST_RAM_BACKUP_PARTITIONS 2u
#else
#define BIST_RAM_BACKUP_PARTITIONS 1u
#endif
volatile uint32_t __attribute__((section(".dram0.safe_ram")))
backup_chunk[BIST_RAM_BACKUP_PARTITIONS * BIST_ESP_RAM_BACKUP_CHUNK_SIZE];

#ifdef CONFIG_ESP_BIST_RAM_ABRAHAM_TEST
/*
 * Schedule indices and progress counters in initialized .dram0.data, below
 * _bist_ram_test_start. Pre-initialized with the magic word at boot so any
 * mismatch indicates runtime corruption.
 */
#define BIST_RAM_ABRAHAM_PROGRESS_MAGIC 0x41425248u /* "ABRH" */

struct abraham_progress_state {
    uint32_t magic;
    uint32_t pairs_completed;
    uint32_t cycles_completed;
    uint32_t pair_i;
    uint32_t pair_j;
};

static volatile struct abraham_progress_state abraham_progress = {
    .magic = BIST_RAM_ABRAHAM_PROGRESS_MAGIC,
    .pairs_completed = 0U,
    .cycles_completed = 0U,
    .pair_i = 0U,
    .pair_j = 1U,
};
#endif

// Stack for the RAM test
static uint8_t __attribute__((section(".dram0.safe_ram"), aligned(16)))
ram_test_stack[MARCH_STACK_SIZE];

#define SAFE_RAM_BACKUP_WORDS (BIST_RAM_BACKUP_PARTITIONS * BIST_ESP_RAM_BACKUP_CHUNK_SIZE)
#define SAFE_RAM_STACK_WORDS  (MARCH_STACK_SIZE / sizeof(uint32_t))

/*
 * Run fn() with SP relocated to ram_test_stack (.dram0.safe_ram).
 * safe_ram sits outside the marched span, so the march algorithms can
 * test the entire linker-defined region — including the normal stack —
 * without ever corrupting their own frame.
 *
 * The caller's stack frames ARE inside the test region, but the chunk-based
 * backup/restore cycle saves them to backup_chunk before each test pass and
 * restores them afterwards, so they are intact when control returns here.
 */
static bist_esp_err_t run_on_safe_stack(bist_esp_err_t (*fn)(void))
{
    bist_esp_err_t result;
    uint8_t *safe_sp = ram_test_stack + MARCH_STACK_SIZE;
    uint32_t irq_key = bist_irq_lock();

    __asm__ volatile(
        "mv   t0, sp\n"
        "mv   sp, %[stk]\n"
        "addi sp, sp, -16\n"
        "sw   t0, 4(sp)\n"
        "sw   ra, 0(sp)\n"
        "jalr ra, 0(%[func])\n"
        "mv   %[ret], a0\n"
        "lw   ra, 0(sp)\n"
        "lw   t0, 4(sp)\n"
        "mv   sp, t0\n"
        : [ret] "=r"(result)
        : [stk] "r"(safe_sp), [func] "r"(fn)
        : "t0", "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7",
        "t1", "t2", "t3", "t4", "t5", "t6", "ra", "memory"
    );

    bist_irq_unlock(irq_key);

    return result;
}

static bool __attribute__((noinline)) march_a_steps(volatile uint32_t *buf, size_t words)
{
    // 1. ↑ {W0} (Write 0 in ascending order)
    for (size_t i = 0; i < words; i++) {
        buf[i] = 0;
    }

    // 2. ↑ {R0, W1} (Read 0, Write 1 in ascending order)
    ASM("bist_ram_test_march_a_step2:");
    for (size_t i = 0; i < words; i++) {
        if (buf[i] != 0) {
            return false;
        }
        buf[i] = 0xFFFFFFFF;
    }

    // 3. ↑ {R1} (Read 1 in ascending order)
    for (size_t i = 0; i < words; i++) {
        if (buf[i] != 0xFFFFFFFF) {
            return false;
        }
    }

    return true;
}

static bist_esp_err_t __attribute__((noinline)) march_a_impl(void)
{
    bool test_passed = true;
    volatile uint32_t *start_addr = (uint32_t *)&BIST_RAM_SPAN_START;
    volatile uint32_t dram_test_size = bist_ram_test_words();

    for (size_t offset = 0; offset < dram_test_size; offset += BIST_ESP_RAM_BACKUP_CHUNK_SIZE) {
        size_t current_chunk_size = ((offset + BIST_ESP_RAM_BACKUP_CHUNK_SIZE) > dram_test_size)
                                    ? (dram_test_size - offset)
                                    : BIST_ESP_RAM_BACKUP_CHUNK_SIZE;

        // Save the current chunk
        for (size_t i = 0; i < current_chunk_size; i++) {
            backup_chunk[i] = start_addr[offset + i];
        }

        test_passed = march_a_steps(&start_addr[offset], current_chunk_size);

        for (size_t i = 0; i < current_chunk_size; i++) {
            start_addr[offset + i] = backup_chunk[i];
        }

        if (!test_passed) {
            return BIST_ESP_RAM_TEST_ERR;
        }
    }

    return BIST_ESP_OK;
}

static bool __attribute__((noinline)) march_x_steps(volatile uint32_t *buf, size_t words)
{
    // 1. ↑ {W0} (Write 0 in ascending order)
    for (size_t i = 0; i < words; i++) {
        buf[i] = 0;
    }

    // 2. ↑ {R0, W1} (Read 0, Write 1 in ascending order)
    ASM("bist_ram_test_march_x_step2:");
    for (size_t i = 0; i < words; i++) {
        if (buf[i] != 0) {
            return false;
        }
        buf[i] = 0xFFFFFFFF; // Write 1
    }

    // 3. ↓ {R1, W0} (Read 1, Write 0 in descending order)
    for (size_t i = words; i != 0; i--) {
        if (buf[i - 1] != 0xFFFFFFFF) {
            return false;
        }
        buf[i - 1] = 0; // Write 0
    }

    // 4. ↑ {R0, W1} (Read 0, Write 1 in ascending order)
    for (size_t i = 0; i < words; i++) {
        if (buf[i] != 0) {
            return false;
        }
        buf[i] = 0xFFFFFFFF; // Write 1
    }

    // 5. ↓ {R1, W0} (Read 1, Write 0 in descending order)
    for (size_t i = words; i != 0; i--) {
        if (buf[i - 1] != 0xFFFFFFFF) {
            return false;
        }
        buf[i - 1] = 0; // Write 0
    }

    return true;
}

static bist_esp_err_t __attribute__((noinline)) march_x_impl(void)
{
    bool test_passed = true;
    volatile uint32_t *start_addr = (uint32_t *)&BIST_RAM_SPAN_START;
    volatile uint32_t dram_test_size = bist_ram_test_words();

    for (size_t offset = 0; offset < dram_test_size; offset += BIST_ESP_RAM_BACKUP_CHUNK_SIZE) {
        size_t current_chunk_size = ((offset + BIST_ESP_RAM_BACKUP_CHUNK_SIZE) > dram_test_size)
                                    ? (dram_test_size - offset)
                                    : BIST_ESP_RAM_BACKUP_CHUNK_SIZE;

        // Save the current chunk
        for (size_t i = 0; i < current_chunk_size; i++) {
            backup_chunk[i] = start_addr[offset + i];
        }

        test_passed = march_x_steps(&start_addr[offset], current_chunk_size);

        for (size_t i = 0; i < current_chunk_size; i++) {
            start_addr[offset + i] = backup_chunk[i];
        }

        if (!test_passed) {
            return BIST_ESP_RAM_TEST_ERR;
        }
    }

    return BIST_ESP_OK;
}

bist_esp_err_t bist_ram_test_march_a(void)
{
    if (!march_a_steps(backup_chunk, SAFE_RAM_BACKUP_WORDS) ||
            !march_a_steps((volatile uint32_t *)ram_test_stack, SAFE_RAM_STACK_WORDS)) {
        return BIST_ESP_RAM_TEST_ERR;
    }
    return run_on_safe_stack(march_a_impl);
}

bist_esp_err_t bist_ram_test_march_x(void)
{
    if (!march_x_steps(backup_chunk, SAFE_RAM_BACKUP_WORDS) ||
            !march_x_steps((volatile uint32_t *)ram_test_stack, SAFE_RAM_STACK_WORDS)) {
        return BIST_ESP_RAM_TEST_ERR;
    }
    return run_on_safe_stack(march_x_impl);
}

#ifdef CONFIG_ESP_BIST_RAM_ABRAHAM_TEST
/*
 * Abraham algorithm (IEC 60730-1 Annex H H.2.19.1) — WOM variant.
 *
 * Operates on the logical concatenation of two partitions (part_a ∪ part_b).
 * Ascending traversal: part_a[0..size_a), then part_b[0..size_b).
 * Descending traversal: part_b[size_b-1..0], then part_a[size_a-1..0].
 *
 * Sequence (10 elements, 30 ops/cell):
 *   ↕(w0)
 *   ↓(r0,w1) ↑(r1)       — Seq 1
 *   ↓(r1,w0) ↑(r0)       — Seq 2
 *   ↑(r0,w1) ↓(r1)       — Seq 3
 *   ↑(r1,w0) ↓(r0)       — Seq 4
 *   ↓(r0,w1,w0) ↑(r0)    — Seq 5
 *   ↑(r0,w1,w0) ↑(r0)    — Seq 6
 *   ↕(w1)
 *   ↑(r1,w0,w1) ↑(r1)    — Seq 7
 *   ↓(r1,w0,w1) ↑(r1)    — Seq 8
 */
static bool __attribute__((noinline)) abraham_steps(volatile uint32_t *part_a, size_t size_a,
                                                    volatile uint32_t *part_b, size_t size_b)
{
    bool test_passed = true;

    // --- ↕(w0): Initialize all cells to 0 ---
    for (size_t i = 0; i < size_a; i++) {
        part_a[i] = 0;
    }
    for (size_t i = 0; i < size_b; i++) {
        part_b[i] = 0;
    }

    // --- Seq 1: ↓(r0,w1) ↑(r1) ---
    ASM("bist_ram_test_abraham_seq1:");
    // ↓(r0,w1)
    for (size_t i = size_b; i != 0; i--) {
        if (part_b[i - 1] != 0) {
            test_passed = false;
            goto done_abraham;
        }
        part_b[i - 1] = 0xFFFFFFFF;
    }
    for (size_t i = size_a; i != 0; i--) {
        if (part_a[i - 1] != 0) {
            test_passed = false;
            goto done_abraham;
        }
        part_a[i - 1] = 0xFFFFFFFF;
    }
    // ↑(r1)
    for (size_t i = 0; i < size_a; i++) {
        if (part_a[i] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
    }
    for (size_t i = 0; i < size_b; i++) {
        if (part_b[i] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
    }

    // --- Seq 2: ↓(r1,w0) ↑(r0) ---
    // ↓(r1,w0)
    for (size_t i = size_b; i != 0; i--) {
        if (part_b[i - 1] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
        part_b[i - 1] = 0;
    }
    for (size_t i = size_a; i != 0; i--) {
        if (part_a[i - 1] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
        part_a[i - 1] = 0;
    }
    // ↑(r0)
    for (size_t i = 0; i < size_a; i++) {
        if (part_a[i] != 0) {
            test_passed = false;
            goto done_abraham;
        }
    }
    for (size_t i = 0; i < size_b; i++) {
        if (part_b[i] != 0) {
            test_passed = false;
            goto done_abraham;
        }
    }

    // --- Seq 3: ↑(r0,w1) ↓(r1) ---
    // ↑(r0,w1)
    for (size_t i = 0; i < size_a; i++) {
        if (part_a[i] != 0) {
            test_passed = false;
            goto done_abraham;
        }
        part_a[i] = 0xFFFFFFFF;
    }
    for (size_t i = 0; i < size_b; i++) {
        if (part_b[i] != 0) {
            test_passed = false;
            goto done_abraham;
        }
        part_b[i] = 0xFFFFFFFF;
    }
    // ↓(r1)
    for (size_t i = size_b; i != 0; i--) {
        if (part_b[i - 1] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
    }
    for (size_t i = size_a; i != 0; i--) {
        if (part_a[i - 1] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
    }

    // --- Seq 4: ↑(r1,w0) ↓(r0) ---
    // ↑(r1,w0)
    for (size_t i = 0; i < size_a; i++) {
        if (part_a[i] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
        part_a[i] = 0;
    }
    for (size_t i = 0; i < size_b; i++) {
        if (part_b[i] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
        part_b[i] = 0;
    }
    // ↓(r0)
    for (size_t i = size_b; i != 0; i--) {
        if (part_b[i - 1] != 0) {
            test_passed = false;
            goto done_abraham;
        }
    }
    for (size_t i = size_a; i != 0; i--) {
        if (part_a[i - 1] != 0) {
            test_passed = false;
            goto done_abraham;
        }
    }

    // --- Seq 5: ↓(r0,w1,w0) ↑(r0) ---
    // ↓(r0,w1,w0)
    for (size_t i = size_b; i != 0; i--) {
        if (part_b[i - 1] != 0) {
            test_passed = false;
            goto done_abraham;
        }
        part_b[i - 1] = 0xFFFFFFFF;
        part_b[i - 1] = 0;
    }
    for (size_t i = size_a; i != 0; i--) {
        if (part_a[i - 1] != 0) {
            test_passed = false;
            goto done_abraham;
        }
        part_a[i - 1] = 0xFFFFFFFF;
        part_a[i - 1] = 0;
    }
    // ↑(r0)
    for (size_t i = 0; i < size_a; i++) {
        if (part_a[i] != 0) {
            test_passed = false;
            goto done_abraham;
        }
    }
    for (size_t i = 0; i < size_b; i++) {
        if (part_b[i] != 0) {
            test_passed = false;
            goto done_abraham;
        }
    }

    // --- Seq 6: ↑(r0,w1,w0) ↑(r0) ---
    // ↑(r0,w1,w0)
    for (size_t i = 0; i < size_a; i++) {
        if (part_a[i] != 0) {
            test_passed = false;
            goto done_abraham;
        }
        part_a[i] = 0xFFFFFFFF;
        part_a[i] = 0;
    }
    for (size_t i = 0; i < size_b; i++) {
        if (part_b[i] != 0) {
            test_passed = false;
            goto done_abraham;
        }
        part_b[i] = 0xFFFFFFFF;
        part_b[i] = 0;
    }
    // ↑(r0)
    for (size_t i = 0; i < size_a; i++) {
        if (part_a[i] != 0) {
            test_passed = false;
            goto done_abraham;
        }
    }
    for (size_t i = 0; i < size_b; i++) {
        if (part_b[i] != 0) {
            test_passed = false;
            goto done_abraham;
        }
    }

    // --- ↕(w1): Reset all cells to 1 ---
    for (size_t i = 0; i < size_a; i++) {
        part_a[i] = 0xFFFFFFFF;
    }
    for (size_t i = 0; i < size_b; i++) {
        part_b[i] = 0xFFFFFFFF;
    }

    // --- Seq 7: ↑(r1,w0,w1) ↑(r1) ---
    // ↑(r1,w0,w1)
    for (size_t i = 0; i < size_a; i++) {
        if (part_a[i] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
        part_a[i] = 0;
        part_a[i] = 0xFFFFFFFF;
    }
    for (size_t i = 0; i < size_b; i++) {
        if (part_b[i] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
        part_b[i] = 0;
        part_b[i] = 0xFFFFFFFF;
    }
    // ↑(r1)
    for (size_t i = 0; i < size_a; i++) {
        if (part_a[i] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
    }
    for (size_t i = 0; i < size_b; i++) {
        if (part_b[i] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
    }

    // --- Seq 8: ↓(r1,w0,w1) ↑(r1) ---
    // ↓(r1,w0,w1)
    for (size_t i = size_b; i != 0; i--) {
        if (part_b[i - 1] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
        part_b[i - 1] = 0;
        part_b[i - 1] = 0xFFFFFFFF;
    }
    for (size_t i = size_a; i != 0; i--) {
        if (part_a[i - 1] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
        part_a[i - 1] = 0;
        part_a[i - 1] = 0xFFFFFFFF;
    }
    // ↑(r1)
    for (size_t i = 0; i < size_a; i++) {
        if (part_a[i] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
    }
    for (size_t i = 0; i < size_b; i++) {
        if (part_b[i] != 0xFFFFFFFF) {
            test_passed = false;
            goto done_abraham;
        }
    }

done_abraham:
    return test_passed;
}

static bist_esp_err_t __attribute__((noinline)) abraham_impl(void)
{
    bool test_passed;
    volatile uint32_t *start_addr = (uint32_t *)&BIST_RAM_SPAN_START;
    volatile uint32_t dram_test_size = bist_ram_test_words();

    uint32_t num_partitions = bist_ram_abraham_partitions((uint32_t)dram_test_size,
                                                          BIST_ESP_RAM_BACKUP_CHUNK_SIZE);
    if (bist_ram_abraham_pairs_total(num_partitions) == 0U) {
        return BIST_ESP_RAM_TEST_ERR;
    }

    // Determine partition pointers and sizes
    volatile uint32_t *part_a;
    volatile uint32_t *part_b;
    size_t size_a, size_b;

    if (num_partitions <= 1) {
        part_a = start_addr;
        size_a = dram_test_size;
        part_b = start_addr; // unused
        size_b = 0;
    } else {
        if (!bist_ram_abraham_pair_valid(abraham_progress.pair_i, abraham_progress.pair_j, num_partitions)) {
            return BIST_ESP_RAM_TEST_ERR;
        }

        size_t off_a = abraham_progress.pair_i * BIST_ESP_RAM_BACKUP_CHUNK_SIZE;
        size_t off_b = abraham_progress.pair_j * BIST_ESP_RAM_BACKUP_CHUNK_SIZE;

        size_a = ((off_a + BIST_ESP_RAM_BACKUP_CHUNK_SIZE) > dram_test_size)
                 ? (dram_test_size - off_a)
                 : BIST_ESP_RAM_BACKUP_CHUNK_SIZE;
        size_b = ((off_b + BIST_ESP_RAM_BACKUP_CHUNK_SIZE) > dram_test_size)
                 ? (dram_test_size - off_b)
                 : BIST_ESP_RAM_BACKUP_CHUNK_SIZE;

        part_a = &start_addr[off_a];
        part_b = &start_addr[off_b];
    }

    // Backup partition A
    for (size_t i = 0; i < size_a; i++) {
        backup_chunk[i] = part_a[i];
    }
    // Backup partition B
    for (size_t i = 0; i < size_b; i++) {
        backup_chunk[BIST_ESP_RAM_BACKUP_CHUNK_SIZE + i] = part_b[i];
    }

    test_passed = abraham_steps(part_a, size_a, part_b, size_b);

    // Restore partition A
    for (size_t i = 0; i < size_a; i++) {
        part_a[i] = backup_chunk[i];
    }
    // Restore partition B
    for (size_t i = 0; i < size_b; i++) {
        part_b[i] = backup_chunk[BIST_ESP_RAM_BACKUP_CHUNK_SIZE + i];
    }

    if (!test_passed) {
        return BIST_ESP_RAM_TEST_ERR;
    }
    return BIST_ESP_OK;
}

static uint32_t abraham_saturating_increment(uint32_t value)
{
    return value == UINT32_MAX ? UINT32_MAX : value + 1U;
}

static void abraham_progress_reset_state(void)
{
    abraham_progress.pair_i = 0U;
    abraham_progress.pair_j = 1U;
    abraham_progress.pairs_completed = 0U;
    abraham_progress.cycles_completed = 0U;
    abraham_progress.magic = BIST_RAM_ABRAHAM_PROGRESS_MAGIC;
}

/* Advance the schedule after one successful Abraham walk. */
static void abraham_advance_pair(uint32_t num_partitions)
{
    if (num_partitions <= 1) {
        abraham_progress.pairs_completed = abraham_saturating_increment(abraham_progress.pairs_completed);
        abraham_progress.cycles_completed = abraham_saturating_increment(abraham_progress.cycles_completed);
        return;
    }

    uint32_t i = abraham_progress.pair_i;
    uint32_t j = abraham_progress.pair_j;

    if (bist_ram_abraham_pair_advance(&i, &j, num_partitions)) {
        abraham_progress.cycles_completed = abraham_saturating_increment(abraham_progress.cycles_completed);
    }
    abraham_progress.pair_i = i;
    abraham_progress.pair_j = j;
    abraham_progress.pairs_completed = abraham_saturating_increment(abraham_progress.pairs_completed);
}

/* Reject corrupted progress magic or out-of-range pair indices. */
static bool abraham_progress_validate(uint32_t num_partitions)
{
    if (abraham_progress.magic != BIST_RAM_ABRAHAM_PROGRESS_MAGIC) {
        return false;
    }

    return bist_ram_abraham_pair_valid(abraham_progress.pair_i, abraham_progress.pair_j, num_partitions);
}

bist_esp_err_t bist_ram_test_abraham(void)
{
    volatile uint32_t dram_test_size = bist_ram_test_words();
    uint32_t num_partitions = bist_ram_abraham_partitions((uint32_t)dram_test_size,
                                                          BIST_ESP_RAM_BACKUP_CHUNK_SIZE);
    if (bist_ram_abraham_pairs_total(num_partitions) == 0U) {
        return BIST_ESP_RAM_TEST_ERR;
    }

    if (!abraham_progress_validate(num_partitions)) {
        return BIST_ESP_RAM_TEST_ERR;
    }

    if (!abraham_steps(backup_chunk, SAFE_RAM_BACKUP_WORDS,
                       (volatile uint32_t *)ram_test_stack, SAFE_RAM_STACK_WORDS)) {
        return BIST_ESP_RAM_TEST_ERR;
    }

    bist_esp_err_t result = run_on_safe_stack(abraham_impl);
    if (result == BIST_ESP_OK) {
        abraham_advance_pair(num_partitions);
    }
    return result;
}

void bist_ram_test_abraham_reset(void)
{
    abraham_progress_reset_state();
}

bist_esp_err_t bist_ram_test_abraham_get_progress(bist_ram_abraham_progress_t *out)
{
    if (out == NULL) {
        return BIST_ESP_RAM_TEST_ERR;
    }

    volatile uint32_t dram_test_size = bist_ram_test_words();
    uint32_t num_partitions = bist_ram_abraham_partitions((uint32_t)dram_test_size,
                                                          BIST_ESP_RAM_BACKUP_CHUNK_SIZE);
    uint32_t total_pairs = bist_ram_abraham_pairs_total(num_partitions);
    if (total_pairs == 0U) {
        return BIST_ESP_RAM_TEST_ERR;
    }

    if (!abraham_progress_validate(num_partitions)) {
        return BIST_ESP_RAM_TEST_ERR;
    }

    out->partition_words = BIST_ESP_RAM_BACKUP_CHUNK_SIZE;
    out->num_partitions = num_partitions;
    out->total_pairs = total_pairs;
    out->next_pair_i = abraham_progress.pair_i;
    out->next_pair_j = abraham_progress.pair_j;
    out->pairs_completed = abraham_progress.pairs_completed;
    out->cycles_completed = abraham_progress.cycles_completed;
    return BIST_ESP_OK;
}

bist_esp_err_t bist_ram_test_abraham_full(void)
{
    volatile uint32_t dram_test_size = bist_ram_test_words();
    uint32_t num_partitions = bist_ram_abraham_partitions((uint32_t)dram_test_size,
                                                          BIST_ESP_RAM_BACKUP_CHUNK_SIZE);
    uint32_t total_pairs = bist_ram_abraham_pairs_total(num_partitions);
    if (total_pairs == 0U) {
        return BIST_ESP_RAM_TEST_ERR;
    }

    bist_ram_test_abraham_reset();
    if (!abraham_progress_validate(num_partitions)) {
        return BIST_ESP_RAM_TEST_ERR;
    }

    if (!abraham_steps(backup_chunk, SAFE_RAM_BACKUP_WORDS,
                       (volatile uint32_t *)ram_test_stack, SAFE_RAM_STACK_WORDS)) {
        return BIST_ESP_RAM_TEST_ERR;
    }

    for (uint32_t p = 0; p < total_pairs; p++) {
        bist_esp_err_t err = run_on_safe_stack(abraham_impl);
        if (err != BIST_ESP_OK) {
            return err;
        }
        abraham_advance_pair(num_partitions);
    }

    return BIST_ESP_OK;
}

#endif /* CONFIG_ESP_BIST_RAM_ABRAHAM_TEST */

#endif /* CONFIG_ESP_BIST_MEMORY_RAM_TEST || HP HD RAM audit */

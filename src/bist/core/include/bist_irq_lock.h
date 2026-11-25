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
 * @file bist_irq_lock.h
 * @brief Standalone M-mode interrupt lock/unlock helpers for interrupt-sensitive BIST routines
 *
 * Active only in bare-metal standalone RISC-V builds (!IS_ULP_COCPU, !ESP_PLATFORM, !__ZEPHYR__).
 * Saves and restores only mstatus.MIE (bit 3, 0x8) so pre-boot calls with MIE=0 stay masked,
 * nested calls are safe, and mstatus.FS (FPU dirty state) is never overwritten.
 */

#ifndef BIST_IRQ_LOCK_H
#define BIST_IRQ_LOCK_H

#include <stdint.h>
#include "bist_esp_types.h"

#define BIST_MSTATUS_MIE_BIT 0x8U

#if defined(__riscv) && !defined(IS_ULP_COCPU) && !defined(ESP_PLATFORM) && !defined(__ZEPHYR__)
#define BIST_STANDALONE_IRQ_LOCK_ENABLED 1
#else
#define BIST_STANDALONE_IRQ_LOCK_ENABLED 0
#endif

#if BIST_STANDALONE_IRQ_LOCK_ENABLED

static inline uint32_t bist_irq_lock(void)
{
    uint32_t mstatus;

    ASM("csrrci %0, mstatus, 0x8" : "=r"(mstatus) :: "memory");
    return mstatus & BIST_MSTATUS_MIE_BIT;
}

static inline void bist_irq_unlock(uint32_t key)
{
    ASM("csrrs zero, mstatus, %0" :: "r"(key & BIST_MSTATUS_MIE_BIT) : "memory");
}

#define BIST_NAKED_IRQ_LOCK(scratch_reg, stack_offset)                         \
    do {                                                                       \
        ASM(" csrrci " #scratch_reg ", mstatus, 0x8");                         \
        ASM(" andi " #scratch_reg ", " #scratch_reg ", 0x8");                  \
        ASM(" sw " #scratch_reg ", " #stack_offset "(sp)");                    \
    } while (0)

#define BIST_NAKED_IRQ_UNLOCK(scratch_reg, stack_offset)                       \
    do {                                                                       \
        ASM(" lw " #scratch_reg ", " #stack_offset "(sp)");                    \
        ASM(" csrrs zero, mstatus, " #scratch_reg);                            \
    } while (0)

#else /* !BIST_STANDALONE_IRQ_LOCK_ENABLED */

static inline uint32_t bist_irq_lock(void)
{
    return 0U;
}

static inline void bist_irq_unlock(uint32_t key)
{
    (void)key;
}

#define BIST_NAKED_IRQ_LOCK(scratch_reg, stack_offset)   do { } while (0)
#define BIST_NAKED_IRQ_UNLOCK(scratch_reg, stack_offset) do { } while (0)

#endif /* BIST_STANDALONE_IRQ_LOCK_ENABLED */

#endif /* BIST_IRQ_LOCK_H */

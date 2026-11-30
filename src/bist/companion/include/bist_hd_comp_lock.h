/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * Companion-owned hardware FFI lockdown (internal).
 *
 * ESP32-P4: LP core revokes HP access to LP_WDT, LP_PERICLKRST, and PMS registers.
 * Other targets: Host revokes its own access via bist_hd_platform_lock_lp_protection().
 */

#pragma once

#if defined(CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP) && defined(SOC_TARGET_ESP32P4)

#include <stdint.h>

#include "soc/hp2lp_peri_pms_reg.h"
#include "soc/lp_peri_pms_reg.h"
#include "soc/soc.h"

#ifdef __cplusplus
extern "C" {
#endif

/* HP permissions revoked by companion (LP_WDT, LP_PERICLKRST, PMS registers). */
#define BIST_HD_HP2LP_DENY_BITS                                          \
    (PMS_HP_CORE0_MM_LP_WDT_ALLOW | PMS_HP_CORE0_MM_LP_PERICLKRST_ALLOW | \
     PMS_HP_CORE0_MM_LP_PMS_ALLOW | PMS_HP_CORE0_MM_HP2LP_PMS_ALLOW)

/* LP permissions retained by companion. */
#define BIST_HD_LP_SELF_ALLOW_BITS                                        \
    (PMS_LP_MM_LP_MAILBOX_ALLOW | PMS_LP_MM_LP_PMU_ALLOW |                \
     PMS_LP_MM_LP_UART_ALLOW | PMS_LP_MM_LP_SRAM_ALLOW |                  \
     PMS_LP_MM_LP_WDT_ALLOW | PMS_LP_MM_LP_PERICLKRST_ALLOW |             \
     PMS_LP_MM_LP_PMS_ALLOW | PMS_LP_MM_HP2LP_PMS_ALLOW)

/* Clear denied bits in target HP2LP_PERI_PMS permission register. */
#define BIST_HD_HP2LP_REVOKE(reg) \
    REG_WRITE((reg), REG_READ(reg) & ~(uint32_t)BIST_HD_HP2LP_DENY_BITS)

/**
 * @brief Revoke HP access to LP safety-critical peripherals.
 *
 * @return 0 on success, -1 if PMS access was already revoked by host.
 */
static inline int bist_hd_comp_lock_lp_peri_pms(void)
{
    const uint32_t self = REG_READ(PMS_LP_MM_LP_PERI_PMS_REG0_REG);

    /* Verify LP core retains access to HP2LP_PERI_PMS. */
    if ((self & PMS_LP_MM_HP2LP_PMS_ALLOW) == 0u) {
        return -1;
    }
    if ((self & BIST_HD_LP_SELF_ALLOW_BITS) != BIST_HD_LP_SELF_ALLOW_BITS) {
        REG_WRITE(PMS_LP_MM_LP_PERI_PMS_REG0_REG,
                  self | (uint32_t)BIST_HD_LP_SELF_ALLOW_BITS);
    }

    /* Revoke HP Core 0 and Core 1 M-mode and U-mode access. U-mode also loses LP SRAM. */
    BIST_HD_HP2LP_REVOKE(PMS_HP_CORE0_MM_PMS_REG0_REG);
    REG_WRITE(PMS_HP_CORE0_UM_PMS_REG0_REG,
              REG_READ(PMS_HP_CORE0_UM_PMS_REG0_REG) &
              ~(uint32_t)(BIST_HD_HP2LP_DENY_BITS | PMS_HP_CORE0_UM_LP_SRAM_ALLOW));
    BIST_HD_HP2LP_REVOKE(PMS_HP_CORE1_MM_PMS_REG0_REG);
    REG_WRITE(PMS_HP_CORE1_UM_PMS_REG0_REG,
              REG_READ(PMS_HP_CORE1_UM_PMS_REG0_REG) &
              ~(uint32_t)(BIST_HD_HP2LP_DENY_BITS | PMS_HP_CORE1_UM_LP_SRAM_ALLOW));

    /* Revoke REGDMA access to LP SRAM and LP peripherals. */
    REG_WRITE(PMS_REGDMA_LP_PERI_PMS_REG,
              REG_READ(PMS_REGDMA_LP_PERI_PMS_REG) &
              ~(uint32_t)(PMS_REGDMA_PERI_LP_SRAM_ALLOW |
                          PMS_REGDMA_PERI_LP_PERI_ALLOW));

    return 0;
}

#ifdef __cplusplus
}
#endif

#else /* !(CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP && SOC_TARGET_ESP32P4) */

/**
 * @brief No-op on targets where companion cannot configure PMS.
 *
 * @return 0
 */
static inline int bist_hd_comp_lock_lp_peri_pms(void)
{
    return 0;
}

#endif

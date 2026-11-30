/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * Private interface between the Zephyr platform adapter and the PMP
 * regions that deny HP access to LP_WDT and companion LP SRAM.
 */

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#if defined(CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP) && defined(CONFIG_RISCV_PMP) && \
    (defined(SOC_TARGET_ESP32C5) || defined(SOC_TARGET_ESP32P4))

/**
 * @brief Lock reserved PMP region over companion LP SRAM to NONE.
 *
 * @return 0 when locked and verified (or not applicable), -1 on failure
 */
int bist_hd_zephyr_pmp_lock_lp_sram(void);

/**
 * @brief Verify that locked PMP entry denies LP_WDT.
 *
 * @return 0 if locked NONE NAPOT entry covers LP_WDT, -1 otherwise.
 */
int bist_hd_zephyr_pmp_verify_lp_wdt(void);

#else

#define bist_hd_zephyr_pmp_lock_lp_sram()  (-1)
#define bist_hd_zephyr_pmp_verify_lp_wdt() (-1)

#endif

#ifdef __cplusplus
}
#endif

/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Probe active LP hardware FFI barriers on the current SoC.
 *
 * Verifies PMP store faults (ESP32-C5/P4 across HP cores), companion-owned
 * HP2LP_PERI_PMS self-lock (ESP32-P4), and LP_APM0 filtering/locks (ESP32-C5).
 *
 * @return true if every active hardware barrier blocked the probe.
 */
bool bist_hd_test_verify_lp_lockdown(void);

/**
 * @brief Trigger an unguarded HP tamper/stall with OS trap vector active.
 *
 * Traps synchronously on locked LP_WDT (C5/P4) or starves the agent
 * until companion LP_WDT resets the SoC.
 */
void bist_hd_test_trigger_lp_tamper(void);

#ifdef __cplusplus
}
#endif

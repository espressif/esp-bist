/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BIST_HD_ZEPHYR_LP_LOCKDOWN_TEST_H_
#define BIST_HD_ZEPHYR_LP_LOCKDOWN_TEST_H_

/**
 * @brief Probe active LP hardware FFI barriers on the current Zephyr target.
 *
 * @retval 0 All active barriers blocked probe as expected.
 * @retval -EIO At least one barrier failed verification.
 */
int hd_zephyr_verify_lp_lockdown(void);

/**
 * @brief Trigger an unguarded HP tamper/stall with Zephyr trap vector active.
 *
 * Traps synchronously on locked LP_WDT (ESP32-C5/P4) or starves agent
 * until companion LP_WDT resets the SoC.
 */
void hd_zephyr_trigger_lp_tamper(void);

#endif /* BIST_HD_ZEPHYR_LP_LOCKDOWN_TEST_H_ */

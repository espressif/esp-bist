/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * LP_APM0 lockdown of companion LP SRAM (internal).
 *
 * Filters transactions tagged with REE security modes.
 * Shared by ESP-IDF and Zephyr HP agents.
 */

#pragma once

#if defined(__has_include)
#if __has_include("soc/soc_caps.h")
#include "soc/soc_caps.h"
#endif
#endif

#if defined(CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP) && \
    defined(SOC_APM_LP_APM0_SUPPORTED) && !defined(CONFIG_SECURE_ENABLE_TEE)

#include <stdint.h>

#include "hal/apm_ll.h"
#include "hal/apm_types.h"
#include "soc/apm_defs.h"
#include "soc/soc.h"
#if defined(SOC_APM_SUPPORT_TEE_PERI_ACCESS_CTRL)
#include "hal/apm_hal.h"
#endif
#if defined(__ZEPHYR__)
#include <zephyr/devicetree.h>
#endif

/* The caller can gate its own code on this instead of repeating the guard. */
#define BIST_HD_LP_APM_AVAILABLE 1

#ifdef __cplusplus
extern "C" {
#endif

#if defined(SOC_APM_SUPPORT_CTRL_CFG_LOCK)
/* ESP32-C5 can lock region attributes and master modes; ESP32-C6 cannot. */
#define BIST_HD_APM_CAN_LOCK 1
#else
#define BIST_HD_APM_CAN_LOCK 0
#endif

/* DMA masters accessing LP SRAM (REGDMA, SDIO slave, GDMA 0..15). */
#define BIST_HD_APM_GDMA_MASTER_MASK 0xFFFF0000u
#define BIST_HD_APM_HOST_MASTER_MASK                                       \
    (BIT(APM_MASTER_REGDMA) | BIT(APM_MASTER_SDIOSLV) |                    \
     BIST_HD_APM_GDMA_MASTER_MASK)

/* LP_APM0 has four regions. */
#define BIST_HD_APM_REGION_BELOW   0u
#define BIST_HD_APM_REGION_LP_SRAM 1u
#define BIST_HD_APM_REGION_ABOVE   2u
#define BIST_HD_APM_REGION_MBOX    3u

/* Software mailbox window reserved at the top of usable LP SRAM. */
#define BIST_HD_LP_MBOX_SIZE       0x80u

/* Program one region for every REE mode, then enable it. */
static inline void bist_hd_apm_set_region(uint32_t regn, uint32_t start, uint32_t end,
                                          uint32_t pms)
{
    apm_security_mode_t mode;

    apm_ll_lp_apm0_set_region_start_addr(regn, start);
    apm_ll_lp_apm0_set_region_end_addr(regn, end);
    for (mode = APM_SEC_MODE_REE0; mode <= APM_SEC_MODE_REE2; mode++) {
        apm_ll_lp_apm0_set_sec_mode_region_attr(regn, mode, pms);
    }
    apm_ll_lp_apm0_enable_region_filter(regn, true);
}

/* Host mailbox window boundaries in LP SRAM. Returns 1 if found, 0 otherwise. */
static inline int bist_hd_lp_mbox_window(uint32_t *base, uint32_t *size)
{
#if defined(__ZEPHYR__)
#if DT_NODE_EXISTS(DT_NODELABEL(ipc_shm))
    const uint32_t addr = DT_REG_ADDR(DT_NODELABEL(ipc_shm));
    const uint32_t hi = (uint32_t)SOC_RTC_IRAM_HIGH;

    if (addr <= (uint32_t)SOC_RTC_IRAM_LOW || addr >= hi) {
        return 0;
    }
    *base = addr;
    *size = hi - addr;
    return 1;
#else
    return 0;
#endif
#else
    extern uint32_t ulp__lp_mbox_base __attribute__((weak));
    extern uint32_t ulp_g_lp_core_mailbox_impl_sw_ctx __attribute__((weak));
    uint32_t addr = 0u;

    if (&ulp__lp_mbox_base != NULL) {
        addr = (uint32_t)(uintptr_t)&ulp__lp_mbox_base;
    } else if (&ulp_g_lp_core_mailbox_impl_sw_ctx != NULL) {
        addr = (uint32_t)(uintptr_t)&ulp_g_lp_core_mailbox_impl_sw_ctx;
    }
    if (addr == 0u) {
        return 0;
    }
    *base = addr;
    *size = BIST_HD_LP_MBOX_SIZE;
    return 1;
#endif
}

#if defined(SOC_APM_SUPPORT_TEE_PERI_ACCESS_CTRL)
/* Grant REE0 peripheral access before switching HP core out of TEE. */
static inline void bist_hd_c5_grant_ree0(void)
{
    apm_hal_tee_set_peri_access_all(APM_TEE_CTRL_HP, APM_SEC_MODE_REE0,
                                    APM_PERM_R | APM_PERM_W);
    apm_hal_tee_set_peri_access_all(APM_TEE_CTRL_LP, APM_SEC_MODE_REE0,
                                    APM_PERM_R | APM_PERM_W);
}
#endif

/**
 * @brief Deny HP core and DMA masters access to companion LP SRAM.
 *
 * @return 0 on success
 */
static inline int bist_hd_apm_lock_lp_sram(void)
{
    const uint32_t sram_lo = (uint32_t)SOC_RTC_IRAM_LOW;
    const uint32_t sram_hi = (uint32_t)SOC_RTC_IRAM_HIGH;
    uint32_t mbox = 0u;
    uint32_t mbox_size = 0u;
    const bool carve = (bist_hd_lp_mbox_window(&mbox, &mbox_size) != 0) &&
                       (mbox > sram_lo) && ((mbox + mbox_size) <= sram_hi);

    /* Allow region below LP SRAM. */
    bist_hd_apm_set_region(BIST_HD_APM_REGION_BELOW, 0u, sram_lo - 1u, APM_PERM_ALL);

    /* Deny companion LP SRAM for REE0..REE2, leaving mailbox accessible. */
    if (carve) {
        bist_hd_apm_set_region(BIST_HD_APM_REGION_LP_SRAM, sram_lo, mbox - 1u,
                               APM_PERM_NONE);
        bist_hd_apm_set_region(BIST_HD_APM_REGION_MBOX, mbox,
                               mbox + mbox_size - 1u, APM_PERM_ALL);
        bist_hd_apm_set_region(BIST_HD_APM_REGION_ABOVE, mbox + mbox_size,
                               UINT32_MAX, APM_PERM_ALL);
    } else {
        bist_hd_apm_set_region(BIST_HD_APM_REGION_LP_SRAM, sram_lo, sram_hi - 1u,
                               APM_PERM_NONE);
        bist_hd_apm_set_region(BIST_HD_APM_REGION_ABOVE, sram_hi, UINT32_MAX,
                               APM_PERM_ALL);
    }
#if BIST_HD_APM_CAN_LOCK
    /* Lock programmed region attributes and boundaries. */
    apm_ll_lp_apm0_lock_sec_mode_region_attr(BIST_HD_APM_REGION_BELOW);
    apm_ll_lp_apm0_lock_sec_mode_region_attr(BIST_HD_APM_REGION_LP_SRAM);
    apm_ll_lp_apm0_lock_sec_mode_region_attr(BIST_HD_APM_REGION_ABOVE);
    if (carve) {
        apm_ll_lp_apm0_lock_sec_mode_region_attr(BIST_HD_APM_REGION_MBOX);
    }
#endif

#if defined(SOC_APM_SUPPORT_TEE_PERI_ACCESS_CTRL)
    if (carve) {
        bist_hd_c5_grant_ree0();
    }
#endif

    for (uint32_t mid = 0u; mid < (uint32_t)APM_MASTER_MAX; mid++) {
        if ((BIST_HD_APM_HOST_MASTER_MASK & (1u << mid)) != 0u) {
            apm_ll_hp_tee_set_master_sec_mode((apm_master_id_t)mid, APM_SEC_MODE_REE0);
#if BIST_HD_APM_CAN_LOCK
            apm_ll_hp_tee_lock_master_sec_mode((apm_master_id_t)mid);
#endif
        }
    }
    apm_ll_lp_apm0_enable_ctrl_filter(APM_CTRL_ACCESS_PATH_M0, true);
    /* Switch HP core to REE0; master mode remains unlocked for reset recovery. */
    if (carve) {
        apm_ll_hp_tee_set_master_sec_mode(APM_MASTER_HPCORE, APM_SEC_MODE_REE0);
    }

    return 0;
}

#ifdef __cplusplus
}
#endif

#else /* !(lockdown enabled && LP_APM0 present && !TEE) */

#define BIST_HD_LP_APM_AVAILABLE 0

/**
 * @brief No-op where LP_APM0 is absent, owned by the TEE, or disabled.
 *
 * @return 0: nothing to program
 */
static inline int bist_hd_apm_lock_lp_sram(void)
{
    return 0;
}

#endif

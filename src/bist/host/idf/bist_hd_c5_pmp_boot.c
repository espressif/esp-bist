/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * ESP32-C5 boot PMP configuration for host diagnostics lockdown.
 *
 * Modifies esp_cpu_configure_region_protection() to reserve PMP entries 11-13
 * and place a single NAPOT allow on entry 14 for LP SRAM image loading.
 */

#include "riscv/csr.h"
#include "soc/soc.h"

#undef PMP_RESET_AND_ENTRY_SET

#define BIST_HD_PMP_SET_RAW(entry, addr, cfg)                                 \
    do {                                                                      \
        PMP_ENTRY_CFG_RESET(entry);                                           \
        RV_WRITE_CSR((CSR_PMPADDR0) + (entry), (addr) >> (PMP_SHIFT));        \
        PMP_ENTRY_CFG_SET((entry), (cfg));                                    \
    } while (0)

/* CSR numbers in the PMP macros must be integer constants. */
static void bist_hd_c5_pmp_reset(unsigned int entry)
{
    switch (entry) {
    case 11: PMP_ENTRY_CFG_RESET(11); break;
    case 12: PMP_ENTRY_CFG_RESET(12); break;
    case 13: PMP_ENTRY_CFG_RESET(13); break;
    default: break;
    }
}

static void bist_hd_c5_pmp_set_raw(unsigned int entry, uintptr_t addr, unsigned int cfg)
{
    switch (entry) {
    case 0: BIST_HD_PMP_SET_RAW(0, addr, cfg); break;
    case 1: BIST_HD_PMP_SET_RAW(1, addr, cfg); break;
    case 2: BIST_HD_PMP_SET_RAW(2, addr, cfg); break;
    case 3: BIST_HD_PMP_SET_RAW(3, addr, cfg); break;
    case 4: BIST_HD_PMP_SET_RAW(4, addr, cfg); break;
    case 5: BIST_HD_PMP_SET_RAW(5, addr, cfg); break;
    case 6: BIST_HD_PMP_SET_RAW(6, addr, cfg); break;
    case 7: BIST_HD_PMP_SET_RAW(7, addr, cfg); break;
    case 8: BIST_HD_PMP_SET_RAW(8, addr, cfg); break;
    case 9: BIST_HD_PMP_SET_RAW(9, addr, cfg); break;
    case 10: BIST_HD_PMP_SET_RAW(10, addr, cfg); break;
    case 14: BIST_HD_PMP_SET_RAW(14, addr, cfg); break;
    case 15: BIST_HD_PMP_SET_RAW(15, addr, cfg); break;
    default: break;
    }
}

static void bist_hd_c5_pmp_set(unsigned int entry, uintptr_t addr, unsigned int cfg)
{
    const uint32_t lp_sram = PMPADDR_NAPOT(SOC_RTC_IRAM_LOW, SOC_RTC_IRAM_HIGH);
    const unsigned int allow = PMP_NAPOT | PMP_L | PMP_R | PMP_W | PMP_X;

    /* Move NAPOT allow from entry 11 to entry 14, freeing 11 for later TOR. */
    if (entry == 11u && (cfg & PMP_A) == PMP_NAPOT) {
        bist_hd_c5_pmp_reset(11);
        bist_hd_c5_pmp_set_raw(14, lp_sram, allow);
        return;
    }
    /* Drop MEMPROT TOR split; keep NAPOT allow on entry 14 and clear 11-13. */
    if (entry >= 11u && entry <= 13u) {
        bist_hd_c5_pmp_reset(entry);
        return;
    }
    if (entry == 14u) {
        bist_hd_c5_pmp_set_raw(14, lp_sram, allow);
        return;
    }
    bist_hd_c5_pmp_set_raw(entry, addr, cfg);
}

#define PMP_RESET_AND_ENTRY_SET(entry, addr, cfg) \
    bist_hd_c5_pmp_set((entry), (uintptr_t)(addr), (unsigned int)(cfg))

#define esp_cpu_configure_region_protection __wrap_esp_cpu_configure_region_protection
#include "cpu_region_protect.c"
#undef esp_cpu_configure_region_protection
#undef PMP_RESET_AND_ENTRY_SET

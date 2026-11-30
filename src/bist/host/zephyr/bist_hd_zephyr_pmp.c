/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * Zephyr PMP regions denying HP access to LP_WDT and companion LP SRAM.
 *
 * bist_lp_wdt: locks LP_WDT at boot via iterable section.
 * bist_lp_sram: reserved unlocked at boot for image loading, then locked to NONE.
 */

#if defined(CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP) && defined(CONFIG_RISCV_PMP) && \
    (defined(SOC_TARGET_ESP32C5) || defined(SOC_TARGET_ESP32P4))

#include "bist_hd_zephyr_pmp.h"

#include <zephyr/arch/riscv/csr.h>
#include <zephyr/arch/riscv/pmp.h>
#include <zephyr/devicetree.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/iterable_sections.h>
#include <zephyr/sys/util.h>

#include "soc/reg_base.h"

/* LP_WDT is 1 KiB on ESP32-C5 and 4 KiB on ESP32-P4. */
#if defined(SOC_TARGET_ESP32C5)
#define BIST_HD_LP_WDT_SIZE 0x400u
#else
#define BIST_HD_LP_WDT_SIZE 0x1000u
#endif

/* Locked entry with no permissions (NONE). */
#define BIST_HD_LP_WDT_PERM PMP_L

#if DT_NODE_EXISTS(DT_NODELABEL(ulp_ram))
#define BIST_HD_HAS_LP_SRAM_PMP 1
#define BIST_HD_LP_SRAM_START   ((uint32_t)DT_REG_ADDR(DT_NODELABEL(ulp_ram)))
#if DT_NODE_EXISTS(DT_NODELABEL(lp_rtc))
#define BIST_HD_LP_SRAM_RAW_END ((uint32_t)DT_REG_ADDR(DT_NODELABEL(lp_rtc)))
#else
#define BIST_HD_LP_SRAM_RAW_END (BIST_HD_LP_SRAM_START + \
				 (uint32_t)DT_REG_SIZE(DT_NODELABEL(ulp_ram)))
#endif
#define BIST_HD_LP_SRAM_END     ((uint32_t)ROUND_DOWN(BIST_HD_LP_SRAM_RAW_END, \
						      CONFIG_PMP_GRANULARITY))
#define BIST_HD_LP_SRAM_SIZE    (BIST_HD_LP_SRAM_END - BIST_HD_LP_SRAM_START)

PMP_SOC_REGION_DEFINE(bist_lp_sram, (const void *)(uintptr_t)BIST_HD_LP_SRAM_START,
		      (const void *)(uintptr_t)BIST_HD_LP_SRAM_END, PMP_R | PMP_W);
#endif

PMP_SOC_REGION_DEFINE(bist_lp_wdt, (const void *)DR_REG_LP_WDT_BASE,
		      (const void *)(DR_REG_LP_WDT_BASE + BIST_HD_LP_WDT_SIZE),
		      BIST_HD_LP_WDT_PERM);

/* Number of pmpcfg CSRs RV32 exposes, i.e. entries 0..(4 * count - 1). */
#define BIST_HD_PMPCFG_COUNT (CONFIG_PMP_SLOTS / sizeof(unsigned long))

static uint32_t pmp_read_cfg_csr(uint32_t csr)
{
	switch (csr) {
	case 0:
		return csr_read(pmpcfg0);
	case 1:
		return csr_read(pmpcfg1);
	case 2:
		return csr_read(pmpcfg2);
	case 3:
		return csr_read(pmpcfg3);
	default:
		return 0u;
	}
}

#if defined(BIST_HD_HAS_LP_SRAM_PMP)
static void pmp_write_cfg_csr(uint32_t csr, uint32_t val)
{
	switch (csr) {
	case 0:
		csr_write(pmpcfg0, val);
		break;
	case 1:
		csr_write(pmpcfg1, val);
		break;
	case 2:
		csr_write(pmpcfg2, val);
		break;
	case 3:
		csr_write(pmpcfg3, val);
		break;
	default:
		break;
	}
}

static void pmp_write_cfg(uint32_t entry, uint32_t cfg)
{
	const uint32_t csr = entry / 4u;
	const uint32_t shift = (entry % 4u) * 8u;
	const uint32_t val = (pmp_read_cfg_csr(csr) & ~(0xFFu << shift)) |
			     ((cfg & 0xFFu) << shift);

	pmp_write_cfg_csr(csr, val);
}
#endif /* BIST_HD_HAS_LP_SRAM_PMP */

static uint32_t pmp_read_cfg(uint32_t entry)
{
	return (pmp_read_cfg_csr(entry / 4u) >> ((entry % 4u) * 8u)) & 0xFFu;
}

static uint32_t pmp_read_addr(uint32_t entry)
{
	switch (entry) {
	case 0:
		return csr_read(pmpaddr0);
	case 1:
		return csr_read(pmpaddr1);
	case 2:
		return csr_read(pmpaddr2);
	case 3:
		return csr_read(pmpaddr3);
	case 4:
		return csr_read(pmpaddr4);
	case 5:
		return csr_read(pmpaddr5);
	case 6:
		return csr_read(pmpaddr6);
	case 7:
		return csr_read(pmpaddr7);
	case 8:
		return csr_read(pmpaddr8);
	case 9:
		return csr_read(pmpaddr9);
	case 10:
		return csr_read(pmpaddr10);
	case 11:
		return csr_read(pmpaddr11);
	case 12:
		return csr_read(pmpaddr12);
	case 13:
		return csr_read(pmpaddr13);
	case 14:
		return csr_read(pmpaddr14);
	case 15:
		return csr_read(pmpaddr15);
	default:
		return 0u;
	}
}

/**
 * @brief Check if entry matches locked NAPOT deny over LP_WDT.
 */
static bool entry_is_lp_wdt_deny(uint32_t entry, uint32_t base, uint32_t size)
{
	const uint32_t cfg = pmp_read_cfg(entry);
	const uint32_t expect_addr = (base | ((size / 2u) - 1u)) >> PMP_SHIFT;

	if (cfg != (uint32_t)(BIST_HD_LP_WDT_PERM | PMP_NAPOT)) {
		return false;
	}
	return pmp_read_addr(entry) == expect_addr;
}

int bist_hd_zephyr_pmp_lock_lp_sram(void)
{
#if defined(BIST_HD_HAS_LP_SRAM_PMP)
	const uint32_t start_addr = BIST_HD_LP_SRAM_START >> PMP_SHIFT;
	const uint32_t end_addr = BIST_HD_LP_SRAM_END >> PMP_SHIFT;
	const uint32_t entries = MIN(BIST_HD_PMPCFG_COUNT * 4u, 16u);

	for (uint32_t entry = 0; entry < entries; entry++) {
		const uint32_t cfg = pmp_read_cfg(entry);
		const uint32_t mode = cfg & PMP_A;

		if (mode == PMP_TOR && entry > 0u &&
		    pmp_read_addr(entry - 1u) == start_addr &&
		    pmp_read_addr(entry) == end_addr) {
			const unsigned int key = irq_lock();
			const uint32_t prev_cfg = pmp_read_cfg(entry - 1u) | (uint32_t)PMP_L;

			/* Lock base entry before top entry. */
			pmp_write_cfg(entry - 1u, prev_cfg);
			pmp_write_cfg(entry, (uint32_t)(PMP_TOR | PMP_L));
			__asm__ volatile("fence" ::: "memory");
			irq_unlock(key);

			if ((pmp_read_cfg(entry - 1u) & (uint32_t)PMP_L) == 0u ||
			    pmp_read_cfg(entry) != (uint32_t)(PMP_TOR | PMP_L) ||
			    pmp_read_addr(entry - 1u) != start_addr ||
			    pmp_read_addr(entry) != end_addr) {
				return -1;
			}
			return 0;
		}

		if (mode == PMP_NAPOT &&
		    ((BIST_HD_LP_SRAM_SIZE & (BIST_HD_LP_SRAM_SIZE - 1u)) == 0u) &&
		    ((BIST_HD_LP_SRAM_START & (BIST_HD_LP_SRAM_SIZE - 1u)) == 0u)) {
			const uint32_t napot_addr =
				(BIST_HD_LP_SRAM_START | ((BIST_HD_LP_SRAM_SIZE / 2u) - 1u)) >>
				PMP_SHIFT;

			if (pmp_read_addr(entry) == napot_addr) {
				const unsigned int key = irq_lock();

				pmp_write_cfg(entry, (uint32_t)(PMP_NAPOT | PMP_L));
				__asm__ volatile("fence" ::: "memory");
				irq_unlock(key);

				if (pmp_read_cfg(entry) != (uint32_t)(PMP_NAPOT | PMP_L) ||
				    pmp_read_addr(entry) != napot_addr) {
					return -1;
				}
				return 0;
			}
		}
	}
	return -1;
#else
	return 0;
#endif
}

int bist_hd_zephyr_pmp_verify_lp_wdt(void)
{
	const uint32_t base = (uint32_t)DR_REG_LP_WDT_BASE;
	const uint32_t entries = MIN(BIST_HD_PMPCFG_COUNT * 4u, 16u);

	/* Verify locked LP_WDT deny entry is present. */
	for (uint32_t entry = 0; entry < entries; entry++) {
		if (entry_is_lp_wdt_deny(entry, base, BIST_HD_LP_WDT_SIZE)) {
			return 0;
		}
	}
	return -1;
}

#endif /* CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP && (C5 || P4) */

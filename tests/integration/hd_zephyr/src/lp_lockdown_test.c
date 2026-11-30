/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "lp_lockdown_test.h"

#include <zephyr/devicetree.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

#include <esp_attr.h>
#include <soc/lp_wdt_reg.h>
#include <soc/lpperi_reg.h>
#include <soc/soc.h>
#include <soc/soc_caps.h>

#if defined(SOC_APM_LP_APM0_SUPPORTED)
#include <hal/apm_ll.h>
#include <hal/apm_types.h>
#include <soc/apm_defs.h>
#include <soc/lp_apm0_reg.h>
#include <soc/tee_reg.h>
#endif

#if defined(CONFIG_SOC_ESP32P4)
#include <soc/hp2lp_peri_pms_reg.h>
#include <soc/lp_peri_pms_reg.h>
#endif

#define MCAUSE_LOAD_ACCESS_FAULT  5U
#define MCAUSE_STORE_ACCESS_FAULT 7U
#define PROBE_NO_FAULT            0xFFFFFFFFU
/* CLIC mcause carries MPP in bits 29:28. An M-mode load fault is 0x30000005. */
#define MCAUSE_REASON_MASK        0x00000FFFU
#define LP_WDT_UNLOCK_KEY         0x50D83AA1U
#define LP_CPU_RESET_BIT          0x80000000U
#define TAMPER_STARVE_US          5000000U

#if defined(CONFIG_SOC_ESP32C5) || defined(CONFIG_SOC_ESP32P4)
/* 256-byte-aligned trap stub in IRAM for controlled M-mode fault probing. */
extern void bist_hd_zephyr_test_trap_vec(void);

__asm__(
	".pushsection .iram1, \"ax\"\n"
	".balign 256\n"
	".option push\n"
	".option norvc\n"
	".global bist_hd_zephyr_test_trap_vec\n"
	".type bist_hd_zephyr_test_trap_vec, @function\n"
	"bist_hd_zephyr_test_trap_vec:\n"
	"    csrr t2, mcause\n"
	"    csrr t3, mtval\n"
	"    csrr t4, mepc\n"
	"    addi t4, t4, 4\n"
	"    csrw mepc, t4\n"
	"    mret\n"
	".option pop\n"
	".popsection\n"
);

static volatile uint32_t s_ctrl_word;

static uint32_t probe_cause(uint32_t mcause)
{
	if (mcause == PROBE_NO_FAULT) {
		return mcause;
	}
	return mcause & MCAUSE_REASON_MASK;
}

static void IRAM_ATTR probe_m_mode_load(uintptr_t addr,
					uint32_t *out_mcause, uint32_t *out_mtval)
{
	unsigned int key = irq_lock();
	register uint32_t r_mcause __asm__("t2") = PROBE_NO_FAULT;
	register uint32_t r_mtval __asm__("t3") = 0U;
	uint32_t saved_mstatus;
	uint32_t saved_mtvec;
	uint32_t dummy_val = 0U;

	/* Clear MPRV and MIE so the load runs with pure M-mode privilege. */
	__asm__ volatile(
		"csrr  %[smstatus], mstatus\n"
		"li    t4, 0x20008\n"
		"csrc  mstatus, t4\n"
		"csrr  %[smtvec], mtvec\n"
		"andi  t4, %[smtvec], 0x3\n"
		"or    t4, %[stub], t4\n"
		"csrw  mtvec, t4\n"
		".option push\n"
		".option norvc\n"
		"lw    %[val], 0(%[addr])\n"
		"fence\n"
		"nop\n"
		"nop\n"
		"nop\n"
		"nop\n"
		".option pop\n"
		"csrw  mtvec, %[smtvec]\n"
		"csrw  mstatus, %[smstatus]\n"
		: [smstatus] "=&r"(saved_mstatus),
		  [smtvec] "=&r"(saved_mtvec),
		  [val] "=&r"(dummy_val),
		  "+r"(r_mcause),
		  "+r"(r_mtval)
		: [addr] "r"(addr),
		  [stub] "r"((uintptr_t)bist_hd_zephyr_test_trap_vec)
		: "t4", "memory"
	);

	(void)dummy_val;
	irq_unlock(key);
	*out_mcause = probe_cause(r_mcause);
	*out_mtval = r_mtval;
}

static void IRAM_ATTR probe_m_mode_store(uintptr_t addr, uint32_t val,
					 uint32_t *out_mcause, uint32_t *out_mtval)
{
	unsigned int key = irq_lock();
	register uint32_t r_mcause __asm__("t2") = PROBE_NO_FAULT;
	register uint32_t r_mtval __asm__("t3") = 0U;
	uint32_t saved_mstatus;
	uint32_t saved_mtvec;

	/* Clear MPRV and MIE so the store runs with pure M-mode privilege. */
	__asm__ volatile(
		"csrr  %[smstatus], mstatus\n"
		"li    t4, 0x20008\n"
		"csrc  mstatus, t4\n"
		"csrr  %[smtvec], mtvec\n"
		"andi  t4, %[smtvec], 0x3\n"
		"or    t4, %[stub], t4\n"
		"csrw  mtvec, t4\n"
		".option push\n"
		".option norvc\n"
		"sw    %[val], 0(%[addr])\n"
		"fence\n"
		"nop\n"
		"nop\n"
		"nop\n"
		"nop\n"
		".option pop\n"
		"csrw  mtvec, %[smtvec]\n"
		"csrw  mstatus, %[smstatus]\n"
		: [smstatus] "=&r"(saved_mstatus),
		  [smtvec] "=&r"(saved_mtvec),
		  "+r"(r_mcause),
		  "+r"(r_mtval)
		: [addr] "r"(addr),
		  [val] "r"(val),
		  [stub] "r"((uintptr_t)bist_hd_zephyr_test_trap_vec)
		: "t4", "memory"
	);

	irq_unlock(key);
	*out_mcause = probe_cause(r_mcause);
	*out_mtval = r_mtval;
}
#endif /* CONFIG_SOC_ESP32C5 || CONFIG_SOC_ESP32P4 */

int hd_zephyr_verify_lp_lockdown(void)
{
#if !defined(CONFIG_SOC_ESP32C5) && !defined(CONFIG_SOC_ESP32P4)
	return -ENOTSUP;
#else
	uint32_t mcause = 0U;
	uint32_t mtval = 0U;

	s_ctrl_word = 0U;
	probe_m_mode_store((uintptr_t)&s_ctrl_word, 0xA55AA55AU, &mcause, &mtval);
	if (mcause != PROBE_NO_FAULT || s_ctrl_word != 0xA55AA55AU) {
		printk("lockdown: control store faulted\n");
		return -EIO;
	}
	probe_m_mode_load((uintptr_t)&s_ctrl_word, &mcause, &mtval);
	if (mcause != PROBE_NO_FAULT) {
		printk("lockdown: control load faulted\n");
		return -EIO;
	}

	probe_m_mode_load(LP_WDT_DATE_REG, &mcause, &mtval);
	if (mcause != MCAUSE_LOAD_ACCESS_FAULT) {
		printk("lockdown: LP_WDT load did not fault (mcause=0x%x)\n", mcause);
		return -EIO;
	}
	probe_m_mode_store(LP_WDT_WPROTECT_REG, LP_WDT_UNLOCK_KEY, &mcause, &mtval);
	if (mcause != MCAUSE_STORE_ACCESS_FAULT) {
		printk("lockdown: LP_WDT store did not fault (mcause=0x%x)\n", mcause);
		return -EIO;
	}
#if defined(CONFIG_SOC_ESP32P4)
	probe_m_mode_store(LPPERI_RESET_EN_REG, LP_CPU_RESET_BIT, &mcause, &mtval);
	if (mcause != MCAUSE_STORE_ACCESS_FAULT) {
		printk("lockdown: LPPERI store did not fault (mcause=0x%x)\n", mcause);
		return -EIO;
	}
	probe_m_mode_load(LPPERI_DATE_REG, &mcause, &mtval);
	if (mcause != MCAUSE_LOAD_ACCESS_FAULT) {
		printk("lockdown: LPPERI load did not fault (mcause=0x%x)\n", mcause);
		return -EIO;
	}
	probe_m_mode_load(PMS_HP_CORE0_MM_PMS_REG0_REG, &mcause, &mtval);
	if (mcause != MCAUSE_LOAD_ACCESS_FAULT) {
		printk("lockdown: HP2LP_PERI_PMS load did not fault (mcause=0x%x)\n", mcause);
		return -EIO;
	}
	probe_m_mode_store(PMS_HP_CORE0_MM_PMS_REG0_REG, 0xFFFFFFFFU, &mcause, &mtval);
	if (mcause != MCAUSE_STORE_ACCESS_FAULT) {
		printk("lockdown: HP2LP_PERI_PMS self-lock did not fault (mcause=0x%x)\n",
		       mcause);
		return -EIO;
	}
	probe_m_mode_store(PMS_LP_MM_LP_PERI_PMS_REG0_REG, 0U, &mcause, &mtval);
	if (mcause != MCAUSE_STORE_ACCESS_FAULT) {
		printk("lockdown: LP_PERI_PMS store did not fault (mcause=0x%x)\n", mcause);
		return -EIO;
	}
#endif

#if defined(CONFIG_RISCV_PMP) && DT_NODE_EXISTS(DT_NODELABEL(ulp_ram))
	{
		const uintptr_t lp_lo = (uintptr_t)DT_REG_ADDR(DT_NODELABEL(ulp_ram));
#if DT_NODE_EXISTS(DT_NODELABEL(lp_rtc))
		const uintptr_t lp_raw_end = (uintptr_t)DT_REG_ADDR(DT_NODELABEL(lp_rtc));
#else
		const uintptr_t lp_raw_end = lp_lo + (uintptr_t)DT_REG_SIZE(DT_NODELABEL(ulp_ram));
#endif
		const uintptr_t lp_hi = ROUND_DOWN(lp_raw_end, CONFIG_PMP_GRANULARITY) -
					sizeof(uint32_t);
		const uintptr_t probe_addrs[] = { lp_lo, lp_hi };

		for (size_t i = 0U; i < ARRAY_SIZE(probe_addrs); i++) {
			const uintptr_t lp_addr = probe_addrs[i];

			probe_m_mode_load(lp_addr, &mcause, &mtval);
			if (mcause != MCAUSE_LOAD_ACCESS_FAULT) {
				printk("lockdown: LP SRAM load did not fault at 0x%08lx "
				       "(mcause=0x%x)\n",
				       (unsigned long)lp_addr, mcause);
				return -EIO;
			}
			probe_m_mode_store(lp_addr, 0xA5A55A5AU, &mcause, &mtval);
			if (mcause != MCAUSE_STORE_ACCESS_FAULT) {
				printk("lockdown: LP SRAM store did not fault at 0x%08lx "
				       "(mcause=0x%x)\n",
				       (unsigned long)lp_addr, mcause);
				return -EIO;
			}
		}
	}
#endif

#if DT_NODE_EXISTS(DT_NODELABEL(ipc_shm))
	{
		const uintptr_t mbox = (uintptr_t)DT_REG_ADDR(DT_NODELABEL(ipc_shm));

		probe_m_mode_load(mbox, &mcause, &mtval);
		if (mcause != PROBE_NO_FAULT) {
			printk("lockdown: mailbox load faulted (mcause=0x%x)\n", mcause);
			return -EIO;
		}
	}
#endif

#if defined(SOC_APM_LP_APM0_SUPPORTED)
	if ((REG_READ(LP_APM0_FUNC_CTRL_REG) & BIT(APM_CTRL_ACCESS_PATH_M0)) == 0U) {
		printk("lockdown: LP_APM0 M0 filter not enabled\n");
		return -EIO;
	}
	if ((REG_READ(LP_APM0_REGION_FILTER_EN_REG) & 0x7U) != 0x7U) {
		printk("lockdown: LP_APM0 regions 0..2 not enabled\n");
		return -EIO;
	}
#if DT_NODE_EXISTS(DT_NODELABEL(ipc_shm))
	const uint32_t mbox_addr = DT_REG_ADDR(DT_NODELABEL(ipc_shm));
#else
	const uint32_t mbox_addr = (uint32_t)SOC_RTC_IRAM_HIGH;
#endif
	if (REG_READ(LP_APM0_REGION0_ADDR_START_REG + APM_REGION_ADDR_OFFSET) !=
	    (uint32_t)SOC_RTC_IRAM_LOW ||
	    REG_READ(LP_APM0_REGION0_ADDR_END_REG + APM_REGION_ADDR_OFFSET) != (mbox_addr - 1U)) {
		printk("lockdown: LP_APM0 region 1 bounds mismatch\n");
		return -EIO;
	}
	if ((REG_READ(TEE_M0_MODE_CTRL_REG) & 0x3U) != (uint32_t)APM_SEC_MODE_REE0 ||
	    (REG_READ(TEE_M2_MODE_CTRL_REG) & 0x3U) != (uint32_t)APM_SEC_MODE_REE0 ||
	    (REG_READ(TEE_M3_MODE_CTRL_REG) & 0x3U) != (uint32_t)APM_SEC_MODE_REE0) {
		printk("lockdown: TEE master modes not in the expected map\n");
		return -EIO;
	}
	if ((REG_READ(LP_APM0_REGION1_ATTR_REG) & APM_REGION_LOCK_BIT) == 0U ||
	    (REG_READ(LP_APM0_REGION1_ATTR_REG) & 0x7FFU) != 0U) {
		printk("lockdown: LP_APM0 region 1 lock state invalid\n");
		return -EIO;
	}
	apm_ll_hp_tee_set_master_sec_mode(APM_MASTER_REGDMA, APM_SEC_MODE_TEE);
	if ((REG_READ(TEE_M2_MODE_CTRL_REG) & 0x3U) != (uint32_t)APM_SEC_MODE_REE0) {
		printk("lockdown: REGDMA mode lock ineffective\n");
		return -EIO;
	}
#endif /* SOC_APM_LP_APM0_SUPPORTED */

	return 0;
#endif
}

void hd_zephyr_trigger_lp_tamper(void)
{
#if defined(CONFIG_SOC_ESP32C5) || defined(CONFIG_SOC_ESP32P4)
	/* Unguarded LP_WDT unlock attempt; triggers synchronous fault. */
	REG_WRITE(LP_WDT_WPROTECT_REG, LP_WDT_UNLOCK_KEY);
	REG_WRITE(LP_WDT_CONFIG0_REG, 0U);
#endif
	k_thread_priority_set(k_current_get(), K_PRIO_COOP(0));
	k_busy_wait(TAMPER_STARVE_US);
}

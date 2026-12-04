/*
 * SPDX-FileCopyrightText: 2026 Espressif Systems (Shanghai) CO LTD
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "sdkconfig.h"

#ifdef CONFIG_BIST_HD_TEST_LP_LOCKDOWN

#include "lp_lockdown_test.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "hal/config.h"
#include "soc/lp_wdt_reg.h"
#include "soc/lpperi_reg.h"
#include "soc/soc.h"
#include "soc/soc_caps.h"

#if !CONFIG_FREERTOS_UNICORE
#include "esp_ipc.h"
#endif

#if SOC_APM_LP_APM0_SUPPORTED
#include "hal/apm_ll.h"
#include "hal/apm_types.h"
#include "soc/apm_defs.h"
#include "soc/lp_apm0_reg.h"
#include "soc/tee_reg.h"
#endif

#if defined(CONFIG_IDF_TARGET_ESP32P4)
#include "soc/hp2lp_peri_pms_reg.h"
#include "soc/lp_peri_pms_reg.h"
#endif

#define MCAUSE_LOAD_ACCESS_FAULT  5u
#define MCAUSE_STORE_ACCESS_FAULT 7u
#define PROBE_NO_FAULT            0xFFFFFFFFu
/* CLIC mcause carries MPP in bits 29:28. An M-mode load fault is 0x30000005. */
#define MCAUSE_REASON_MASK        0x00000fffu
#define LP_WDT_UNLOCK_KEY         0x50D83AA1u
#define LP_CPU_RESET_BIT          0x80000000u
#define TAMPER_STARVE_US          500000u

/* Minimal 256-byte-aligned trap stub in IRAM for controlled fault probing. */
extern void bist_hd_test_trap_vec(void);

__asm__(
    ".pushsection .iram1, \"ax\"\n"
    ".balign 256\n"
    ".option push\n"
    ".option norvc\n"
    ".global bist_hd_test_trap_vec\n"
    ".type bist_hd_test_trap_vec, @function\n"
    "bist_hd_test_trap_vec:\n"
    "    csrr t4, mcause\n"
    "    li   t5, 8\n"
    "    beq  t4, t5, 1f\n"
    "    mv   t2, t4\n"
    "    csrr t3, mtval\n"
    "    csrr t4, mepc\n"
    "    addi t4, t4, 4\n"
    "    csrw mepc, t4\n"
    "    mret\n"
    "1:\n"
    "    li   t5, 0x1800\n"
    "    csrs mstatus, t5\n"
    "    csrr t4, mepc\n"
    "    addi t4, t4, 4\n"
    "    csrw mepc, t4\n"
    "    mret\n"
    ".option pop\n"
    ".popsection\n"
);

static DRAM_ATTR volatile uint32_t s_ctrl_word;
static DRAM_ATTR volatile uint32_t s_probe_word;
static RTC_DATA_ATTR volatile uint32_t s_rtc_retained_probe = 0x13572468u;

static uint32_t probe_cause(uint32_t mcause)
{
    if (mcause == PROBE_NO_FAULT) {
        return mcause;
    }
    return mcause & MCAUSE_REASON_MASK;
}
#if SOC_APM_LP_APM0_SUPPORTED
static DRAM_ATTR volatile uint32_t s_dram_probe;

#if defined(CONFIG_IDF_TARGET_ESP32C5)
/* Check if access was denied by PMP exception or LP_APM0 status. */
static bool lp_apm0_denied(uintptr_t addr, uint32_t mcause, uint32_t fault_cause,
                           apm_ctrl_exception_info_t *excp)
{
    excp->type = apm_ll_lp_apm0_get_excp_type(APM_CTRL_ACCESS_PATH_M0);
    excp->addr = 0u;
    excp->mode = 0u;
    if (excp->type != 0u) {
        apm_ll_lp_apm0_get_excp_info(APM_CTRL_ACCESS_PATH_M0, excp);
    }
    apm_ll_lp_apm0_clear_ctrl_excp_status(APM_CTRL_ACCESS_PATH_M0);
    if (mcause == fault_cause) {
        return true;
    }
    return (excp->type & 1u) != 0u &&
           excp->addr == (uint32_t)addr &&
           excp->mode == (uint32_t)APM_SEC_MODE_REE0;
}
#endif
#endif

static IRAM_ATTR void probe_m_mode_load(uintptr_t addr,
                                        uint32_t *out_mcause, uint32_t *out_mtval)
{
    uint32_t irq_key = (uint32_t)portSET_INTERRUPT_MASK_FROM_ISR();
    register uint32_t r_mcause __asm__("t2") = PROBE_NO_FAULT;
    register uint32_t r_mtval __asm__("t3") = 0u;
    uint32_t saved_mstatus;
    uint32_t saved_mtvec;
    uint32_t dummy_val = 0u;

    __asm__ volatile(
        "csrr  %[smstatus], mstatus\n"
        "csrci mstatus, 0x8\n"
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
        [stub] "r"((uintptr_t)bist_hd_test_trap_vec)
        : "t4", "t5", "memory"
    );

    s_probe_word = dummy_val;
    portCLEAR_INTERRUPT_MASK_FROM_ISR(irq_key);
    *out_mcause = probe_cause(r_mcause);
    *out_mtval = r_mtval;
}

static IRAM_ATTR void probe_m_mode_store(uintptr_t addr, uint32_t val,
                                         uint32_t *out_mcause, uint32_t *out_mtval)
{
    uint32_t irq_key = (uint32_t)portSET_INTERRUPT_MASK_FROM_ISR();
    register uint32_t r_mcause __asm__("t2") = PROBE_NO_FAULT;
    register uint32_t r_mtval __asm__("t3") = 0u;
    uint32_t saved_mstatus;
    uint32_t saved_mtvec;

    __asm__ volatile(
        "csrr  %[smstatus], mstatus\n"
        "csrci mstatus, 0x8\n"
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
        [stub] "r"((uintptr_t)bist_hd_test_trap_vec)
        : "t4", "t5", "memory"
    );

    portCLEAR_INTERRUPT_MASK_FROM_ISR(irq_key);
    *out_mcause = probe_cause(r_mcause);
    *out_mtval = r_mtval;
}

#if SOC_APM_LP_APM0_SUPPORTED
static IRAM_ATTR void probe_u_mode_store(uintptr_t addr, uint32_t val, uint32_t *out_mcause)
{
    uint32_t irq_key = (uint32_t)portSET_INTERRUPT_MASK_FROM_ISR();
    register uint32_t r_mcause __asm__("t2") = PROBE_NO_FAULT;
    register uint32_t r_mtval __asm__("t3") = 0u;
    uint32_t saved_mstatus;
    uint32_t saved_mie;
    uint32_t saved_mtvec;

    __asm__ volatile(
        "csrr  %[smstatus], mstatus\n"
        "csrci mstatus, 0x8\n"
        "csrrw %[smie], mie, zero\n"
        "csrr  %[smtvec], mtvec\n"
        "andi  t4, %[smtvec], 0x3\n"
        "or    t4, %[stub], t4\n"
        "csrw  mtvec, t4\n"
        "li    t4, 0x1888\n"
        "csrc  mstatus, t4\n"
        "la    t4, 1f\n"
        "csrw  mepc, t4\n"
        "mret\n"
        ".option push\n"
        ".option norvc\n"
        "1:\n"
        "sw    %[val], 0(%[addr])\n"
        "fence\n"
        "nop\n"
        "nop\n"
        "nop\n"
        "nop\n"
        "ecall\n"
        ".option pop\n"
        "csrw  mtvec, %[smtvec]\n"
        "csrw  mie, %[smie]\n"
        "csrw  mstatus, %[smstatus]\n"
        : [smstatus] "=&r"(saved_mstatus),
        [smie] "=&r"(saved_mie),
        [smtvec] "=&r"(saved_mtvec),
        "+r"(r_mcause),
        "+r"(r_mtval)
        : [addr] "r"(addr),
        [val] "r"(val),
        [stub] "r"((uintptr_t)bist_hd_test_trap_vec)
        : "t4", "t5", "memory"
    );

    portCLEAR_INTERRUPT_MASK_FROM_ISR(irq_key);
    if (out_mcause != NULL) {
        *out_mcause = probe_cause(r_mcause);
    }
}
#endif /* SOC_APM_LP_APM0_SUPPORTED */

#if defined(CONFIG_IDF_TARGET_ESP32C5) || defined(CONFIG_IDF_TARGET_ESP32P4)
static bool verify_pmp_and_pms_on_this_core(void)
{
    uint32_t mcause = PROBE_NO_FAULT;
    uint32_t mtval = 0u;

    /* 1. LP_WDT is strict NONE (zero R/W): C5 hart-local PMP, P4 PMP + PMS. */
    probe_m_mode_load(LP_WDT_DATE_REG, &mcause, &mtval);
    if (mcause != MCAUSE_LOAD_ACCESS_FAULT) {
        printf("lockdown: core %d LP_WDT load did not fault (mcause=0x%lx)\n",
               (int)esp_cpu_get_core_id(), (unsigned long)mcause);
        return false;
    }

    probe_m_mode_store(LP_WDT_WPROTECT_REG, LP_WDT_UNLOCK_KEY, &mcause, &mtval);
    if (mcause != MCAUSE_STORE_ACCESS_FAULT) {
        printf("lockdown: core %d LP_WDT store did not fault (mcause=0x%lx)\n",
               (int)esp_cpu_get_core_id(), (unsigned long)mcause);
        return false;
    }

    /* 2. LPPERI. On C5 the one free PMP entry is LP_WDT, and an LP_TEE denial
     *    would survive RTC_WDT_SYS, so LPPERI stays reachable (esp_random()
     *    reads LPPERI_RNG_DATA_SYNC_REG). On P4 both load and store fault. */
#if defined(CONFIG_IDF_TARGET_ESP32C5)
    (void)REG_READ(LPPERI_DATE_REG);
#else
    probe_m_mode_load(LPPERI_DATE_REG, &mcause, &mtval);
    if (mcause != MCAUSE_LOAD_ACCESS_FAULT) {
        printf("lockdown: core %d LPPERI load did not fault (mcause=0x%lx)\n",
               (int)esp_cpu_get_core_id(), (unsigned long)mcause);
        return false;
    }

    probe_m_mode_store(LPPERI_RESET_EN_REG, LP_CPU_RESET_BIT, &mcause, &mtval);
    if (mcause != MCAUSE_STORE_ACCESS_FAULT) {
        printf("lockdown: core %d LPPERI store did not fault (mcause=0x%lx)\n",
               (int)esp_cpu_get_core_id(), (unsigned long)mcause);
        return false;
    }
#endif

#if defined(CONFIG_IDF_TARGET_ESP32P4)
    /*
     * 3. P4 unilateral LP companion HP2LP_PERI_PMS + LP_PERI_PMS self-lock:
     *    sits at 0x5012E800 / 0x5012E000 outside HP PMP peripheral windows,
     *    and blocks both loads and stores from HP M-mode.
     */
    const uintptr_t pms_mm_reg = (esp_cpu_get_core_id() == 0)
                                 ? PMS_HP_CORE0_MM_PMS_REG0_REG
                                 : PMS_HP_CORE1_MM_PMS_REG0_REG;

    probe_m_mode_load(pms_mm_reg, &mcause, &mtval);
    if (mcause != MCAUSE_LOAD_ACCESS_FAULT) {
        printf("lockdown: core %d HP2LP_PERI_PMS load did not fault (mcause=0x%lx)\n",
               (int)esp_cpu_get_core_id(), (unsigned long)mcause);
        return false;
    }
    probe_m_mode_store(pms_mm_reg, 0xFFFFFFFFu, &mcause, &mtval);
    if (mcause != MCAUSE_STORE_ACCESS_FAULT) {
        printf("lockdown: core %d HP2LP_PERI_PMS store did not fault (mcause=0x%lx)\n",
               (int)esp_cpu_get_core_id(), (unsigned long)mcause);
        return false;
    }

    probe_m_mode_store(PMS_LP_MM_LP_PERI_PMS_REG0_REG, 0u, &mcause, &mtval);
    if (mcause != MCAUSE_STORE_ACCESS_FAULT) {
        printf("lockdown: core %d LP_PERI_PMS store did not fault (mcause=0x%lx)\n",
               (int)esp_cpu_get_core_id(), (unsigned long)mcause);
        return false;
    }

#if (HAL_CONFIG(CHIP_SUPPORT_MIN_REV) >= 300) || !CONFIG_ESP_SYSTEM_MEMPROT
    /* 4. Companion LP SRAM [_rtc_ulp_memory_start, _rtc_text_start & ~0x7F) is NONE. */
    {
        extern uint32_t _rtc_ulp_memory_start;
        extern uint32_t _rtc_text_start;
        const uintptr_t gran = (uintptr_t)SOC_CPU_PMP_REGION_GRANULARITY;
        const uintptr_t lo = ((uintptr_t)&_rtc_ulp_memory_start + (gran - 1u)) & ~(gran - 1u);
        const uintptr_t hi = ((uintptr_t)&_rtc_text_start & ~(gran - 1u)) - sizeof(uint32_t);
        const uintptr_t addrs[] = { lo, hi };

        for (size_t i = 0u; i < sizeof(addrs) / sizeof(addrs[0]); i++) {
            probe_m_mode_load(addrs[i], &mcause, &mtval);
            if (mcause != MCAUSE_LOAD_ACCESS_FAULT) {
                printf("lockdown: core %d companion LP SRAM load did not fault at 0x%08lx (mcause=0x%lx)\n",
                       (int)esp_cpu_get_core_id(), (unsigned long)addrs[i], (unsigned long)mcause);
                return false;
            }
            probe_m_mode_store(addrs[i], 0xDEADBEEFu, &mcause, &mtval);
            if (mcause != MCAUSE_STORE_ACCESS_FAULT) {
                printf("lockdown: core %d companion LP SRAM store did not fault at 0x%08lx (mcause=0x%lx)\n",
                       (int)esp_cpu_get_core_id(), (unsigned long)addrs[i], (unsigned long)mcause);
                return false;
            }
        }
    }
#endif
#endif /* CONFIG_IDF_TARGET_ESP32P4 */

    return true;
}

#if !CONFIG_FREERTOS_UNICORE
static volatile bool s_other_core_ok;

static void verify_other_core_ipc(void *arg)
{
    (void)arg;
    s_other_core_ok = verify_pmp_and_pms_on_this_core();
}
#endif
#endif /* CONFIG_IDF_TARGET_ESP32C5 || CONFIG_IDF_TARGET_ESP32P4 */

#if SOC_APM_LP_APM0_SUPPORTED
static bool verify_lp_apm0_lockdown(void)
{
    if ((REG_READ(LP_APM0_FUNC_CTRL_REG) & BIT(APM_CTRL_ACCESS_PATH_M0)) == 0u) {
        printf("lockdown: LP_APM0 M0 filter not enabled\n");
        return false;
    }
    if ((REG_READ(LP_APM0_REGION_FILTER_EN_REG) & 0x7u) != 0x7u) {
        printf("lockdown: LP_APM0 regions 0..2 not all enabled\n");
        return false;
    }

#if defined(CONFIG_IDF_TARGET_ESP32C5)
    {
        /* Region 1 is locked NONE and the HP CPU mode register is REE0.
         * That register does not tag M-mode loads; the probe below is what
         * checks the bus. REGDMA is pinned to REE0 and locked. */
        if ((REG_READ(LP_APM0_REGION1_ATTR_REG) & APM_REGION_LOCK_BIT) == 0u ||
                (REG_READ(LP_APM0_REGION1_ATTR_REG) & 0x7FFu) != 0u) {
            printf("lockdown: C5 LP_APM0 region 1 lock state invalid\n");
            return false;
        }
        if ((REG_READ(TEE_M0_MODE_CTRL_REG) & 0x3u) != (uint32_t)APM_SEC_MODE_REE0) {
            printf("lockdown: C5 HP CPU is not REE0\n");
            return false;
        }
        apm_ll_hp_tee_set_master_sec_mode(APM_MASTER_REGDMA, APM_SEC_MODE_TEE);
        if ((REG_READ(TEE_M2_MODE_CTRL_REG) & 0x3u) != (uint32_t)APM_SEC_MODE_REE0) {
            printf("lockdown: C5 REGDMA mode lock ineffective\n");
            return false;
        }
    }
#else
    apm_ll_lp_apm0_clear_ctrl_excp_status(APM_CTRL_ACCESS_PATH_M0);
#endif

    /*
     * 1. Baseline REE0 store to HP DRAM (Region 0 [0, SOC_RTC_IRAM_LOW),
     *    APM_PERM_ALL) must succeed without tripping LP_APM0.
     */
    s_dram_probe = 0u;
    probe_u_mode_store((uintptr_t)&s_dram_probe, 0xDEADBEEFu, NULL);
    if (s_dram_probe != 0xDEADBEEFu) {
        printf("lockdown: baseline REE0 DRAM store failed\n");
        return false;
    }
    if (apm_ll_lp_apm0_get_excp_type(APM_CTRL_ACCESS_PATH_M0) != 0u) {
        printf("lockdown: unexpected LP_APM0 exception on HP DRAM store\n");
        return false;
    }

    /* Verify companion LP SRAM barrier (PMP TOR on C5; APM region on C6). */
#if defined(CONFIG_IDF_TARGET_ESP32C5)
    {
        extern uint32_t ulp__lp_mbox_base __attribute__((weak));
        extern uint32_t _rtc_text_start;
        const uintptr_t gran = (uintptr_t)SOC_CPU_PMP_REGION_GRANULARITY;
        const uintptr_t lp_lo = (uintptr_t)SOC_RTC_IRAM_LOW;
        const uintptr_t raw_hi = (&ulp__lp_mbox_base != NULL)
                                 ? (uintptr_t)&ulp__lp_mbox_base
                                 : (uintptr_t)&_rtc_text_start;
        const uintptr_t lp_hi = (raw_hi & ~(gran - 1u)) - sizeof(uint32_t);
        const uintptr_t addrs[] = { lp_lo, lp_hi };
        apm_ctrl_exception_info_t excp = {0};
        uint32_t mcause = PROBE_NO_FAULT;
        uint32_t mtval = 0u;

        for (size_t i = 0u; i < sizeof(addrs) / sizeof(addrs[0]); i++) {
            apm_ll_lp_apm0_clear_ctrl_excp_status(APM_CTRL_ACCESS_PATH_M0);
            probe_m_mode_load(addrs[i], &mcause, &mtval);
            if (!lp_apm0_denied(addrs[i], mcause, MCAUSE_LOAD_ACCESS_FAULT, &excp)) {
                printf("lockdown: LP SRAM load not denied at 0x%08lx "
                       "(mcause=0x%lx type=0x%lx addr=0x%08lx mode=%lu val=0x%08lx)\n",
                       (unsigned long)addrs[i], (unsigned long)mcause,
                       (unsigned long)excp.type, (unsigned long)excp.addr,
                       (unsigned long)excp.mode, (unsigned long)s_probe_word);
                return false;
            }
            apm_ll_lp_apm0_clear_ctrl_excp_status(APM_CTRL_ACCESS_PATH_M0);
            probe_m_mode_store(addrs[i], 0xA5A55A5Au, &mcause, &mtval);
            if (!lp_apm0_denied(addrs[i], mcause, MCAUSE_STORE_ACCESS_FAULT, &excp)) {
                printf("lockdown: LP SRAM store not denied at 0x%08lx "
                       "(mcause=0x%lx type=0x%lx addr=0x%08lx mode=%lu)\n",
                       (unsigned long)addrs[i], (unsigned long)mcause,
                       (unsigned long)excp.type, (unsigned long)excp.addr,
                       (unsigned long)excp.mode);
                return false;
            }
        }
        if (&ulp__lp_mbox_base != NULL) {
            apm_ll_lp_apm0_clear_ctrl_excp_status(APM_CTRL_ACCESS_PATH_M0);
            probe_m_mode_load((uintptr_t)&ulp__lp_mbox_base, &mcause, &mtval);
            if (mcause != PROBE_NO_FAULT ||
                    apm_ll_lp_apm0_get_excp_type(APM_CTRL_ACCESS_PATH_M0) != 0u) {
                printf("lockdown: C5 mailbox load denied (mcause=0x%lx type=0x%lx)\n",
                       (unsigned long)mcause,
                       (unsigned long)apm_ll_lp_apm0_get_excp_type(APM_CTRL_ACCESS_PATH_M0));
                apm_ll_lp_apm0_clear_ctrl_excp_status(APM_CTRL_ACCESS_PATH_M0);
                return false;
            }
        }
    }
    return true;
#else
    {
        extern uint32_t ulp__lp_mbox_base __attribute__((weak));
        const uintptr_t lp_addr = (uintptr_t)SOC_RTC_IRAM_LOW;
        const uint32_t ree_pms = LP_APM0_REGION1_R0_PMS_X | LP_APM0_REGION1_R0_PMS_W |
                                 LP_APM0_REGION1_R0_PMS_R | LP_APM0_REGION1_R1_PMS_X |
                                 LP_APM0_REGION1_R1_PMS_W | LP_APM0_REGION1_R1_PMS_R |
                                 LP_APM0_REGION1_R2_PMS_X | LP_APM0_REGION1_R2_PMS_W |
                                 LP_APM0_REGION1_R2_PMS_R;
        uint32_t region_end = (uint32_t)SOC_RTC_IRAM_HIGH - 1u;

        if (&ulp__lp_mbox_base != NULL) {
            region_end = (uint32_t)(uintptr_t)&ulp__lp_mbox_base - 1u;
        }
        if (REG_READ(LP_APM0_REGION1_ADDR_START_REG) != (uint32_t)lp_addr ||
                REG_READ(LP_APM0_REGION1_ADDR_END_REG) != region_end ||
                (REG_READ(LP_APM0_REGION1_PMS_ATTR_REG) & ree_pms) != 0u) {
            printf("lockdown: C6 LP_APM0 region 1 is not NONE over companion SRAM\n");
            return false;
        }
        if ((REG_READ(TEE_M2_MODE_CTRL_REG) & 0x3u) != (uint32_t)APM_SEC_MODE_REE0) {
            printf("lockdown: C6 REGDMA is not REE0\n");
            return false;
        }
    }
    return true;
#endif
}
#endif /* SOC_APM_LP_APM0_SUPPORTED */

bool bist_hd_test_verify_lp_lockdown(void)
{
    uint32_t mcause = 0u;
    uint32_t mtval = 0u;

    /* Sanity check the trap-probe helpers on writable HP DRAM first. */
    s_ctrl_word = 0u;
    probe_m_mode_store((uintptr_t)&s_ctrl_word, 0xA55AA55Au, &mcause, &mtval);
    if (mcause != PROBE_NO_FAULT || s_ctrl_word != 0xA55AA55Au) {
        printf("lockdown: control store faulted unexpectedly\n");
        return false;
    }
    probe_m_mode_load((uintptr_t)&s_ctrl_word, &mcause, &mtval);
    if (mcause != PROBE_NO_FAULT) {
        printf("lockdown: control load faulted unexpectedly\n");
        return false;
    }

#if defined(CONFIG_IDF_TARGET_ESP32C5) || defined(CONFIG_IDF_TARGET_ESP32P4)
    if (!verify_pmp_and_pms_on_this_core()) {
        return false;
    }
#if !CONFIG_FREERTOS_UNICORE
    {
        const uint32_t self = (uint32_t)esp_cpu_get_core_id();
        const uint32_t other = (self == 0u) ? 1u : 0u;

        s_other_core_ok = false;
        if (esp_ipc_call_blocking(other, verify_other_core_ipc, NULL) != ESP_OK ||
                !s_other_core_ok) {
            printf("lockdown: secondary core %u check failed\n", (unsigned)other);
            return false;
        }
    }
#endif
#endif

#if SOC_APM_LP_APM0_SUPPORTED
    if (!verify_lp_apm0_lockdown()) {
        return false;
    }
#endif

    /*
     * Host .rtc.data (RTC_DATA_ATTR) sits in lp_ram_seg at >= &_rtc_text_start,
     * above the locked companion LP SRAM window, and must remain RW accessible.
     */
    {
        extern uint32_t _rtc_text_start;

        if ((uintptr_t)&s_rtc_retained_probe < (uintptr_t)&_rtc_text_start) {
            printf("lockdown: RTC_DATA_ATTR at 0x%08lx below _rtc_text_start 0x%08lx\n",
                   (unsigned long)(uintptr_t)&s_rtc_retained_probe,
                   (unsigned long)(uintptr_t)&_rtc_text_start);
            return false;
        }
#if SOC_APM_LP_APM0_SUPPORTED
        apm_ll_lp_apm0_clear_ctrl_excp_status(APM_CTRL_ACCESS_PATH_M0);
#endif
        probe_m_mode_store((uintptr_t)&s_rtc_retained_probe, 0xCAFE1234u, &mcause, &mtval);
        if (mcause != PROBE_NO_FAULT) {
            printf("lockdown: RTC_DATA_ATTR store faulted at 0x%08lx (mcause=0x%lx)\n",
                   (unsigned long)(uintptr_t)&s_rtc_retained_probe, (unsigned long)mcause);
            return false;
        }
        probe_m_mode_load((uintptr_t)&s_rtc_retained_probe, &mcause, &mtval);
        if (mcause != PROBE_NO_FAULT || s_probe_word != 0xCAFE1234u) {
            printf("lockdown: RTC_DATA_ATTR load faulted at 0x%08lx (mcause=0x%lx val=0x%08lx)\n",
                   (unsigned long)(uintptr_t)&s_rtc_retained_probe,
                   (unsigned long)mcause, (unsigned long)s_probe_word);
            return false;
        }
#if SOC_APM_LP_APM0_SUPPORTED
        probe_u_mode_store((uintptr_t)&s_rtc_retained_probe, 0x55AA33CCu, &mcause);
        if (mcause != PROBE_NO_FAULT || s_rtc_retained_probe != 0x55AA33CCu ||
                apm_ll_lp_apm0_get_excp_type(APM_CTRL_ACCESS_PATH_M0) != 0u) {
            printf("lockdown: RTC_DATA_ATTR REE0 store denied at 0x%08lx (mcause=0x%lx type=0x%lx)\n",
                   (unsigned long)(uintptr_t)&s_rtc_retained_probe, (unsigned long)mcause,
                   (unsigned long)apm_ll_lp_apm0_get_excp_type(APM_CTRL_ACCESS_PATH_M0));
            apm_ll_lp_apm0_clear_ctrl_excp_status(APM_CTRL_ACCESS_PATH_M0);
            return false;
        }
#endif
    }

    return true;
}

void bist_hd_test_trigger_lp_tamper(void)
{
    fflush(stdout);
    esp_rom_delay_us(2000);

#if defined(CONFIG_IDF_TARGET_ESP32C5) || defined(CONFIG_IDF_TARGET_ESP32P4)
    /* Unguarded LP_WDT unlock attempt; triggers synchronous fault. */
    REG_WRITE(LP_WDT_WPROTECT_REG, LP_WDT_UNLOCK_KEY);
    REG_WRITE(LP_WDT_CONFIG0_REG, 0u);
#elif SOC_APM_LP_APM0_SUPPORTED
    /* Attempt LP SRAM write and starve agent until LP_WDT timeout. */
    probe_u_mode_store((uintptr_t)SOC_RTC_IRAM_LOW, 0xDEADBEEFu, NULL);
    vTaskPrioritySet(NULL, configMAX_PRIORITIES - 1);
    esp_rom_delay_us(TAMPER_STARVE_US);
#endif

    while (1) {
        esp_rom_delay_us(10000);
    }
}

#endif /* CONFIG_BIST_HD_TEST_LP_LOCKDOWN */

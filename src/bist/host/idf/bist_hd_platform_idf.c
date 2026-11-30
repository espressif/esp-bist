/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * ESP-IDF / FreeRTOS platform adapter for the Host Diagnostic Agent.
 */

#include "bist_hd_platform.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "esp_log.h"

#if CONFIG_ESP_SYSTEM_HW_STACK_GUARD
#include "esp_private/hw_stack_guard.h"
#endif

#if !CONFIG_FREERTOS_UNICORE
#include "esp_cpu.h"
#endif

#if defined(CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP)
#include "esp_ipc.h"
#include "soc/soc.h"
#include "soc/soc_caps.h"
#if SOC_APM_CTRL_FILTER_SUPPORTED
#include "soc/apm_defs.h"
#endif
#include "bist_hd_lp_apm.h"
#if defined(SOC_TARGET_ESP32C5) || defined(SOC_TARGET_ESP32P4)
#include "hal/config.h"
#include "riscv/csr.h"
#endif
#endif

#if defined(CONFIG_ESP_BIST_HD_AUDIT_RAM) && \
    defined(CONFIG_ESP_BIST_HD_SAFE_DMA_POOL_SIZE) && \
    (CONFIG_ESP_BIST_HD_SAFE_DMA_POOL_SIZE > 0)
#ifndef MULTI_HEAP_FREERTOS
#define MULTI_HEAP_FREERTOS
#endif
#include "esp_attr.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_heap_caps_init.h"
#include "esp_private/esp_sys_event_app_init.h"
#include "heap_private.h"
#endif

#ifndef CONFIG_ESP_BIST_HD_AGENT_TASK_STACK
#define CONFIG_ESP_BIST_HD_AGENT_TASK_STACK 3072
#endif

#ifndef CONFIG_ESP_BIST_HD_AGENT_TASK_PRIO
#define CONFIG_ESP_BIST_HD_AGENT_TASK_PRIO (configMAX_PRIORITIES - 1)
#endif

#define LP_STATUS_QUEUE_LEN 4

static const char *TAG = "bist_hd_platform_idf";
static QueueHandle_t s_lp_status_q;

#if defined(CONFIG_ESP_BIST_HD_AUDIT_RAM) && \
    defined(CONFIG_ESP_BIST_HD_SAFE_DMA_POOL_SIZE) && \
    (CONFIG_ESP_BIST_HD_SAFE_DMA_POOL_SIZE > 0)
#define SAFE_DMA_POOL_WORDS ((CONFIG_ESP_BIST_HD_SAFE_DMA_POOL_SIZE + 3) / 4)

static uint32_t __attribute__((section(".dram0.safe_ram"), aligned(16)))
s_safe_dma_pool[SAFE_DMA_POOL_WORDS];

static bool safe_dma_pool_postboot_test(void)
{
    volatile uint32_t *pool = (volatile uint32_t *)s_safe_dma_pool;

    for (size_t i = 0; i < SAFE_DMA_POOL_WORDS; i++) {
        pool[i] = 0U;
    }
    for (size_t i = 0; i < SAFE_DMA_POOL_WORDS; i++) {
        if (pool[i] != 0U) {
            return false;
        }
        pool[i] = 0xFFFFFFFFU;
    }
    for (size_t i = SAFE_DMA_POOL_WORDS; i != 0U; i--) {
        if (pool[i - 1U] != 0xFFFFFFFFU) {
            return false;
        }
        pool[i - 1U] = 0U;
    }
    for (size_t i = 0; i < SAFE_DMA_POOL_WORDS; i++) {
        if (pool[i] != 0U) {
            return false;
        }
    }
    return true;
}

ESP_PRE_APP_MAIN_HANDLER_REGISTER(bist_hd_init_safe_dma_heap, 115)
{
    (void)user_arg;
    (void)ctx;
    heap_t *heap;
    /*
     * Priority 0 advertises only MALLOC_CAP_DMA while get_all_caps()
     * (prio 0 | prio 1) includes MALLOC_CAP_INTERNAL | 8BIT | 32BIT.
     * Consequently, MALLOC_CAP_DMA allocations match this pool at prio 0,
     * whereas non-DMA allocations (xTaskCreate, malloc) skip this pool at
     * prio 0 and allocate from the marched main heap first.
     */
    const uint32_t dma_caps[SOC_MEMORY_TYPE_NO_PRIOS] = {
        MALLOC_CAP_DMA,
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT | MALLOC_CAP_32BIT,
        0U,
    };

    if (!safe_dma_pool_postboot_test()) {
        ESP_LOGE(TAG, "Safe DMA pool postboot test failed");
        return ESP_FAIL;
    }

    SLIST_FOREACH(heap, &registered_heaps, next) {
        if ((get_ored_caps(heap->caps) & MALLOC_CAP_INTERNAL) != 0U) {
            for (int prio = 0; prio < SOC_MEMORY_TYPE_NO_PRIOS; prio++) {
                heap->caps[prio] &= ~MALLOC_CAP_DMA;
            }
        }
    }

    return heap_caps_add_region_with_caps(dma_caps,
                                          (intptr_t)s_safe_dma_pool,
                                          (intptr_t)(s_safe_dma_pool + SAFE_DMA_POOL_WORDS));
}
#endif

int bist_hd_platform_init(void)
{
    if (s_lp_status_q != NULL) {
        return 0;
    }

    s_lp_status_q = xQueueCreate(LP_STATUS_QUEUE_LEN, sizeof(uint32_t));
    if (s_lp_status_q == NULL) {
        return -1;
    }
    return 0;
}

int bist_hd_platform_start_worker(bist_hd_worker_fn_t fn, void *arg)
{
    BaseType_t ok;

    if (fn == NULL) {
        return -1;
    }

    ok = xTaskCreate(fn, "bist_hd_agent", CONFIG_ESP_BIST_HD_AGENT_TASK_STACK, arg,
                     CONFIG_ESP_BIST_HD_AGENT_TASK_PRIO, NULL);
    return (ok == pdPASS) ? 0 : -1;
}

int bist_hd_platform_lp_status_push(uint32_t status)
{
    if (s_lp_status_q == NULL) {
        return -1;
    }
    return (xQueueSend(s_lp_status_q, &status, 0) == pdTRUE) ? 0 : -1;
}

int bist_hd_platform_lp_status_pop(uint32_t *status_out, int32_t timeout_ms)
{
    TickType_t ticks;

    if (status_out == NULL || s_lp_status_q == NULL) {
        return -1;
    }

    if (timeout_ms < 0) {
        ticks = portMAX_DELAY;
    } else {
        ticks = pdMS_TO_TICKS((uint32_t)timeout_ms);
    }

    if (xQueueReceive(s_lp_status_q, status_out, ticks) != pdTRUE) {
        return -1;
    }
    return 0;
}

uint32_t bist_hd_platform_time_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

void bist_hd_platform_sleep_ms(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);

    /* pdMS_TO_TICKS truncates to 0 below one tick period; always yield. */
    vTaskDelay((ticks == 0) ? 1 : ticks);
}

uint32_t bist_hd_platform_irq_lock(void)
{
    uint32_t key = (uint32_t)portSET_INTERRUPT_MASK_FROM_ISR();

#if CONFIG_ESP_SYSTEM_HW_STACK_GUARD
    esp_hw_stack_guard_monitor_stop();
#endif
#if !CONFIG_FREERTOS_UNICORE
    esp_cpu_stall((esp_cpu_get_core_id() == 0) ? 1 : 0);
#endif
    return key;
}

void bist_hd_platform_irq_unlock(uint32_t key)
{
#if !CONFIG_FREERTOS_UNICORE
    esp_cpu_unstall((esp_cpu_get_core_id() == 0) ? 1 : 0);
#endif
#if CONFIG_ESP_SYSTEM_HW_STACK_GUARD
    esp_hw_stack_guard_monitor_start();
#endif
    portCLEAR_INTERRUPT_MASK_FROM_ISR(key);
}

void bist_hd_platform_preempt_lock(void)
{
    vTaskSuspendAll();
}

void bist_hd_platform_preempt_unlock(void)
{
    (void)xTaskResumeAll();
}

/*
 * Hardware FFI lockdown of LP peripherals and LP memory.
 * - ESP32-P4: PMP over LP_WDT/LPPERI/LP-SRAM; companion owns HP2LP_PERI_PMS.
 * - ESP32-C5: PMP over LP_WDT/LP-SRAM; LP_APM0 for DMA masters.
 * - ESP32-C6: LP_APM0 over LP SRAM.
 */

#if defined(CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP)

/* ESP32-C5 and ESP32-P4 support runtime overlapping PMP lockdown. */
#if defined(SOC_TARGET_ESP32C5) || defined(SOC_TARGET_ESP32P4)
#define BIST_HD_HAS_PMP_LOCKDOWN 1
#endif

#define BIST_HD_HAS_LP_APM0_LOCKDOWN BIST_HD_LP_APM_AVAILABLE

#if defined(BIST_HD_HAS_PMP_LOCKDOWN)
/* Hart-local PMP configuration for LP_WDT, LPPERI, and LP SRAM. */

/* Hardware PMP scan ranges (highest index first). */
#if defined(SOC_TARGET_ESP32P4) && (HAL_CONFIG(CHIP_SUPPORT_MIN_REV) >= 300)
#define BIST_HD_PMP_NUM_ENTRIES     32u
#define BIST_HD_PMP_PERIPH_FIRST    26u
#define BIST_HD_PMP_SRAM_FIRST      26u
#define BIST_HD_PMP_SCAN_LAST       8u
#elif defined(SOC_TARGET_ESP32P4)
#define BIST_HD_PMP_NUM_ENTRIES     16u
#define BIST_HD_PMP_PERIPH_FIRST    15u
#define BIST_HD_PMP_SRAM_FIRST      8u
#define BIST_HD_PMP_SCAN_LAST       5u
#else /* ESP32-C5 */
#define BIST_HD_PMP_NUM_ENTRIES     16u
#define BIST_HD_PMP_SRAM_FIRST      13u
#define BIST_HD_PMP_SCAN_LAST       5u
#endif

#if defined(SOC_TARGET_ESP32P4)
#define BIST_HD_PMP_LP_WDT_SIZE     0x1000u
#define BIST_HD_PMP_LPPERI_SIZE     0x1000u
#elif defined(SOC_TARGET_ESP32C5)
/* 1 KiB window covers LP_WDT at 0x600B1C00 without overlapping PMU. */
#define BIST_HD_PMP_LP_WDT_SIZE     0x400u
#endif

/** pmpaddr field for a naturally aligned power-of-two window. */
#define BIST_HD_PMPADDR_NAPOT(addr, size) \
    (((uint32_t)(addr) | (((size) / 2u) - 1u)) >> PMP_SHIFT)

/* Whole pmpcfg CSR, indexed by CSR number (entries in groups of four). */
static uint32_t pmp_read_cfg_csr(uint32_t csr)
{
    switch (csr) {
    case 0:
        return RV_READ_CSR(CSR_PMPCFG0);
    case 1:
        return RV_READ_CSR((CSR_PMPCFG0) + 1u);
    case 2:
        return RV_READ_CSR((CSR_PMPCFG0) + 2u);
    case 3:
        return RV_READ_CSR((CSR_PMPCFG0) + 3u);
#if BIST_HD_PMP_NUM_ENTRIES > 16u
    case 4:
        return RV_READ_CSR((CSR_PMPCFG0) + 4u);
    case 5:
        return RV_READ_CSR((CSR_PMPCFG0) + 5u);
    case 6:
        return RV_READ_CSR((CSR_PMPCFG0) + 6u);
#endif
    default:
        return 0u;
    }
}

/* One entry's pmpcfg byte. Four entries share a CSR, so the shift is by
 * (entry % 4) * 8. */
static uint32_t pmp_read_cfg(uint32_t entry)
{
    return (pmp_read_cfg_csr(entry / 4u) >> (((entry % 4u) * 8u))) & 0xFFu;
}

/* Replace one entry's pmpcfg byte in place: writing the whole CSR would clear
 * the other three entries that share it. */
static void pmp_write_cfg(uint32_t entry, uint32_t cfg)
{
    const uint32_t csr = entry / 4u;
    const uint32_t shift = (entry % 4u) * 8u;
    const uint32_t val = (pmp_read_cfg_csr(csr) & ~(0xFFu << shift)) |
                         ((cfg & 0xFFu) << shift);

    switch (csr) {
    case 0:
        RV_WRITE_CSR(CSR_PMPCFG0, val);
        break;
    case 1:
        RV_WRITE_CSR((CSR_PMPCFG0) + 1u, val);
        break;
    case 2:
        RV_WRITE_CSR((CSR_PMPCFG0) + 2u, val);
        break;
    case 3:
        RV_WRITE_CSR((CSR_PMPCFG0) + 3u, val);
        break;
#if BIST_HD_PMP_NUM_ENTRIES > 16u
    case 4:
        RV_WRITE_CSR((CSR_PMPCFG0) + 4u, val);
        break;
    case 5:
        RV_WRITE_CSR((CSR_PMPCFG0) + 5u, val);
        break;
    case 6:
        RV_WRITE_CSR((CSR_PMPCFG0) + 6u, val);
        break;
#endif
    default:
        break;
    }
}

/* Write pmpaddr for one candidate entry in the scan range. */
static void pmp_write_addr(uint32_t entry, uint32_t addr)
{
    switch (entry) {
    case 5:
        RV_WRITE_CSR((CSR_PMPADDR0) + 5u, addr);
        break;
    case 6:
        RV_WRITE_CSR((CSR_PMPADDR0) + 6u, addr);
        break;
    case 7:
        RV_WRITE_CSR((CSR_PMPADDR0) + 7u, addr);
        break;
    case 8:
        RV_WRITE_CSR((CSR_PMPADDR0) + 8u, addr);
        break;
    case 9:
        RV_WRITE_CSR((CSR_PMPADDR0) + 9u, addr);
        break;
    case 10:
        RV_WRITE_CSR((CSR_PMPADDR0) + 10u, addr);
        break;
    case 11:
        RV_WRITE_CSR((CSR_PMPADDR0) + 11u, addr);
        break;
    case 12:
        RV_WRITE_CSR((CSR_PMPADDR0) + 12u, addr);
        break;
    case 13:
        RV_WRITE_CSR((CSR_PMPADDR0) + 13u, addr);
        break;
    case 14:
        RV_WRITE_CSR((CSR_PMPADDR0) + 14u, addr);
        break;
    case 15:
        RV_WRITE_CSR((CSR_PMPADDR0) + 15u, addr);
        break;
#if BIST_HD_PMP_NUM_ENTRIES > 16u
    case 16:
        RV_WRITE_CSR((CSR_PMPADDR0) + 16u, addr);
        break;
    case 17:
        RV_WRITE_CSR((CSR_PMPADDR0) + 17u, addr);
        break;
    case 18:
        RV_WRITE_CSR((CSR_PMPADDR0) + 18u, addr);
        break;
    case 19:
        RV_WRITE_CSR((CSR_PMPADDR0) + 19u, addr);
        break;
    case 20:
        RV_WRITE_CSR((CSR_PMPADDR0) + 20u, addr);
        break;
    case 21:
        RV_WRITE_CSR((CSR_PMPADDR0) + 21u, addr);
        break;
    case 22:
        RV_WRITE_CSR((CSR_PMPADDR0) + 22u, addr);
        break;
    case 23:
        RV_WRITE_CSR((CSR_PMPADDR0) + 23u, addr);
        break;
    case 24:
        RV_WRITE_CSR((CSR_PMPADDR0) + 24u, addr);
        break;
    case 25:
        RV_WRITE_CSR((CSR_PMPADDR0) + 25u, addr);
        break;
    case 26:
        RV_WRITE_CSR((CSR_PMPADDR0) + 26u, addr);
        break;
    case 27:
        RV_WRITE_CSR((CSR_PMPADDR0) + 27u, addr);
        break;
#endif
    default:
        break;
    }
}

static bool pmp_entry_is_free(uint32_t entry)
{
    const uint32_t cfg = pmp_read_cfg(entry);

    if ((cfg & (PMP_A | PMP_L)) != 0u) {
        return false;
    }
    if ((entry + 1u) >= BIST_HD_PMP_NUM_ENTRIES) {
        return true;
    }
    /* A disabled entry directly below a TOR entry is not usable: programming
     * its pmpaddr would silently resize the TOR region above. */
    return (pmp_read_cfg(entry + 1u) & PMP_A) != PMP_TOR;
}

/* Highest free entry in [first, last], or -1 when none is available. */
static int32_t pmp_find_free(uint32_t first, uint32_t last)
{
    uint32_t entry;

    if (first < last) {
        return -1;
    }
    entry = first;
    for (;;) {
        if (pmp_entry_is_free(entry)) {
            return (int32_t)entry;
        }
        if (entry == last) {
            return -1;
        }
        entry--;
    }
}

/* Highest consecutive free pair (top - 1, top) in [last, first] usable as TOR. */
static int32_t pmp_find_free_tor_pair(uint32_t first, uint32_t last)
{
    if (first <= last) {
        return -1;
    }
    for (uint32_t top = first; top > last; top--) {
#if defined(SOC_TARGET_ESP32P4)
        /* ESP32-P4 rev >= 3.0 erratum DIG-752: entry 24 cannot use PMP_TOR. */
        if (top == 24u) {
            continue;
        }
#endif
        if (pmp_entry_is_free(top) && pmp_entry_is_free(top - 1u)) {
            return (int32_t)top;
        }
    }
    return -1;
}

/* Lock one NAPOT entry with NONE (no R/W/X) over [addr, addr + size). */
static void pmp_lock_denied(uint32_t entry, uint32_t addr, uint32_t size)
{
    pmp_write_addr(entry, BIST_HD_PMPADDR_NAPOT(addr, size));
    pmp_write_cfg(entry, (uint32_t)(PMP_NAPOT | PMP_L));
}

/* Lock a 2-entry TOR range [start_addr, end_addr) with NONE (no R/W/X). */
static void pmp_lock_tor_denied(uint32_t top_entry, uint32_t start_addr, uint32_t end_addr)
{
    const uint32_t base_entry = top_entry - 1u;

    pmp_write_addr(base_entry, start_addr >> PMP_SHIFT);
    pmp_write_cfg(base_entry, (uint32_t)PMP_L);
    pmp_write_addr(top_entry, end_addr >> PMP_SHIFT);
    pmp_write_cfg(top_entry, (uint32_t)(PMP_TOR | PMP_L));
}

/*
 * Lock companion LP SRAM [sram_lo, sram_hi) with NONE (no R/W/X), preferring
 * an exact 2-entry TOR pair and falling back to greedy power-of-two NAPOT
 * sub-windows when only isolated PMP slots remain. Returns the number of PMP
 * regions programmed.
 */
static size_t pmp_lock_lp_sram_span(uint32_t *next_inout, uint32_t sram_lo, uint32_t sram_hi)
{
    const uint32_t gran = (uint32_t)SOC_CPU_PMP_REGION_GRANULARITY;
    uint32_t lo = (sram_lo + (gran - 1u)) & ~(gran - 1u);
    uint32_t hi = sram_hi & ~(gran - 1u);
    int32_t tor_top;
    size_t placed = 0u;

    if (hi <= lo || *next_inout < BIST_HD_PMP_SCAN_LAST) {
        return 0u;
    }

    tor_top = pmp_find_free_tor_pair(*next_inout, BIST_HD_PMP_SCAN_LAST);
    if (tor_top > 0) {
        pmp_lock_tor_denied((uint32_t)tor_top, lo, hi);
        *next_inout = ((uint32_t)tor_top >= 2u) ? ((uint32_t)tor_top - 2u) : 0u;
        return 1u;
    }

    while (lo < hi && *next_inout >= BIST_HD_PMP_SCAN_LAST) {
        const uint32_t rem = hi - lo;
        const uint32_t align_sz = lo & (~lo + 1u);
        const uint32_t pow2_rem = 1u << (31u - (uint32_t)__builtin_clz(rem));
        const uint32_t sz = (align_sz < pow2_rem) ? align_sz : pow2_rem;
        int32_t entry;

        if (sz < gran) {
            break;
        }
        entry = pmp_find_free(*next_inout, BIST_HD_PMP_SCAN_LAST);
        if (entry < 0) {
            break;
        }
        pmp_lock_denied((uint32_t)entry, lo, sz);
        lo += sz;
        placed++;
        if ((uint32_t)entry <= BIST_HD_PMP_SCAN_LAST) {
            *next_inout = 0u;
            break;
        }
        *next_inout = (uint32_t)entry - 1u;
    }

    return placed;
}

static int pmp_lock_lp_windows(void)
{
#if defined(SOC_TARGET_ESP32P4)
    extern uint32_t _rtc_ulp_memory_start;
    extern uint32_t _rtc_text_start;
    static const uint32_t windows[][2] = {
        { DR_REG_LP_WDT_BASE, BIST_HD_PMP_LP_WDT_SIZE },
        { DR_REG_LPPERI_BASE, BIST_HD_PMP_LPPERI_SIZE },
    };
    uint32_t next = BIST_HD_PMP_PERIPH_FIRST;
    uint32_t sram_next;

    for (size_t w = 0; w < sizeof(windows) / sizeof(windows[0]); w++) {
        const int32_t entry = pmp_find_free(next, BIST_HD_PMP_SCAN_LAST);

        if (entry < 0) {
#if BIST_HD_PMP_NUM_ENTRIES > 16u
            ESP_LOGE(TAG, "no free PMP entry for LP lockdown window %u", (unsigned)w);
            return -1;
#else
            ESP_LOGW(TAG, "no free PMP slot on P4 rev<3 for LP window %u; HP2LP_PERI_PMS active", (unsigned)w);
            break;
#endif
        }
        pmp_lock_denied((uint32_t)entry, windows[w][0], windows[w][1]);
        next = ((uint32_t)entry > BIST_HD_PMP_SCAN_LAST) ? ((uint32_t)entry - 1u) : 0u;
    }

    sram_next = (next < BIST_HD_PMP_SRAM_FIRST) ? next : BIST_HD_PMP_SRAM_FIRST;
    /* ESP32-P4 uses hardware LP_MAILBOX: deny HP M-mode all access (NONE) to
     * the entire companion LP SRAM partition [_rtc_ulp_memory_start, _rtc_text_start). */
    if (pmp_lock_lp_sram_span(&sram_next, (uint32_t)(uintptr_t)&_rtc_ulp_memory_start,
                              (uint32_t)(uintptr_t)&_rtc_text_start) == 0u) {
#if BIST_HD_PMP_NUM_ENTRIES > 16u
        ESP_LOGE(TAG, "no free PMP entry for companion LP SRAM lockdown");
        return -1;
#else
        ESP_LOGW(TAG, "no free PMP slot <9 on P4 rev<3 for M-mode LP SRAM lockdown; U-mode + REGDMA blocked via PMS");
#endif
    }
    return 0;
#else
    /* ESP32-C5: Lock LP_WDT via PMP (clears on reset).
     * Lock companion LP SRAM via TOR NONE below mailbox. */
    extern uint32_t ulp__lp_mbox_base __attribute__((weak));
    extern uint32_t ulp_g_lp_core_mailbox_impl_sw_ctx __attribute__((weak));
    extern uint32_t _rtc_text_start;
    uint32_t next = BIST_HD_PMP_SRAM_FIRST;
    uint32_t lp_sram_hi;
    const int32_t wdt_entry = pmp_find_free(next, BIST_HD_PMP_SCAN_LAST);

    if (wdt_entry < 0) {
        ESP_LOGW(TAG, "no free PMP slot for LP_WDT");
    } else {
        pmp_lock_denied((uint32_t)wdt_entry, DR_REG_LP_WDT_BASE, BIST_HD_PMP_LP_WDT_SIZE);
        next = ((uint32_t)wdt_entry > BIST_HD_PMP_SCAN_LAST) ?
               ((uint32_t)wdt_entry - 1u) : 0u;
    }

    if (&ulp__lp_mbox_base != NULL) {
        lp_sram_hi = (uint32_t)(uintptr_t)&ulp__lp_mbox_base;
    } else if (&ulp_g_lp_core_mailbox_impl_sw_ctx != NULL) {
        lp_sram_hi = (uint32_t)(uintptr_t)&ulp_g_lp_core_mailbox_impl_sw_ctx;
    } else {
        lp_sram_hi = (uint32_t)(uintptr_t)&_rtc_text_start;
    }

    if (pmp_lock_lp_sram_span(&next, (uint32_t)SOC_RTC_IRAM_LOW, lp_sram_hi) == 0u) {
        ESP_LOGW(TAG, "no free PMP slot left for M-mode LP SRAM cover; LP_APM0 does not filter M-mode");
    }
    return 0;
#endif
}

#endif /* BIST_HD_HAS_PMP_LOCKDOWN */

/* The LP_APM0 sequence is shared with the Zephyr adapter (bist_hd_lp_apm.h);
 * only the SoC-independent call sites differ. */

/* Apply every mechanism this core has. Hart-local parts are replicated by
 * bist_hd_platform_lock_lp_protection(); LP_APM0 is SoC-wide, so running it
 * from more than one core is harmless. */
static int lock_lp_protection_on_this_core(void)
{
    int ret = 0;

#if defined(BIST_HD_HAS_PMP_LOCKDOWN)
    ret = pmp_lock_lp_windows();
#endif
#if defined(BIST_HD_HAS_LP_APM0_LOCKDOWN)
    if (bist_hd_apm_lock_lp_sram() != 0) {
        ret = -1;
    }
#endif
#if !defined(BIST_HD_HAS_PMP_LOCKDOWN) && !defined(BIST_HD_HAS_LP_APM0_LOCKDOWN)
    ESP_LOGE(TAG, "LP lockdown needs PMP or LP_APM; this SoC has neither");
    ret = -1;
#endif
    return ret;
}

#if !CONFIG_FREERTOS_UNICORE
static volatile int s_lock_result;

static void lock_lp_protection_ipc(void *arg)
{
    (void)arg;
    /* Configure PMP on secondary core. */
    s_lock_result = lock_lp_protection_on_this_core();
}
#endif

int bist_hd_platform_lock_lp_protection(void)
{
    const int ret = lock_lp_protection_on_this_core();

    if (ret != 0) {
        return ret;
    }

#if !CONFIG_FREERTOS_UNICORE
    {
        /* Replicate hart-local PMP configuration on Core 1. */
        const uint32_t self = (uint32_t)esp_cpu_get_core_id();
        const uint32_t other = (self == 0u) ? 1u : 0u;

        s_lock_result = -1;
        if (esp_ipc_call_blocking(other, lock_lp_protection_ipc, NULL) != ESP_OK) {
            ESP_LOGE(TAG, "cannot reach core %u for the LP lockdown", (unsigned)other);
            return -1;
        }
        if (s_lock_result != 0) {
            ESP_LOGE(TAG, "LP lockdown failed on core %u", (unsigned)other);
            return s_lock_result;
        }
    }
#endif
    return 0;
}

#endif /* CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP */

#if !defined(CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP)
int bist_hd_platform_lock_lp_protection(void)
{
    return -1;
}
#endif

/*
 * Copyright (c) 2025 Espressif Systems (Shanghai) Co., Ltd.
 *
 * This file is part of Espressif's BIST (Built-In Self Test) Library.
 *
 * BIST library is free software: you can redistribute it and/or modify it under the terms of the GNU Lesser General Public License
 * as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version.
 *
 * BIST library is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
 * warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License along with BIST library. If not, see
 * <https://www.gnu.org/licenses/lgpl-3.0.html>.
 */

#include "lp_wdt.h"
#include "hal/lpwdt_ll.h"
#include "soc/lp_wdt_struct.h"
#include "bist_conf.h"
#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
#include "bist_log.h"
#include "bist_metrics.h"
#include "ulp_lp_core_cpu_freq_shared.h"
#endif

/*
 * LP WDT for safety-critical systems:
 *
 * If the LP core fails to feed the watchdog within the configured timeout,
 * the LP WDT triggers a full SoC reset (WDT_STAGE_ACTION_RESET_RTC, stage
 * action 4 = LP_WDT_SYS / RTC_WDT_SYS) covering both the HP digital system
 * and the LP/RTC domain (LP CPU, LP peripherals, and LP WDT). Note that
 * WDT_STAGE_ACTION_RESET_SYSTEM (stage action 3 = LP_WDT_HPSYS) only resets
 * the HP digital domain and leaves the LP core running.
 *
 * Uses the lpwdt_ll API which correctly handles the eFuse-based implicit
 * multiplier on stage 0 timeout configuration.
 */

/* LP WDT is clocked by the RTC slow clock. The source depends on sdkconfig:
 *   - RC_SLOW (default): ~136 kHz (SOC_CLK_RC_SLOW_FREQ_APPROX)
 *   - XTAL32K or RC32K:   ~32 kHz */
#if defined(SOC_CLK_RC_SLOW_FREQ_APPROX) && !defined(CONFIG_RTC_CLK_SRC_EXT_CRYS) && !defined(CONFIG_RTC_CLK_SRC_INT_RC32K)
#define LP_SLOW_CLK_FREQ_HZ    SOC_CLK_RC_SLOW_FREQ_APPROX
#else
#define LP_SLOW_CLK_FREQ_HZ    32768
#endif

#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
/* LP core clock: LP_CORE_CYCLES_PER_US_NUM / LP_CORE_CYCLES_PER_US_DENOM cycles per us. */
#define FEED_LOG_CYCLES_TO_US(cycles) \
    ((cycles) * LP_CORE_CYCLES_PER_US_DENOM / LP_CORE_CYCLES_PER_US_NUM)

static const char *TAG = "LP_WDT";

struct lp_wdt_feed_log {
    bist_metrics_t metrics;
    uint32_t min_cycles;
    uint32_t max_cycles;
    uint32_t count;
    uint32_t all_min_cycles;
    uint32_t all_max_cycles;
};

static struct lp_wdt_feed_log feed_log;
#endif

void lp_wdt_init(uint32_t timeout_us)
{
    uint32_t timeout_ticks = (uint32_t)((uint64_t)timeout_us * LP_SLOW_CLK_FREQ_HZ / 1000000);

    lpwdt_ll_write_protect_disable(&LP_WDT);
    lpwdt_ll_disable(&LP_WDT);

    lpwdt_ll_config_stage(&LP_WDT, WDT_STAGE0, timeout_ticks, WDT_STAGE_ACTION_RESET_RTC);
    lpwdt_ll_disable_stage(&LP_WDT, WDT_STAGE1);
    lpwdt_ll_disable_stage(&LP_WDT, WDT_STAGE2);
    lpwdt_ll_disable_stage(&LP_WDT, WDT_STAGE3);

    lpwdt_ll_set_flashboot_en(&LP_WDT, false);
    lpwdt_ll_set_pause_in_sleep_en(&LP_WDT, false);

    lpwdt_ll_enable(&LP_WDT);
    lpwdt_ll_feed(&LP_WDT);
    lpwdt_ll_write_protect_enable(&LP_WDT);

#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
    feed_log.min_cycles = UINT32_MAX;
    feed_log.max_cycles = 0;
    feed_log.count = 0;
    feed_log.all_min_cycles = UINT32_MAX;
    feed_log.all_max_cycles = 0;
    BIST_METRICS_INIT(BIST_METRICS_MODE_CYCLE);
    BIST_METRICS_BEGIN(feed_log.metrics);
#endif
}

void lp_wdt_feed(void)
{
#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
    uint32_t cycles;

    BIST_METRICS_END(feed_log.metrics);
    cycles = feed_log.metrics.end_value - feed_log.metrics.start_value;
    if (cycles < feed_log.min_cycles) {
        feed_log.min_cycles = cycles;
    }
    if (cycles > feed_log.max_cycles) {
        feed_log.max_cycles = cycles;
    }
    if (cycles < feed_log.all_min_cycles) {
        feed_log.all_min_cycles = cycles;
    }
    if (cycles > feed_log.all_max_cycles) {
        feed_log.all_max_cycles = cycles;
    }
    feed_log.count++;
#endif

    lpwdt_ll_write_protect_disable(&LP_WDT);
    lpwdt_ll_feed(&LP_WDT);
    lpwdt_ll_write_protect_enable(&LP_WDT);

#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
    if (feed_log.count >= CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL_PERIOD) {
        ESP_LOGI(TAG, "WDT feed interval: min=%u us (%u cyc) max=%u us (%u cyc)",
                 FEED_LOG_CYCLES_TO_US(feed_log.min_cycles), feed_log.min_cycles,
                 FEED_LOG_CYCLES_TO_US(feed_log.max_cycles), feed_log.max_cycles);
        ESP_LOGI(TAG, "WDT feed interval all-time: min=%u us (%u cyc) max=%u us (%u cyc)",
                 FEED_LOG_CYCLES_TO_US(feed_log.all_min_cycles), feed_log.all_min_cycles,
                 FEED_LOG_CYCLES_TO_US(feed_log.all_max_cycles), feed_log.all_max_cycles);
        feed_log.min_cycles = UINT32_MAX;
        feed_log.max_cycles = 0;
        feed_log.count = 0;

        lpwdt_ll_write_protect_disable(&LP_WDT);
        lpwdt_ll_feed(&LP_WDT);
        lpwdt_ll_write_protect_enable(&LP_WDT);
    }
    BIST_METRICS_BEGIN(feed_log.metrics);
#endif
}

void lp_wdt_disable(void)
{
    lpwdt_ll_write_protect_disable(&LP_WDT);
    lpwdt_ll_disable(&LP_WDT);
    lpwdt_ll_write_protect_enable(&LP_WDT);
}

/*
 * Copyright (c) 2024 Espressif Systems (Shanghai) Co., Ltd.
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

#include "sdkconfig.h"
#include "esp_memory_utils.h"
#include "bist_log.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "rom/ets_sys.h"
#include "hal/wdt_hal.h"
#include "bist_esp_types.h"
#include "esp_timer.h"
#include "hal/clk_tree_ll.h"
#include "hal/timg_ll.h"
#include "esp_private/periph_ctrl.h"
#include "soc/system_intr.h"
#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
#include "bist_metrics.h"
#include "esp_private/esp_clk.h"
#endif

#define MWDT_DEFAULT_TICKS_PER_US       500
#define MWDT_TIMER_GROUP                0

static const char *TAG = "WDT";

struct wdt_context {
    wdt_hal_context_t wdt_hal_ctx;
    uint32_t overflow_timeout;
    uint32_t underflow_timeout;
    bool is_windowed;
    void (*callback)(void *);
    void *arg;
    volatile bool window_open_flag;
    volatile bool stop_feed;
};

static struct wdt_context wdt_ctx = {0};

static esp_timer_handle_t periodic_timer;

#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
struct wdt_feed_log {
    bist_metrics_t metrics;
    uint32_t cpu_mhz;
    uint32_t min_cycles;
    uint32_t max_cycles;
    uint32_t count;
    uint32_t all_min_cycles;
    uint32_t all_max_cycles;
};

static struct wdt_feed_log feed_log;

FORCE_INLINE_ATTR uint32_t feed_log_cycles_to_us(uint32_t cycles)
{
    return cycles / feed_log.cpu_mhz;
}

FORCE_INLINE_ATTR uint32_t feed_log_elapsed_cycles(void)
{
    BIST_METRICS_END(feed_log.metrics);
    return feed_log.metrics.end_value - feed_log.metrics.start_value;
}

static void feed_log_reset(void)
{
    feed_log.min_cycles = UINT32_MAX;
    feed_log.max_cycles = 0;
    feed_log.count = 0;
}

static void feed_log_start(void)
{
    feed_log.cpu_mhz = (uint32_t)(esp_clk_cpu_freq() / 1000000);
    feed_log_reset();
    feed_log.all_min_cycles = UINT32_MAX;
    feed_log.all_max_cycles = 0;
    BIST_METRICS_INIT(BIST_METRICS_MODE_CYCLE);
    BIST_METRICS_BEGIN(feed_log.metrics);
}

static void feed_log_record(uint32_t cycles)
{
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

    if (feed_log.count >= CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL_PERIOD) {
        ESP_LOGI(TAG, "WDT feed interval: min=%u us (%u cyc) max=%u us (%u cyc)",
                 feed_log_cycles_to_us(feed_log.min_cycles), feed_log.min_cycles,
                 feed_log_cycles_to_us(feed_log.max_cycles), feed_log.max_cycles);
        ESP_LOGI(TAG, "WDT feed interval all-time: min=%u us (%u cyc) max=%u us (%u cyc)",
                 feed_log_cycles_to_us(feed_log.all_min_cycles), feed_log.all_min_cycles,
                 feed_log_cycles_to_us(feed_log.all_max_cycles), feed_log.all_max_cycles);
        feed_log_reset();
    }
}
#endif /* CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL */

void IRAM_ATTR mwdt_default_callback(void *args)
{
#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
    uint32_t elapsed = feed_log_elapsed_cycles();
    ESP_LOGE(TAG, "WDT timeout: %u us (%u cyc) since last feed (configured %u us)",
             feed_log_cycles_to_us(elapsed), elapsed, wdt_ctx.overflow_timeout);
#else
    ESP_LOGE(TAG, "WDT timeout");
#endif
    wdt_hal_write_protect_disable(&wdt_ctx.wdt_hal_ctx);
    mwdt_ll_clear_intr_status(wdt_ctx.wdt_hal_ctx.mwdt_dev);
    wdt_hal_write_protect_enable(&wdt_ctx.wdt_hal_ctx);

    if (wdt_ctx.callback) {
        wdt_ctx.callback(wdt_ctx.arg);
    }
}

void wdt_windowed_underflow_callback(void *arg)
{
    (void)arg;

    /* Set window flag to allow feeding */
    wdt_ctx.window_open_flag = true;
}

void wdt_deinit(void)
{
    wdt_hal_write_protect_disable(&wdt_ctx.wdt_hal_ctx);
    wdt_hal_disable(&wdt_ctx.wdt_hal_ctx);
    wdt_hal_write_protect_enable(&wdt_ctx.wdt_hal_ctx);
    wdt_hal_deinit(&wdt_ctx.wdt_hal_ctx);
}

int wdt_init(uint32_t timeout_us)
{
    if (timeout_us < MWDT_DEFAULT_TICKS_PER_US) {
        ESP_LOGE(TAG, "Timeout %lu us too small (minimum %lu us)",
                 (unsigned long)timeout_us, (unsigned long)MWDT_DEFAULT_TICKS_PER_US);
        return -1;
    }

    uint32_t stage_timeout_ticks = timeout_us / MWDT_DEFAULT_TICKS_PER_US;

    wdt_ctx.overflow_timeout = timeout_us;

    ESP_LOGI(TAG, "Enabling WDT(%lu us)", (unsigned long)timeout_us);
    ESP_LOGI(TAG, "WDT prescaler: %u", MWDT_LL_DEFAULT_CLK_PRESCALER);
    ESP_LOGI(TAG, "Stage timeout ticks: %u", stage_timeout_ticks);

    /* Without its bus clock, MWDT register writes are silently dropped and the
     * watchdog never counts. The clock is on at reset, but esp_perip_clk_init()
     * gates it again on some SoCs (ESP32-P4). BIST is the only TIMG0 user, so
     * ungate unconditionally instead of reference counting. */
    PERIPH_RCC_ATOMIC() {
        _timg_ll_enable_bus_clock(MWDT_TIMER_GROUP, true);
        _timg_ll_reset_register(MWDT_TIMER_GROUP);
    }

    esp_cpu_intr_disable(1 << ETS_INT_WDT_INUM);
    esp_rom_route_intr_matrix(esp_cpu_get_core_id(), SYS_TG0_WDT_INTR_SOURCE, ETS_INT_WDT_INUM);

    esp_cpu_intr_set_type(ETS_INT_WDT_INUM, 0);
    esp_cpu_intr_set_priority(ETS_INT_WDT_INUM, SOC_INTERRUPT_LEVEL_MEDIUM);
    esp_cpu_intr_set_handler(ETS_INT_WDT_INUM, mwdt_default_callback, NULL);
    esp_cpu_intr_enable(1 << ETS_INT_WDT_INUM);

    wdt_hal_init(&wdt_ctx.wdt_hal_ctx, WDT_MWDT0, MWDT_LL_DEFAULT_CLK_PRESCALER, true);
    wdt_hal_write_protect_disable(&wdt_ctx.wdt_hal_ctx);
    wdt_hal_config_stage(&wdt_ctx.wdt_hal_ctx, WDT_STAGE0, stage_timeout_ticks, WDT_STAGE_ACTION_INT);
    wdt_hal_config_stage(&wdt_ctx.wdt_hal_ctx, WDT_STAGE1, stage_timeout_ticks * 2, WDT_STAGE_ACTION_RESET_SYSTEM);
    wdt_hal_enable(&wdt_ctx.wdt_hal_ctx);
    wdt_hal_write_protect_enable(&wdt_ctx.wdt_hal_ctx);

#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
    feed_log_start();
#endif

    return 0;
}

void wdt_feed(void)
{
#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
    uint32_t elapsed = feed_log_elapsed_cycles();
#endif

    if (wdt_ctx.stop_feed) {
        return;
    }

    if (wdt_ctx.is_windowed && !wdt_ctx.window_open_flag) {
#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
        ESP_LOGE(TAG, "WDT underflow detected: feeding is not allowed "
                 "(min required = %u us, measured = %u us (%u cyc))",
                 wdt_ctx.underflow_timeout, feed_log_cycles_to_us(elapsed), elapsed);
#else
        ESP_LOGE(TAG, "WDT underflow detected: feeding is not allowed (min required = %u us)",
                 wdt_ctx.underflow_timeout);
#endif
        wdt_ctx.stop_feed = true;
        return;
    }

    wdt_hal_write_protect_disable(&wdt_ctx.wdt_hal_ctx);
    wdt_hal_feed(&wdt_ctx.wdt_hal_ctx);
    wdt_hal_write_protect_enable(&wdt_ctx.wdt_hal_ctx);

#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
    feed_log_record(elapsed);
    wdt_hal_write_protect_disable(&wdt_ctx.wdt_hal_ctx);
    wdt_hal_feed(&wdt_ctx.wdt_hal_ctx);
    wdt_hal_write_protect_enable(&wdt_ctx.wdt_hal_ctx);
#endif

    if (wdt_ctx.is_windowed) {
        wdt_ctx.window_open_flag = false;
        /* Stop timer if running, then start fresh */
        esp_timer_stop(periodic_timer);  /* Ignore error if not running */
        esp_err_t ret = esp_timer_start_once(periodic_timer, wdt_ctx.underflow_timeout);
        if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "Failed to start windowed timer: %d", ret);
        }
    }

#if CONFIG_ESP_BIST_WDT_LOG_FEED_INTERVAL
    BIST_METRICS_BEGIN(feed_log.metrics);
#endif
}

void wdt_register_callback(void (*callback)(void *), void *arg)
{
    if (callback == NULL) {
        ESP_LOGE(TAG, "WDT Callback function cannot be NULL");
        return;
    }

    if (!esp_ptr_in_iram(callback)) {
        ESP_LOGE(TAG, "WDT Callback function must be in IRAM");
        return;
    }

    wdt_ctx.callback = callback;
    wdt_ctx.arg = arg;

    wdt_hal_write_protect_disable(&wdt_ctx.wdt_hal_ctx);
    esp_cpu_intr_set_handler(ETS_INT_WDT_INUM, mwdt_default_callback, wdt_ctx.arg);
    wdt_hal_write_protect_enable(&wdt_ctx.wdt_hal_ctx);
}

void wdt_windowed_deinit(void)
{
    if (wdt_ctx.is_windowed && periodic_timer != NULL) {
        esp_timer_stop(periodic_timer);
        esp_timer_delete(periodic_timer);
        periodic_timer = NULL;
    }

    wdt_ctx.is_windowed = false;
    wdt_ctx.underflow_timeout = 0;
    wdt_ctx.window_open_flag = false;
    wdt_ctx.stop_feed = false;
}

bool wdt_is_underflow_detected(void)
{
    volatile bool underflow = wdt_ctx.stop_feed;
    BIST_ADD_LABEL("bist_windowed_wdt_underflow_check");
    return underflow;
}

/*
 * Initialize the windowed watchdog mode.
 *
 * Returns 0 on success, -1 on failure.
 *
 * Cleanup contract on failure:
 *   - the periodic_timer object is owned only between a successful
 *     esp_timer_create and a failure-or-success exit. On any failure
 *     after create, the timer is deleted before returning.
 *   - the esp_timer library, once initialized by this function, is
 *     left initialized. esp_timer_init is idempotent, so this is safe.
 *   - wdt_ctx.is_windowed is only set to true after every fallible step
 *     has succeeded; callers can re-invoke this function after a -1
 *     return without leaving wdt_feed in a poisoned state.
 */
int wdt_init_windowed(uint32_t underflow_timeout_us)
{
    if (underflow_timeout_us == 0) {
        ESP_LOGE(TAG, "Underflow timeout cannot be 0");
        return -1;
    }

    /* Initialize esp_timer library first (idempotent - safe to call multiple times) */
    esp_err_t ret = esp_timer_init();
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "Failed to initialize esp_timer: %d", ret);
        return -1;
    }

    /* Create timer with proper arguments */
    const esp_timer_create_args_t periodic_timer_args = {
        .callback = wdt_windowed_underflow_callback,
        .arg = NULL,
        .dispatch_method = ESP_TIMER_ISR,
        .name = "wdt_windowed",
        .skip_unhandled_events = false,
    };
    ret = esp_timer_create(&periodic_timer_args, &periodic_timer);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create periodic timer: %d", ret);
        return -1;
    }

    /* Start the timer */
    ret = esp_timer_start_once(periodic_timer, underflow_timeout_us);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to start windowed timer: %d", ret);
        esp_timer_delete(periodic_timer);
        periodic_timer = NULL;
        return -1;
    }

    /* Commit windowed-mode state only after all fallible steps succeed,
     * so an early failure does not leave wdt_feed thinking we are in
     * windowed mode and permanently disabling itself on the next call. */
    wdt_ctx.is_windowed = true;
    wdt_ctx.underflow_timeout = underflow_timeout_us;
    wdt_ctx.window_open_flag = true;

    ESP_LOGI(TAG, "WDT windowed mode initialized");

    return 0;
}

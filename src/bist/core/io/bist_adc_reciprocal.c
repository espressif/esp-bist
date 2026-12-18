/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
 *
 * This file is part of Espressif's BIST (Built-In Self Test) Library.
 *
 * BIST library is free software: you can redistribute it and/or modify it under the terms of the GNU Lesser General
 * Public License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any
 * later version.
 *
 * BIST library is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied
 * warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU Lesser General Public License for more
 * details.
 *
 * You should have received a copy of the GNU Lesser General Public License along with BIST library. If not, see
 * <https://www.gnu.org/licenses/lgpl-3.0.html>.
 */

/**
 * @file bist_adc_reciprocal.c
 * @brief Reciprocal ADC input test for ESP32-P4
 *
 * Implements IEC 60730 H.2.18.15 reciprocal comparison for one ADC channel.
 * Both HP cores read the same configured channel into their own fixed-layout
 * slot, and each core then compares the two samples. The walk only calls
 * adc_oneshot_read().
 */

#include "bist_adc_reciprocal.h"
#include "adc_oneshot.h"
#include "bist_conf.h"
#include "bist_log.h"
#include "bist_multicore.h"
#include "hal/adc_ll.h"
#include "soc/soc_caps.h"

#ifndef SOC_TARGET_ESP32P4
# error "Reciprocal ADC test is only supported on ESP32-P4"
#endif

#ifndef CONFIG_ESP_BIST_MULTICORE
# error "Reciprocal ADC test requires CONFIG_ESP_BIST_MULTICORE=y"
#endif

#define BIST_ADC_DEPTH     ADC_LL_RTC_MAX_BITWIDTH
#define BIST_ADC_MAX_RAW   ((1U << BIST_ADC_DEPTH) - 1U)
#define BIST_ADC_TOLERANCE (BIST_ADC_MAX_RAW * CONFIG_ESP_BIST_ADC_PERCENT_DEVIATION / 100U)

static const char *TAG = "bist.adc.reciprocal";

/* Slot 0 is core 0 and slot 1 is core 1. Ordering comes from bist_multicore_call(). */
static volatile bist_adc_input_result_t bist_adc_input_shared_results[BIST_ADC_INPUT_RESULT_SLOT_COUNT]
__attribute__((aligned(8)));

/* Channel sampled by both cores. bist_multicore_call() blocks, so only one
 * sample runs at a time and core 1 reads this through the same image. */
static adc_oneshot_unit_handle_t s_adc_input_handle;
static adc_channel_t s_adc_input_channel;

/*
 * Collect-only sample: one oneshot read per call, no comparison and no logging.
 * Core 1 receives the slot pointer as its only argument. The status is preset
 * to the failure code so a read that does not return ESP_OK cannot look like a pass.
 */
static void __attribute__((noinline, noclone)) bist_adc_input_sample_job(void *arg)
{
    volatile bist_adc_input_result_t *result = (volatile bist_adc_input_result_t *)arg;
    int raw = 0;

    if (result == NULL) {
        return;
    }

    result->raw = 0;
    result->status = (uint32_t)BIST_ESP_ADC_TEST_ERR;

    BIST_ADD_LABEL("bist_adc_input_sample");

    if (adc_oneshot_read(s_adc_input_handle, s_adc_input_channel, &raw) != ESP_OK) {
        return;
    }

    if (raw < 0) {
        return;
    }

    result->raw = (uint32_t)raw;
    result->status = (uint32_t)BIST_ESP_OK;
}

/*
 * Pure evidence check: no hardware access and no logging, so either core can
 * run it. A NULL slot or a producer status still at its fail-closed value
 * rejects the pair. The two raw samples must agree within the Kconfig percent
 * of full scale.
 */
static bist_esp_err_t __attribute__((noinline, noclone))
verify_adc_input(volatile bist_adc_input_result_t *slot_a, volatile bist_adc_input_result_t *slot_b)
{
    uint32_t difference;

    if (slot_a == NULL || slot_b == NULL) {
        return BIST_ESP_ADC_TEST_ERR;
    }

    if (slot_a->status != (uint32_t)BIST_ESP_OK || slot_b->status != (uint32_t)BIST_ESP_OK) {
        return BIST_ESP_ADC_TEST_ERR;
    }

    /* Reject out-of-range raw values. */
    if (slot_a->raw > BIST_ADC_MAX_RAW || slot_b->raw > BIST_ADC_MAX_RAW) {
        return BIST_ESP_ADC_TEST_ERR;
    }

    difference = (slot_a->raw > slot_b->raw) ? (slot_a->raw - slot_b->raw) : (slot_b->raw - slot_a->raw);
    if (difference > BIST_ADC_TOLERANCE) {
        return BIST_ESP_ADC_TEST_ERR;
    }

    return BIST_ESP_OK;
}

static void verify_adc_input_job(void *arg)
{
    volatile bist_adc_input_result_t *result = (volatile bist_adc_input_result_t *)arg;

    if (result == NULL) {
        return;
    }

    result->status = (uint32_t)verify_adc_input(&bist_adc_input_shared_results[0],
                                                &bist_adc_input_shared_results[1]);
}

/* True when the channel is past the last channel of every ADC unit. */
static int adc_channel_invalid(adc_channel_t channel)
{
    unsigned chan = (unsigned)channel;

#if SOC_ADC_PERIPH_NUM == 1
    return chan >= ADC_LL_CHANNEL_NUM(0);
#elif SOC_ADC_PERIPH_NUM == 2
    return chan >= ADC_LL_CHANNEL_NUM(0) && chan >= ADC_LL_CHANNEL_NUM(1);
#else
# error "SOC_ADC_PERIPH_NUM is neither 1 nor 2"
#endif
}

bist_esp_err_t bist_adc_read_reciprocal(adc_oneshot_unit_handle_t handle, adc_channel_t channel, int *raw)
{
    if (raw == NULL) {
        ESP_LOGE(TAG, "Invalid raw pointer");
        return BIST_ESP_ADC_TEST_ERR;
    }

    *raw = 0;

    volatile bist_adc_input_result_t *test_result_core_0 = &bist_adc_input_shared_results[0];
    volatile bist_adc_input_result_t *test_result_core_1 = &bist_adc_input_shared_results[1];
    bist_esp_err_t status;
    bist_esp_err_t ret;

    if (handle == NULL) {
        ESP_LOGE(TAG, "ADC handle is NULL");
        return BIST_ESP_ADC_TEST_ERR;
    }

    if (adc_channel_invalid(channel)) {
        ESP_LOGE(TAG, "ADC channel error: %d", (int)channel);
        return BIST_ESP_ADC_TEST_ERR;
    }

    s_adc_input_handle = handle;
    s_adc_input_channel = channel;

    /* Sample on core 0 */
    bist_adc_input_sample_job((void *)test_result_core_0);
    if (test_result_core_0->status != (uint32_t)BIST_ESP_OK) {
        ESP_LOGE(TAG, "Core 0 could not sample ADC channel %d", (int)channel);
        return BIST_ESP_ADC_TEST_ERR;
    }

    /* Sample on core 1 */
    ret = bist_multicore_call(1, bist_adc_input_sample_job, (void *)test_result_core_1);
    if (ret != BIST_ESP_OK) {
        ESP_LOGE(TAG, "Sampling dispatch to core 1 failed (%d)", (int)ret);
        return BIST_ESP_ADC_TEST_ERR;
    }
    if (test_result_core_1->status != (uint32_t)BIST_ESP_OK) {
        ESP_LOGE(TAG, "Core 1 could not sample ADC channel %d", (int)channel);
        return BIST_ESP_ADC_TEST_ERR;
    }

    /* Cross-validate both samples on core 1 */
    BIST_ADD_LABEL("bist_adc_input_verify_core0_on_core1");
    ret = bist_multicore_call(1, verify_adc_input_job, (void *)test_result_core_1);
    if (ret != BIST_ESP_OK) {
        ESP_LOGE(TAG, "Cross-check dispatch to core 1 failed (%d)", (int)ret);
        return BIST_ESP_ADC_TEST_ERR;
    }
    if (test_result_core_1->status != (uint32_t)BIST_ESP_OK) {
        ESP_LOGE(TAG, "ADC channel %d rejected on core 1: raw %u on core 0, %u on core 1",
                 (int)channel, (unsigned)test_result_core_0->raw, (unsigned)test_result_core_1->raw);
        return BIST_ESP_ADC_TEST_ERR;
    }

    /* Cross-validate both samples on core 0 */
    BIST_ADD_LABEL("bist_adc_input_verify_core1_on_core0");
    status = verify_adc_input(test_result_core_0, test_result_core_1);
    if (status != BIST_ESP_OK) {
        ESP_LOGE(TAG, "ADC channel %d rejected on core 0: raw %u on core 0, %u on core 1",
                 (int)channel, (unsigned)test_result_core_0->raw, (unsigned)test_result_core_1->raw);
        return BIST_ESP_ADC_TEST_ERR;
    }

    *raw = test_result_core_0->raw;

    return BIST_ESP_OK;
}

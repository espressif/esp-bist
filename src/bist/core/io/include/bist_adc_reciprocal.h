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
 * @file bist_adc_reciprocal.h
 * @brief Fixed-layout evidence for the reciprocal ADC input test
 *
 * Defines the pointer-free result layout for one raw sample per HP core.
 * The two slots are stored in bist_adc_reciprocal.c. Each core reads the same
 * channel into its own slot; both cores then compare the two samples.
 */

#pragma once

#include "stddef.h"
#include "stdint.h"
#include "bist_esp_types.h"
#include "adc_oneshot.h"

/** Number of shared result slots (one per HP core). */
#define BIST_ADC_INPUT_RESULT_SLOT_COUNT 2

/** Expected byte size of bist_adc_input_result_t. */
#define BIST_ADC_INPUT_RESULT_TOTAL_SIZE 8

/** Expected byte offset of status in bist_adc_input_result_t. */
#define BIST_ADC_INPUT_RESULT_OFFSET_STATUS 0

/** Expected byte offset of raw in bist_adc_input_result_t. */
#define BIST_ADC_INPUT_RESULT_OFFSET_RAW 4

/**
 * @brief Fixed-layout reciprocal ADC input sample
 *
 * The frame carries the raw sample of one channel taken on one HP core: Core 0
 * fills slot 0 and Core 1 fills slot 1. status is preset to the failure code
 * before the read, so an interrupted or incomplete sample can never be mistaken
 * for a passing frame.
 */
typedef struct {
    uint32_t status; /**< bist_esp_err_t return value as uint32_t. */
    uint32_t raw;    /**< Oneshot raw code from the configured channel. */
} bist_adc_input_result_t;

/** @cond */
#if defined(__cplusplus)
#define BIST_ADC_INPUT_STATIC_ASSERT(condition, message) static_assert(condition, message)
#else
#define BIST_ADC_INPUT_STATIC_ASSERT(condition, message) _Static_assert(condition, message)
#endif

BIST_ADC_INPUT_STATIC_ASSERT(offsetof(bist_adc_input_result_t, status) == BIST_ADC_INPUT_RESULT_OFFSET_STATUS,
                             "ADC input result status offset changed");
BIST_ADC_INPUT_STATIC_ASSERT(offsetof(bist_adc_input_result_t, raw) == BIST_ADC_INPUT_RESULT_OFFSET_RAW,
                             "ADC input result raw offset changed");
BIST_ADC_INPUT_STATIC_ASSERT(sizeof(bist_adc_input_result_t) == BIST_ADC_INPUT_RESULT_TOTAL_SIZE,
                             "ADC input result size changed");
BIST_ADC_INPUT_STATIC_ASSERT(BIST_ADC_INPUT_RESULT_SLOT_COUNT == 2, "ADC input result slot count changed");

#undef BIST_ADC_INPUT_STATIC_ASSERT
/** @endcond */

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Read an ADC input reciprocally and write the raw value to a pointer
 *
 * Core 0 and Core 1 each read @p channel through @p handle into their own
 * evidence slot, then both cores compare the two raw samples. The walk only
 * calls adc_oneshot_read(), so the unit and channel stay as the caller
 * configured them. When the return is BIST_ESP_OK, writes Core 0's raw value through @p raw.
 *
 * @param handle Oneshot unit the caller already created
 * @param channel Channel the caller already configured on that unit
 * @param raw Pointer to store the raw value of the channel
 *
 * @return BIST_ESP_OK if both samples completed and agree within tolerance
 * @return BIST_ESP_ADC_TEST_ERR if the handle is NULL, the channel is invalid
 *         on every unit, a dispatch failed, a sample did not complete, or the
 *         samples differ by more than the configured tolerance
 *
 * @note The caller holds a stable voltage on the channel for the whole test.
 * @note Call from HP core 0. Only Core 0 may post work to Core 1.
 */
bist_esp_err_t bist_adc_read_reciprocal(adc_oneshot_unit_handle_t handle, adc_channel_t channel, int *raw);

#ifdef __cplusplus
}
#endif

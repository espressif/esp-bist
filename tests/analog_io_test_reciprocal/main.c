/*
 * Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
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

/**
 * @file main.c
 * @brief Unity app for the reciprocal ADC input test
 *
 * The caller owns the unit, the channel, and the voltage on the pad. This app
 * biases the channel with the internal pull-up so the two samples agree without
 * external hardware, then calls bist_adc_read_reciprocal() and checks the raw
 * value it writes. The fault injection case rewrites one evidence slot before
 * the compare; see pytest_device_analog_io_test_reciprocal.py.
 */

#include <stdio.h>
#include "rom/ets_sys.h"
#include "bist_esp.h"
#include "unity.h"
#include "gpio.h"
#include "hal/adc_ll.h"
#include "adc_hw_calibration.h"

#if defined(SOC_TARGET_ESP32P4)

#define BIST_TEST_ADC_UNIT      ADC_UNIT_1
#define BIST_TEST_ADC_CHANNEL   ADC_CHANNEL_2
/* Same pull-up band as bist_adc_high_level_test() on ESP32-P4. */
#define BIST_TEST_ADC_HIGH_RAW  3360
#define BIST_TEST_ADC_MAX_RAW   ((1U << ADC_LL_RTC_MAX_BITWIDTH) - 1U)
#define BIST_TEST_ADC_TOLERANCE (BIST_TEST_ADC_MAX_RAW * CONFIG_ESP_BIST_ADC_PERCENT_DEVIATION / 100U)

void setUp(void)
{
    adc_hw_calibration();
}

void tearDown(void) {}

void test_BIST_Adc_Input_Reciprocal(void)
{
    adc_oneshot_unit_handle_t handle = NULL;
    int io_num = 0;
    int raw = -1;

    adc_oneshot_unit_init_cfg_t init_config = {
        .unit_id = BIST_TEST_ADC_UNIT,
    };
    TEST_ASSERT_EQUAL(ESP_OK, adc_oneshot_new_unit(&init_config, &handle));

    adc_oneshot_chan_cfg_t chan_config = {
        .atten = ADC_ATTEN_DB_12,
        .bitwidth = ADC_BITWIDTH_DEFAULT,
    };
    TEST_ASSERT_EQUAL(ESP_OK, adc_oneshot_config_channel(handle, BIST_TEST_ADC_CHANNEL, &chan_config));

    /* Caller-held voltage: the internal pull-up replaces an external source. */
    TEST_ASSERT_EQUAL(ESP_OK, adc_oneshot_channel_to_io(BIST_TEST_ADC_UNIT, BIST_TEST_ADC_CHANNEL, &io_num));
    TEST_ASSERT_EQUAL(ESP_OK, gpio_set_pull_mode(io_num, GPIO_PULLUP_ONLY));
    ets_delay_us(10000);

    TEST_ASSERT_EQUAL(BIST_ESP_OK, bist_adc_read_reciprocal(handle, BIST_TEST_ADC_CHANNEL, &raw));
    TEST_ASSERT_GREATER_OR_EQUAL(BIST_TEST_ADC_HIGH_RAW - BIST_TEST_ADC_TOLERANCE, raw);
    TEST_ASSERT_LESS_OR_EQUAL(BIST_TEST_ADC_MAX_RAW, raw);

    TEST_ASSERT_EQUAL(ESP_OK, gpio_reset_pin(io_num));
    TEST_ASSERT_EQUAL(ESP_OK, adc_oneshot_del_unit(handle));
}

void test_BIST_Adc_Input_Reciprocal_Invalid_Args(void)
{
    adc_oneshot_unit_handle_t handle = NULL;
    int raw = -1;

    adc_oneshot_unit_init_cfg_t init_config = {
        .unit_id = BIST_TEST_ADC_UNIT,
    };
    TEST_ASSERT_EQUAL(ESP_OK, adc_oneshot_new_unit(&init_config, &handle));

    TEST_ASSERT_EQUAL(BIST_ESP_ADC_TEST_ERR, bist_adc_read_reciprocal(handle, BIST_TEST_ADC_CHANNEL, NULL));

    TEST_ASSERT_EQUAL(BIST_ESP_ADC_TEST_ERR, bist_adc_read_reciprocal(NULL, BIST_TEST_ADC_CHANNEL, &raw));
    TEST_ASSERT_EQUAL(0, raw);

    raw = -1;
    TEST_ASSERT_EQUAL(BIST_ESP_ADC_TEST_ERR,
                      bist_adc_read_reciprocal(handle, ADC_LL_CHANNEL_NUM(BIST_TEST_ADC_UNIT), &raw));
    TEST_ASSERT_EQUAL(0, raw);

    TEST_ASSERT_EQUAL(ESP_OK, adc_oneshot_del_unit(handle));
}

#endif

int main(void)
{
    UNITY_BEGIN();
#if defined(SOC_TARGET_ESP32P4)
    RUN_TEST(test_BIST_Adc_Input_Reciprocal);
    RUN_TEST(test_BIST_Adc_Input_Reciprocal_Invalid_Args);
#endif
    return UNITY_END();
}

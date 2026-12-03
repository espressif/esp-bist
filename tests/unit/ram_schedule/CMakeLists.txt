# Copyright (c) 2026 Espressif Systems (Shanghai) Co., Ltd.
# SPDX-License-Identifier: Apache-2.0
#
# Host-native unit tests for the Abraham time-division pair schedule
# (no IDF / target required).
#
#   cmake -S tests/unit/ram_schedule -B build/ram_schedule_test
#   cmake --build build/ram_schedule_test
#   ctest --test-dir build/ram_schedule_test

cmake_minimum_required(VERSION 3.16)
project(ram_schedule_test C)

set(BIST_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../..")

add_executable(ram_schedule_test
    test_bist_ram_schedule.c
)

target_include_directories(ram_schedule_test PRIVATE
    "${BIST_ROOT}/src/bist/core/memory/include"
)

target_compile_options(ram_schedule_test PRIVATE -Wall -Wextra -Werror)

enable_testing()
add_test(NAME ram_schedule_test COMMAND ram_schedule_test)

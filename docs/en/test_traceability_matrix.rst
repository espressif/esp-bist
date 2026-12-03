Test Traceability Matrix
========================

Overview
--------

This document provides a traceability overview linking IEC 60730 Table H.1 requirements to module design, test implementations, test results, and coverage. Traceability demonstrates that all safety requirements are implemented and validated.

Traceability Structure
----------------------

Each component entry records:

1. **Requirement**: IEC 60730 Table H.1 component ID and safety objective
2. **Design**: Implementation source files, entry functions, and design reference
3. **Test Implementation**: Test suites across QEMU emulation, target hardware, and host environments
4. **Test Results**: Location of machine-readable test execution reports (JUnit XML)
5. **Coverage**: Test case counts and fault coverage summary

Detailed Test Traceability
---------------------------

CPU Register Test (IEC 60730 ID: 1.1)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: Verify integrity of CPU general-purpose registers (X1–X31) and single-precision FPU registers (f0–f31 on FPU targets). For Class C, perform dual-core reciprocal comparison (H.2.18.15).

**Design**:

- Module: ``src/bist/core/cpu/bist_cpu_regs.c`` (Static), ``src/bist/core/cpu/bist_cpu_regs_reciprocal.c`` (Reciprocal)
- Function: ``bist_cpu_regs_test()``
- Design Doc: :ref:`cpu-register-test`

**Test Implementation**:

- Static:

  - QEMU: ``tests/cpu_reg_test/pytest_qemu_cpu_reg_test.py`` (pattern pass test and GDB fault injection per register)
  - Hardware: ``tests/cpu_reg_test/pytest_device_cpu_reg_test.py`` (hardware execution on target DUT and GDB fault injection per register)

- Reciprocal (ESP32-P4):

  - QEMU: ``tests/cpu_reg_test_reciprocal/pytest_qemu_cpu_reg_test_reciprocal.py`` (dual-core reciprocal walk and cross-validation pass; GDB fault injection)
  - Hardware: ``tests/cpu_reg_test_reciprocal/pytest_device_cpu_reg_test_reciprocal.py`` (dual-core reciprocal register test validated on real ESP32-P4 hardware; GDB fault injection per register across Core 0 and Core 1)

**Test Results**:

- QEMU: ``tests/cpu_reg_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml``
- Hardware: ``tests/cpu_reg_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``

**Coverage**: 32 integer registers (64 test cases); +32 FPU registers (+64 test cases) on FPU targets.

CPU CSR Test (IEC 60730 ID: 1.1)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: Verify integrity of CPU Control and Status Registers, including FPU CSRs (``fflags``, ``frm``, ``fcsr``) on FPU targets. For Class C, perform dual-core reciprocal comparison (H.2.18.15).

**Design**:

- Module: ``src/bist/core/cpu/bist_cpu_csr_regs.c`` (Static), ``src/bist/core/cpu/bist_cpu_csr_regs_reciprocal.c`` (Reciprocal)
- Function: ``bist_cpu_csr_regs_test()``
- Design Doc: :doc:`module_design_and_coding` (CPU CSR Register Test section)

**Test Implementation**:

- Static:

  - QEMU: ``tests/cpu_reg_test/pytest_qemu_cpu_reg_test.py`` (CSR pattern pass and GDB fault injection per CSR)
  - Hardware: ``tests/cpu_reg_test/pytest_device_cpu_reg_test.py`` (hardware execution on target DUT and GDB fault injection per CSR)

- Reciprocal (ESP32-P4):

  - QEMU: ``tests/cpu_reg_test_reciprocal/pytest_qemu_cpu_reg_test_reciprocal.py`` (dual-core reciprocal CSR walk and cross-validation pass; GDB fault injection)
  - Hardware: ``tests/cpu_reg_test_reciprocal/pytest_device_cpu_reg_test_reciprocal.py`` (dual-core reciprocal CSR test validated on real ESP32-P4 hardware; GDB fault injection per CSR across Core 0 and Core 1)

**Test Results**:

- QEMU: ``tests/cpu_reg_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml``
- Hardware: ``tests/cpu_reg_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``

**Coverage**: 25 to 40 CSRs tested per SoC (2 test cases each: pass and GDB fault injection).

CPU Instruction Equivalence Test (IEC 60730 ID: 1.2)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: Validate instruction decoding and execution integrity via equivalence-class self-tests (IEC 60730-1 Annex H, Table H.1 component 1.2, measure H.2.18.5)

**Design**:

- Module: ``src/bist/core/cpu/bist_cpu_instructions.c`` and assembly modules:

  - ``src/bist/core/cpu/bist_cpu_instructions_integer.S`` (RV32I Integer ALU, 80 vectors)
  - ``src/bist/core/cpu/bist_cpu_instructions_shift.S`` (RV32I Shifts, 36 vectors)
  - ``src/bist/core/cpu/bist_cpu_instructions_upperimm.S`` (RV32I Upper Immediate LUI/AUIPC, 11 vectors)
  - ``src/bist/core/cpu/bist_cpu_instructions_ctrl.S`` (RV32I Control Flow Branches/Jumps, 28 vectors)
  - ``src/bist/core/cpu/bist_cpu_instructions_ldst.S`` (RV32I Load/Store, 15 vectors)
  - ``src/bist/core/cpu/bist_cpu_instructions_mul.S`` (RV32M Multiply/Divide, 48 vectors)
  - ``src/bist/core/cpu/bist_cpu_instructions_csr.S`` (Zicsr/Zifencei CSR and Fence, 15 vectors)
  - ``src/bist/core/cpu/bist_cpu_instructions_amo.S`` (RV32A Atomics, 13 vectors; excluded on ESP32-C3)
  - ``src/bist/core/cpu/bist_cpu_instructions_fp.S`` (RV32F Floating Point, 60 vectors; on ESP32-H4 and ESP32-P4)
  - ``src/bist/core/cpu/bist_cpu_instructions_comp.S`` (RV32C Compressed, 75 vectors)
- Functions: ``bist_cpu_instruction_test()``, ``bist_cpu_instruction_last_failure_id()``, ``bist_cpu_instruction_last_failure_group()``
- Design Doc: :doc:`module_design_and_coding` (CPU Instruction Equivalence Test section)

**Test Implementation**:

- QEMU / On-target: ``tests/cpu_instruction_test/main.c``, ``tests/cpu_instruction_test/pytest_device_cpu_instruction_test.py``
  - Success test: All Kconfig-enabled instruction equivalence groups execute sequentially and pass without error (returning ``BIST_ESP_OK``, failure ID 0, group ``BIST_INSN_GROUP_NONE``)
  - Negative / fault injection tests: Validated via build-time operand mutation, expected value corruption, link-resolved size witness corruption, and stack restoration verification on error exits
- Hardware: Clean execution on supported SoCs

**Test Results**:

- QEMU: ``tests/cpu_instruction_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml``
- Hardware: ``tests/cpu_instruction_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``

**Coverage**: 10 instruction groups comprising 381 hand-crafted equivalence-class test vectors total (80 Integer ALU + 36 Shifts + 11 Upper Imm + 28 Control Flow + 15 Load/Store + 48 Mul/Div + 15 CSR/Fence + 13 Atomics + 60 Floating Point + 75 Compressed)

Program Counter Test (IEC 60730 ID: 1.3)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: Exercise PC bits across execution regions and detect unexpected jumps or stuck PC. For reciprocal testing on ESP32-P4, execute the region walk on both HP cores and reciprocally cross-validate results (H.2.18.15).

**Design**:

- Module: ``src/bist/core/cpu/bist_pc.c`` (Static), ``src/bist/core/cpu/bist_pc_reciprocal.c`` (Reciprocal)
- Function: ``bist_pc_test()``
- Design Doc: :ref:`program-counter-test`

**Test Implementation**:

- Static:

  - QEMU: ``tests/pc_test/pytest_qemu_pc_test.py`` (multi-region pass, GDB bit-flip fault injection, and zero-pointer Watchdog reset)
  - Hardware: ``tests/pc_test/pytest_device_pc_test.py`` (multi-region execution on target DUT, GDB bit-flip fault injection, and zero-pointer Watchdog reset)

- Reciprocal (ESP32-P4):

  - QEMU: ``tests/pc_test_reciprocal/pytest_qemu_pc_test_reciprocal.py`` (dual-core pass and returned-address fault injection for all five functions in both result slots)
  - Hardware: ``tests/pc_test_reciprocal/pytest_device_pc_test_reciprocal.py`` (dual-core pass and returned-address fault injection for all five functions in both result slots)

**Test Results**:

- Static QEMU: ``tests/pc_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml``
- Static Hardware: ``tests/pc_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``
- Reciprocal QEMU/Hardware: ``tests/pc_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml`` and ``{IDF_TARGET_PATH_NAME}_device_report.xml``

**Coverage**: Static: 4 functions (5 on ESP32-P4) exercised by 1 pass and 2 failure test cases. Reciprocal: 5 functions exercised across both cores by 1 pass and 10 fault-injection test cases.

Interrupt Test (IEC 60730 ID: 2)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: Validate interrupt handling and execution — interrupt-matrix routing for software IRQ sources and concurrent hardware interrupt delivery. For reciprocal testing on ESP32-P4, execute the walks on both HP cores and reciprocally cross-validate results (H.2.18.15).

**Design**:

- Modules: ``src/bist/core/interrupt/bist_interrupt_sw.c`` / ``bist_interrupt.c`` (Static), ``bist_interrupt_sw_reciprocal.c`` / ``bist_interrupt_reciprocal.c`` (Reciprocal)
- Functions: ``bist_interrupt_source_map_test()``, ``bist_hardware_interrupt_test()``
- Design Doc: :doc:`module_design_and_coding` (Interrupt Handling and Execution Test section)

**Test Implementation**:

- Static:

  - QEMU: ``tests/interrupt_test/pytest_qemu_interrupt_test.py`` (software source map pass and GDB count corruption)
  - Hardware: ``tests/interrupt_test/pytest_device_interrupt_test.py`` (software source map and dual-timer 2:1 period ratio validation and GDB count corruption)

- Reciprocal (ESP32-P4):

  - QEMU: ``tests/interrupt_test_reciprocal/pytest_qemu_interrupt_test_reciprocal.py`` (dual-core software source-map pass and fault injection on Core 0/1)
  - Hardware: ``tests/interrupt_test_reciprocal/pytest_device_interrupt_test_reciprocal.py`` (dual-core software source map and sequential dual-timer hardware tests with fault injection)

**Test Results**:

- Static QEMU: ``tests/interrupt_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml``
- Static Hardware: ``tests/interrupt_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``
- Reciprocal QEMU/Hardware: ``tests/interrupt_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml`` and ``{IDF_TARGET_PATH_NAME}_device_report.xml``

**Coverage**: Static: 2 functions (software source map and hardware dual-timer) with pass and fault-injection test cases. Reciprocal: 2 functions exercised across both HP cores (QEMU covers software path with 1 pass and 14 fault cases; hardware covers both paths with 1 pass and 5 fault cases).

Clock Test (IEC 60730 ID: 3)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: Validate main and reference clock sources and monitor frequency drift.

**Design**: ``src/bist/core/clock/bist_clock_fail.c``, ``src/bist/core/clock/include/bist_clock_math.h`` (``bist_ext_crystal_fail_test()``, ``bist_main_crystal_test()``, ``xtal_deviation_percent()``; :ref:`clock-test`)

**Test Implementation**:

- Hardware: ``tests/clock_test/`` (``main.c``; 32 kHz XT WDT and main crystal drift against ``CONFIG_XTAL_FREQ``)
- Host: ``tests/unit/clock_math/test_bist_clock_math.c`` (deviation arithmetic validated under ``ctest``)

**Test Results**:

- Hardware: ``tests/clock_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``
- Host: ``ctest --test-dir build/clock_math_test --output-on-failure``

**Coverage**: 2 clock sources validated on hardware + deviation math verified on host.

Flash CRC Test (IEC 60730 ID: 4.1)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: Validate invariable memory integrity via CRC32. For reciprocal testing on ESP32-P4, compute the flash section CRCs on both HP cores and reciprocally cross-validate results (H.2.18.15).

**Design**:

- Static: ``src/bist/core/memory/bist_flash.c`` (``bist_flash_test()``, ``calculate_crc32()``; :ref:`flash-test`)
- Reciprocal (ESP32-P4): ``src/bist/core/memory/bist_flash_reciprocal.c`` (``bist_flash_test()``; :ref:`flash-test`)

**Test Implementation**:

- Static:

  - QEMU: ``tests/flash_test/pytest_qemu_flash_test.py`` (text and rodata CRC pass + GDB length corruption)
  - Hardware: ``tests/flash_test/pytest_device_flash_test.py`` (CRC validation on target DUT + GDB length corruption)

- Reciprocal (ESP32-P4):

  - QEMU: ``tests/flash_test_reciprocal/pytest_qemu_flash_test_reciprocal.py`` (dual-core pass, ``.flash.rodata`` length faults on Core 0 and Core 1, a ``.flash.text`` length fault on Core 0, and 6 cross-check evidence corruptions across both slots)
  - Hardware: ``tests/flash_test_reciprocal/pytest_device_flash_test_reciprocal.py`` (dual-core reciprocal CRC validation pass and 4 cross-check CRC fault injections across both core slots on target DUT)

**Test Results**:

- Static QEMU: ``tests/flash_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml``
- Static Hardware: ``tests/flash_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``
- Reciprocal QEMU/Hardware: ``tests/flash_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml`` and ``{IDF_TARGET_PATH_NAME}_device_report.xml``

**Coverage**: Static: 2 flash sections tested for integrity with 1 pass and 2 GDB fault-injection tests in QEMU and hardware. Reciprocal: 2 flash sections verified across both HP cores with 1 pass, 9 QEMU fault-injection test cases, and 4 hardware fault-injection test cases.

RAM Test (IEC 60730 ID: 4.2)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: Variable memory testing per IEC 60730 Table H.1 Item 4.2:

- **Class B**: Static memory test for DC faults per H.2.19.6 using March A (3 steps) and March X (5 steps).
- **Class C**: Detection of DC faults and dynamic cross links (coupling faults) per H.2.19.1 using the 10-element (30 operations per cell) Abraham algorithm with time-division partition pairs and schedule progress tracking.

**Design**: ``src/bist/core/memory/bist_ram.c``, ``src/bist/core/memory/include/bist_ram_schedule.h``, ``src/bist/core/memory/include/bist_ram.h`` (``bist_ram_test_march_a()``, ``bist_ram_test_march_x()``, ``bist_ram_test_abraham()``, ``bist_ram_test_abraham_full()``, ``bist_ram_test_abraham_reset()``, ``bist_ram_test_abraham_get_progress()``; :ref:`ram-test`)

**Test Implementation**:

- Host Unit Test: ``tests/unit/ram_schedule/test_bist_ram_schedule.c`` (validates partition ceiling arithmetic, :math:`C(N, 2)` pair counts, ``BIST_RAM_ABRAHAM_MAX_PARTITIONS`` overflow handling, pair validity, corrupted index rejection, and complete schedule traversal)
- QEMU: ``tests/ram_test/pytest_qemu_ram_test.py`` (March A, March X, Abraham single-pair, Abraham full-schedule, and Abraham progress API pass + GDB memory and progress-magic corruption)
- Hardware: ``tests/ram_test/pytest_device_ram_test.py`` (algorithm execution on target DUT, progress verification, and GDB memory corruption)
- Metrics: ``tests/metrics/main.c`` (outputs schedule geometry and execution timings for fault detection time sizing)

**Test Results**:

- Host Unit Test: ``build/ram_schedule_test/`` (registered as ``test_ram_schedule_unit`` in CI)
- QEMU: ``tests/ram_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml``
- Hardware: ``tests/ram_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``

**Coverage**: 3 algorithms × 2 test cases (pass + fail) + 1 full-schedule pass + 1 progress API verification + 1 progress-magic corruption fail + 1 host unit test suite = 10 verification items total.

Stack Overflow Test (IEC 60730 ID: 4.2)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: Detect stack overflow via pattern sentinel and watermark monitoring.

**Design**: ``src/bist/core/cpu/bist_cpu_stack.c`` (``bist_cpu_stack_overflow_init()``, ``bist_cpu_stack_overflow_check()``, ``bist_cpu_stack_overflow_test()``; :doc:`module_design_and_coding`)

**Test Implementation**:

- QEMU: ``tests/cpu_stack_test/pytest_qemu_cpu_stack_test.py`` (bounds verification, overflow detection, and GDB recursion limit)
- Hardware: ``tests/cpu_stack_test/pytest_device_cpu_stack_test.py`` (stack overflow detection on target DUT and GDB recursion limit)

**Test Results**:

- QEMU: ``tests/cpu_stack_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml``
- Hardware: ``tests/cpu_stack_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``

**Coverage**: 3 test cases (bounds verification, overflow pass, and shallow recursion fail).

Watchdog Test (IEC 60730 ID: 6.3)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: Hardware Main Watchdog Timer (MWDT) timeout detection and reset reason verification.

**Design**: ``src/bist/core/wdt/bist_wdt.c`` (``bist_wdt_test()``; :doc:`module_design_and_coding`)

**Test Implementation**:

- QEMU: ``tests/wdt_test/pytest_qemu_wdt_test.py`` (two-boot reset verification and GDB timeout failure injection)
- Hardware: ``tests/wdt_test/pytest_device_wdt_test.py`` (two-boot reset check and sub-tick timeout rejection and GDB timeout failure injection)

**Test Results**:

- QEMU: ``tests/wdt_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml``
- Hardware: ``tests/wdt_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``

**Coverage**: 2 QEMU test cases (pass + fail) + 2 hardware test cases (two-boot reset + sub-tick rejection).

Windowed Watchdog Test & esp_timer Validation (IEC 60730 ID: 6.3)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: Windowed watchdog timing monitoring (underflow and normal feed windows) and software timer (esp_timer) driver operation.

**Design**: ``src/bist/drivers/wdt.c``, ``src/bist/drivers/esp_timer.c`` (``wdt_init_windowed()``, ``wdt_feed()``, ``wdt_is_underflow_detected()``, ``wdt_windowed_deinit()``; :ref:`windowed-watchdog-operation`)

**Test Implementation**:

- QEMU: ``tests/windowed_wdt_test/pytest_qemu_windowed_wdt_test.py`` (normal feed, underflow detection, consecutive cycles)
- Hardware: ``tests/windowed_wdt_test/pytest_device_windowed_wdt_test.py`` (normal feed, underflow, consecutive cycles and GDB underflow corruption)

**Test Results**:

- QEMU: ``tests/windowed_wdt_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml``
- Hardware: ``tests/windowed_wdt_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``

**Coverage**: 3 test cases (pass + fail) validating windowed WDT logic and in-situ ``esp_timer`` driver functionality.

GPIO Test (IEC 60730 ID: 7.1)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: GPIO configuration and plausibility checks (output drive and input read), plus dual-core reciprocal cross-validation on supported SoCs (H.2.18.15).

**Design**:

- Static: ``src/bist/core/io/bist_gpio.c``, ``src/bist/drivers/gpio.c`` (``bist_gpio_output_test()``, ``bist_gpio_input_test()``; :ref:`digital-io-test`)
- Reciprocal (ESP32-P4): ``src/bist/core/io/bist_gpio_reciprocal.c``, ``src/bist/drivers/gpio.c`` (``bist_gpio_input_reciprocal_test()``; :ref:`digital-io-test`)

**Test Implementation**:

- Static (Hardware-only): ``tests/digital_io_test/pytest_device_digital_io_test.py`` (invalid pin rejection, GPIO2 output drive, configured input level, and GDB read value injection)
- Reciprocal (ESP32-P4): ``tests/digital_io_test_reciprocal/pytest_device_digital_io_test_reciprocal.py`` (dual-core reciprocal GPIO input sampling and cross-validation pass on device; GDB level mismatch fault injection via OpenOCD)

**Test Results**:

- Static Hardware: ``tests/digital_io_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``
- Reciprocal Hardware: ``tests/digital_io_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``

**Coverage**: 3 static pass tests and 2 static fail cases on target hardware; 2 reciprocal pass tests and 1 reciprocal fail case on target hardware.

ADC Test (IEC 60730 ID: 7.2)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Requirement**: Validate ADC configuration and reading plausibility (internal pull-down, pull-up, and VREF biasing). For reciprocal testing on dual-core targets (such as ESP32-P4), sample the configured analog input channel on both HP cores and reciprocally cross-validate results (H.2.18.15).

**Design**:

- Static: ``src/bist/core/io/bist_adc.c``, ``src/bist/drivers/adc_oneshot.c`` (``bist_adc_low_level_test()``, ``bist_adc_high_level_test()``, ``bist_adc_reference_test()``; :ref:`analog-io-test`)
- Reciprocal (ESP32-P4): ``src/bist/core/io/bist_adc_reciprocal.c``, ``src/bist/drivers/adc_oneshot.c`` (``bist_adc_input_reciprocal_test()``; :ref:`analog-io-test`)

**Test Implementation**:

- Static (Hardware-only): ``tests/analog_io_test/pytest_device_analog_io_test.py`` (invalid parameter rejection, pull-down, pull-up, and VREF on ESP32-C3; GDB raw read corruption)
- Reciprocal (ESP32-P4): ``tests/analog_io_test_reciprocal/pytest_device_analog_io_test_reciprocal.py`` (dual-core reciprocal ADC input sampling and cross-validation pass on device; GDB raw mismatch fault injection on Core 1 and Core 0)

**Test Results**:

- Static Hardware: ``tests/analog_io_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``
- Reciprocal Hardware: ``tests/analog_io_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml``

**Coverage**: Hardware-only — Static: 3 pass tests and 2 fail cases on target hardware (4 pass and 3 fail on ESP32-C3). Reciprocal (dual-core targets such as ESP32-P4): 2 pass tests and 2 fail cases on target hardware.

Traceability Summary
--------------------

- **Total IEC 60730 Components**: 10 (1.1, 1.2, 1.3, 2, 3, 4.1, 4.2, 6.3, 7.1, 7.2)
- **Total Test Applications**: 12 standalone target test suites + 1 host unit test suite
- **Test Environments**: QEMU (deterministic emulation & GDB fault injection), Hardware (real-world DUT), Host (algorithmic verification)
- **Coverage & Evidence**: Complete requirement-to-test mapping and JUnit XML report locations are tabulated in :doc:`coverage_analysis`.

This traceability matrix demonstrates complete coverage from requirements through design, implementation, testing, and validation, supporting IEC 60730-1 Annex H compliance.

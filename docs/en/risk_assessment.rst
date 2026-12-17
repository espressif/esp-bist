Risk Assessment
===============

Overview
--------

This chapter provides a systematic risk assessment for the ESP-BIST library, mapping potential hazards to safety functions and documenting the risk mitigation measures implemented. This assessment supports IEC 60730-1 Annex H compliance by demonstrating that all identified hazards are addressed through appropriate safety mechanisms.

Risk Assessment Methodology
----------------------------

The risk assessment follows a systematic approach:

1. **Hazard Identification**: Identification of potential hazards that could arise from hardware or software faults
2. **Risk Classification**: Classification of risks based on severity and probability
3. **Safety Function Mapping**: Mapping of hazards to IEC 60730 component IDs and safety functions
4. **Mitigation Verification**: Documentation of how each safety function mitigates the identified risk

Hazard Analysis and Risk Mitigation
------------------------------------

The following table maps identified hazards to safety functions, risk levels, and mitigation measures:

.. list-table::
   :class: longtable hazard-table
   :header-rows: 1
   :widths: 10 25 10 20 30

   * - Hazard ID
     - Hazard Description
     - Risk Level
     - IEC 60730 Component
     - Mitigation Measure

   * - H1
     - CPU register corruption leading to incorrect computation or control flow
     - High
     - 1.1 (CPU Registers)
     - ``bist_cpu_regs_test()`` verifies all general-purpose registers can store and retrieve 0/1 patterns, detecting stuck-at faults and data path errors; on FPU supported devices, also tests all 32 single-precision FPU registers; on ESP32-P4 with reciprocal testing enabled, performs dual-core reciprocal comparison across both HP cores

   * - H2
     - CPU CSR corruption causing incorrect exception handling or memory protection failures
     - High
     - 1.1 (CPU CSRs)
     - ``bist_cpu_csr_regs_test()`` validates critical trap CSRs (MTVEC, MEPC, MCAUSE, MTVAL, MSCRATCH), memory protection registers (PMPADDR, PMPCFG, and PMA address registers on PMA-capable SoCs), custom CSRs (MEXSTATUS, MHINT on ESP32-C5), and FPU registers (``fflags``, ``frm``, ``fcsr``) on FPU supported devices; on ESP32-P4 with reciprocal testing enabled, performs dual-core reciprocal comparison across both HP cores

   * - H3
     - CPU instruction decode faults, ALU calculation errors, branch decision errors, register field corruption, or immediate scrambling faults causing incorrect execution
     - High
     - 1.2 (Instruction Decoding & Execution)
     - ``bist_cpu_instruction_test()`` validates in-scope ISA equivalence classes across 10 groups (381 vectors total: RV32I ALU, shifts, upper immediate, control flow, loads/stores, RV32M multiply/divide, Zicsr/Zifencei, RV32A atomics, RV32F floating point, and RV32C compressed instructions)

   * - H4
     - Program counter corruption causing execution outside intended code regions
     - High
     - 1.3 (Program Counter)
     - ``bist_pc_test()`` exercises PC bits by calling functions placed in IRAM, Flash, RTC, and TCM (ESP32-P4) regions, detecting stuck-at faults or unexpected jumps

   * - H5
     - Interrupt handling or execution failure causing missed, stuck, or incorrectly routed interrupts
     - High
     - 2 (Interrupt handling and execution)
     - ``bist_interrupt_source_map_test()`` verifies software IRQ source mapping, enable/disable, and ISR delivery; ``bist_hardware_interrupt_test()`` validates concurrent timer-group interrupt delivery via a 2:1 period ratio check; on ESP32-P4 with reciprocal testing enabled, performs dual-core reciprocal execution and mutual cross-validation across both HP cores

   * - H6
     - Clock oscillator failure causing timing violations and missed deadlines
     - High
     - 3 (Clock)
     - ``bist_ext_crystal_fail_test()`` monitors the 32 kHz crystal via XT WDT when ``SOC_XT_WDT_SUPPORTED`` is set; ``bist_main_crystal_test()`` validates the main crystal (``CONFIG_XTAL_FREQ``) within ``CONFIG_ESP_BIST_CLOCK_PERCENT_FREQUENCY_DRIFT`` (default 1%)

   * - H7
     - Flash memory corruption leading to execution of incorrect code or use of corrupted data
     - High
     - 4.1 (Invariable Memory)
     - ``bist_flash_test()`` computes CRC32 over ``.flash.text`` and ``.flash.rodata`` sections and compares against post-build injected checksums; with the reciprocal flash test selected on ESP32-P4, both HP cores compute the CRCs and cross-validate each other's results

   * - H8
     - RAM corruption, DC faults, dynamic cross links (coupling faults), transition faults, address decoder faults, stack overflow, or out-of-bounds schedule indices
     - High
     - 4.2 (Variable Memory)
     - ``bist_ram_test_march_a()`` and ``bist_ram_test_march_x()`` detect static DC and coupling faults (Class B per H.2.19.6); ``bist_ram_test_abraham()`` / ``bist_ram_test_abraham_full()`` (H.2.19.1) provide Class C dynamic cross link, pattern sensitivity, and address decoder fault coverage using time-division partition pairs; initialized progress state in ``.dram0.data`` is validated for magic word integrity and schedule index bounds on each call; ``bist_cpu_stack_overflow_check()`` monitors stack sentinel with safe-stack execution isolation

   * - H9
     - Infinite loop or deadlock preventing watchdog feeding and system recovery
     - High
     - 6.3 (Timing)
     - Windowed watchdog (MWDT) with configurable timeout enforces periodic ``wdt_feed()`` calls; early feeds detect underflow; timeout triggers system reset

   * - H10
     - GPIO misconfiguration or stuck I/O lines causing incorrect system behavior
     - Medium
     - 7.1 (Digital I/O)
     - ``bist_gpio_output_test()`` and ``bist_gpio_input_test()`` verify GPIO configuration, output drive capability, and input level readback; ``bist_gpio_read_reciprocal()`` cross-validates the input on both HP cores and writes the agreed level on success (ESP32-P4)

   * - H11
     - ADC misconfiguration or stuck analog input lines causing incorrect sensor readings
     - Medium
     - 7.2 (Analog I/O)
     - ``bist_adc_low_level_test()`` and ``bist_adc_high_level_test()`` verify ADC configuration and conversion with hardware calibration (plus mid-scale VREF validation via ``bist_adc_reference_test()`` on ESP32-C3); with the reciprocal ADC test selected on dual-core targets (such as ESP32-P4), ``bist_adc_read_reciprocal()`` cross-validates the channel on both HP cores and writes the agreed raw sample on success

Risk Level Definitions
----------------------

- **High**: Hazards that could lead to system failure, unsafe operation, or inability to detect faults
- **Medium**: Hazards that could degrade system performance or reduce fault detection capability
- **Low**: Hazards with minimal impact on safety or functionality

Residual Risk Assessment
------------------------

All identified hazards are mitigated through the safety functions documented in :doc:`module_design_and_coding`. The residual risk for each hazard is considered acceptable for IEC 60730 Class B and Class C (on relevant Espressif SoCs) applications because:

1. **Multiple Detection Mechanisms**: Critical components (CPU, memory, clock) are tested both at startup and during runtime
2. **Deterministic Execution**: All BIST code runs from IRAM, eliminating cache-related timing variability
3. **Fail-Safe Design**: Test failures trigger explicit error codes, allowing application to transition to safe state
4. **Watchdog Escalation**: If application cannot recover, watchdog reset ensures system returns to known safe state
5. **Comprehensive Coverage**: Tests cover all IEC 60730 Table H.1 components relevant to embedded systems

Traceability
------------

Each hazard maps directly to:

- **IEC 60730 Component ID**: See :doc:`software_safety_requirements` for component mapping
- **Architecture Design**: System architecture documented in :doc:`software_architecture`
- **Safety Function**: Documented in :doc:`module_design_and_coding`
- **Validation Evidence**: Test results documented in :doc:`software_validation`

This traceability ensures that all identified risks are addressed through verified safety mechanisms, supporting the safety case for IEC 60730 compliance.

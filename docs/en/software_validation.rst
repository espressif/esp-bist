Software Validation
===================

Validation Overview
-------------------

The ESP-BIST library is validated with three complementary approaches:

1. **QEMU-based emulation**: full system simulation with fault injection via GDB for deterministic, repeatable testing in CI pipelines

2. **Hardware testing**: On-device validation on actual {IDF_TARGET_NAME} hardware for real-world condition verification with fault injection via GDB

3. **Host unit testing**: Off-target tests in ``tests/unit/`` that run on the build machine without hardware or an emulator, covering pure algorithmic helpers and protocol logic that can be exercised outside the firmware environment

QEMU and hardware tests use pytest with the Unity test framework. Host unit tests are built with CMake and run under ctest.

Test Execution Infrastructure
-----------------------------

QEMU Environment Setup
^^^^^^^^^^^^^^^^^^^^^^
- QEMU: ``qemu-system-riscv32`` machine ``{IDF_TARGET_PATH_NAME}`` with ``-icount 3`` (instruction counting mode for deterministic execution)
- Flash image: ``build/<app_name>_qemu_image.bin`` - Raw binary image with MCUboot header and metadata
- GDB: ``riscv32-esp-elf-gdb`` for remote debugging at TCP port `:1234` (QEMU debug server)
- Test framework: Unity testing framework (from ESP-IDF) with assertion macros (`TEST_ASSERT_EQUAL`, etc.)

Test Execution Flow
^^^^^^^^^^^^^^^^^^^

.. blockdiag::
    :scale: 85%
    :caption: Test Execution Architecture
    :align: center

    blockdiag {
        orientation = portrait;
        span_height = 35;
        node_width = 220;
        node_height = 50;
        default_fontsize = 11;

        Build -> TargetCheck;
        TargetCheck -> QEMU [label = "Emulation"];
        TargetCheck -> Device [label = "Hardware"];
        TargetCheck -> Host [label = "Host Unit"];

        QEMU -> ModeCheck;
        ModeCheck -> QemuRun [label = "Normal"];
        ModeCheck -> GdbInject [label = "Fault Injection"];
        GdbInject -> QemuRun;
        QemuRun -> PytestVal;

        Device -> FlashDUT -> SerialCapture -> PytestVal;

        Host -> CTestRun -> CTestVal;

        PytestVal -> Report;
        CTestVal -> Report;

        Build [label = "Build firmware / tests\n(CMake + Ninja)", shape = roundedbox];
        TargetCheck [label = "Validation Target?", shape = diamond];
        QEMU [label = "QEMU Environment\n(qemu-system-riscv32)"];
        Device [label = "Target Hardware\n({IDF_TARGET_NAME} DUT)"];
        Host [label = "Host Machine\n(Off-target CMake)"];
        ModeCheck [label = "Test Mode?", shape = diamond];
        GdbInject [label = "Attach GDB (:1234)\nInject breakpoint & fault"];
        QemuRun [label = "Execute BIST in QEMU"];
        FlashDUT [label = "Flash firmware\n(esptool.py)"];
        SerialCapture [label = "Execute BIST on DUT\nCapture UART output"];
        PytestVal [label = "pytest validates output\n(assert PASS/FAIL)"];
        CTestRun [label = "ctest execution\n(clock_math)"];
        CTestVal [label = "CTest assertions\n(assert 0 failures)"];
        Report [label = "JUnit XML / Test Report", shape = roundedbox];
    }

GDB Fault Injection Pattern
^^^^^^^^^^^^^^^^^^^^^^^^^^^

All fault injection follows this GDB script pattern:

.. code-block::

    # Connect to QEMU debug server
    target remote :1234

    # Break, modify, resume
    tb <test_label>
    continue

    commands
        set <reg_or_var>=<fault_value>
        continue
    end

Key characteristics:

- Breakpoints are set before test execution begins
- Modifications are applied deterministically when breakpoint is triggered
- Execution resumes immediately after modification
- GDB process terminates, leaving QEMU running the faulted test
- Test output is captured by pytest and validated

Device OpenOCD / GDB
^^^^^^^^^^^^^^^^^^^^

Device FAIL cases in ``pytest_device_*`` use the same test labels and assertions as QEMU, attaching through OpenOCD's GDB stub instead of QEMU's ``:1234`` debug server.

**Environment:**

- OpenOCD: ``openocd-esp32`` with board config ``board/{IDF_TARGET_PATH_NAME}-builtin.cfg`` (USB-JTAG)
- GDB stub: TCP port ``:3333``
- ``OPENOCD_SCRIPTS`` must be set (source ESP-IDF ``export.sh``)
- pytest requires an explicit ``--target=<soc>`` (not ``auto``)

**Execution flow:**

.. blockdiag::
    :scale: 100%
    :caption: Device OpenOCD / GDB Flow
    :align: center

    blockdiag {
        Flash -> "Start OpenOCD\n(:3333)" -> "GDB attach\nreset halt" -> "Inject fault" -> "Resume DUT" -> "pytest dut.expect\nFAIL/reset" -> Cleanup;
    }

**GDB script pattern:**

.. code-block::

    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb <test_label>
    commands
        set <reg_or_var>=<fault_value>
        monitor step
        monitor resume
    end
    continue


CPU Register Integrity Test
---------------------------

**Purpose:** Verify that CPU general-purpose registers (X1-X31) maintain integrity and can retain both 0 and 1 patterns without corruption. Static mode runs a single-core checkerboard walk. Reciprocal mode (ESP32-P4) adds dual-core reciprocal comparison between HP Core 0 and HP Core 1.

Static CPU Register Test
^^^^^^^^^^^^^^^^^^^^^^^^

**Purpose:** Verify register integrity on the executing core using checkerboard write/read-back of ``0xAAAAAAAA`` and ``0x55555555``.

QEMU/Emulation Validation
"""""""""""""""""""""""""

**Test Script:** ``tests/cpu_reg_test/pytest_qemu_cpu_reg_test.py``

**Execution:**

1. QEMU starts in normal mode (no debug), executes ``bist_cpu_regs_test()``
2. Test writes 0xAAAAAAAA to each register X1-X31, reads back and compares
3. Test writes 0x55555555 to each register, reads back and compares
4. Test returns ``BIST_ESP_OK`` and prints "test_BIST_Cpu_Regs:PASS"
5. pytest validates output presence within 3-second timeout

**Expected Output:**

.. code-block::

    test_BIST_Cpu_Regs:PASS

**Failure Test: ``test_reg_error`` (Parameterized, 32 registers)**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to QEMU debug server
    target remote :1234

    # Set temporary breakpoint at register test label
    tb testRegA_<reg_name>
    continue

    # When breakpoint is hit, modify register to wrong value
    commands
        set $<reg_name>=0x55555555
        continue
    end

**Script Parameterization:**

The script is executed 32 times, once for each general-purpose integer register:

- ``ra``, ``sp``, ``gp``, ``tp``
- ``t0``, ``t1``, ``t2``, ``t3``, ``t4``, ``t5``, ``t6``
- ``s0``, ``s1``, ``s2``, ``s3``, ``s4``, ``s5``, ``s6``, ``s7``, ``s8``, ``s9``, ``s10``, ``s11``
- ``a0``, ``a1``, ``a2``, ``a3``, ``a4``, ``a5``, ``a6``, ``a7``

Each test replaces ``<reg_name>`` with the specific register name.

**Failure Test: ``test_freg_error`` (Parameterized, 32 FPU registers, ESP32-H4/P4 only)**

On FPU-supported SoCs, ``test_freg_error`` tests each single-precision floating-point register:

- ``ft0``–``ft11``
- ``fs0``–``fs11``
- ``fa0``–``fa7``

Breakpoint is placed at ``testFRegA_<freg_name>``, and GDB corrupts the register value to ``0x55555555``, verifying that the comparison detects the fault.

**Fault Injection Method:**

1. GDB sets breakpoint at label ``testRegA_<reg_name>`` (or ``testFRegA_<freg_name>``)
2. When breakpoint hits, register is forcibly set to wrong value (0x55555555)
3. Test continues and verifies register, expecting 0xAAAAAAAA
4. Mismatch detected, test returns error code ``BIST_ESP_CPU_TEST_ERR``
5. Test prints "test_BIST_Cpu_Regs:FAIL"

**Test Coverage:** 32 test cases on integer cores; 64 test cases on FPU-enabled cores (ESP32-H4, ESP32-P4)

**Expected Output per Register:**

.. code-block::

    test_BIST_Cpu_Regs:FAIL

Hardware Validation
"""""""""""""""""""

**Test Script:** ``tests/cpu_reg_test/pytest_device_cpu_reg_test.py``

**Expected Inputs/Environment:**

- Device running at ``CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ`` from the SoC ``sdkconfig.h``
- No active interrupts during test execution

**Execution:**

1. Flash firmware to device via ``ninja -C build flash``
2. Run ``pytest pytest_device_cpu_reg_test.py`` to capture serial output
3. Application initializes and runs ``bist_cpu_regs_test()``
4. Test writes patterns (0xAAAAAAAA, 0x55555555) to all 32 registers
5. Serial monitor captures "test_BIST_Cpu_Regs:PASS" message
6. pytest validates presence in output

**Expected Behavior:**

- All 32 registers pass integrity checks on real hardware
- No stuck-at faults or register corruption detected

**Failure Test: ``test_reg_error_device`` (Parameterized, 32 registers)**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb testRegA_<reg_name>
    commands
        set $<reg_name>=0x55555555
        monitor step
        monitor resume
    end
    continue

**Script Parameterization:**

The script is executed 32 times, once for each register:

- ``ra``, ``sp``, ``gp``, ``tp``
- ``t0``, ``t1``, ``t2``, ``t3``, ``t4``, ``t5``, ``t6``
- ``s0``, ``s1``, ``s2``, ``s3``, ``s4``, ``s5``, ``s6``, ``s7``, ``s8``, ``s9``, ``s10``, ``s11``
- ``a0``, ``a1``, ``a2``, ``a3``, ``a4``, ``a5``, ``a6``, ``a7``

Each test replaces ``<reg_name>`` with the specific register name.

**Fault Injection Method:**

1. GDB sets breakpoint at label ``testRegA_<reg_name>`` (where register is tested against 0xAAAAAAAA)
2. When breakpoint hits, register is forcibly set to 0x55555555 (wrong value)
3. Test continues and reads register, expecting 0xAAAAAAAA
4. Mismatch detected, test returns error code ``BIST_ESP_CPU_TEST_ERR``
5. Test prints "test_BIST_Cpu_Regs:FAIL"

FPU registers use ``test_freg_error_device`` on ESP32-H4/P4.

**Test Coverage:** 32 test cases (one per register)

**Expected Output per Register:**

.. code-block::

    test_BIST_Cpu_Regs:FAIL

Reciprocal CPU Register Test
^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Purpose:** Verify CPU register integrity in dual-core configuration (ESP32-P4) using reciprocal comparison and cross-validation between HP Core 0 and HP Core 1.

QEMU/Emulation Validation
"""""""""""""""""""""""""

**Test Script:** ``tests/cpu_reg_test_reciprocal/pytest_qemu_cpu_reg_test_reciprocal.py``

**Execution:**

1. QEMU starts in dual-core mode, executing ``bist_cpu_regs_test()`` in reciprocal configuration.
2. Core 0 executes the register walk into shared SRAM slot 0.
3. Core 0 validates its own recorded read-backs.
4. Core 0 dispatches the register walk to Core 1 via ``bist_multicore_call()`` into shared SRAM slot 1.
5. Core 0 dispatches validation of Core 1 results to Core 1 via ``bist_multicore_call()``.
6. Core 0 dispatches validation of Core 0 results to Core 1 via ``bist_multicore_call()``.
7. Core 0 validates Core 1 results directly.
8. Test returns ``BIST_ESP_OK`` and prints "test_BIST_Cpu_Regs:PASS".
9. pytest validates output presence within timeout.

**Expected Output:**

.. code-block::

    test_BIST_Cpu_Regs:PASS

**Failure Test: ``test_reg_error`` (Parameterized, 31 general-purpose registers)**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to QEMU debug server
    target remote :1234

    # Set temporary breakpoint at register test label
    tb bist_cc_test_gpr_a_<reg_name>
    commands
        set $<reg_name>=0x55555555
        continue
    end
    continue

**Script Parameterization:**

The script is executed for each general-purpose integer register:

- ``ra``, ``sp``, ``gp``, ``tp``
- ``t0``, ``t1``, ``t2``, ``t3``, ``t4``, ``t5``, ``t6``
- ``s0``, ``s1``, ``s2``, ``s3``, ``s4``, ``s5``, ``s6``, ``s7``, ``s8``, ``s9``, ``s10``, ``s11``
- ``a0``, ``a1``, ``a2``, ``a3``, ``a4``, ``a5``, ``a6``, ``a7``

Each test replaces ``<reg_name>`` with the specific register name.

**Failure Test: ``test_freg_error`` (Parameterized, 32 FPU registers)**

Breakpoint is placed at ``bist_cc_test_fpr_a_<freg_name>``, and GDB corrupts the register value to ``0x55555555``, verifying that the reciprocal comparison detects the fault:

- ``ft0``–``ft11``
- ``fs0``–``fs11``
- ``fa0``–``fa7``

**Fault Injection Method:**

1. GDB sets breakpoint at label ``bist_cc_test_gpr_a_<reg_name>`` (or ``bist_cc_test_fpr_a_<freg_name>``)
2. When breakpoint hits, register is forcibly set to wrong value (0x55555555)
3. Test continues and verifies register against expected pattern (0xAAAAAAAA)
4. Mismatch detected, test fails
5. Test prints "test_BIST_Cpu_Regs:FAIL"

**Test Coverage:** 63 test cases (31 GPRs + 32 FPRs)

**Expected Output per Register:**

.. code-block::

    test_BIST_Cpu_Regs:FAIL

Hardware Validation
"""""""""""""""""""

**Test Script:** ``tests/cpu_reg_test_reciprocal/pytest_device_cpu_reg_test_reciprocal.py``

**Expected Inputs/Environment:**

- ESP32-P4 device with both HP cores running in bare-metal standalone mode
- Shared memory region configured in HP SRAM

**Execution:**

1. Flash firmware to ESP32-P4 device
2. Run ``pytest pytest_device_cpu_reg_test_reciprocal.py`` to capture serial output
3. Application initializes both cores and executes ``bist_cpu_regs_test()`` and ``bist_cpu_csr_regs_test()``
4. Dual-core register walk and mutual cross-validation complete
5. Serial monitor captures "test_BIST_Cpu_Regs:PASS" and "test_BIST_Cpu_Csr_Regs:PASS"
6. pytest validates presence in output

**Expected Behavior:**

- Both HP cores pass register integrity and reciprocal cross-validation on real hardware
- No stuck-at faults, register corruption, or inter-core communication faults detected

**Failure Test: ``test_reg_error_device`` (Parameterized across Core 0 and Core 1, 31 registers)**

**GDB Fault Injection Scripts:**

*Core 0 Fault Injection:*

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb bist_cc_test_gpr_a_<reg_name>
    commands
        set $<reg_name>=0x55555555
        monitor step
        monitor resume
    end
    continue

*Core 1 Fault Injection:*

OpenOCD groups both HP cores into one SMP group and arms a hardware breakpoint across both cores. GDB attaches to Core 0, which hits the label first. For Core 1 injection, GDB single-steps Core 0 past the label, waits for Core 1's hit, and writes the corrupted value directly to Core 1 target (``esp32p4.hp.cpu1``):

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    hbreak bist_cc_test_gpr_a_<reg_name>
    continue
    monitor step
    continue
    monitor targets esp32p4.hp.cpu1
    monitor reg <reg_name> 0x55555555
    disable breakpoints
    monitor targets esp32p4.hp.cpu0
    monitor resume

**Script Parameterization:**

Executed for both cores (Core 0 and Core 1) across all 31 general-purpose registers:

- ``ra``, ``sp``, ``gp``, ``tp``
- ``t0``, ``t1``, ``t2``, ``t3``, ``t4``, ``t5``, ``t6``
- ``s0`` (mapped to ``fp`` in OpenOCD), ``s1``–``s11``
- ``a0``–``a7``

**Failure Test: ``test_freg_error_device`` (Parameterized across Core 0 and Core 1, 32 FPU registers)**

Breakpoint is placed at ``bist_cc_test_fpr_a_<freg_name>``, and register is corrupted to ``0x55555555`` on Core 0 or Core 1 across all 32 single-precision floating-point registers (``ft0``–``ft11``, ``fs0``–``fs11``, ``fa0``–``fa7``).

**Fault Injection Method:**

1. GDB/OpenOCD halts execution and sets breakpoint at ``bist_cc_test_gpr_a_<reg_name>`` (or ``bist_cc_test_fpr_a_<freg_name>``)
2. On Core 0 injection, GDB sets register to 0x55555555 upon temporary breakpoint hit
3. On Core 1 injection, Core 0 is stepped past the label and OpenOCD sets register on Core 1 target
4. Cross-validation detects the mismatch between expected and actual register values
5. Test returns error and prints "test_BIST_Cpu_Regs:FAIL"

**Test Coverage:** 126 test cases (63 on Core 0 + 63 on Core 1: 31 GPRs + 32 FPRs per core)

**Expected Output per Register:**

.. code-block::

    test_BIST_Cpu_Regs:FAIL

CPU CSR Integrity Test
----------------------

**Purpose:** Verify that CPU Control and Status Registers maintain integrity and can be read/written reliably. Tested CSRs include trap registers (MTVEC, MSCRATCH, MEPC, MCAUSE, MTVAL), PMP registers (PMPADDR0–15, PMPCFG0–3), PMA address registers (pma_addr0–11) on PMA-capable SoCs (C6, H2, C5), and MEXSTATUS/MHINT on C5 only. Static mode runs a single-core test. Reciprocal mode (ESP32-P4) adds dual-core reciprocal comparison between HP Core 0 and HP Core 1.

Static CPU CSR Test
^^^^^^^^^^^^^^^^^^^

**Purpose:** Verify CSR integrity on the executing core by writing alternating bit patterns (``0xAAAAAAAA`` and ``0x55555555``) masked to writable bits and verifying read-backs.

QEMU/Emulation Validation
"""""""""""""""""""""""""

**Test Script:** ``tests/cpu_reg_test/pytest_qemu_cpu_reg_test.py``

**Execution:**

1. QEMU executes ``bist_cpu_csr_regs_test()``
2. Test saves original CSR value
3. Writes 0xAAAAAAAA masked by CSR-specific write mask, reads back
4. Writes 0x55555555 masked by CSR-specific write mask, reads back
5. Restores original CSR value
6. Returns ``BIST_ESP_OK`` if all CSRs pass, ``BIST_ESP_CPU_CSR_TEST_ERR`` on mismatch

**Expected Output:**

.. code-block::

    test_BIST_Cpu_Csr_Regs:PASS

**GDB Fault Injection Script:**

.. code-block::

    # Connect to QEMU debug server
    target remote :1234

    # Set temporary breakpoint at CSR test label
    tb testRegA_<csr_name>
    continue

    # When breakpoint is hit, modify temporary register used in CSR verification
    commands
        set $t0=0x55555555
        continue
    end

**Script Parameterization:**

The script is executed once for each CSR. The full list varies by SoC:

- **Trap CSRs** (all SoCs): ``mtvec``, ``mscratch``, ``mepc``, ``mcause``, ``mtval``
- **PMP Address CSRs** (all SoCs): ``pmpaddr0``–``pmpaddr15``
- **PMP Configuration CSRs** (all SoCs): ``pmpcfg0``–``pmpcfg3``
- **PMA Address CSRs** (C6, H2, C5, C61, P4, H4): ``0xBD0``–``0xBDB`` (pma_addr0–11)
- **Custom CSRs** (C5 only): ``0x7E1`` (mexstatus), ``0x7C5`` (mhint)
- **FPU CSRs** (H4, P4 only): ``fflags``, ``frm``, ``fcsr`` tested by ``test_freg_csr_error``

Each test replaces ``<csr_name>`` with the specific CSR name or number.

**Note:** GDB modifies the temporary register ``t0`` which is used by the test logic to verify CSR contents.

**Fault Injection Method:**

1. GDB sets breakpoint at CSR test label (``testRegA_<csr_name>`` or ``testRegA_<fcsr_name>``)
2. When hit, modifies temporary register (t0) to incorrect value (0x55555555)
3. Test logic uses t0 to verify CSR contents
4. Mismatch detected, test fails
5. Returns ``BIST_ESP_CPU_CSR_TEST_ERR``

**Test Coverage:** 25 test cases on ESP32-C3 (5 trap + 16 pmpaddr + 4 pmpcfg), 37 on ESP32-C6/H2/C61 (adds 12 pma_addr), 39 on ESP32-C5 (adds 12 pma_addr + mexstatus + mhint), 40 on ESP32-H4/P4 (adds 12 pma_addr + ``fflags``, ``frm``, ``fcsr``)

**Expected Output per CSR:**

.. code-block::

    test_BIST_Cpu_Csr_Regs:FAIL

Hardware Validation
"""""""""""""""""""

**Test Script:** ``tests/cpu_reg_test/pytest_device_cpu_reg_test.py``

**Expected Inputs/Environment:**

- Device running with standard CSR configuration
- Machine mode privilege level (typical for bare-metal)
- PMP registers available for testing; PMA address registers available on C6/H2/C5/P4; mexstatus/mhint on C5 only; FPU CSRs on H4/P4

**Execution:**

1. Flash firmware to device
2. Run ``pytest pytest_device_cpu_reg_test.py`` to capture serial output
3. Application runs ``bist_cpu_csr_regs_test()``
4. Test saves original CSR values, writes patterns, verifies, and restores

**Expected Behavior:**

- All CSRs pass integrity checks on real hardware (25 on C3, 37 on C6/H2/C61, 39 on C5, 40 on H4/P4)
- No stuck-at faults or CSR corruption detected

**Failure Test: ``test_reg_csr_error_device``**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb testRegA_<csr_name>
    commands
        set $t0=0x55555555
        monitor step
        monitor resume
    end
    continue

**Script Parameterization:**

The script is executed once for each CSR. The full list varies by SoC:

- **Trap CSRs** (all SoCs): ``mtvec``, ``mscratch``, ``mepc``, ``mcause``, ``mtval``
- **PMP Address CSRs** (all SoCs): ``pmpaddr0``–``pmpaddr15``
- **PMP Configuration CSRs** (all SoCs): ``pmpcfg0``–``pmpcfg3``
- **PMA Address CSRs** (C6, H2, C5 only): ``0xBD0``–``0xBDB`` (pma_addr0–11)
- **Custom CSRs** (C5 only): ``0x7E1`` (mexstatus), ``0x7C5`` (mhint)

Each test replaces ``<csr_name>`` with the specific CSR name or number.

**Note:** GDB modifies the temporary register ``t0`` which is used by the test logic to verify CSR contents. FPU CSRs use ``test_freg_csr_error_device`` on ESP32-H4/P4.

**Fault Injection Method:**

1. GDB sets breakpoint at CSR test label
2. When hit, modifies temporary register (t0) to incorrect value
3. Test logic uses t0 to verify CSR contents
4. Mismatch detected, test fails
5. Returns ``BIST_ESP_CPU_CSR_TEST_ERR``

**Test Coverage:** 25 test cases on ESP32-C3 (5 trap + 16 pmpaddr + 4 pmpcfg), 37 on ESP32-C6/H2/C61 (adds 12 pma_addr), 39 on ESP32-C5 (adds 12 pma_addr + mexstatus + mhint), 40 on ESP32-H4/P4 (adds 12 pma_addr + ``fflags``, ``frm``, ``fcsr``)

**Expected Output per CSR:**

.. code-block::

    test_BIST_Cpu_Csr_Regs:FAIL

Reciprocal CPU CSR Test
^^^^^^^^^^^^^^^^^^^^^^^

**Purpose:** Verify CPU CSR integrity in dual-core configuration (ESP32-P4) using reciprocal comparison and cross-validation between HP Core 0 and HP Core 1.

QEMU/Emulation Validation
"""""""""""""""""""""""""

**Test Script:** ``tests/cpu_reg_test_reciprocal/pytest_qemu_cpu_reg_test_reciprocal.py``

**Execution:**

1. QEMU starts in dual-core mode, executing ``bist_cpu_csr_regs_test()`` in reciprocal configuration.
2. Core 0 executes the CSR walk into shared SRAM slot 0.
3. Core 0 validates its own recorded read-backs.
4. Core 0 dispatches the CSR walk to Core 1 via ``bist_multicore_call()`` into shared SRAM slot 1.
5. Core 0 dispatches validation of Core 1 results to Core 1 via ``bist_multicore_call()``.
6. Core 0 dispatches validation of Core 0 results to Core 1 via ``bist_multicore_call()``.
7. Core 0 validates Core 1 results directly.
8. Test returns ``BIST_ESP_OK`` and prints "test_BIST_Cpu_Csr_Regs:PASS".
9. pytest validates output presence within timeout.

**Expected Output:**

.. code-block::

    test_BIST_Cpu_Csr_Regs:PASS

**Failure Test: ``test_reg_csr_error`` (Parameterized, 37 CSRs)**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to QEMU debug server
    target remote :1234

    # Set temporary breakpoint at CSR test label
    tb bist_cc_test_csr_a_<csr_name>
    commands
        set $t0=0x55555555
        continue
    end
    continue

**Script Parameterization:**

Executed for all 37 trap, PMP, and PMA CSRs tested in reciprocal mode on ESP32-P4:

- **Trap CSRs**: ``mtvec``, ``mscratch``, ``mepc``, ``mcause``, ``mtval``
- **PMP Address CSRs**: ``pmpaddr0``–``pmpaddr15``
- **PMP Configuration CSRs**: ``pmpcfg0``–``pmpcfg3``
- **PMA Address CSRs**: ``pmaaddr0``–``pmaaddr11``

Each test replaces ``<csr_name>`` with the specific CSR name.

**Failure Test: ``test_freg_csr_error`` (Parameterized, 3 FPU CSRs)**

Breakpoint is placed at ``bist_cc_test_csr_a_<fcsr_name>`` for FPU CSRs (``fflags``, ``frm``, ``fcsr``), and temporary register ``t0`` is set to ``0x55555555``.

**Fault Injection Method:**

1. GDB sets breakpoint at CSR test label (``bist_cc_test_csr_a_<csr_name>``)
2. When hit, modifies temporary register (t0) to incorrect value (0x55555555)
3. Test logic uses t0 to verify CSR contents
4. Mismatch detected, test fails
5. Test prints "test_BIST_Cpu_Csr_Regs:FAIL"

**Test Coverage:** 40 test cases (37 trap/PMP/PMA CSRs + 3 FPU CSRs)

**Expected Output per CSR:**

.. code-block::

    test_BIST_Cpu_Csr_Regs:FAIL

Hardware Validation
"""""""""""""""""""

**Test Script:** ``tests/cpu_reg_test_reciprocal/pytest_device_cpu_reg_test_reciprocal.py``

**Expected Inputs/Environment:**

- ESP32-P4 device with both HP cores running in bare-metal standalone mode
- Shared memory region configured in HP SRAM

**Execution:**

1. Flash firmware to ESP32-P4 device
2. Run ``pytest pytest_device_cpu_reg_test_reciprocal.py`` to capture serial output
3. Application initializes both cores and executes ``bist_cpu_regs_test()`` and ``bist_cpu_csr_regs_test()``
4. Dual-core CSR walk and mutual cross-validation complete
5. Serial monitor captures "test_BIST_Cpu_Regs:PASS" and "test_BIST_Cpu_Csr_Regs:PASS"
6. pytest validates presence in output

**Expected Behavior:**

- Both HP cores pass CSR integrity and reciprocal cross-validation on real hardware
- No stuck-at faults, CSR corruption, or inter-core communication faults detected

**Failure Test: ``test_reg_csr_error_device`` (Parameterized across Core 0 and Core 1, 37 CSRs)**

**GDB Fault Injection Scripts:**

*Core 0 Fault Injection:*

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb bist_cc_test_csr_a_<csr_name>
    commands
        set $t0=0x55555555
        monitor step
        monitor resume
    end
    continue

*Core 1 Fault Injection:*

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    hbreak bist_cc_test_csr_a_<csr_name>
    continue
    monitor step
    continue
    monitor targets esp32p4.hp.cpu1
    monitor reg t0 0x55555555
    disable breakpoints
    monitor targets esp32p4.hp.cpu0
    monitor resume

**Script Parameterization:**

Executed for both cores (Core 0 and Core 1) across all 37 CSRs (5 trap + 16 PMP address + 4 PMP config + 12 PMA address).

**Failure Test: ``test_freg_csr_error_device`` (Parameterized across Core 0 and Core 1, 3 FPU CSRs)**

Breakpoint is placed at ``bist_cc_test_csr_a_<fcsr_name>`` for FPU CSRs (``fflags``, ``frm``, ``fcsr``), and temporary register ``t0`` is corrupted on Core 0 or Core 1.

**Fault Injection Method:**

1. GDB/OpenOCD sets breakpoint at CSR test label (``bist_cc_test_csr_a_<csr_name>``)
2. On Core 0, GDB modifies register ``t0`` upon breakpoint hit
3. On Core 1, OpenOCD modifies register ``t0`` on target ``esp32p4.hp.cpu1``
4. Test logic uses corrupted ``t0`` for CSR comparison, detecting mismatch
5. Test fails and prints "test_BIST_Cpu_Csr_Regs:FAIL"

**Test Coverage:** 80 test cases (40 on Core 0 + 40 on Core 1: 37 CSRs + 3 FPU CSRs per core)

**Expected Output per CSR:**

.. code-block::

    test_BIST_Cpu_Csr_Regs:FAIL

CI Test Results
^^^^^^^^^^^^^^^

**QEMU Test:**

.. xml-junit-test-results:: tests/cpu_reg_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml
   :title: CPU Register QEMU Test Results

**Device Test:**

.. xml-junit-test-results:: tests/cpu_reg_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
   :title: CPU Register Device Test Results

CPU Instruction Decoding and Execution Test
-------------------------------------------

**Purpose:** Verify the decoding, ALU calculations, branch evaluation, register data paths, immediate value unscrambling, and execution integrity of all supported RISC-V instruction equivalence classes (IEC 60730 Table H.1 component 1.2, measure H.2.18.5) across 10 distinct instruction groups (381 test vectors total).

QEMU/Emulation Validation
^^^^^^^^^^^^^^^^^^^^^^^^^^

**Test Application:** ``tests/cpu_instruction_test/main.c``

**Test Script:** ``tests/cpu_instruction_test/pytest_device_cpu_instruction_test.py``

**Execution Flow:**

1. QEMU or target hardware boots the Unity test runner in ``tests/cpu_instruction_test/main.c``.
2. Executes ``bist_cpu_instruction_test()``, which invokes enabled instruction groups in sequence:

   - Integer ALU (80 vectors, RV32I)
   - Shifts (36 vectors, RV32I)
   - Upper Immediate (11 vectors, LUI/AUIPC)
   - Control Flow (28 vectors, conditional branches and unconditional jumps)
   - Loads and Stores (15 vectors, SB/SH/SW and LB/LBU/LH/LHU/LW)
   - Multiply and Divide (48 vectors, RV32M)
   - CSR and Fence (15 vectors, Zicsr/Zifencei operating on ``mscratch``)
   - Atomics (13 vectors, RV32A Zaamo/Zalrsc; excluded on ESP32-C3)
   - Floating Point (60 vectors, RV32F single-precision binary32 on ESP32-H4/P4)
   - Compressed Instructions (75 vectors, RV32C 16-bit formats)
3. Each vector computes results from specified operand equivalence classes and compares against expected values.
4. On complete pass, the function returns ``BIST_ESP_OK``, writes ``0`` to ``bist_cpu_instruction_failure_id``, and sets failure group to ``BIST_INSN_GROUP_NONE``.
5. Unity asserts that ``bist_cpu_instruction_test() == BIST_ESP_OK``, ``bist_cpu_instruction_last_failure_id() == 0``, and ``bist_cpu_instruction_last_failure_group() == BIST_INSN_GROUP_NONE``.

**Expected Output:**

.. code-block::

    test_BIST_Cpu_Instructions:PASS

Fault Injection and Negative Testing
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Negative testing and fault injection validate the diagnostic capability, fail-fast behavior, error reporting, and stack restoration:

1. **Fail-Fast Mechanics and Vector ID Reporting**:
   - When an injected fault causes a vector check to fail (e.g., modifying expected ALU, shift, or compressed arithmetic results), the assembly routine immediately halts further vector execution, stores the failing 1-based vector ID into ``bist_cpu_instruction_failure_id``, and returns error code ``14`` (``BIST_ESP_CPU_INSTRUCTION_TEST_ERR``).
   - The C dispatcher captures the failing group enum (``bist_insn_group_t``) in ``bist_cpu_instruction_failure_group``, logs the error via ``ESP_LOGE`` with the group name and vector ID, and exits immediately without invoking subsequent groups.
2. **Stack Frame Restoration on Error Exits**:
   - The RV32C compressed group uses a 544-byte stack frame with frame base register ``t4``. When testing stack pointer manipulation (``c.addi16sp`` vectors), corrupting expected values (e.g., vector 59) proved that ``sp`` is restored cleanly from ``t4`` and callee-saved registers (``ra``, ``s0``, ``s1``) are restored before returning, guaranteeing no stack corruption on error paths.
3. **Size Witness Verification for Relaxable Compressed Instructions**:
   - For relaxable branch and jump instructions (``c.j``, ``c.jal``, ``c.beqz``, ``c.bnez``), link-resolved ``.rodata`` size witnesses (relocation pairs ``R_RISCV_ADD8`` / ``R_RISCV_SUB8``) are validated at run time. Mutating the expected witness check from 2 to 4 successfully caught vector 67 as an error, proving that silent widening at link time is reliably detected.

Hardware Validation
^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/cpu_instruction_test/pytest_device_cpu_instruction_test.py``

**Expected Inputs/Environment:**

- Device running in machine mode at nominal system frequency.
- BIST code executing from IRAM for deterministic timing.

**Execution:**

1. Flash test binary to the target SoC.
2. Monitor UART output during test suite execution.
3. Verify that all 381 instruction test vectors execute cleanly and report ``PASS`` across all enabled groups.

Stack Overflow Detection Test
-----------------------------

**Purpose:** Detect and report stack overflow conditions that could corrupt memory or cause undefined behavior.

QEMU/Emulation Validation
^^^^^^^^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/cpu_stack_test/pytest_qemu_cpu_stack_test.py``

**Execution:**

1. QEMU runs the Unity test suite in ``tests/cpu_stack_test/main.c``
2. ``test_BIST_Cpu_Stack_Overflow_Bounds``: verifies that ``bist_cpu_stack_overflow_init()`` fills only the protection region ``[_end, _start)`` and does **not** overwrite the word at ``_stack_overflow_protection_start``. The test writes a probe pattern (``0xCAFEBABE``) to that word, calls init, and asserts the probe survives. A minimum SP margin (``BOUNDS_TEST_MIN_SP_MARGIN = 256``) is checked first to ensure init's own stack frame cannot reach the probe.
3. ``test_BIST_Cpu_Stack_Overflow``: initializes sentinel, performs intentional deep recursion with 128-byte stack frames (count_max=20000), and detects sentinel corruption via ``bist_cpu_stack_overflow_check()``.

**Expected Output:**

.. code-block::

    test_BIST_Cpu_Stack_Overflow_Bounds:PASS
    test_BIST_Cpu_Stack_Overflow:PASS

**GDB Fault Injection Script:**

.. code-block::

    # Connect to QEMU debug server
    target remote :1234

    # Set temporary breakpoint at stack test data
    tb bist_cpu_stack_overflow_data
    continue

    # Modify recursion depth to insufficient value
    commands
        set count_max=10
        continue
    end

**Fault Injection Method:**

1. GDB sets breakpoint at stack test initialization
2. When hit, reduces recursion depth (count_max) to 10 (insufficient for overflow)
3. Test attempts recursion but cannot reach deep enough to corrupt sentinel
4. Stack overflow detection fails to trigger
5. Returns ``BIST_ESP_STACK_TEST_ERR``

**Expected Output:**

.. code-block::

    test_BIST_Cpu_Stack_Overflow:FAIL

Hardware Validation
^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/cpu_stack_test/pytest_device_cpu_stack_test.py``

**Expected Inputs/Environment:**

- Device with configured stack size and sentinel region
- Sufficient RAM for 20000 recursive calls with 128-byte frames

**Execution:**

1. Flash firmware to device
2. Run ``pytest pytest_device_cpu_stack_test.py``
3. Application runs ``bist_cpu_stack_overflow_test()``
4. Deep recursion corrupts stack sentinel
5. Overflow detection confirms protection is functional

**Expected Behavior:**

- Stack overflow detected on real hardware
- Sentinel pattern successfully corrupted and identified

**Failure Test: ``test_cpu_stack_error_device``**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb bist_cpu_stack_overflow_data
    commands
        set count_max=10
        monitor step
        monitor resume
    end
    continue

**Fault Injection Method:**

1. GDB sets breakpoint at stack test initialization
2. When hit, reduces recursion depth (count_max) to 10 (insufficient for overflow)
3. Test attempts recursion but cannot reach deep enough to corrupt sentinel
4. Stack overflow detection fails to trigger
5. Returns ``BIST_ESP_STACK_TEST_ERR``

**Expected Output:**

.. code-block::

    test_BIST_Cpu_Stack_Overflow:FAIL

CI Test Results
^^^^^^^^^^^^^^^

**QEMU Test:**

.. xml-junit-test-results:: tests/cpu_stack_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml
    :title: Stack Overflow QEMU Test Results

**Device Test:**

.. xml-junit-test-results:: tests/cpu_stack_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
    :title: Stack Overflow Device Test Results

RAM Integrity Test
------------------

**Purpose:** Verify that RAM can store and retrieve both 0 and 1 patterns reliably, detecting coupling faults and data path errors.

QEMU/Emulation Validation
^^^^^^^^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/ram_test/pytest_qemu_ram_test.py``

**Execution:**

1. QEMU executes all RAM test algorithms over linker-defined RAM region
2. **March A** (ascending):

   - Write 0x00000000 to all addresses ascending
   - Read 0, write 0xFFFFFFFF ascending
   - Read 0xFFFFFFFF ascending
3. **March X** (asc/desc):

   - Write 0x00000000 to all addresses ascending
   - Read 0, write 0xFFFFFFFF ascending
   - Read 0xFFFFFFFF, write 0 descending
   - Read 0, write 0xFFFFFFFF ascending
   - Read 0xFFFFFFFF, write 0 descending
4. **Abraham** (H.2.19.1, time-division):

   - Single period: tests one partition pair through the 10-element/30n-op sequence
   - Full: resets pair schedule and runs all C(N,2) pairs to completion
   - Progress: verifies schedule state initialization, pair advancement, cycle wrap, and NULL parameter rejection
5. Backup/restore chunk buffer preserves RAM content on failure
6. Returns ``BIST_ESP_OK`` if all patterns verified

**Expected Output:**

.. code-block::

    test_BIST_ram_march_a:PASS
    test_BIST_ram_march_x:PASS
    test_BIST_ram_abraham:PASS
    test_BIST_ram_abraham_full:PASS
    test_BIST_ram_abraham_progress:PASS

**Failure Tests: Memory and State Corruption via GDB**

The test suite validates failure detection for all three algorithms and Abraham progress-state corruption:

- ``test_ram_march_a_error``: breaks at ``bist_ram_test_march_a_step2`` and writes ``0xFF`` to ``_bist_ram_test_start``
- ``test_ram_march_x_error``: breaks at ``bist_ram_test_march_x_step2`` and writes ``0xFF`` to ``_bist_ram_test_start``
- ``test_ram_abraham_error``: breaks at ``bist_ram_test_abraham_seq1`` and writes ``0xFF`` to ``_bist_ram_test_start``
- ``test_ram_abraham_magic_error``: breaks at ``bist_ram_test_abraham`` and writes ``0x0`` to ``abraham_progress.magic``

**GDB Fault Injection Script:**

.. code-block::

    # Connect to QEMU debug server
    target remote :1234

    # Set temporary breakpoint at algorithm verification label or entry point
    # (bist_ram_test_march_a_step2, bist_ram_test_march_x_step2,
    #  bist_ram_test_abraham_seq1, or bist_ram_test_abraham)
    tb <test_breakpoint>
    continue

    # Corrupt memory or progress magic to trigger BIST_ESP_RAM_TEST_ERR
    commands
        set <symbol>=<injected_value>
        continue
    end

**Fault Injection Method:**

1. For pattern-mismatch tests, GDB breaks during RAM pattern verification (step 2 or Abraham sequence 1) and writes ``0xFF`` to ``_bist_ram_test_start`` (the local pointer ``start_addr`` is optimized into a register by ``-Os`` and is not accessible to GDB).
2. For progress-state corruption, GDB breaks at ``bist_ram_test_abraham`` and clears ``abraham_progress.magic`` to ``0x0``.
3. Test continues and detects either the memory pattern mismatch or the invalid magic word, returning ``BIST_ESP_RAM_TEST_ERR``.
4. Test prints the failure report for the specific test case.

**Test Coverage:** 4 test cases (March A, March X, Abraham pattern mismatch, and Abraham progress magic corruption)

**Expected Output per Test:**

.. code-block::

    test_BIST_ram_march_a:FAIL
    test_BIST_ram_march_x:FAIL
    test_BIST_ram_abraham:FAIL

Hardware Validation
^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/ram_test/pytest_device_ram_test.py``

**Expected Inputs/Environment:**

- Device with full RAM available for testing
- No external access to RAM during test execution
- Backup buffer in safe RAM section (excluded from test)

**Execution:**

1. Flash firmware to device
2. Run ``pytest pytest_device_ram_test.py``
3. Application runs ``bist_ram_test_march_a()``, ``bist_ram_test_march_x()``,
   ``bist_ram_test_abraham()``, ``bist_ram_test_abraham_full()``, and
   ``bist_ram_test_abraham_get_progress()``
4. All algorithms verify RAM patterns and schedule progress reporting
5. Serial output captured and validated

**Expected Behavior:**

- March A, March X, and Abraham tests pass on real hardware
- Abraham progress API reports valid schedule geometry and increment counters
- No stuck-at, coupling, or address decoder faults detected
- RAM backup/restore prevents data loss during test

**Failure Test: Memory Corruption via GDB**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb bist_ram_test_march_a_step2
    commands
        set _bist_ram_test_start=0xFF
        monitor step
        monitor resume
    end
    continue

March X uses ``bist_ram_test_march_x_step2``; Abraham uses ``bist_ram_test_abraham_seq1``.

**Fault Injection Method:**

1. GDB sets breakpoint during RAM pattern verification (step 2: Read 0, Write 1)
2. When hit, writes ``0xFF`` to the first word of the test region via the linker
   symbol ``_bist_ram_test_start`` (the local pointer ``start_addr`` is optimized
   into a register by ``-Os`` and is not accessible to GDB)
3. Test continues and reads memory, expecting the all-zeros pattern written in step 1
4. Mismatch detected, returns ``BIST_ESP_RAM_TEST_ERR``
5. Test prints ``test_BIST_ram_march_a:FAIL`` (or March X / Abraham)

**Test Coverage:** 3 test cases (March A, March X, and Abraham algorithms)

**Expected Output per Test:**

.. code-block::

    test_BIST_ram_march_a:FAIL
    test_BIST_ram_march_x:FAIL
    test_BIST_ram_abraham:FAIL

CI Test Results
^^^^^^^^^^^^^^^

**QEMU Test:**

.. xml-junit-test-results:: tests/ram_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml
    :title: RAM QEMU Test Results

**Device Test:**

.. xml-junit-test-results:: tests/ram_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
    :title: RAM Device Test Results

Flash CRC Validation Test
-------------------------

**Purpose:** Verify that flash code and data sections have not been corrupted or tampered with since firmware build time.

QEMU/Emulation Validation
^^^^^^^^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/flash_test/pytest_qemu_flash_test.py``

**Execution:**

1. QEMU executes ``bist_flash_test()``
2. Test reads post-build injected CRC values from flash
3. Computes CRC32 over ``.flash.text`` section in chunks (1024 bytes default)
4. Compares computed CRC against stored value
5. Repeats for ``.flash.rodata`` section
6. Returns ``BIST_ESP_OK`` if both CRCs match

**Expected Output:**

.. code-block::

    test_BIST_flash:PASS

**Failure Tests: CRC Length Corruption via GDB**

The test suite validates failure detection on both flash regions:

- ``test_bist_flash_test_data``: breaks at ``bist_flash_test_data`` to corrupt the ``.flash.rodata`` section length
- ``test_bist_flash_test_text``: breaks at ``bist_flash_test_text`` to corrupt the ``.flash.text`` section length

**GDB Fault Injection Script:**

.. code-block::

    # Connect to QEMU debug server
    target remote :1234

    # Set temporary breakpoint at CRC test label
    # (bist_flash_test_data for rodata or bist_flash_test_text for text)
    tb <test_breakpoint>
    continue

    # Corrupt section length to cause wrong CRC
    commands
        set crc_section_len=0xFF
        continue
    end

**Fault Injection Method:**

1. GDB sets breakpoint at CRC test section initialization (data or text)
2. When hit, modifies section length to incorrect value (0xFF)
3. Test computes CRC over wrong region
4. Computed CRC does not match stored value
5. Returns ``BIST_ESP_FLASH_TEST_ERR``

**Expected Output:**

.. code-block::

    test_BIST_flash:FAIL

Hardware Validation
^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/flash_test/pytest_device_flash_test.py``

**Expected Inputs/Environment:**

- Device with CRC values injected post-build
- Firmware unchanged since flashing
- No external flash modifications during test

**Execution:**

1. Flash firmware to device (with injected CRCs)
2. Run ``pytest pytest_device_flash_test.py``
3. Application runs ``bist_flash_test()``
4. CRCs computed and verified against stored values
5. Serial output captured and validated

**Expected Behavior:**

- Both ``.flash.text`` and ``.flash.rodata`` CRCs match on real hardware
- No flash corruption or tampering detected
- Test detects any flash section modifications

**Failure Test: CRC Length Corruption via GDB**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb bist_flash_test_data
    commands
        set crc_section_len=0xFF
        monitor step
        monitor resume
    end
    continue

``.flash.text`` uses the same script at ``bist_flash_test_text``.

**Fault Injection Method:**

1. GDB sets breakpoint at CRC test initialization
2. When hit, modifies section length to incorrect value (0xFF)
3. Test computes CRC over wrong region
4. Computed CRC does not match stored value
5. Returns ``BIST_ESP_FLASH_TEST_ERR``

**Expected Output:**

.. code-block::

    test_BIST_flash:FAIL

Flash CRC Reciprocal Comparison Test
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Purpose:** Verify on ESP32-P4 that both HP cores compute the CRC32 checksums of ``.flash.rodata`` and ``.flash.text`` and that each core's fixed-layout evidence is validated against the post-build reference checksums on both cores.

QEMU/Emulation Validation
"""""""""""""""""""""""""

**Test Script:** ``tests/flash_test_reciprocal/pytest_qemu_flash_test_reciprocal.py`` (ESP32-P4 only; skipped on other targets)

**Execution:**

1. ``bist_flash_test()`` runs the flash CRC walk on Core 0 (using ``calculate_crc32()``) into shared slot 0 (``bist_flash_shared_results[0]``) and validates it locally against ``_crc_section_data_start`` and ``_crc_section_text_start``.
2. Core 0 dispatches ``bist_flash_walk_job`` to Core 1 via ``bist_multicore_call()``, which writes shared slot 1 (``bist_flash_shared_results[1]``).
3. Core 1 validates slot 1 and then validates slot 0.
4. Core 0 validates slot 1.
5. The test returns ``BIST_ESP_OK`` only if both walks and all four validations pass, and prints ``test_BIST_flash:PASS``.

**Fault Injection:**

1. **Section Length Corruption (``test_flash_length_error_core0``, ``test_flash_length_error_core1``, ``test_flash_length_error_text``)**:

   - At ``bist_flash_walk_rodata`` (first hit for Core 0; second hit via ``ignore $bpnum 1`` for Core 1) or ``bist_flash_walk_text``, GDB overwrites ``crc_section_len`` with ``0xFF``.
   - Because ``bist_flash_walk_job`` is collect-only, the walk completes and records the wrong CRC in the core's slot, which the local verifier rejects with ``test_BIST_flash:FAIL``.

2. **Cross-Core Evidence Corruption (``test_flash_slot0_cross_check_error``, ``test_flash_slot1_cross_check_error``)**:

   - Parameterized across all three evidence fields (``status``, ``crc_rodata``, ``crc_text``) for both directions (6 cases total).
   - At ``bist_flash_verify_core0_on_core1`` or ``bist_flash_verify_core1_on_core0`` (after both local validations have passed), GDB flips a bit (``^ 4``) in the target slot field.
   - The peer core's cross-validation detects the corrupted evidence and reports ``test_BIST_flash:FAIL``.

Hardware Validation
"""""""""""""""""""

**Test Script:** ``tests/flash_test_reciprocal/pytest_device_flash_test_reciprocal.py``

**Expected Inputs/Environment:**

- ESP32-P4 in standalone bare-metal mode with both HP cores initialized
- Firmware flashed with post-build CRC32 values injected into ``.crc_section_data`` and ``.crc_section_text``

**Expected Behavior:**

- ``test_BIST_flash:PASS`` is reported after both HP cores compute the flash section CRCs and all four validations complete.

**Fault Injection:**

``test_flash_crc_error_device`` runs with ``pytest --injection`` and is parameterized across both result slots (``core0``, ``core1``) and both CRC fields (``crc_rodata``, ``crc_text``) for 4 test cases total. At ``bist_flash_verify_core0_on_core1`` or ``bist_flash_verify_core1_on_core0``, GDB flips a bit (``^ 4``) in ``bist_flash_shared_results[core].<field>``. The peer core compares the corrupted checksum against the local post-build reference and reports ``test_BIST_flash:FAIL``.

CI Test Results
^^^^^^^^^^^^^^^

**QEMU Test:**

.. xml-junit-test-results:: tests/flash_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml
    :title: Flash CRC QEMU Test Results

.. only:: esp32p4

    .. xml-junit-test-results:: tests/flash_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml
        :title: Flash CRC Reciprocal QEMU Test Results

**Device Test:**

.. xml-junit-test-results:: tests/flash_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
    :title: Flash CRC Device Test Results

.. only:: esp32p4

    .. xml-junit-test-results:: tests/flash_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
        :title: Flash CRC Reciprocal Device Test Results

Program Counter Integrity Test
------------------------------

**Purpose:** Verify that the program counter maintains integrity and that code execution occurs in expected memory regions (IRAM, Flash, RTC, and TCM on ESP32-P4).

QEMU/Emulation Validation
^^^^^^^^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/pc_test/pytest_qemu_pc_test.py``

**Execution:**

1. QEMU executes ``bist_pc_test()``
2. Test calls functions placed in different memory regions (four on most SoCs; five on ESP32-P4):
   - ``pcTestFunction0`` in IRAM
   - ``pcTestFunction1`` in Flash
   - ``pcTestFunction2`` in Flash (with 64 KB gap)
   - ``pcTestFunction3`` in RTC memory
   - ``pcTestFunction4`` in TCM (ESP32-P4 only)
3. Each function returns its own address
4. Test verifies return addresses match expected function addresses
5. Returns ``BIST_ESP_OK`` if all addresses are verified.

**Expected Output:**

.. code-block::

    test_BIST_PC:PASS

**Failure Test 1: Function Pointer Bit-Flip (no WDT)**

This test simulates a single stuck-at fault on PC bit 2 by flipping that bit in
the first function pointer. The CPU jumps to an offset within the function body,
skipping the ``lui`` that loads the address constant, so the called code returns
a wrong value and the verification detects the mismatch — without crashing.

**GDB Fault Injection Script:**

.. code-block::

    # Connect to QEMU debug server
    target remote :1234

    # Break at the PC verification loop entry. The function pointer array is
    # dynamically located on the stack ($sp on most SoCs, $sp + 12 on ESP32-P4)
    # by matching the pcTestFunction0 / pcTestFunction1 address pair into $slot.
    tb bist_verify_pc_test
    continue

    # Flip bit 2 of the first function pointer (stuck-at fault on PC bit 2).
    commands
        <locate_pc_test_array>
        set *(int*)$slot = *(int*)$slot ^ 4
        continue
    end

**Failure Test 2: Function Pointer Corruption (WDT Reset)**

This test zeroes the first function pointer so that ``jalr`` jumps to address 0,
triggering an instruction access fault. The firmware cannot recover, so the
watchdog timer fires and resets the CPU (reset reason 7).

**GDB Fault Injection Script:**

.. code-block::

    # Connect to QEMU debug server
    target remote :1234

    # Break at the PC verification loop entry
    tb bist_verify_pc_test
    continue

    # Zero the first function pointer — causes an instruction access fault
    # that leads to a WDT reset.
    commands
        <locate_pc_test_array>
        set *(int*)$slot = 0
        continue
    end

**Fault Injection Method:**

1. GDB sets a breakpoint at ``bist_verify_pc_test`` (the loop label)
2. At the breakpoint, GDB dynamically locates the ``pcTestFunctions`` array on the stack
3. Test 1 flips bit 2 of the pointer — the CPU jumps to a valid but wrong address
   and the return-value comparison detects the mismatch (``BIST_ESP_PC_TEST_ERR``)
4. Test 2 zeroes the pointer — the CPU jumps to address 0, faults, and the WDT
   resets the system (reset reason 7)

**Expected Output:**

.. code-block::

    test_BIST_PC:FAIL

Hardware Validation
^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/pc_test/pytest_device_pc_test.py``

**Expected Inputs/Environment:**

- Device running with standard memory layout (IRAM, Flash, RTC)
- Functions placed in correct memory regions per linker script
- No code relocation or address space layout randomization (ASLR)

**Execution:**

1. Flash firmware to device
2. Run ``pytest pytest_device_pc_test.py``
3. Application runs ``bist_pc_test()``
4. Four function calls with return address verification
5. Serial output captured and validated

**Expected Behavior:**

- All four function addresses (five on ESP32-P4) verified correctly on real hardware
- PC bits exercised across memory regions
- No unexpected code execution or address corruption detected

**Failure Test: Function Pointer Corruption (WDT Reset)**

This test zeroes the first function pointer so that ``jalr`` jumps to address 0,
triggering an instruction access fault. The firmware cannot recover, so the
watchdog timer fires and resets the CPU.

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb bist_verify_pc_test
    commands
        silent
        set $arr = $sp
        set {int}$arr = 0
        set $sp = $arr - 256
        call wdt_init(10000)
        set $sp = $arr
        monitor resume
    end
    continue

**Fault Injection Method:**

1. GDB sets a breakpoint at ``bist_verify_pc_test`` (the loop label)
2. At the breakpoint ``$sp`` points to the ``pcTestFunctions`` array on the stack
3. The first pointer is set to 0 — the CPU jumps to address 0, faults, and the WDT
   resets the system
4. pytest expects serial ``Reset reason: 1`` or ``Reset reason: 7``

**Expected Output:**

.. code-block::

    Reset reason: 7

Program Counter Reciprocal Comparison Test
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Purpose:** Verify on ESP32-P4 that both HP cores execute the five PC test
regions (HP SRAM, two Flash locations, LP SRAM, and TCM) at their linked
addresses, and that each core's fixed-layout evidence is validated against the
canonical linked addresses on both cores.

QEMU/Emulation Validation
"""""""""""""""""""""""""

**Test Script:** ``tests/pc_test_reciprocal/pytest_qemu_pc_test_reciprocal.py`` (ESP32-P4 only; skipped on other targets)

**Execution:**

1. Core 0 runs the five-region walk into shared slot 0 (``bist_pc_shared_results[0]``) and validates it.
2. Core 0 dispatches the walk to Core 1 via ``bist_cpu_call()``, which writes shared slot 1.
3. Core 1 validates slot 1 and then validates slot 0.
4. Core 0 validates slot 1.
5. The test returns ``BIST_ESP_OK`` only if both walks and all four validations pass, and prints ``test_BIST_PC:PASS``.

**Fault Injection:**

``test_pc_expected_address_error`` is parameterized for both result slots and
all five region functions. At ``bist_pc_verify_core0_on_core1`` or
``bist_pc_verify_core1_on_core0``, GDB sets the selected
``bist_pc_shared_results[core].returned_address[function]`` to zero. The other
core then compares the corrupted address with the canonical linked address and
reports ``test_BIST_PC:FAIL``.

There are 10 QEMU injection cases: five function addresses for each of the two
core result slots. The injection occurs after both local validations have
passed, so each case is detectable only by the corresponding cross-core
validation.

Hardware Validation
"""""""""""""""""""

**Test Script:** ``tests/pc_test_reciprocal/pytest_device_pc_test_reciprocal.py``

**Expected Inputs/Environment:**

- ESP32-P4 in standalone bare-metal mode with both HP cores initialized
- Shared HP SRAM and HP SPM (TCM) accessible by both cores

**Expected Behavior:**

- ``test_BIST_PC:PASS`` is reported after both walks and reciprocal validations complete.

**Fault Injection:**

``test_pc_expected_address_error_device`` runs with ``pytest --injection`` and
is parameterized for both result slots and all five region functions (10 test
cases total). At ``bist_pc_verify_core0_on_core1`` or
``bist_pc_verify_core1_on_core0``, GDB sets the selected
``bist_pc_shared_results[core].returned_address[function]`` to zero. The other
core compares the corrupted address with the canonical linked address and
reports ``test_BIST_PC:FAIL``.

CI Test Results
^^^^^^^^^^^^^^^

**QEMU Test:**

.. xml-junit-test-results:: tests/pc_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml
    :title: Program Counter QEMU Test Results

.. only:: esp32p4

    .. xml-junit-test-results:: tests/pc_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml
        :title: Program Counter Reciprocal QEMU Test Results

**Device Test:**

.. xml-junit-test-results:: tests/pc_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
    :title: Program Counter Device Test Results

.. only:: esp32p4

    .. xml-junit-test-results:: tests/pc_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
        :title: Program Counter Reciprocal Device Test Results

Interrupt Handling and Execution Test
-------------------------------------

**Purpose:** Verify interrupt-matrix routing and ISR delivery for software interrupt sources, and concurrent hardware interrupt delivery via dual timer-group alarms (IEC 60730 Table H.1 ID 2). Static and reciprocal (ESP32-P4) implementations share the same public APIs.

QEMU/Emulation Validation
^^^^^^^^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/interrupt_test/pytest_qemu_interrupt_test.py``

**Note:** QEMU validates the software interrupt source map path only. Timer Group (TIMG0/TIMG1) alarms used by ``bist_hardware_interrupt_test()`` are not supported in QEMU, so the hardware interrupt Unity test is not expected to PASS under emulation.

**Execution:**

1. QEMU executes ``bist_interrupt_source_map_test()``
2. Test configures CPU interrupt line 9 and maps each software source ``CPU_INTR_FROM_CPU_0`` through ``CPU_INTR_FROM_CPU_3``
3. Each source is triggered eight times; the ISR clears the request and increments a counter
4. Test verifies the enable mask and that the ISR count equals eight for each source
5. Returns ``BIST_ESP_OK`` and prints ``test_BIST_Interrupt_Source_Map:PASS``

**Expected Output:**

.. code-block::

    test_BIST_Interrupt_Source_Map:PASS

**Failure Test: ``test_interrupt_source_map_error`` (ISR Count Corruption)**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to QEMU debug server
    target remote :1234

    # Set temporary breakpoint after the software interrupt trigger loop
    tb bist_interrupt_source_map_count
    continue

    # Corrupt ISR delivery count to force mismatch
    commands
        set interrupt_count=0
        continue
    end

**Fault Injection Method:**

1. GDB sets breakpoint at ``bist_interrupt_source_map_count`` after the 8-iteration trigger loop finishes
2. When hit, sets ``interrupt_count`` to 0 (mismatch against expected 8)
3. Test verifies interrupt delivery count, detects mismatch, and returns ``BIST_ESP_INTERRUPT_TEST_ERR``

**Expected Output:**

.. code-block::

    test_BIST_Interrupt_Source_Map:FAIL

Hardware Validation
^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/interrupt_test/pytest_device_interrupt_test.py``

**Expected Inputs/Environment:**

- Device with interrupt matrix and two Timer Groups (``TIMG_LL_INST_NUM >= 2``)
- Free CPU interrupt lines 9 and 10 available for the test
- No conflicting handlers on ``CPU_INTR_FROM_CPU_0..3`` or the TIMG GPTimer alarm sources used by the test

**Execution:**

1. Flash firmware to device
2. Run ``pytest pytest_device_interrupt_test.py``
3. Application runs ``bist_interrupt_source_map_test()`` then ``bist_hardware_interrupt_test()``
4. Software path: map/trigger/unmap four software IRQ sources on CPU interrupt 9
5. Hardware path: start TIMG0 (500 µs) and TIMG1 (1000 µs) alarms on CPU interrupts 9 and 10; poll until either ISR count reaches 1000 while checking the 2:1 period ratio with ±1 count tolerance asynchronously in the ISR
6. Serial output captured and validated

**Expected Behavior:**

- ``test_BIST_Interrupt_Source_Map:PASS``
- ``test_BIST_Hardware_Interrupt:PASS``
- Incorrect routing, missed ISRs, or period-ratio failures return ``BIST_ESP_INTERRUPT_TEST_ERR``

**Expected Output:**

.. code-block::

    test_BIST_Interrupt_Source_Map:PASS
    test_BIST_Hardware_Interrupt:PASS

**Failure Test: ``test_interrupt_source_map_error_device``**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb bist_interrupt_source_map_count
    commands
        set interrupt_count=0
        monitor step
        monitor resume
    end
    continue

**Fault Injection Method:**

1. GDB sets breakpoint after the software-source ISR loop
2. When hit, ``interrupt_count`` is set to 0 (less than the expected 8)
3. Test compares the count and returns ``BIST_ESP_INTERRUPT_TEST_ERR``
4. Test prints ``test_BIST_Interrupt_Source_Map:FAIL``

**Expected Output:**

.. code-block::

    test_BIST_Interrupt_Source_Map:FAIL

Reciprocal QEMU/Emulation Validation (ESP32-P4)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/interrupt_test_reciprocal/pytest_qemu_interrupt_test_reciprocal.py`` (ESP32-P4 only; skipped on other targets)

**Note:** QEMU validates the software source-map path (``CPU_INTR_FROM_CPU_0..2``); hardware timer testing requires real hardware.

**Execution:**

1. Core 0 executes the software source-map walk for sources 0..2 into shared slot 0 (``bist_interrupt_sw_shared_results[0]``) and validates it.
2. Core 0 dispatches the walk to Core 1 via ``bist_multicore_call()``, which writes shared slot 1.
3. Core 0 dispatches validation of slot 1 to Core 1 via ``bist_multicore_call()``.
4. Core 0 dispatches validation of slot 0 to Core 1 via ``bist_multicore_call()``.
5. Core 0 validates slot 1 directly.
6. The test returns ``BIST_ESP_OK`` only if both walks and all four validations pass, and prints ``test_BIST_Interrupt_Source_Map:PASS``.

**Expected Output:**

.. code-block::

    test_BIST_Interrupt_Source_Map:PASS

**Fault Injection:**

.. list-table::
   :header-rows: 1
   :widths: 30 40 30

   * - Test
     - GDB injection
     - Expected output
   * - ``test_interrupt_source_map_count_error``
     - At ``bist_interrupt_source_map_count`` (first hit, Core 0), set ``s_interrupt_count=0``
     - ``Failed to validate core 0 SW interrupt results on core 0`` and ``test_BIST_Interrupt_Source_Map:FAIL``
   * - ``test_interrupt_sw_walk_core1_count_error``
     - At ``bist_interrupt_source_map_count`` (Core 1 hit, after ignoring Core 0 hits), set ``s_interrupt_count=0``
     - ``Failed to validate core 1 SW interrupt results on core 1`` and ``test_BIST_Interrupt_Source_Map:FAIL``
   * - ``test_interrupt_sw_slot0_cross_check_error[field]``
     - At ``bist_interrupt_sw_verify_core0_on_core1``, flip bit 2 (XOR 4) of ``bist_interrupt_sw_shared_results[0].<field>`` for each of ``status``, ``completion_mask``, and ``interrupt_count[0..2]``
     - ``Failed to validate core 0 SW interrupt results on core 1`` and ``test_BIST_Interrupt_Source_Map:FAIL``
   * - ``test_interrupt_sw_slot1_cross_check_error[field]``
     - At ``bist_interrupt_sw_verify_core1_on_core0``, flip bit 2 (XOR 4) of ``bist_interrupt_sw_shared_results[1].<field>`` for each of ``status``, ``completion_mask``, and ``interrupt_count[0..2]``
     - ``Failed to validate core 1 SW interrupt results on core 0`` and ``test_BIST_Interrupt_Source_Map:FAIL``
   * - ``test_interrupt_sw_slot0_enable_mask_cross_check_error``
     - At ``bist_interrupt_sw_verify_core0_on_core1``, clear CPU interrupt bit 9 in ``bist_interrupt_sw_shared_results[0].enabled_mask_active[0]``
     - ``Failed to validate core 0 SW interrupt results on core 1`` and ``test_BIST_Interrupt_Source_Map:FAIL``
   * - ``test_interrupt_sw_slot1_cleared_mask_cross_check_error``
     - At ``bist_interrupt_sw_verify_core1_on_core0``, set CPU interrupt bit 9 in ``bist_interrupt_sw_shared_results[1].enabled_mask_cleared[0]``
     - ``Failed to validate core 1 SW interrupt results on core 0`` and ``test_BIST_Interrupt_Source_Map:FAIL``

The slot corruptions are injected after local validations have completed, verifying that cross-core checks independently detect evidence tampering.

Reciprocal Hardware Validation (ESP32-P4)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/interrupt_test_reciprocal/pytest_device_interrupt_test_reciprocal.py``

**Expected Inputs/Environment:**

- ESP32-P4 device in standalone bare-metal mode with both HP cores initialized
- Shared HP SRAM accessible by both cores for evidence exchange
- Two Timer Groups (TIMG0 and TIMG1) available for sequential hardware testing

**Execution:**

1. Flash firmware to ESP32-P4 device
2. Run ``pytest pytest_device_interrupt_test_reciprocal.py``
3. Application initializes multicore environment and executes ``bist_interrupt_source_map_test()`` and ``bist_hardware_interrupt_test()``
4. Reciprocal software source map test executes on Core 0, dispatches to Core 1, and performs mutual cross-validation
5. Reciprocal hardware interrupt test executes sequential TIMG0/TIMG1 walks on Core 0 then Core 1, deinitializing timers between cores, and cross-validates ISR count ratios
6. Serial monitor captures test outputs

**Expected Behavior:**

- Both HP cores pass software interrupt matrix routing and hardware dual-timer ratio checks and reciprocal cross-validation on real hardware
- Serial output reports ``test_BIST_Interrupt_Source_Map:PASS`` and ``test_BIST_Hardware_Interrupt:PASS``

**Expected Output:**

.. code-block::

    test_BIST_Interrupt_Source_Map:PASS
    test_BIST_Hardware_Interrupt:PASS

**Fault Injection:**

``pytest --injection`` runs the following cases against the same firmware:

.. list-table::
   :header-rows: 1
   :widths: 30 40 30

   * - Test
     - GDB injection
     - Expected output
   * - ``test_interrupt_source_map_count_error_device``
     - At ``bist_interrupt_source_map_count`` (first hit, Core 0), set ``s_interrupt_count=0``
     - ``Failed to validate core 0 SW interrupt results on core 0`` and ``test_BIST_Interrupt_Source_Map:FAIL``
   * - ``test_interrupt_cross_check_error_device[core0-sw]``
     - At ``bist_interrupt_sw_verify_core0_on_core1``, set ``bist_interrupt_sw_shared_results[0].interrupt_count[0]=0``
     - ``Failed to validate core 0 SW interrupt results on core 1`` and ``test_BIST_Interrupt_Source_Map:FAIL``
   * - ``test_interrupt_cross_check_error_device[core1-sw]``
     - At ``bist_interrupt_sw_verify_core1_on_core0``, set ``bist_interrupt_sw_shared_results[1].interrupt_count[0]=0``
     - ``Failed to validate core 1 SW interrupt results on core 0`` and ``test_BIST_Interrupt_Source_Map:FAIL``
   * - ``test_interrupt_cross_check_error_device[core0-hw]``
     - At ``bist_interrupt_hw_verify_core0_on_core1``, set ``bist_interrupt_hw_shared_results[0].count_1=0``
     - ``Failed to validate core 0 HW interrupt results on core 1`` and ``test_BIST_Hardware_Interrupt:FAIL``
   * - ``test_interrupt_cross_check_error_device[core1-hw]``
     - At ``bist_interrupt_hw_verify_core1_on_core0``, set ``bist_interrupt_hw_shared_results[1].count_1=0``
     - ``Failed to validate core 1 HW interrupt results on core 0`` and ``test_BIST_Hardware_Interrupt:FAIL``

Local fault injection verifies detection on the executing core, while
shared-slot corruption verifies that peer cross-validation independently
detects evidence tampering across both software and hardware paths.

CI Test Results
^^^^^^^^^^^^^^^

**QEMU Test:**

.. xml-junit-test-results:: tests/interrupt_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml
    :title: Interrupt QEMU Test Results

.. only:: esp32p4

    .. xml-junit-test-results:: tests/interrupt_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml
        :title: Interrupt Reciprocal QEMU Test Results

**Device Test:**

.. xml-junit-test-results:: tests/interrupt_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
    :title: Interrupt Device Test Results

.. only:: esp32p4

    .. xml-junit-test-results:: tests/interrupt_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
        :title: Interrupt Reciprocal Device Test Results

Clock Integrity Test
--------------------

**Purpose:** Verify the 32 kHz crystal, on SoCs with ``SOC_XT_WDT_SUPPORTED``, and the main crystal (``CONFIG_XTAL_FREQ``).

QEMU/Emulation Validation
^^^^^^^^^^^^^^^^^^^^^^^^^^

**Note:** Clock tests are hardware-only. QEMU cannot accurately model crystal oscillators or frequency measurements.

Hardware Validation
^^^^^^^^^^^^^^^^^^^

**Test Application:** ``tests/clock_test/``

The device clock test runs under Unity via ``tests/clock_test/main.c``:

**External 32kHz Crystal Test: ``test_BIST_ext_crystal_fail``**

**Execution:**

1. Flash firmware to device
2. Run the clock test application
3. Application registers XT WDT callback via ``esp_xt_wdt_register_callback()``
4. Configure XT WDT with a 200-cycle timeout and ``auto_backup_clk_enable`` false
5. Test waits 2 ms (``ets_delay_us(2000)``)
6. If the callback is not fired, returns ``BIST_ESP_OK``
7. If the callback is fired, returns ``BIST_ESP_CLOCK_TEST_ERR``
8. On SoCs without ``SOC_XT_WDT_SUPPORTED``, the test returns ``BIST_ESP_OK`` without programming the XT WDT

**Fail Case:** Remove or disconnect 32kHz crystal → XT WDT fires → ``FAIL``

**Expected Output:**

.. code-block::

    test_BIST_ext_crystal_fail:PASS

**Main Crystal Test: ``test_BIST_main_crystal``**

**Execution:**

1. Flash firmware to device
2. Run the clock test application
3. Read the expected frequency with ``rtc_clk_xtal_freq_get()``
4. Measure the 32 kHz reference with ``rtc_clk_cal(CLK_CAL_32K_XTAL, 500)``. A zero result returns ``BIST_ESP_CLOCK_TEST_ERR``
5. Derive the main-crystal frequency from that calibration and the expected frequency
6. Calculate deviation with ``xtal_deviation_percent()`` (``bist_clock_math.h``): ``|measured - expected| / expected * 100``
7. Fail when the deviation exceeds ``CONFIG_ESP_BIST_CLOCK_PERCENT_FREQUENCY_DRIFT`` (default 1)

**Fail Case:** A missing or failed 32 kHz calibration, or a main-crystal deviation above the configured limit, returns ``FAIL``

**Expected Output:**

.. code-block::

    test_BIST_main_crystal:PASS

**Expected Behavior:**

- External 32kHz crystal monitored successfully
- Main crystal frequency within ±1% of expected value
- Any crystal failure or significant frequency drift detected and reported

.. _watchdog-operation-test:

Watchdog Operation Test
-----------------------

**Purpose:** Verify that the watchdog timer functions correctly to detect and recover from system faults.

QEMU/Emulation Validation
^^^^^^^^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/wdt_test/pytest_qemu_wdt_test.py``

**Success Test: ``test_wdt_success`` (Two-Boot Sequence)**

**First Boot:**

1. QEMU starts firmware first time
2. Application calls ``bist_wdt_test()``
3. Initialize MWDT with timeout (``CONFIG_ESP_BIST_WDT_TIMEOUT_US``, typically 10000 µs in test)
4. Delay for longer than timeout (e.g., 50000 µs)
5. Watchdog timeout expires → system reset

**Second Boot:**

1. QEMU restarts after WDT reset
2. Application checks reset reason via ``rom_get_reset_reason()``
3. Verify reset reason is ``RESET_REASON_CORE_MWDT0`` (MWDT0 reset)
4. Returns ``BIST_ESP_OK`` (watchdog working correctly)

.. note::
   ESP32-P4 reset reason is ``RESET_REASON_CORE_MWDT`` instead of ``RESET_REASON_CORE_MWDT0``.

**Expected Output:**

.. code-block::

    test_BIST_WDT:PASS

**Failure Test: ``test_wdt_error`` (No WDT Reset)**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to QEMU debug server
    target remote :1234

    # Set breakpoint at WDT test timeout setup
    tb bist_test_wdt_timeout
    continue

    # Set timeout too long to trigger during test (1 second)
    commands
        set wdt_timeout_us=1000000
        continue
    end

**Fault Injection Method:**

1. GDB sets breakpoint at WDT timeout initialization
2. When hit, sets timeout to very large value (1 second)
3. Test delay (50 ms) completes before timeout expires
4. No WDT reset occurs
5. Returns ``BIST_ESP_WDT_TEST_ERR`` (watchdog failed)

**Expected Output:**

.. code-block::

    test_BIST_WDT:FAIL

Hardware Validation
^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/wdt_test/pytest_device_wdt_test.py``

**Expected Inputs/Environment:**

- Device with functional watchdog hardware
- Two-boot testing supported (persistent reset reason storage)
- Serial output captured across both boots

**Execution:**

1. Flash firmware to device
2. Run first iteration: ``pytest pytest_device_wdt_test.py``
3. First boot runs WDT test, triggers timeout and reset
4. Device restarts automatically
5. Second boot verifies reset reason and completes test
6. Serial output captured and validated

**Expected Behavior:**

- First boot: Watchdog timeout detected, system resets
- Second boot: Reset reason correctly identified as ``RESET_REASON_CORE_MWDT0`` (ESP32-P4: ``RESET_REASON_CORE_MWDT``)
- Sub-tick timeout rejection verified (``test_BIST_WDT_INIT_SUB_TICK_TIMEOUT:PASS``)
- Both tests return PASS on real hardware
- Two-boot sequence completes within test timeout window

**Failure Test: ``test_wdt_error_device`` (No WDT Reset)**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb bist_test_wdt_timeout
    commands
        set wdt_timeout_us=1000000
        monitor step
        monitor resume
    end
    continue

``test_wdt_success_device`` uses the same label with ``wdt_timeout_us=10000`` so the timeout still fires.

**Fault Injection Method:**

1. GDB sets breakpoint at WDT timeout initialization
2. When hit, sets timeout to a large value (1 second)
3. Test delay completes before timeout expires
4. No WDT reset occurs
5. Returns ``BIST_ESP_WDT_TEST_ERR`` (watchdog failed)

**Expected Output:**

.. code-block::

    test_BIST_WDT:FAIL

CI Test Results
^^^^^^^^^^^^^^^

**QEMU Test:**

.. xml-junit-test-results:: tests/wdt_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml
    :title: Watchdog QEMU Test Results

**Device Test:**

.. xml-junit-test-results:: tests/wdt_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
    :title: Watchdog Device Test Results

Windowed Watchdog Test
----------------------

**Purpose:** Verify that the windowed watchdog correctly enforces the feed window (minimum and maximum time between feeds) and detects underflow (feeding too early).

QEMU/Emulation Validation
^^^^^^^^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/windowed_wdt_test/pytest_qemu_windowed_wdt_test.py``

**Test Cases:**

1. **Normal operation:** Feed after underflow timeout plus margin; no underflow detected.
2. **Underflow detection:** Feed immediately after a previous feed (before underflow window); ``wdt_is_underflow_detected()`` returns true.
3. **Consecutive cycles:** Multiple feed cycles within the allowed window; all pass without underflow.

**Expected Output:**

.. code-block::

    test_BIST_WINDOWED_WDT_NORMAL:PASS
    test_BIST_WINDOWED_WDT_UNDERFLOW:PASS
    test_BIST_WINDOWED_WDT_CONSECUTIVE:PASS

Hardware Validation
^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/windowed_wdt_test/pytest_device_windowed_wdt_test.py``

**Execution:**

1. Flash firmware to device
2. Run ``pytest pytest_device_windowed_wdt_test.py``
3. Application runs windowed WDT tests: normal feed window, underflow detection, consecutive cycles
4. Serial output captured and validated

**Expected Behavior:**

- Normal feeds within the window pass; early feeds set underflow flag; consecutive valid feeds complete without error.

**Failure Test: ``test_windowed_wdt_*_error_device``**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    break bist_windowed_wdt_underflow_check
    ignore $bpnum <calls_before>
    commands
        set underflow=<injected_value>
        monitor step
        set $a0=<injected_value>
        monitor resume
    end
    continue

``<calls_before>`` skips hits from earlier Unity cases (NORMAL: 0, UNDERFLOW: 2, CONSECUTIVE: 3). NORMAL/CONSECUTIVE inject ``1``; UNDERFLOW injects ``0``.

**Fault Injection Method:**

1. GDB breaks after underflow is assigned, before return
2. The underflow flag (and ``$a0``) is forced to the wrong value
3. The Unity test sees an incorrect underflow result and fails

**Expected Output:**

.. code-block::

    test_BIST_WINDOWED_WDT_NORMAL:FAIL
    test_BIST_WINDOWED_WDT_UNDERFLOW:FAIL
    test_BIST_WINDOWED_WDT_CONSECUTIVE:FAIL

CI Test Results
^^^^^^^^^^^^^^^

**QEMU Test:**

.. xml-junit-test-results:: tests/windowed_wdt_test/build/tests/{IDF_TARGET_PATH_NAME}_qemu_report.xml
   :title: Windowed WDT QEMU Test Results

**Device Test:**

.. xml-junit-test-results:: tests/windowed_wdt_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
   :title: Windowed WDT Device Test Results

esp_timer Validation
---------------------

**Purpose:** Verify that the high-resolution software timer (esp_timer) driver operates correctly for one-shot timers (creation, start, callback invocation, and cancellation).

**Validation through Windowed Watchdog:**

The standalone BIST library uses `esp_timer` (``src/bist/drivers/esp_timer.c``) to enforce underflow windows in ``wdt_init_windowed()``. Full driver functionality is validated in-situ by ``tests/windowed_wdt_test/``:

1. **One-shot initialization & start:** ``wdt_init_windowed()`` creates and starts an esp_timer one-shot alarm set to ``underflow_timeout_us``.
2. **Callback invocation & flag reset:** The timer ISR runs upon expiration to set ``window_open_flag = true``, permitting the subsequent feed.
3. **Timer restart & cancellation:** Tested over consecutive feed cycles and verified on teardown via ``wdt_windowed_deinit()``.

Both QEMU and device test pipelines execute ``tests/windowed_wdt_test/``, validating ``esp_timer`` operation under both emulation and real hardware.

Digital I/O Test
----------------

**Purpose:** Verify that GPIO pins can be configured, IO levels are readable and controllable, and digital inputs pass dual-core reciprocal cross-validation on supported SoCs.

Static Plausibility Test
^^^^^^^^^^^^^^^^^^^^^^^^

QEMU/Emulation Validation
"""""""""""""""""""""""""

**Note:** Static GPIO plausibility tests require hardware.

Hardware Validation
"""""""""""""""""""

**Test Script:** ``tests/digital_io_test/pytest_device_digital_io_test.py``

**Test Cases:**

1. **Invalid GPIO Test: ``test_BIST_IO_INVALID_GPIO``**

   **Execution:**

   - Attempt to configure invalid GPIO numbers (outside valid range)
   - Verify API validation catches invalid GPIO numbers
   - Returns ``BIST_ESP_IO_TEST_ERR`` for invalid GPIO

   **Expected Output:**

   .. code-block::

       test_BIST_IO_INVALID_GPIO:PASS

2. **GPIO Output Test: ``test_BIST_IO_OUTPUT_GPIO``**

   **Execution:**

   - Configure GPIO2 as output (GPIO_MODE_INPUT_OUTPUT)
   - Set level to 0, read back, verify 0
   - Set level to 1, read back, verify 1
   - Reset GPIO to default state
   - Returns ``BIST_ESP_OK`` if both levels verified

   **Expected Output:**

   .. code-block::

       test_BIST_IO_OUTPUT_GPIO:PASS

3. **GPIO Input Test: ``test_BIST_IO_INPUT_GPIO``**

   **Execution:**

   - Configure GPIO as input (``GPIO_MODE_INPUT``)
      - GPIO8 is used for C6, C5, C61, and P4
      - GPIO9 is used for C3 and H2
      - GPIO34 is used for H4
   - Pin level is verified against configured expected level (``BIST_TEST_GPIO_INPUT_LEVEL = 1``)
   - Read GPIO level and verify it matches expected value
   - Reset GPIO to default state
   - Returns ``BIST_ESP_OK`` if level matches expected

   **Expected Output:**

   .. code-block::

       test_BIST_IO_INPUT_GPIO:PASS

**Complete Test Output:**

.. code-block::

    test_BIST_IO_INVALID_GPIO:PASS
    test_BIST_IO_OUTPUT_GPIO:PASS
    test_BIST_IO_INPUT_GPIO:PASS

**Expected Behavior:**

- Invalid GPIO numbers properly rejected
- GPIO2 output drive/read functionality confirmed
- GPIO input reads correct configured level (high level 1)
- All GPIO configurations properly reset after test
- No GPIO configuration errors or stuck pins detected

**Failure Test: ``test_io_output_gpio_error_device`` / ``test_io_input_gpio_error_device``**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb bist_gpio_output_check
    commands
        set level=1
        monitor step
        monitor resume
    end
    continue

Input uses ``bist_gpio_input_check`` with ``level=0``.

**Fault Injection Method:**

1. GDB sets breakpoint at the GPIO level check
2. When hit, ``level`` is forced to the wrong value
3. The comparison fails and the test returns ``BIST_ESP_IO_TEST_ERR``

**Expected Output:**

.. code-block::

    test_BIST_IO_OUTPUT_GPIO:FAIL
    test_BIST_IO_INPUT_GPIO:FAIL

Reciprocal GPIO Input Test
^^^^^^^^^^^^^^^^^^^^^^^^^^

**Purpose:** Verify digital input pin integrity in dual-core configuration using reciprocal cross-validation between HP Core 0 and HP Core 1.

Hardware Validation
"""""""""""""""""""

**Test Script:** ``tests/digital_io_test_reciprocal/pytest_device_digital_io_test_reciprocal.py``

**Execution:**

1. Firmware executes on ESP32-P4 hardware:

   - Configures GPIO2 in ``GPIO_MODE_INPUT_OUTPUT``, sets level to 0 and runs ``bist_gpio_read_reciprocal(GPIO2, &level)``, sets level to 1 and runs ``bist_gpio_read_reciprocal(GPIO2, &level)``, then resets GPIO2.
   - Configures GPIO8 in ``GPIO_MODE_INPUT`` (with internal pull-up enabled by ``gpio_reset_pin()``), runs ``bist_gpio_read_reciprocal(GPIO8, &level)``, then resets GPIO8.

2. On each ``bist_gpio_read_reciprocal()`` call, Core 0 samples the pin into shared SRAM slot 0 via ``gpio_get_level()``.
3. Core 0 dispatches sampling of the same pin to Core 1 via ``bist_multicore_call()`` into shared SRAM slot 1.
4. Core 0 dispatches cross-validation of both slots to Core 1 via ``bist_multicore_call()``.
5. Core 0 cross-validates both slots locally. On success, Core 0's level is written through the caller's ``level`` pointer.
6. Test returns ``BIST_ESP_OK`` for all runs and prints ``test_BIST_Gpio_Input_Reciprocal:PASS``.
7. Invalid pin test calls ``bist_gpio_read_reciprocal()`` with ``SOC_GPIO_PIN_COUNT`` and ``-1`` and a level pointer, verifying ``BIST_ESP_IO_TEST_ERR``.

**Expected Output:**

.. code-block::

    test_BIST_Gpio_Input_Reciprocal:PASS
    test_BIST_Gpio_Input_Reciprocal_Invalid_Pin:PASS

**Failure Test: ``test_gpio_input_reciprocal_level_mismatch_device``**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    # Breakpoint at verification step after both samples are collected
    tb bist_gpio_input_verify
    commands
        set bist_gpio_input_shared_results[1].level = bist_gpio_input_shared_results[0].level ^ 1
        monitor step
        monitor resume
    end
    continue

**Fault Injection Method:**

1. GDB attaches to OpenOCD and sets a hardware breakpoint at ``bist_gpio_input_verify`` after both cores collect their samples into shared SRAM.
2. When the breakpoint hits, slot 1 level is inverted relative to slot 0.
3. The cross-check detects the mismatched levels and returns ``BIST_ESP_IO_TEST_ERR``.
4. Test prints ``test_BIST_Gpio_Input_Reciprocal:FAIL``.

CI Test Results
^^^^^^^^^^^^^^^

**Device Test:**

.. xml-junit-test-results:: tests/digital_io_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
    :title: GPIO Device Test Results

.. only:: esp32p4

    .. xml-junit-test-results:: tests/digital_io_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
        :title: Reciprocal GPIO Input Device Test Results

Analog I/O Test
---------------

**Purpose:** Verify that ADC channels can be configured, internal biasing and VREF references produce expected digital levels, and analog input channels pass dual-core reciprocal cross-validation on supported SoCs.

Static Plausibility Test
^^^^^^^^^^^^^^^^^^^^^^^^

QEMU/Emulation Validation
"""""""""""""""""""""""""

**Note:** Static ADC plausibility tests are hardware-only (QEMU does not emulate SAR ADC analog conversion or internal pad biasing).

Hardware Validation
"""""""""""""""""""

**Test Script:** ``tests/analog_io_test/pytest_device_analog_io_test.py``

**Test Cases:**

1. **Invalid ADC Test: ``test_BIST_ANALOG_IO_INVALID_ADC``**

   **Execution:**

   - Attempt to run ADC tests with invalid unit and channel numbers (outside valid range)
   - Verify API validation catches invalid parameters
   - Returns ``BIST_ESP_ADC_TEST_ERR`` for invalid unit/channel
   - On ESP32-C3, also validates ``bist_adc_reference_test`` with invalid parameters

   **Expected Output:**

   .. code-block::

       test_BIST_ANALOG_IO_INVALID_ADC:PASS

2. **ADC Low Level Test: ``test_BIST_ANALOG_IO_LOW_LEVEL``**

   **Execution:**

   - Configure ADC1 channel 2 with 12 dB attenuation
   - Enable internal pull-down on the mapped GPIO
   - Read raw ADC value after 10 ms settling time
   - Verify raw value is within tolerance of the SoC-specific low reference (``BIST_ADC_LOW_VAL``)
   - Reset GPIO and delete ADC unit
   - Returns ``BIST_ESP_OK`` if reading is within tolerance

   **Expected Output:**

   .. code-block::

       test_BIST_ANALOG_IO_LOW_LEVEL:PASS

3. **ADC High Level Test: ``test_BIST_ANALOG_IO_HIGH_LEVEL``**

   **Execution:**

   - Configure ADC1 channel 2 with 12 dB attenuation
   - Enable internal pull-up on the mapped GPIO
   - Read raw ADC value after 10 ms settling time
   - Verify raw value is within tolerance of the SoC-specific high reference
   - Reset GPIO and delete ADC unit
   - Returns ``BIST_ESP_OK`` if reading is within tolerance

   **Expected Output:**

   .. code-block::

       test_BIST_ANALOG_IO_HIGH_LEVEL:PASS

4. **ADC Reference Test: ``test_BIST_ANALOG_IO_REFERENCE``** (ESP32-C3 only)

   **Execution:**

   - Configure ADC1 channel 2 with 12 dB attenuation
   - Enable internal VREF output to bias the pin near mid-scale
   - Read raw ADC value after 10 ms settling time
   - Verify raw value is within tolerance of the reference level
   - Reset GPIO and delete ADC unit
   - Returns ``BIST_ESP_OK`` if reading is within tolerance

   **Expected Output:**

   .. code-block::

       test_BIST_ANALOG_IO_REFERENCE:PASS

**Complete Test Output (ESP32-C3):**

.. code-block::

    test_BIST_ANALOG_IO_INVALID_ADC:PASS
    test_BIST_ANALOG_IO_LOW_LEVEL:PASS
    test_BIST_ANALOG_IO_HIGH_LEVEL:PASS
    test_BIST_ANALOG_IO_REFERENCE:PASS

**Complete Test Output (other supported SoCs):**

.. code-block::

    test_BIST_ANALOG_IO_INVALID_ADC:PASS
    test_BIST_ANALOG_IO_LOW_LEVEL:PASS
    test_BIST_ANALOG_IO_HIGH_LEVEL:PASS

**Expected Behavior:**

- Invalid ADC unit/channel numbers properly rejected
- ADC channel reads near the SoC-specific low reference with internal pull-down
- ADC channel reads near high reference with internal pull-up
- On ESP32-C3, VREF-biased reading is within mid-scale reference range
- All ADC and GPIO configurations properly reset after test
- No stuck-at faults or configuration errors detected

**Failure Test: ``test_analog_io_*_error_device``**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    tb bist_adc_low_check
    commands
        set raw=0xFFFF
        monitor step
        monitor resume
    end
    continue

High and reference checks use ``bist_adc_high_check`` / ``bist_adc_reference_check`` with ``raw=0``. Reference runs on ESP32-C3 only.

**Fault Injection Method:**

1. GDB sets breakpoint at the ADC plausibility check
2. When hit, ``raw`` is forced outside the allowed band
3. The test returns ``BIST_ESP_ADC_TEST_ERR``

**Expected Output:**

.. code-block::

    test_BIST_ANALOG_IO_LOW_LEVEL:FAIL
    test_BIST_ANALOG_IO_HIGH_LEVEL:FAIL
    test_BIST_ANALOG_IO_REFERENCE:FAIL

Reciprocal ADC Input Test
^^^^^^^^^^^^^^^^^^^^^^^^^

**Purpose:** Verify analog input channel conversion integrity on dual-core targets (such as ESP32-P4) using reciprocal cross-validation between HP Core 0 and HP Core 1.

QEMU/Emulation Validation
"""""""""""""""""""""""""

**Note:** Reciprocal ADC input tests are hardware-only (QEMU does not emulate SAR ADC analog conversion).

Hardware Validation
"""""""""""""""""""

**Test Script:** ``tests/analog_io_test_reciprocal/pytest_device_analog_io_test_reciprocal.py``

**Execution:**

1. Firmware executes on ESP32-P4 hardware: creates an ADC1 oneshot unit, configures ``ADC_CHANNEL_2`` with 12 dB attenuation and the default bitwidth, enables the internal pull-up on the mapped GPIO, waits 10 ms, runs ``bist_adc_read_reciprocal(handle, ADC_CHANNEL_2, &raw)``, checks that ``raw`` is at least the ESP32-P4 pull-up reference (3360) minus ``CONFIG_ESP_BIST_ADC_PERCENT_DEVIATION`` of full scale, then resets the GPIO and deletes the unit.
2. On the ``bist_adc_read_reciprocal()`` call, Core 0 samples ``ADC_CHANNEL_2`` into shared SRAM slot 0 via ``adc_oneshot_read()``.
3. Core 0 dispatches sampling of ``ADC_CHANNEL_2`` to Core 1 via ``bist_multicore_call()`` into shared SRAM slot 1.
4. Core 0 dispatches cross-validation of both slots to Core 1 via ``bist_multicore_call()``.
5. Core 0 cross-validates both slots locally. On success, Core 0's raw sample is written through the caller's ``raw`` pointer.
6. Test returns ``BIST_ESP_OK`` and prints ``test_BIST_Adc_Input_Reciprocal:PASS``.
7. Invalid arguments test calls the API with a NULL ``raw`` pointer, a ``NULL`` handle, and an out-of-range channel (``ADC_LL_CHANNEL_NUM(unit)``). Each returns ``BIST_ESP_ADC_TEST_ERR``. The handle and channel failures leave ``*raw`` at 0.

**Expected Output:**

.. code-block::

    test_BIST_Adc_Input_Reciprocal:PASS
    test_BIST_Adc_Input_Reciprocal_Invalid_Args:PASS

**Failure Test: ``test_adc_input_reciprocal_mismatch_core1_device`` / ``test_adc_input_reciprocal_mismatch_core0_device``**

**GDB Fault Injection Script:**

.. code-block::

    # Connect to OpenOCD GDB stub
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    # Breakpoint at Core 1 verification step
    tb bist_adc_input_verify_core0_on_core1
    commands
        set bist_adc_input_shared_results[1].raw = bist_adc_input_shared_results[0].raw + 246
        monitor step
        monitor resume
    end
    continue

``test_adc_input_reciprocal_mismatch_core0_device`` uses the same script at ``bist_adc_input_verify_core1_on_core0`` so the offset is applied after Core 1 accepts the original pair.

**Fault Injection Method:**

1. GDB attaches to OpenOCD and sets a hardware breakpoint at ``bist_adc_input_verify_core0_on_core1`` (Core 1 check) or ``bist_adc_input_verify_core1_on_core0`` (Core 0 check).
2. When hit, slot 1 ``raw`` is offset by 246 codes, exceeding ``CONFIG_ESP_BIST_ADC_PERCENT_DEVIATION`` full-scale tolerance.
3. The verifying core detects the deviation mismatch and returns ``BIST_ESP_ADC_TEST_ERR``.

**Expected Output:**

.. code-block::

    test_BIST_Adc_Input_Reciprocal:FAIL

CI Test Results
^^^^^^^^^^^^^^^

**Device Test:**

.. xml-junit-test-results:: tests/analog_io_test/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
    :title: ADC Device Test Results

.. only:: esp32p4

    .. xml-junit-test-results:: tests/analog_io_test_reciprocal/build/tests/{IDF_TARGET_PATH_NAME}_device_report.xml
        :title: Reciprocal ADC Input Device Test Results

Host Unit Tests
---------------

**Purpose:** Verify pure algorithmic helpers on the build machine, independently of target hardware or QEMU.

Host unit tests live in ``tests/unit/``. Each suite is a standalone CMake project built with the host C compiler and run under ``ctest``:

.. code-block:: bash

   cmake -S tests/unit/<suite> -B build/<suite>_test
   cmake --build build/<suite>_test
   ctest --test-dir build/<suite>_test --output-on-failure

Clock Math (``tests/unit/clock_math``)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/unit/clock_math/test_bist_clock_math.c``

**Execution:**

1. Build and run on the host (no target or emulator required)
2. Exercises ``xtal_deviation_percent()`` (``bist_clock_math.h``) with exact match, ±1%, ±10%, sub-ppm drift, and ``expected == 0`` guard inputs
3. Validates the signed-subtraction path that previously relied on implementation-defined unsigned-wrap-through-``int`` conversion

**Rationale:** The device clock test (``tests/clock_test``) short-circuits on boards without a 32 kHz crystal because ``rtc_clk_cal`` returns 0 before the deviation math executes. This host test is the only regression guard for that arithmetic.

**Float-ABI caveat:** The host build uses hard-float (x86 SSE), while the device build uses soft-float on targets without an F extension (ESP32-C3/C6/H2). The chosen tolerances are loose enough to absorb the ABI difference.

**Expected Output:**

.. code-block::

    All bist_clock_math tests passed

RAM Schedule Arithmetic (``tests/unit/ram_schedule``)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**Test Script:** ``tests/unit/ram_schedule/test_bist_ram_schedule.c``

**Execution:**

1. Build and run on the host:

   .. code-block:: bash

      cmake -S tests/unit/ram_schedule -B build/ram_schedule_test
      cmake --build build/ram_schedule_test
      ctest --test-dir build/ram_schedule_test --output-on-failure

2. Exercises schedule calculation and validation functions in ``bist_ram_schedule.h``:

   - ``bist_ram_abraham_partitions()``: Ceiling division, single-word spans, and zero-size partition rejection.
   - ``bist_ram_abraham_pairs_total()``: :math:`C(N, 2)` pair counts, single-partition handling, 32-bit wrap survival for :math:`N = 65537`, and rejection of :math:`N > \text{BIST\_RAM\_ABRAHAM\_MAX\_PARTITIONS}` (92682).
   - ``bist_ram_abraham_pair_valid()``: Schedule bounds check, rejection of out-of-order or equal indices, and rejection of all-ones and all-zeros corrupted pair indices.
   - ``bist_ram_abraham_pair_advance()``: Full-cycle traversal across multiple partition counts (2 to 8, and 64 partitions), verifying lexicographical ordering without omission, and wrapping after exactly :math:`C(N, 2)` steps.
   - Incremental multi-cycle advancement: Validates pair and wrap counters over successive single-pair calls.

**Rationale:** The on-target RAM test application tests the linker-defined DRAM region. On targets with large SRAM spans and hundreds of partitions, a complete :math:`C(N, 2)` cycle requires tens of thousands of calls, which exceeds bounded CI test timeouts. The host unit test exhaustively exercises all schedule arithmetic, boundary conditions, and wrap behavior independently of hardware execution time.

**Expected Output:**

.. code-block::

    All bist_ram_schedule tests passed

Validation Summary
------------------

- QEMU covers CPU regs, CSRs, stack, RAM, flash, PC, watchdog, windowed WDT, and esp_timer with deterministic fault injection where applicable.
- Hardware covers all modules including OpenOCD/GDB FAIL cases; clock, GPIO, and ADC are hardware-only; watchdog requires two-boot sequence; windowed WDT and esp_timer have dedicated test applications.
- Host unit tests cover the clock deviation math helper (``xtal_deviation_percent``) and Abraham RAM schedule arithmetic (``bist_ram_schedule.h``).
- Fault injections uniformly use temporary breakpoints and value corruption to assert FAIL paths.

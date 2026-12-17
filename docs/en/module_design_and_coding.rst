Module Design and Coding
========================

For each BIST test, this chapter captures implementation structure, defensive techniques, and interfaces.

.. _cpu-register-test:

CPU Register Test
-----------------

The CPU Register Test verifies the integrity of CPU general-purpose registers (GPRs x1–x31) and, on FPU-supported devices (such as ESP32-P4 and ESP32-H4), floating-point registers (FPRs f0–f31). The test ensures registers can accurately store and retrieve both ``0xAAAAAAAA`` and ``0x55555555`` checkerboard bit patterns to detect stuck-at faults and data path corruption.

Two implementations are available based on the safety requirements:

- **Static (Single-Core Walk)**: Default implementation running entirely on the executing core.
- **Reciprocal (Dual-Core Comparison)**: Available on dual-core targets (ESP32-P4) using cross-core dispatch, shared memory, and mutual verification.

Static Single-Core Register Test
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. blockdiag::
    :scale: 50%
    :caption: CPU Register Test (Static)
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> SaveOrig -> "Write 0xAAAAAAAA" -> "Read back" -> CheckA;
        CheckA -> Error [label = "No"];
        CheckA -> "Write 0x55555555" [label = "Yes"];
        "Write 0x55555555" -> "Read back 2" -> Check5;
        Check5 -> Error [label = "No"];
        Check5 -> Restore [label = "Yes"];
        Restore -> NextReg -> SaveOrig;
        SaveOrig -> Success[label = "End"];

        Start [label = "Start\nFor each register", shape = roundedbox];
        SaveOrig [label = "Save original\nif needed"];
        "Write 0xAAAAAAAA" [label = "Write\n0xAAAAAAAA"];
        "Read back" [label = "Read back\nvalue"];
        CheckA [label = "Value ==\n0xAAAAAAAA?", shape = diamond];
        Error [label = "Return\nBIST_ESP_CPU_TEST_ERR"];
        "Write 0x55555555" [label = "Write\n0x55555555"];
        "Read back 2" [label = "Read back\nvalue"];
        Check5 [label = "Value ==\n0x55555555?", shape = diamond];
        Restore [label = "Restore\noriginal"];
        NextReg [label = "Next register"];
        Success [label = "Return\nBIST_ESP_OK"];
    }

This diagram shows the generic logic for all tested CPU registers in static mode: save original value if needed, write test patterns (``0xAAAAAAAA`` and ``0x55555555``), verify, restore, and return error on any mismatch. On FPU supported devices, the same flow applies to FPU registers.

Reciprocal Dual-Core Register Test (ESP32-P4)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. blockdiag::
    :scale: 50%
    :caption: CPU Register Test (Reciprocal)
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> "Core 0: Register Walk" -> "Core 0: Validate Core 0" -> "Core 1: Register Walk" -> "Core 1: Validate Core 1" -> "Core 1: Validate Core 0" -> "Core 0: Validate Core 1" -> Success;
        "Core 0: Register Walk" -> Error [label = "Fail"];
        "Core 0: Validate Core 0" -> Error [label = "Fail"];
        "Core 1: Register Walk" -> Error [label = "Fail"];
        "Core 1: Validate Core 1" -> Error [label = "Fail"];
        "Core 1: Validate Core 0" -> Error [label = "Fail"];
        "Core 0: Validate Core 1" -> Error [label = "Fail"];

        Start [label = "Start\n(Core 0 caller)", shape = roundedbox];
        "Core 0: Register Walk" [label = "Core 0: Walk regs\nWrite to slot 0"];
        "Core 0: Validate Core 0" [label = "Core 0:\nValidate slot 0", shape = diamond];
        "Core 1: Register Walk" [label = "Core 1: Walk regs\nWrite to slot 1 (IPC)"];
        "Core 1: Validate Core 1" [label = "Core 1:\nValidate slot 1 (IPC)", shape = diamond];
        "Core 1: Validate Core 0" [label = "Core 1:\nValidate slot 0 (IPC)", shape = diamond];
        "Core 0: Validate Core 1" [label = "Core 0:\nValidate slot 1", shape = diamond];
        Error [label = "Return\nBIST_ESP_CPU_TEST_ERR"];
        Success [label = "Return\nBIST_ESP_OK"];
    }

For dual-core reciprocal comparison (Annex H Table H.1 / H.2.18.15 reciprocal comparison), ESP32-P4 utilizes both high-performance (HP) cores to perform mutual cross-validation:

1. **Independent Execution (Core 0)**: Core 0 executes a full register walk (x1–x31 and f0–f31 on FPU-supported hardware) and writes the raw read-back values directly into shared memory slot 0 (``bist_cpu_regs_shared_results_cc[0]``).
2. **Local Validation (Core 0 on Core 0)**: Core 0 verifies that its own recorded read-backs match the expected checkerboard patterns (``0xAAAAAAAA`` and ``0x55555555``).
3. **Remote Execution (Core 1)**: Core 0 synchronously dispatches the register walk to HP Core 1 via ``bist_multicore_call()``. Core 1 executes the walk and writes its raw read-backs into shared memory slot 1 (``bist_cpu_regs_shared_results_cc[1]``).
4. **Remote Validation (Core 1 on Core 1)**: Core 0 dispatches validation of Core 1's results to Core 1 via ``bist_multicore_call()``, ensuring Core 1 independently validates its own register data.
5. **Cross-Validation (Core 1 on Core 0)**: Core 0 dispatches validation of Core 0's results to Core 1 via ``bist_multicore_call()``, ensuring Core 1 independently validates Core 0's evidence.
6. **Cross-Validation (Core 0 on Core 1)**: Core 0 validates Core 1's recorded read-backs directly.

Fixed-Layout Result Buffer
^^^^^^^^^^^^^^^^^^^^^^^^^^

The reciprocal test exchanges evidence using a fixed-layout structure (``bist_cpu_regs_result_cc_t``) placed in statically allocated HP SRAM (``bist_cpu_regs_shared_results_cc``):

- Exactly 520 bytes per slot (2 slots: Core 0 and Core 1).
- Contains no pointers, ensuring deterministic memory layout across cores and compiler configurations.
- Verified at compile time via ``_Static_assert`` on total structure size, field offsets, and read-back entry sizes.
- Contains ``feature_flags``, execution ``status``, 32 GPR read-back entries, and 32 FPR read-back entries (each entry storing the raw value after writing ``0xAAAAAAAA`` and ``0x55555555``).

Module API
^^^^^^^^^^

.. metrics-table:: tests/metrics/build/tests/{IDF_TARGET_PATH_NAME}_metrics.json
   :functions: bist_cpu_regs_test


Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 30 20 50

   * - Source File
     - Version
     - MD5
   * - ``src/bist/core/cpu/bist_cpu_regs.c``
     - v1.1.0
     - 97f021ba1b6a09d1f5f753172ae70df5
   * - ``src/bist/core/cpu/bist_cpu_regs_reciprocal.c``
     - N/A
     - 556a865546dc2ed2818654be6b4f07ea
   * - ``src/bist/core/include/bist_irq_lock.h``
     - N/A
     - 08b10add71b54dffa26aace7b8910c12

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- Macros enforce identical pattern/write/read/restore for each register.
- Explicit error handling: If a register value does not match the expected pattern, the test jumps to a labeled error handler.
- No dynamic memory allocation is used, reducing risk of undefined behavior.
- Single public API declared in ``bist_cpu_regs.h`` (Static) or ``bist_cpu_regs_reciprocal.h`` (Reciprocal).
- In static mode, this test is self-contained and only depends on BIST error code definitions and configuration macros. All operations are performed on CPU registers directly with no pointer dereferencing.
- In reciprocal mode, register results are recorded into statically allocated shared HP SRAM. No pointers are stored within the structure, and layout is verified with compile-time assertions.
- The walk functions are declared ``__attribute__((naked))`` and manage their own 16-byte stack frame explicitly (``addi sp, sp, -16`` at entry, ``addi sp, sp, 16`` at every return path). This is necessary because the function body is pure inline assembly with manual ``ret``.
- In reciprocal mode, cross-core dispatch uses ``bist_multicore_call()`` with dedicated job callbacks (``verify_bist_cpu_regs_test_result_job`` and wrapper jobs). Only Core 0 initiates dispatch to Core 1.
- The main function has a single entry and, under normal conditions, a single exit. Error handling uses dedicated assembly labels for early exit on failure.
- Branching is limited to error detection and is implemented via macro-generated assembly. There is no deep nesting or complex logic.
- No explicit C loops are used during the register walk; iteration is performed via repeated macro invocations. All operations are statically bounded.
- Only bitwise and equality operations are performed on integer registers. For FPU register tests on FPU supported devices, floating-point equality (``feq.s``) is performed in assembly.
- In standalone builds, ``mstatus.MIE`` is atomically cleared and saved at ``8(sp)`` on entry to the register walk and restored on every exit path so an asynchronous ISR cannot trap while ``sp`` or ``gp`` holds a test pattern. In reciprocal mode, Core 1 idle wake-up uses a dedicated cross-core software interrupt while ``bist_multicore_call()`` runs outside the masked walk.
- No recursion is used in this test.

CPU CSR Register Test
---------------------

The CPU Control and Status Register (CSR) Test verifies the integrity of critical machine-mode and floating-point CSRs by writing alternating bit patterns (``0xAAAAAAAA`` and ``0x55555555``) masked to each register's writable bits, verifying read-backs, and restoring original values.

Two implementations are available based on the safety requirements:

- **Static (Single-Core Test)**: Default implementation running entirely on the executing core.
- **Reciprocal (Dual-Core Comparison)**: Available on dual-core targets (ESP32-P4) using cross-core dispatch, shared memory, and mutual verification.

Static Single-Core CSR Test
^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. blockdiag::
    :scale: 50%
    :caption: CPU CSR Register Test (Static)
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> SaveOrig -> WriteA -> ReadA -> CheckA;
        CheckA -> Error [label = "No"];
        CheckA -> Write5 [label = "Yes"];
        Write5 -> Read5 -> Check5;
        Check5 -> Error [label = "No"];
        Check5 -> Restore [label = "Yes"];
        Restore -> Next -> SaveOrig;
        SaveOrig -> Success[label = "End"];

        Start [label = "Start\nFor each CSR", shape = roundedbox];
        SaveOrig [label = "Save original\nCSR value"];
        WriteA [label = "Write\n0xAAAAAAAA\n& mask"];
        ReadA [label = "Read back\nvalue & mask"];
        CheckA [label = "Value ==\n0xAAAAAAAA\n& mask?", shape = diamond];
        Error [label = "Return\nBIST_ESP_CPU_CSR_TEST_ERR"];
        Write5 [label = "Write\n0x55555555\n& mask"];
        Read5 [label = "Read back\nvalue & mask"];
        Check5 [label = "Value ==\n0x55555555\n& mask?", shape = diamond];
        Restore [label = "Restore\noriginal CSR"];
        Next [label = "Next CSR"];
        Success [label = "Return\nBIST_ESP_OK"];
    }

This diagram shows the generic logic for all tested CSRs in static mode: save original value, write test patterns (``0xAAAAAAAA`` and ``0x55555555`` masked as needed), verify, and restore. Any mismatch returns an error.

The CSR groups tested vary by SoC capability:

- **All SoCs**: Machine Trap CSRs — ``mtvec``, ``mscratch``, ``mepc``, ``mcause``, ``mtval``
- **All SoCs**: PMP — ``pmpaddr0``–``pmpaddr15`` (mask: ``0xFFFFFFFF`` on C3/C6/H2, ``0x3FFFFFE0`` on C5/C61/H4/P4), ``pmpcfg0``–``pmpcfg3`` (mask: ``0x1D1D1D1D`` on C3/C6/H2, ``0x0D0D0D0D`` on C5/C61/H4/P4). The W bit (bit 1) is excluded because the ``0xAA`` test pattern sets R=0,W=1, a reserved RISC-V encoding that hardware WARL-clears. C5/C61/H4/P4 additionally exclude A[1] (A=NA4 not selectable at G≥1).
- **SoCs other than ESP32-C3** (``SOC_CPU_HAS_PMA``; the standalone build sets this for every target except C3): PMA address — CSRs ``0xBD0``–``0xBDB``, mask ``0x3FFFFFE0``
- **C5 only** (guarded by ``SOC_TARGET_ESP32C5``): ``mexstatus`` (CSR ``0x7E1``, mask: ``0x00102C00``), ``mhint`` (CSR ``0x7C5``, mask: ``0x00100000``). On C6/H2, ``mexstatus`` only exposes SOFT_RST bits (unsafe to test) and ``mhint`` does not exist.
- **FPU-capable SoCs** (H4, P4; guarded by ``ESP_BIST_USE_FPU``): ``fflags`` (mask ``0x1F``), ``frm`` (mask ``0x07``), ``fcsr`` (mask ``0xFF``)

PMA address entries 12–15 are skipped because the ROM bootloader may configure them as active regions whose NAPOT/TOR encoding forces the low-order address bits. PMA configuration registers (``pma_cfg``) are not tested because the ``PMA_L`` (Lock) bit is write-once.

Total CSRs tested: 25 on ESP32-C3, 37 on ESP32-C6/H2/C61, 39 on ESP32-C5, 40 on ESP32-H4/P4 (adds 12 ``pma_addr`` + ``fflags``, ``frm``, ``fcsr`` on FPU-capable SoCs).

Reciprocal Dual-Core CSR Test (ESP32-P4)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. blockdiag::
    :scale: 50%
    :caption: CPU CSR Register Test (Reciprocal)
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> "Core 0: CSR Walk" -> "Core 0: Validate Core 0" -> "Core 1: CSR Walk" -> "Core 1: Validate Core 1" -> "Core 1: Validate Core 0" -> "Core 0: Validate Core 1" -> Success;
        "Core 0: CSR Walk" -> Error [label = "Fail"];
        "Core 0: Validate Core 0" -> Error [label = "Fail"];
        "Core 1: CSR Walk" -> Error [label = "Fail"];
        "Core 1: Validate Core 1" -> Error [label = "Fail"];
        "Core 1: Validate Core 0" -> Error [label = "Fail"];
        "Core 0: Validate Core 1" -> Error [label = "Fail"];

        Start [label = "Start\n(Core 0 caller)", shape = roundedbox];
        "Core 0: CSR Walk" [label = "Core 0: Walk CSRs\nWrite to slot 0"];
        "Core 0: Validate Core 0" [label = "Core 0:\nValidate slot 0", shape = diamond];
        "Core 1: CSR Walk" [label = "Core 1: Walk CSRs\nWrite to slot 1 (IPC)"];
        "Core 1: Validate Core 1" [label = "Core 1:\nValidate slot 1 (IPC)", shape = diamond];
        "Core 1: Validate Core 0" [label = "Core 1:\nValidate slot 0 (IPC)", shape = diamond];
        "Core 0: Validate Core 1" [label = "Core 0:\nValidate slot 1", shape = diamond];
        Error [label = "Return\nBIST_ESP_CPU_CSR_TEST_ERR"];
        Success [label = "Return\nBIST_ESP_OK"];
    }

For dual-core reciprocal comparison, ESP32-P4 utilizes both high-performance (HP) cores to perform mutual cross-validation on 40 CSRs (5 trap + 16 PMP address + 4 PMP config + 12 PMA address + 3 FPU CSRs):

1. **Independent Execution (Core 0)**: Core 0 executes the CSR walk and writes raw read-back values directly into shared memory slot 0 (``bist_cpu_csr_regs_shared_results_cc[0]``).
2. **Local Validation (Core 0 on Core 0)**: Core 0 verifies that its own recorded read-backs match the expected masked patterns.
3. **Remote Execution (Core 1)**: Core 0 synchronously dispatches the CSR walk to HP Core 1 via ``bist_multicore_call()``. Core 1 executes the walk and writes its raw read-backs into shared memory slot 1 (``bist_cpu_csr_regs_shared_results_cc[1]``).
4. **Remote Validation (Core 1 on Core 1)**: Core 0 dispatches validation of Core 1's results to Core 1 via ``bist_multicore_call()``, ensuring Core 1 independently validates its own CSR data.
5. **Cross-Validation (Core 1 on Core 0)**: Core 0 dispatches validation of Core 0's results to Core 1 via ``bist_multicore_call()``, ensuring Core 1 independently validates Core 0's evidence.
6. **Cross-Validation (Core 0 on Core 1)**: Core 0 validates Core 1's recorded read-backs directly.

Fixed-Layout CSR Result Buffer
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

The reciprocal CSR test exchanges evidence using a fixed-layout structure (``bist_cpu_csr_regs_result_cc_t``) placed in statically allocated HP SRAM (``bist_cpu_csr_regs_shared_results_cc``):

- Exactly 324 bytes per slot (2 slots: Core 0 and Core 1).
- Contains no pointers, ensuring deterministic memory layout across cores and compiler configurations.
- Verified at compile time via ``_Static_assert`` on total structure size, field offsets, and read-back entry sizes.
- Contains execution ``status`` followed by an array of 40 CSR read-back entries (``bist_cpu_csr_reg_readback_cc_t``), each storing raw ``pattern_a`` and ``pattern_5`` values.

Module API
^^^^^^^^^^

.. metrics-table:: tests/metrics/build/tests/{IDF_TARGET_PATH_NAME}_metrics.json
   :functions: bist_cpu_csr_regs_test


Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 30 20 50

   * - Source File
     - Version
     - MD5
   * - ``src/bist/core/cpu/bist_cpu_csr_regs.c``
     - v1.1.0
     - 8a5d9e0c416cd915777ee54ff323d2d3
   * - ``src/bist/core/cpu/bist_cpu_csr_regs_reciprocal.c``
     - N/A
     - a0dd2be670d57d035d28b699850c418f

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- The CPU CSR test uses macros to ensure all test operations are performed in a controlled, repeatable way.
- Error code ``BIST_ESP_CPU_CSR_TEST_ERR`` on mismatch
- Single API in ``bist_cpu_csr_regs.h`` (Static) or ``bist_cpu_csr_regs_reciprocal.h`` (Reciprocal).
- In static mode, this test is self-contained and only depends on BIST error code definitions and configuration macros. All operations are performed on CPU CSRs directly.
- In reciprocal mode, CSR results are recorded into statically allocated shared HP SRAM. No pointers are stored within the structure, and layout is verified with compile-time assertions.
- The walk functions are declared ``__attribute__((naked))`` and manage their own 16-byte stack frame explicitly (``addi sp, sp, -16`` at entry, ``addi sp, sp, 16`` at every return path) because the function body is pure inline assembly with manual ``ret``.
- In reciprocal mode, cross-core dispatch uses ``bist_multicore_call()`` with dedicated job callbacks. Only Core 0 initiates dispatch to Core 1.
- The main function has a single entry and, under normal conditions, a single exit. Error handling uses dedicated assembly labels for early exit on failure.
- No explicit C loops are used during the walk; the test iterates over CSRs via repeated macro invocations. All operations are statically bounded.
- Only bitwise and equality operations are performed on integer CSRs. FPU CSR tests use ``csrr``/``csrw`` only; no floating-point arithmetic is executed in C.
- In standalone builds, ``mstatus.MIE`` is atomically cleared and saved at ``8(sp)`` before ``mtvec`` is modified and restored on every exit path (after restoring ``mtvec`` on failure) so an asynchronous ISR cannot trap through a test pattern in ``mtvec`` or clobber ``mscratch``. In reciprocal mode, Core 1 idle wake-up uses a dedicated cross-core software interrupt outside the masked walk.
- No recursion is used in this test.

.. _cpu-instruction-test:

CPU Instruction Equivalence Test
--------------------------------

The CPU instruction self-test verifies that the processor correctly decodes and executes instructions (IEC 60730-1 Annex H, component 1.2, measure H.2.18.5). It runs assembly test vectors covering representative instruction groups and operand corner cases (such as zero, boundary values, sign extension, and bit patterns) to ensure the CPU hardware behaves as expected.

Execution Flow
^^^^^^^^^^^^^^

The C dispatcher (``bist_cpu_instruction_test``) executes enabled instruction groups sequentially with a fail-fast strategy: upon the first mismatch or error in any group, the test halts immediately, records the failing group and per-group vector ID, and returns ``BIST_ESP_CPU_INSTRUCTION_TEST_ERR``.

.. blockdiag::
    :scale: 60%
    :caption: CPU Instruction Equivalence Test Execution Flow
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> IntALU -> Shift -> UpperImm -> Ctrl -> LdSt -> Mul -> CSR -> AMO -> FP -> Comp -> Pass;
        IntALU -> Fail [label = "Mismatch"];
        Shift -> Fail [label = "Mismatch"];
        UpperImm -> Fail [label = "Mismatch"];
        Ctrl -> Fail [label = "Mismatch"];
        LdSt -> Fail [label = "Mismatch"];
        Mul -> Fail [label = "Mismatch"];
        CSR -> Fail [label = "Mismatch"];
        AMO -> Fail [label = "Mismatch"];
        FP -> Fail [label = "Mismatch"];
        Comp -> Fail [label = "Mismatch"];
        Fail -> ReportError;

        Start [label = "bist_cpu_instruction_test()", shape = roundedbox];
        IntALU [label = "Integer ALU (80)\nRV32I"];
        Shift [label = "Shifts (36)\nRV32I"];
        UpperImm [label = "Upper Imm (11)\nLUI / AUIPC"];
        Ctrl [label = "Control Flow (28)\nBranches / Jumps"];
        LdSt [label = "Load/Store (15)\nRV32I"];
        Mul [label = "Multiply/Divide (48)\nRV32M"];
        CSR [label = "CSR/Fence (15)\nZicsr/Zifencei"];
        AMO [label = "Atomics (13)\nRV32A (Non-C3)"];
        FP [label = "Floating Point (60)\nRV32F (H4/P4)"];
        Comp [label = "Compressed (75)\nRV32C"];
        Pass [label = "Return BIST_ESP_OK\nID=0, Group=NONE", shape = roundedbox];
        Fail [label = "Fail-Fast Halt\nSave Vector ID & Group", shape = box];
        ReportError [label = "Return\nBIST_ESP_CPU_INSTRUCTION_TEST_ERR", shape = roundedbox];
    }

Instruction Test Groups (381 Vectors Total)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

The suite comprises 10 specialized assembly test groups covering a total of 381 test vectors:

1. **Integer ALU (RV32I, 80 vectors, IDs 1–80)**

   - **Source**: ``src/bist/core/cpu/bist_cpu_instructions_integer.S`` (enum: ``bist_insn_integer_id_t`` in ``bist_cpu_instructions_integer.h``)

   - **Coverage**: Register-register and register-immediate arithmetic (``ADD``, ``ADDI``, ``SUB``), bitwise logic (``AND``, ``ANDI``, ``OR``, ``ORI``, ``XOR``, ``XORI``), and comparisons (``SLT``, ``SLTI``, ``SLTU``, ``SLTIU``).

   - **Equivalence Classes**: Zero operands, smallest non-zero (``1``), all-ones (``-1``), signed maximum (``0x7FFFFFFF`` / ``INT32_MAX``), signed minimum (``0x80000000`` / ``INT32_MIN``), alternating bit patterns (``0xAAAAAAAA``, ``0x55555555``), 12-bit immediate boundary values (``-2048``, ``-1``, ``0``, ``1``, ``2047``), immediate sign-extension, and signed versus unsigned comparison truth tables.

2. **Shifts (RV32I, 36 vectors, IDs 1–36)**

   - **Source**: ``src/bist/core/cpu/bist_cpu_instructions_shift.S`` (enum: ``bist_insn_shift_id_t`` in ``bist_cpu_instructions_shift.h``)

   - **Coverage**: Logical left (``SLL``, ``SLLI``), logical right (``SRL``, ``SRLI``), and arithmetic right (``SRA``, ``SRAI``) shift operations in both register-register and register-immediate forms.

   - **Equivalence Classes**: Shift counts of 0 (no-op pass-through), 1 (single-bit shift), and 31 (maximum standard RV32 shift amount); shift counts :math:`\ge 32` (verifying low 5-bit masking of ``rs2[4:0]`` / ``shamt[4:0]``); sign-extension preservation for arithmetic right shifts on negative operands; alternating bit patterns.

3. **Upper Immediate (RV32I, 11 vectors, IDs 1–11)**

   - **Source**: ``src/bist/core/cpu/bist_cpu_instructions_upperimm.S`` (enum: ``bist_insn_upperimm_id_t`` in ``bist_cpu_instructions_upperimm.h``)

   - **Coverage**: U-type instructions ``LUI`` (Load Upper Immediate) and ``AUIPC`` (Add Upper Immediate to PC).

   - **Equivalence Classes**: ``LUI`` 20-bit immediate boundary classes: zero, smallest non-zero (``1``), max positive (``0x7FFFF``), sign bit set (``0x80000``), all-ones (``0xFFFFF``), and alternating pattern (``0xAAAAA``). ``AUIPC`` PC-relative calculations: zero addend (``rd == pc``), positive addend (``+0x1000``), negative addend (``-4096``), max positive (``0x7FFFF``), and most negative addend (``0x80000``), verified against independently recovered PC values via ``jal``.

4. **Control Flow (RV32I, 28 vectors, IDs 1–28)**

   - **Source**: ``src/bist/core/cpu/bist_cpu_instructions_ctrl.S`` (enum: ``bist_insn_ctrl_id_t`` in ``bist_cpu_instructions_ctrl.h``)

   - **Coverage**: Conditional branch instructions (``BEQ``, ``BNE``, ``BLT``, ``BGE``, ``BLTU``, ``BGEU``) and unconditional jumps (``JAL``, ``JALR``).

   - **Equivalence Classes**: Every branch condition evaluated for both taken and not-taken outcomes in both forward and backward jump directions; equality boundary cases for signed/unsigned inequalities; ``JAL`` and ``JALR`` forward/backward target calculations and return-address link register (``ra``) writeback verification.

5. **Loads and Stores (RV32I, 15 vectors, IDs 1–15)**

   - **Source**: ``src/bist/core/cpu/bist_cpu_instructions_ldst.S`` (enum: ``bist_insn_ldst_id_t`` in ``bist_cpu_instructions_ldst.h``)

   - **Coverage**: Store instructions (``SB``, ``SH``, ``SW``) and load instructions (``LB``, ``LBU``, ``LH``, ``LHU``, ``LW``).

   - **Equivalence Classes**: Word, half-word, and byte access to aligned stack scratchpad storage; positive and negative base displacement offsets; signed sign-extension (``LB``, ``LH``) versus unsigned zero-extension (``LBU``, ``LHU``); writing zero patterns and byte/half-word isolation within 32-bit words. (Aligned access only; unaligned accesses are excluded to avoid hardware trap exceptions).

6. **Multiply and Divide (RV32M, 48 vectors, IDs 1–48)**

   - **Source**: ``src/bist/core/cpu/bist_cpu_instructions_mul.S`` (enum: ``bist_insn_mul_id_t`` in ``bist_cpu_instructions_mul.h``)

   - **Coverage**: Hardware multiplier (``MUL``, ``MULH``, ``MULHSU``, ``MULHU``) and hardware divider (``DIV``, ``DIVU``, ``REM``, ``REMU``).

   - **Equivalence Classes**: Low 32-bit products; high 32-bit signed/signed (``MULH``), signed/unsigned (``MULHSU``), and unsigned/unsigned (``MULHU``) products; signed/unsigned quotients and remainders with varied sign combinations; ISA-mandated corner cases: division by zero (``DIV`` yields ``-1``, ``DIVU`` yields ``0xFFFFFFFF``, ``REM``/``REMU`` yield dividend) and signed overflow (``INT32_MIN / -1`` yielding ``INT32_MIN`` for ``DIV`` and ``0`` for ``REM``).

7. **CSR and Fence (Zicsr / Zifencei / RV32I, 15 vectors, IDs 1–15)**

   - **Source**: ``src/bist/core/cpu/bist_cpu_instructions_csr.S`` (enum: ``bist_insn_csr_id_t`` in ``bist_cpu_instructions_csr.h``)

   - **Coverage**: Atomic CSR register/immediate read, write, set, and clear instructions (``CSRRW``, ``CSRRS``, ``CSRRC``, ``CSRRWI``, ``CSRRSI``, ``CSRRCI``, plus ``x0``/``rd0`` forms), alongside ``FENCE`` (RV32I) and ``FENCE.I`` (Zifencei).

   - **Equivalence Classes**: Exercises all CSR access modes exclusively on ``mscratch``, which is saved on entry and restored on both pass and fail paths (ensuring zero persistent side-effects on processor state). Tests 5-bit unsigned immediate extremes (0, 31) and bitmask patterns (``0xAAAA``, ``0x5555``). ``FENCE`` and ``FENCE.I`` validate instruction fetch, decoding, and pipeline execution.

8. **Atomics (RV32A, 13 vectors, IDs 1–13)**

   - **Source**: ``src/bist/core/cpu/bist_cpu_instructions_amo.S`` (enum: ``bist_insn_amo_id_t`` in ``bist_cpu_instructions_amo.h``)

   - **Coverage**: Zaamo atomic memory operations (``AMOADD.W``, ``AMOSWAP.W``, ``AMOAND.W``, ``AMOOR.W``, ``AMOXOR.W``, ``AMOMIN.W``, ``AMOMAX.W``, ``AMOMINU.W``, ``AMOMAXU.W``, ``AMOSWAP.W.AQRL``) and Zalrsc load-reserved/store-conditional (``LR.W``, ``SC.W``).

   - **Equivalence Classes**: Atomic word arithmetic, bitwise logic, and signed/unsigned min/max on memory words; successful reservation sequence (``LR.W`` followed by ``SC.W`` returning 0); attempted reservation break sequence. Excluded on ESP32-C3 (which lacks the A extension).

9. **Floating Point (RV32F, 60 vectors, IDs 1–60)**

   - **Source**: ``src/bist/core/cpu/bist_cpu_instructions_fp.S`` (enum: ``bist_insn_fp_id_t`` in ``bist_cpu_instructions_fp.h``)

   - **Coverage**: Single-precision IEEE-754 binary32 arithmetic (``FADD.S``, ``FSUB.S``, ``FMUL.S``, ``FDIV.S``, ``FSQRT.S``), fused multiply-add (``FMADD.S``, ``FMSUB.S``, ``FNMSUB.S``, ``FNMADD.S``), sign injection (``FSGNJ.S``, ``FSGNJN.S``, ``FSGNJX.S``), min/max (``FMIN.S``, ``FMAX.S``), comparisons (``FEQ.S``, ``FLT.S``, ``FLE.S``), conversions (``FCVT.W.S``, ``FCVT.WU.S``, ``FCVT.S.W``, ``FCVT.S.WU``), register transfers (``FMV.X.W``, ``FMV.W.X``), classification (``FCLASS.S``), static rounding modes (``RNE``, ``RTZ``), and sticky exception flags accrual in ``fflags`` (DZ, NV, NX). Gated on ``ESP_BIST_USE_FPU`` (ESP32-H4, ESP32-P4).

   - **Equivalence Classes**: Exact bit-pattern verification via ``fmv.x.w`` against IEEE-754 bit representations (no floating-point tolerance); canonical quiet NaN (``0x7FC00000``) generation; subnormal, infinity, and signed zero handling; NaN payload preservation across raw moves; saturation on integer conversions. Caller-saved float registers (``ft0``–``ft3``) used; ``fcsr`` saved and restored.

10. **Compressed Instructions (RV32C, 75 vectors, IDs 1–75)**

    - **Source**: ``src/bist/core/cpu/bist_cpu_instructions_comp.S`` (enum: ``bist_insn_comp_id_t`` in ``bist_cpu_instructions_comp.h``)

    - **Coverage**: 16-bit compressed instruction formats: CR (register), CI (immediate), CI-sp (stack-pointer immediate), CSS (stack-pointer store), CIW (wide immediate), CL (load), CS (store), CA (arithmetic), CB (branch), CJ (jump).

    - **Equivalence Classes**: Non-contiguous immediate bit unscrambling (e.g. ``c.addi16sp`` ``nzimm[9|4|6|8:7|5]``, ``c.addi4spn`` ``nzuimm[5:4|9:6|2|3]``), 3-bit restricted register field (``x8``–``x15`` mapped to ``a2``–``a5`` and ``s0``/``s1``), opcode discrimination across overlapping formats (e.g. ``c.lui`` vs ``c.addi16sp``), stack-pointer movement discipline, and link-resolved size witnesses for relaxable jump/branch instructions (``c.j``, ``c.jal``, ``c.beqz``, ``c.bnez``).

Module API
^^^^^^^^^^

.. metrics-table:: tests/metrics/build/tests/{IDF_TARGET_PATH_NAME}_metrics.json
   :functions: bist_cpu_instruction_test

.. note::

   Measured from the ESP32-P4 ``cpu_instruction_test`` ELF: code size and
   instruction count cover ``bist_cpu_instruction_test`` plus all linked group
   routines. Cycles were not sampled from the performance-monitor CSRs;
   execution time is instruction count / 400 MHz (``CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ``).

Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 30 15 55

   * - Source File
     - Version
     - MD5
   * - ``src/bist/core/cpu/bist_cpu_instructions.c``
     - N/A
     - 672d3ed8375b6682804ecfbf6b3ca8aa
   * - ``src/bist/core/cpu/bist_cpu_instructions_integer.S``
     - N/A
     - fae2bd5fb5b03945c89024a3538f400c
   * - ``src/bist/core/cpu/bist_cpu_instructions_shift.S``
     - N/A
     - 32703a588a7769dc4b8a14f1f24b642b
   * - ``src/bist/core/cpu/bist_cpu_instructions_upperimm.S``
     - N/A
     - ca28026075bdacc3eb2a12a0a0498784
   * - ``src/bist/core/cpu/bist_cpu_instructions_ctrl.S``
     - N/A
     - b7ab45e0dd439d8859013a620bc29b2d
   * - ``src/bist/core/cpu/bist_cpu_instructions_ldst.S``
     - N/A
     - 64518224f56bb36bb1e49ec9713e986b
   * - ``src/bist/core/cpu/bist_cpu_instructions_mul.S``
     - N/A
     - 0a4c69eb0d2a386af1db47c2e64cc0ea
   * - ``src/bist/core/cpu/bist_cpu_instructions_csr.S``
     - N/A
     - e26412dcd527ebad0ebf24c4a9526db5
   * - ``src/bist/core/cpu/bist_cpu_instructions_amo.S``
     - N/A
     - 92a1c6104843e4e51eacd00a4ce502c1
   * - ``src/bist/core/cpu/bist_cpu_instructions_fp.S``
     - N/A
     - 3ca0354b0ed9da520929d43a26c12f36
   * - ``src/bist/core/cpu/bist_cpu_instructions_comp.S``
     - N/A
     - c2c08051fbff030d448a3a42595a1604
   * - ``src/bist/core/cpu/include/bist_cpu_instructions.h``
     - N/A
     - 954eb045c5a2839f9298246848d9d464
   * - ``src/bist/core/cpu/include/bist_cpu_instructions_integer.h``
     - N/A
     - de3aadbbba246fbfdccd073f2c047677
   * - ``src/bist/core/cpu/include/bist_cpu_instructions_shift.h``
     - N/A
     - bc12b43789eaf46959fd8d253a07eed8
   * - ``src/bist/core/cpu/include/bist_cpu_instructions_upperimm.h``
     - N/A
     - e088da74621a9b609251cce85a27ed13
   * - ``src/bist/core/cpu/include/bist_cpu_instructions_ctrl.h``
     - N/A
     - dd3c8aba9d10b96bef58b32de54ceb98
   * - ``src/bist/core/cpu/include/bist_cpu_instructions_ldst.h``
     - N/A
     - 48625db0fc1d9be539e3f634fa2e0ba2
   * - ``src/bist/core/cpu/include/bist_cpu_instructions_mul.h``
     - N/A
     - 2c45681599e53c2d6b01878ddc22dbf2
   * - ``src/bist/core/cpu/include/bist_cpu_instructions_csr.h``
     - N/A
     - 4c7a3ecb74ef28b83ee2013039d0d643
   * - ``src/bist/core/cpu/include/bist_cpu_instructions_amo.h``
     - N/A
     - e59a857d2e9f41f1ff6ef42e86a555a5
   * - ``src/bist/core/cpu/include/bist_cpu_instructions_fp.h``
     - N/A
     - de9d47b7a6f18a2e8e24f0fed0b20eb4
   * - ``src/bist/core/cpu/include/bist_cpu_instructions_comp.h``
     - N/A
     - 2a18de01ca714a50e4e8e9dc7c26e474

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- **Assembly Implementation**: Hand-written in pure assembly for full control over generated instructions. No dynamic memory allocation or recursion is used.
- **Deterministic Execution**: Statically bounded execution time and minimal stack usage suitable for periodic runtime testing.
- **Register Preservation**:
  - Callee-saved registers (``s0``, ``s1``) and return address (``ra``) are saved at entry and restored on all exit paths.
  - Floating-point control/status register (``fcsr``) and machine scratch register (``mscratch``) are saved and restored by their respective test groups.
  - In standalone builds, ``bist_cpu_instructions.c`` masks ``mstatus.MIE`` around the CSR, AMO, FP, and compressed instruction groups (releasing before any diagnostic logging) so asynchronous interrupts cannot clobber ``mscratch``, clear the ``lr.w``/``sc.w`` reservation, or preempt ``c.addi16sp`` stack-pointer tests.
- **Instruction Encodings**:
  - 32-bit test groups use ``.option norvc`` to prevent the assembler from emitting 16-bit compressed instructions.
  - The compressed test group uses ``.option rvc`` and verifies that instructions encode into 16 bits.
- **Architecture Gating**:
  - Atomic instructions (RV32A) and floating-point instructions (RV32F) are enabled only on supported targets and gated in their respective assembly files.
- **Deliberate Exclusions**:
  - Trap instructions (such as ``c.ebreak`` and ``c.unimp``) and unaligned memory accesses are excluded to prevent hardware exceptions and ensure deterministic execution.


Stack Overflow Test
-------------------

Runtime Check
^^^^^^^^^^^^^

.. blockdiag::
    :scale: 50%
    :caption: Stack Overflow Runtime Check
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> ReadSentinel -> CheckPattern;
        CheckPattern -> HandleOverflow [label = "Corrupted"];
        CheckPattern -> ReturnOK [label = "Intact"];
        HandleOverflow -> ReturnOverflow;
        ReturnOK -> End;
        ReturnOverflow -> End;

        Start [label = "bist_cpu_stack_overflow_check()", shape = roundedbox];
        ReadSentinel [label = "Scan protection\nregion words"];
        CheckPattern [label = "All == 0xDEADBEEF?", shape = diamond];
        HandleOverflow [label = "handle_stack_overflow()"];
        ReturnOverflow [label = "BIST_ESP_STACK_TEST_OVERFLOW"];
        ReturnOK [label = "BIST_ESP_OK"];
        End [label = "End"];
    }

- ``bist_cpu_stack_overflow_init()`` fills every word in the half-open region ``[_stack_overflow_protection_end, _stack_overflow_protection_start)`` with sentinel pattern ``0xDEADBEEF``. The region size is set by ``CONFIG_ESP_BIST_STACK_PROTECTION_BLOCK_SIZE``; the word at ``_stack_overflow_protection_start`` itself is live stack and is **not** written.
- ``bist_cpu_stack_overflow_check()`` scans the same region and returns ``BIST_ESP_STACK_TEST_OVERFLOW`` if any word has been corrupted, ``BIST_ESP_OK`` otherwise.
- Called periodically in main loop to detect stack overflow during normal operation.

Stress Test
^^^^^^^^^^^

.. blockdiag::
    :scale: 50%
    :caption: Stack Overflow Stress Test
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> InitTest -> WritePattern -> SetCount -> Loop;
        Loop -> Recurse -> AllocBuffer -> WriteBuffer -> RecurseCheck;
        RecurseCheck -> RecurseCall [label = "Yes"];
        RecurseCall -> Recurse;
        RecurseCheck -> ReturnRecurse [label = "No"];
        ReturnRecurse -> Check -> ReadSentinel -> CheckSentinel;
        CheckSentinel -> OverflowDetected [label = "No"];
        CheckSentinel -> NextIteration [label = "Yes"];
        NextIteration -> Loop;
        OverflowDetected -> Success;
        Loop -> NoOverflow;
        NoOverflow -> Failure;
        Success -> End;
        Failure -> End;

        Start [label = "Start", shape = roundedbox];
        InitTest [label = "Call bist_cpu_stack_overflow_init"];
        WritePattern [label = "Write 0xDEADBEEF to sentinel"];
        SetCount [label = "Set count_max = 20000"];
        Loop [label = "For k=0 to count_max", shape = diamond];
        Recurse [label = "Call bist_cpu_stack_recursive k"];
        AllocBuffer [label = "Allocate volatile char buffer 128 bytes"];
        WriteBuffer [label = "buffer0 = k"];
        RecurseCheck [label = "k > 0?", shape = diamond];
        RecurseCall [label = "Recursive call k-1"];
        ReturnRecurse [label = "Return"];
        Check [label = "Call bist_cpu_stack_overflow_check"];
        ReadSentinel [label = "Read sentinel"];
        CheckSentinel [label = "value == 0xDEADBEEF?", shape = diamond];
        OverflowDetected [label = "Overflow detected"];
        NextIteration [label = "k++"];
        NoOverflow [label = "Loop completed without overflow"];
        Success [label = "Return BIST_ESP_OK"];
        Failure [label = "Return BIST_ESP_STACK_TEST_ERR"];
        End [label = "End"];
    }

- ``bist_cpu_stack_overflow_test()`` intentionally causes stack overflow to verify detection works
- Uses bounded recursion (max 20000 iterations) with 128-byte local buffer per call
- Each recursive call consumes stack space; test checks sentinel after each iteration
- Returns ``BIST_ESP_OK`` if overflow detected (test passed), ``BIST_ESP_STACK_TEST_ERR`` if not (test failed)

High Watermark Calculation
^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. blockdiag::
    :scale: 50%
    :caption: Stack High Watermark Calculation
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> Init -> BoundCheck;
        BoundCheck -> PatternCheck [label = "Yes"];
        BoundCheck -> Ret [label = "No"];
        PatternCheck -> Inc [label = "Yes"];
        PatternCheck -> Ret [label = "No"];
        Inc -> BoundCheck;
        Ret -> End;

        Start [label = "Start", shape = roundedbox];
        Init [label = "high_watermark = 0\np = stack_bottom + 1"];
        BoundCheck [label = "p < stack_top?", shape = diamond];
        PatternCheck [label = "*p == 0xBADC0FFE?", shape = diamond];
        Inc [label = "high_watermark++\np++"];
        Ret [label = "Return high_watermark * 4"];
        End [label = "End", shape = roundedbox];
    }

- ``bist_get_stack_high_watermark()`` scans stack from ``_stack_overflow_protection_start + 1`` to ``_stack_top``
- Counts consecutive words equal to fill pattern ``0xBADC0FFE`` (unused stack)
- Stops at first modified word (deepest stack usage point)
- Returns unused bytes: ``high_watermark * sizeof(uint32_t)``
- Used for runtime stack usage analysis and detection of stack pressure


Module API
^^^^^^^^^^

.. metrics-table:: tests/metrics/build/tests/{IDF_TARGET_PATH_NAME}_metrics.json
   :functions: bist_cpu_stack_overflow_init, bist_cpu_stack_overflow_check, bist_cpu_stack_overflow_test, bist_get_stack_high_watermark



Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 30 20 50

   * - Source File
     - Version
     - MD5
   * - ``src/bist/core/cpu/bist_cpu_stack.c``
     - v1.1.0
     - cd31b405cd1a43233998a4c756223c51

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- The stack overflow test uses explicit pattern initialization and checking to detect stack overflows. The sentinel value ``0xDEADBEEF`` is written to every word in the protection region ``[_stack_overflow_protection_end, _stack_overflow_protection_start)`` at the bottom of the stack. The upper bound is exclusive: the word at ``_stack_overflow_protection_start`` belongs to the live stack and must not be touched. The region size is controlled by ``CONFIG_ESP_BIST_STACK_PROTECTION_BLOCK_SIZE``. The check function scans this region and calls a weak handler (``handle_stack_overflow``) if any word has been corrupted. All error paths return explicit error codes.
- Bounded recursion (max 20000) with 128-byte frames to force overflow during test
- High watermark scans fill pattern ``0xBADC0FFE`` to measure unused stack
- This test is self-contained but relies on linker-defined symbols for stack region boundaries.
- Uses linker symbols (``_stack_overflow_protection_start``, ``_stack_overflow_protection_end``) to locate the sentinel region.
- No dynamic memory is used.
- All functions have a single entry and exit, except for the recursive test, which exits early if overflow is detected.
- Public APIs are declared in ``bist_cpu_stack.h`` and return explicit error codes. The handler is weak and can be overridden.
- Branching is limited to error detection and recursion depth checks. No deep nesting.
- The main test uses a bounded loop (``count_max = 20000``) and recursion depth is limited by this value. All loops are finite and predictable.
- Only integer comparisons and assignments are used. No floating-point or complex arithmetic.
- In standalone builds, ``bist_cpu_stack_overflow_test()`` masks ``mstatus.MIE`` around each ``bist_cpu_stack_recursive(k)`` call and restores it once ``sp`` unwinds, preventing an ISR from pushing its frame past ``_stack_overflow_protection_end`` into the heap at peak recursion depth.
- Pointers are only used to access the sentinel region via linker symbols. No pointer arithmetic beyond this.
- Recursion is used intentionally in ``bist_cpu_stack_recursive`` to stress the stack. The recursion depth is bounded and controlled.
- No goto or label-based jumps are used.

.. _ram-test:

RAM Test
--------

March A
^^^^^^^
.. blockdiag::
    :scale: 100%
    :caption: RAM March A Test
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> Init -> ChunkLoop;
        ChunkLoop -> CalcSize -> Backup -> Step1 -> Step2 -> Step2Check;
        Step2Check -> Restore [label = "No"];
        Step2Check -> Step3 [label = "Yes"];
        Step3 -> Step3Check;
        Step3Check -> Restore [label = "No"];
        Step3Check -> Restore [label = "Yes"];
        Restore -> TestPassed;
        TestPassed -> Error [label = "No"];
        TestPassed -> NextChunk [label = "Yes"];
        NextChunk -> ChunkLoop;
        ChunkLoop -> Success;
        Error -> End;
        Success -> End;

        Start [label = "Start", shape = roundedbox];
        Init [label = "Get ram test\nstart and size"];
        ChunkLoop [label = "For each\nchunk", shape = diamond];
        CalcSize [label = "Calc chunk\nsize"];
        Backup [label = "Backup chunk"];
        Step1 [label = "Write 0x00000000\nascending"];
        Step2 [label = "Read 0, Write\n0xFFFFFFFF ascending"];
        Step2Check [label = "All reads\nzero?", shape = diamond];
        Restore [label = "Restore chunk"];
        Step3 [label = "Read 0xFFFFFFFF\nascending"];
        Step3Check [label = "All reads\n0xFFFFFFFF?", shape = diamond];
        TestPassed [label = "test passed?", shape = diamond];
        Error [label = "Return\nBIST_ESP_RAM_TEST_ERR"];
        NextChunk [label = "Next chunk"];
        Success [label = "Return\nBIST_ESP_OK"];
        End [label = "End"];
    }

- **Sequence:**

  1. Write 0 to all cells (ascending)
  2. Read 0, then write 1 to all cells (ascending)
  3. Read 1 from all cells (ascending)

- **Direction:** All steps are performed in ascending address order.

- **Fault Coverage:** Detects coupling and transition faults. Simpler and faster, but less comprehensive than March X.

- **Usage in ESP-BIST:** Used for a quick integrity check with lower runtime overhead.

March X
^^^^^^^
.. blockdiag::
    :scale: 40%
    :caption: RAM March X Test
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> Init -> ChunkLoop;
        ChunkLoop -> CalcSize -> Backup -> Step1 -> Step2 -> Step2Check;
        Step2Check -> Restore [label = "No"];
        Step2Check -> Step3 [label = "Yes"];
        Step3 -> Step3Check;
        Step3Check -> Restore [label = "No"];
        Step3Check -> Step4 [label = "Yes"];
        Step4 -> Step4Check;
        Step4Check -> Restore [label = "No"];
        Step4Check -> Step5 [label = "Yes"];
        Step5 -> Step5Check;
        Step5Check -> Restore [label = "No"];
        Step5Check -> Restore [label = "Yes"];
        Restore -> TestPassed;
        TestPassed -> Error [label = "No"];
        TestPassed -> NextChunk [label = "Yes"];
        NextChunk -> ChunkLoop;
        ChunkLoop -> Success;
        Error -> End;
        Success -> End;

        Start [label = "Start", shape = roundedbox];
        Init [label = "Get ram test\nstart and size"];
        ChunkLoop [label = "For each\nchunk", shape = diamond];
        CalcSize [label = "Calc chunk\nsize"];
        Backup [label = "Backup chunk"];
        Step1 [label = "Write 0x00000000\nascending"];
        Step2 [label = "Read 0, Write\n0xFFFFFFFF ascending"];
        Step2Check [label = "All reads\nzero?", shape = diamond];
        Step3 [label = "Read 0xFFFFFFFF\nWrite 0 descending"];
        Step3Check [label = "All reads\n0xFFFFFFFF?", shape = diamond];
        Step4 [label = "Read 0, Write\n0xFFFFFFFF ascending"];
        Step4Check [label = "All reads\nzero?", shape = diamond];
        Step5 [label = "Read 0xFFFFFFFF\nWrite 0 descending"];
        Step5Check [label = "All reads\n0xFFFFFFFF?", shape = diamond];
        Restore [label = "Restore chunk"];
        TestPassed [label = "test passed?", shape = diamond];
        Error [label = "Return\nBIST_ESP_RAM_TEST_ERR"];
        NextChunk [label = "Next chunk"];
        Success [label = "Return\nBIST_ESP_OK"];
        End [label = "End"];
    }

- **Sequence:**

  1. Write 0 to all cells (ascending)
  2. Read 0, then write 1 to all cells (ascending)
  3. Read 1, then write 0 to all cells (descending)
  4. Read 0, then write 1 to all cells (ascending)
  5. Read 1, then write 0 to all cells (descending)

- **Direction:** Alternates between ascending and descending address order.

- **Fault Coverage:** Detects stuck-at, transition, and more coupling faults (between adjacent cells) than March A. More comprehensive, but takes longer to execute.

- **Usage in ESP-BIST:** Used for thorough RAM integrity validation.

Comparison of March A and March X
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**March A** and **March X** are both memory test algorithms used to detect stuck-at, transition, and coupling faults in RAM. Their main differences are in the sequence and direction of read/write operations, which affect fault coverage and test duration.

- March X provides higher fault coverage by alternating directions and including more read/write transitions, at the cost of increased test time.
- March A is a subset of March X, suitable for faster but less exhaustive checks.

Abraham (IEC 60730-1 H.2.19.1)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

The Abraham algorithm implements the IEC 60730-1 Annex H H.2.19.1 variable-memory
test, providing Class C coverage for stuck-at faults (SAF), transition faults (TF),
dynamic cross links and coupling faults (CF), and address decoder faults (AF).

- **Sequence (10 elements, 30 operations per cell):**

  | ``↕(w0)``
  | ``↓(r0,w1)  ↑(r1)``   — Sequence 1
  | ``↓(r1,w0)  ↑(r0)``   — Sequence 2
  | ``↑(r0,w1)  ↓(r1)``   — Sequence 3
  | ``↑(r1,w0)  ↓(r0)``   — Sequence 4
  | ``↓(r0,w1,w0)  ↑(r0)`` — Sequence 5
  | ``↑(r0,w1,w0)  ↑(r0)`` — Sequence 6
  | ``↕(w1)``
  | ``↑(r1,w0,w1)  ↑(r1)`` — Sequence 7
  | ``↓(r1,w0,w1)  ↑(r1)`` — Sequence 8

- **Word-Oriented Memory (WOM) variant:** The implementation uses 32-bit word patterns
  ``0x00000000`` (w0) and ``0xFFFFFFFF`` (w1) as data backgrounds. This detects
  inter-word coupling faults between any cell in partition A and any cell in partition B.

- **Time-Division Partition Pairs Schedule:** The test region is divided into N partitions
  whose size is set by ``CONFIG_ESP_BIST_RAM_PARTITION_SIZE`` (default 512 words = 2 KiB).
  Schedule arithmetic in ``bist_ram_schedule.h`` calculates:

  - Partition count: ``bist_ram_abraham_partitions()`` uses ceiling division
    ``(words / partition_words) + ((words % partition_words) != 0)``.
  - Total pair count: ``bist_ram_abraham_pairs_total()`` calculates
    :math:`C(N, 2) = \frac{N(N - 1)}{2}`. If :math:`N = 1`, the function returns 1.
  - Overflow limit: The constant ``BIST_RAM_ABRAHAM_MAX_PARTITIONS = 92682`` bounds N so
    that :math:`C(N, 2)` does not exceed ``UINT32_MAX``.
  - Sizing validation: A compile-time ``_Static_assert`` and Kconfig range check enforce
    that ``CONFIG_ESP_BIST_RAM_PARTITION_SIZE`` is between 1 and 1024 words.

  Each invocation of ``bist_ram_test_abraham()`` tests one pair ``(i, j)`` with ``i < j``
  and advances the pair index lexicographically via ``bist_ram_abraham_pair_advance()``.
  Over :math:`C(N, 2)` successive calls, all pairs are tested, providing complete
  inter-partition coupling coverage across the memory span.

- **Backup model:** Two partitions are backed up into ``backup_chunk``
  (``2 × CONFIG_ESP_BIST_RAM_PARTITION_SIZE`` words) in ``.dram0.safe_ram``. On failure,
  both partitions are restored before returning ``BIST_ESP_RAM_TEST_ERR``.

- **Schedule State and Integrity Check:** Schedule indices and coverage progress
  counters are stored in ``struct abraham_progress_state`` in initialized
  ``.dram0.data`` (below ``_bist_ram_test_start``), pre-initialized at boot with
  a magic word and pair ``(0, 1)``.

  On each call, ``bist_ram_test_abraham()`` and
  ``bist_ram_test_abraham_get_progress()`` verify the magic word and check that
  the stored pair indices lie within valid schedule bounds via
  ``bist_ram_abraham_pair_valid()``. Either a corrupted magic word or
  out-of-range pair indices cause an immediate ``BIST_ESP_RAM_TEST_ERR`` return.

- **Progress and Coverage Tracking API:**

  - ``bist_ram_test_abraham()``: Tests one partition pair and advances the schedule.
  - ``bist_ram_test_abraham_full()``: Resets the schedule and executes all :math:`C(N, 2)`
    pairs in sequence for complete post-boot verification.
  - ``bist_ram_test_abraham_reset()``: Resets pair indices to ``(0, 1)`` and clears
    progress counters.
  - ``bist_ram_test_abraham_get_progress(bist_ram_abraham_progress_t *out)``: Returns
    a progress snapshot containing ``partition_words``, ``num_partitions``,
    ``total_pairs``, ``next_pair_i``, ``next_pair_j``, ``pairs_completed``, and
    ``cycles_completed``.

- **Fault Coverage:** Detects SAF, TF, CF (inter-partition coupling between cells in tested
  pairs), and AF per IEC 60730-1 Annex H H.2.19.1 (Class C variable memory requirement).

- **Usage in ESP-BIST:** Standalone Class C builds call ``bist_ram_test_abraham_full()``
  at post-boot and ``bist_ram_test_abraham()`` at runtime. IDF and Zephyr Class B
  builds run March A and March X only.

Module API
^^^^^^^^^^

.. metrics-table:: tests/metrics/build/tests/{IDF_TARGET_PATH_NAME}_metrics.json
   :functions: bist_ram_test_march_a, bist_ram_test_march_x, bist_ram_test_abraham, bist_ram_test_abraham_full

.. note::

   Abraham execution cost depends on ``CONFIG_ESP_BIST_RAM_PARTITION_SIZE``:
   a single pair scales with the partition size, and
   ``bist_ram_test_abraham_full()`` scales with the number of pairs :math:`C(N, 2)`,
   where N is the number of partitions in the tested region. March A and
   March X walk the whole region.

.. note::

   March A and March X back up one chunk of
   ``CONFIG_ESP_BIST_RAM_PARTITION_SIZE`` words at a time into
   ``backup_chunk``. With ``CONFIG_ESP_BIST_RAM_ABRAHAM_TEST`` that buffer
   holds two partitions so a pair can be restored; Class B builds
   (ESP-IDF and Zephyr) keep one partition. The standalone default
   partition is 512 words.

Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 30 20 50

   * - Source File
     - Version
     - MD5
   * - ``src/bist/core/memory/bist_ram.c``
     - v1.1.0
     - c9850f3e8fb1bf332884721d95371302
   * - ``src/bist/core/memory/include/bist_ram.h``
     - v1.1.0
     - 9fd44d6469381c2c16eaa78a8e8392e7
   * - ``src/bist/core/memory/include/bist_ram_schedule.h``
     - v1.1.0
     - 1214af3f011874565a006bb78d04c26d

Stack-Pointer Relocation (Safe Stack)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Each SoC linker script defines the RAM test region via the symbol pair
``_bist_ram_test_start`` / ``_bist_ram_test_end``. The end symbol is the top of
the RAM region that is also the stack top: ``_dram0_end`` on ESP32-C3, and
``_sram_end`` on ESP32-C5, ESP32-C6, ESP32-C61, ESP32-H2, ESP32-H4, and ESP32-P4.
Because that address is also the stack top, the test region includes the active
call stack.

During the W0 pass the march algorithm writes zeros to every word in the current chunk;
if that chunk overlaps the function's own stack frame, local variables (``start_addr``,
loop counters, etc.) are corrupted, causing undefined behaviour whose symptom depends on
the compiler's stack-frame layout — different GCC versions place variables at different
offsets, so the defect can manifest as a crash on one toolchain and a silent early loop
exit on another.

The region size is computed at run time as
``(&_bist_ram_test_end - &_bist_ram_test_start) / 4`` rather than read from an
absolute linker symbol. Materialising an absolute value
forces a GP-relative relocation on RV32, which is limited to ±2 KiB; a large
under-test region overflows that range. Subtracting two address-taken boundary
symbols avoids the relocation entirely.

To eliminate this class of failure the public entry points ``bist_ram_test_march_a()``,
``bist_ram_test_march_x()``, ``bist_ram_test_abraham()``, and ``bist_ram_test_abraham_full()``
relocate the stack pointer into a 256-byte buffer (``ram_test_stack``) placed in
``.dram0.safe_ram`` — the same linker section that holds ``backup_chunk``. Because
``.dram0.safe_ram`` is located **below** ``_bist_ram_test_start``, the march algorithm
never writes to the relocated stack, and the full linker-defined region — including the
normal stack — is tested.

Before ``run_on_safe_stack()`` switches SP to ``ram_test_stack``, each public entry point
destructively tests ``backup_chunk`` and ``ram_test_stack`` in place using the steps of the
requested algorithm (March A, March X, or Abraham). Because neither buffer holds live state
prior to stack relocation, this pre-march check verifies that ``backup_chunk`` and
``ram_test_stack`` have no stuck-at or coupling faults before live RAM is backed up into them.

The relocation is performed by ``run_on_safe_stack()``, a thin wrapper that:

1. Masks ``mstatus.MIE`` in standalone builds and records the previous enable bit.
2. Saves the original SP and RA on the safe stack using inline assembly.
3. Switches SP to the top of ``ram_test_stack``.
4. Calls the march implementation via an indirect ``jalr``.
5. Restores the original SP and restores ``mstatus.MIE`` after the implementation returns.

Callers' stack frames (``main()``, Unity runner, etc.) **are** inside the test region,
but the chunk-based backup/restore cycle saves them to ``backup_chunk`` before each
destructive pass and restores them afterwards, so they are intact when control returns.

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- The RAM test uses explicit backup and restore of memory regions to prevent data loss during testing. If a test fails, the original memory contents are restored before returning an error.
- Explicit error codes; bounded loops sized by region and chunk size
- No dynamic memory; statically allocated backup buffer and safe stack
- This test uses linker-defined symbols for the region boundaries
  (``_bist_ram_test_start`` / ``_bist_ram_test_end``) and computes the size from
  their difference at run time.
- Uses a statically allocated backup buffer (``backup_chunk``) and a 256-byte safe stack (``ram_test_stack``), both placed in a dedicated ``.dram0.safe_ram`` section that is excluded from the RAM test region and destructively self-tested on each call before live data is backed up.
- The stack pointer is temporarily relocated to ``ram_test_stack`` via inline assembly before calling the march implementation, ensuring the march algorithm can test the entire linker-defined region — including the normal stack — without corrupting its own frame. See *Stack-Pointer Relocation* above.
- No dynamic memory is used.
- The main function has a single entry and, under normal conditions, a single exit. The use of ``goto`` for cleanup is documented and justified for resource safety.
- Branching is limited to error detection and cleanup. No deep nesting or complex logic.
- Loops are bounded by the size of the RAM region and the backup chunk size. All loops are finite and predictable.
- Only integer comparisons and assignments are used. No floating-point or complex arithmetic.
- In standalone builds, ``run_on_safe_stack()`` masks ``mstatus.MIE`` while ``sp`` points to the 256-byte ``ram_test_stack`` and live DRAM/heap is overwritten, restoring ``mstatus.MIE`` once the caller stack and heap are restored.
- Pointers are used to access RAM regions and the backup buffer. All pointer arithmetic is explicit and bounds-checked.
- No recursion is used in this test.
- Division is only used to convert the boundary difference
  (``_bist_ram_test_end - _bist_ram_test_start``) from byte size to word count;
  the difference is guaranteed to be nonzero and 4-byte aligned by the linker.
- Inline assembly is used in ``run_on_safe_stack()`` to save/restore the stack pointer; the clobber list is explicit and covers all caller-saved registers.

.. _flash-test:

Flash CRC Test
--------------

The Flash CRC Test validates ``.flash.rodata`` and ``.flash.text`` by computing CRC32 checksums and comparing them against post-build reference values:

- **Static (Single-Core)**: ``bist_flash_test()`` in ``bist_flash.c`` runs on the calling core.
- **Reciprocal (Dual-Core Comparison)**: the same ``bist_flash_test()`` in ``bist_flash_reciprocal.c`` reuses ``calculate_crc32()`` from ``bist_flash.c`` on both HP cores, records the section CRCs in shared result slots, and cross-validates each core's output. ``CONFIG_ESP_BIST_MEMORY_FLASH_TEST_TYPE`` selects one implementation.

Static Single-Core Flash CRC Test
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. blockdiag::
    :scale: 50%
    :caption: Flash CRC Test (Static)
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> GetSymbols -> GetStoredCRC -> CalcRODataSize -> CalcRODataCRC -> CompareROData;
        CompareROData -> ErrorROData [label = "No"];
        CompareROData -> CalcTextSize [label = "Yes"];
        CalcTextSize -> CalcTextCRC -> CompareText;
        CompareText -> ErrorText [label = "No"];
        CompareText -> Success [label = "Yes"];
        ErrorROData -> Error;
        ErrorText -> Error;
        Success -> End;
        Error -> End;

        Start [label = "Start", shape = roundedbox];
        GetSymbols [label = "Get linker symbols"];
        GetStoredCRC [label = "Get stored CRCs"];
        CalcRODataSize [label = "Calc rodata size"];
        CalcRODataCRC [label = "CRC32 for flash.rodata"];
        CompareROData [label = "crc_data == stored rodata CRC?", shape = diamond];
        ErrorROData [label = "Log error: rodata CRC mismatch"];
        CalcTextSize [label = "Calc text size"];
        CalcTextCRC [label = "CRC32 for flash.text"];
        CompareText [label = "crc_text == stored text CRC?", shape = diamond];
        ErrorText [label = "Log error: text CRC mismatch"];
        Success [label = "Return BIST_ESP_OK"];
        Error [label = "Return BIST_ESP_FLASH_TEST_ERR"];
        End [label = "End"];
    }

This diagram shows the concrete implementation of the static flash CRC validation. The test reads ``.flash.rodata`` and ``.flash.text`` sections from linker-defined symbols, computes CRC32 in configurable chunk sizes, and compares against stored checksums injected post-build by ``scripts/calculate_crc32.py``.

Reciprocal Dual-Core Flash CRC Test (ESP32-P4)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. blockdiag::
    :scale: 50%
    :caption: Flash CRC Test (Reciprocal)
    :align: center

    blockdiag {
        orientation = portrait;
        span_height = 40;
        node_width = 260;
        node_height = 55;
        default_fontsize = 11;

        Start -> "Core 0: Flash Walk" -> "Core 0: Validate Core 0" -> "Core 1: Flash Walk" -> "Core 1: Validate Core 1" -> "Core 1: Validate Core 0" -> "Core 0: Validate Core 1" -> Success;
        "Core 0: Flash Walk" -> Error [label = "Fail"];
        "Core 0: Validate Core 0" -> Error [label = "Fail"];
        "Core 1: Flash Walk" -> Error [label = "Fail"];
        "Core 1: Validate Core 1" -> Error [label = "Fail"];
        "Core 1: Validate Core 0" -> Error [label = "Fail"];
        "Core 0: Validate Core 1" -> Error [label = "Fail"];

        Start [label = "Start\n(Core 0 caller)", shape = roundedbox];
        "Core 0: Flash Walk" [label = "Core 0: Compute CRCs -> slot 0"];
        "Core 0: Validate Core 0" [label = "Core 0: Validate slot 0", shape = diamond];
        "Core 1: Flash Walk" [label = "Core 1: Compute CRCs -> slot 1 (IPC)"];
        "Core 1: Validate Core 1" [label = "Core 1: Validate slot 1 (IPC)", shape = diamond];
        "Core 1: Validate Core 0" [label = "Core 1: Validate slot 0 (IPC)", shape = diamond];
        "Core 0: Validate Core 1" [label = "Core 0: Validate slot 1", shape = diamond];
        Error [label = "Return\nBIST_ESP_FLASH_TEST_ERR"];
        Success [label = "Return BIST_ESP_OK", shape = roundedbox];
    }

On ESP32-P4, both HP cores independently compute and cross-validate the flash CRCs via ``bist_multicore_call()``:

1. **Core 0 Walk & Local Check**: Core 0 computes ``.flash.rodata`` and ``.flash.text`` CRCs into ``bist_flash_shared_results[0]`` and validates slot 0 locally.
2. **Core 1 Walk & Remote Check**: Core 0 dispatches the walk and local validation of ``bist_flash_shared_results[1]`` to Core 1.
3. **Cross-Validation**: Core 1 validates slot 0 (via IPC), and Core 0 validates slot 1 locally.

Validation requires ``status == BIST_ESP_OK``, non-zero post-build reference CRCs (``_crc_section_data_start``, ``_crc_section_text_start``), and matching ``crc_rodata`` and ``crc_text`` values. Each 12-byte slot (``bist_flash_result_t`` in static HP SRAM) holds only ``status``, ``crc_rodata``, and ``crc_text`` with no pointers; each core reads linker symbols locally.

Module API
^^^^^^^^^^

.. metrics-table:: tests/metrics/build/tests/{IDF_TARGET_PATH_NAME}_metrics.json
   :functions: bist_flash_test



In this analysis CONFIG_BIST_FLASH_TEST_CHUNK_SIZE was set to 1024 bytes.

Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 30 20 50

   * - Source File
     - Version
     - MD5
   * - ``src/bist/core/memory/bist_flash.c``
     - v1.1.0
     - 9049f90b40044923a5c08ce965a302bd
   * - ``src/bist/core/memory/bist_flash_reciprocal.c``
     - N/A
     - 28e1534f9a791470380471fd3b8e4d3d

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- Returns ``BIST_ESP_FLASH_TEST_ERR`` on CRC mismatch, invalid reference, or multicore dispatch failure.
- Post-build reference CRCs are injected by ``scripts/calculate_crc32.py`` and accessed via linker symbols.
- ``bist_flash.c`` provides ``calculate_crc32()`` and, for the static selection, ``bist_flash_test()``. When ``CONFIG_ESP_BIST_MEMORY_FLASH_TEST_RECIPROCAL`` is selected, ``bist_flash_reciprocal.c`` provides ``bist_flash_test()`` and reuses ``calculate_crc32()``. The static ``bist_flash_test()`` is compiled out.
- Uses a static CRC32 lookup table (``bist_hd_crc32_update()``); reciprocal mode dispatches Core 1 jobs via ``bist_multicore_call()`` using two fixed-layout static result slots in HP SRAM.
- No dynamic memory is used.
- All buffers are stack-allocated or provided by the linker.
- The main function has a single entry and, under normal conditions, a single exit. Early returns are used for error handling.
- Branching is limited to error detection and chunk processing. No deep nesting or complex logic.
- Loops are bounded by the size of the flash region and the chunk size. All loops are finite and predictable.
- Only integer comparisons, CRC32 table lookups, and assignments are used. No floating-point or complex arithmetic.
- In static mode, no interrupts are used or manipulated by this test.
- Pointers are used to access flash regions and shared result slots. All pointer arithmetic is explicit and bounds-checked.
- No recursion is used in this test.
- No goto or label-based jumps are used.
- Type conversions are only used for linker symbol addresses and job arguments, which is standard and explicit.
- Division is only used to calculate chunk sizes and is always bounded by the region size.

Flash CRC Calculation Script
----------------------------

The ESP-BIST system uses a post-build script, ``scripts/calculate_crc32.py``, to compute and inject reference CRC32 checksums for the ``.flash.text`` and ``.flash.rodata`` sections of the firmware image. These pre-calculated checksums are stored in dedicated ELF sections and serve as reference values for runtime flash integrity validation performed by ``bist_flash_test()``.

Execution Flow
^^^^^^^^^^^^^^

The script executes the following steps when invoked:

1. **Extract source section**: Dumps the source ELF section (``.flash.text`` or ``.flash.rodata``) to a temporary binary file using ``objcopy --dump-section``.

2. **Calculate CRC32**: Reads the extracted binary data in 4KB chunks and calculates the CRC32 checksum using the CRC-32/ISO-HDLC algorithm (polynomial 0x04C11DB7, IEEE 802.3 standard) with a 256-entry lookup table. This is the same algorithm implemented in the runtime code (``src/bist/core/memory/bist_flash.c``), ensuring identical checksum computation.

3. **Create CRC binary**: Writes the calculated CRC32 value as a 4-byte little-endian binary file (``crc_value.bin``).

4. **Inject into ELF**: Updates the destination section (``.crc_section_text`` or ``.crc_section_data``) in the ELF file using ``objcopy --update-section``.

5. **Verify injection**: Reads back the injected section and compares it with the calculated value to ensure successful injection.

6. **Cleanup**: Removes all temporary files and exits with an error code if verification fails.

Build System Integration
^^^^^^^^^^^^^^^^^^^^^^^^^

The script is automatically invoked twice as POST_BUILD custom commands in ``cmake/project.cmake``, after the ELF executable is generated but before the flash binary is created:

.. code-block:: cmake

   # Calculate CRC32 for .flash.text section
   add_custom_command(TARGET ${APP_EXECUTABLE} POST_BUILD
       COMMAND ${CMAKE_COMMAND} -E env OBJCOPY=${CMAKE_OBJCOPY}
       python ${BIST_ROOT_DIR}/scripts/calculate_crc32.py
       ${APP_EXECUTABLE} .flash.text .crc_section_text
   )

   # Calculate CRC32 for .flash.rodata section
   add_custom_command(TARGET ${APP_EXECUTABLE} POST_BUILD
       COMMAND ${CMAKE_COMMAND} -E env OBJCOPY=${CMAKE_OBJCOPY}
       python ${BIST_ROOT_DIR}/scripts/calculate_crc32.py
       ${APP_EXECUTABLE} .flash.rodata .crc_section_data
   )

Linker Script Integration
^^^^^^^^^^^^^^^^^^^^^^^^^^

The linker script (``src/soc/{IDF_TARGET_PATH_NAME}/ld/linker.ld``) defines two dedicated sections for storing the injected CRC32 values:

- **``.crc_section_text``**: Stores the CRC32 checksum of the ``.flash.text`` section.

- **``.crc_section_data``**: Stores the CRC32 checksum of the ``.flash.rodata`` section.

Both sections are placed in the ``drom0_0_seg`` (DROM) memory region and are mapped to flash memory. Linker symbols ``_crc_section_text_start`` and ``_crc_section_data_start`` provide the addresses where the CRC32 values are stored.

Runtime Flash Test Integration
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

The runtime flash test (``src/bist/core/memory/bist_flash.c``) uses the injected CRC32 values as follows:

1. **Read reference CRCs**: Accesses the pre-calculated CRC32 values via linker symbols ``_crc_section_text_start`` and ``_crc_section_data_start``.

2. **Recompute CRCs**: Calls ``calculate_crc32()`` to recompute the CRC32 checksums of the ``.flash.text`` and ``.flash.rodata`` sections at runtime, using the same algorithm and CRC32 table as the build script.

3. **Compare values**: Compares the recomputed CRC32 values against the reference values stored in flash. If they match, flash integrity is confirmed; otherwise, ``BIST_ESP_FLASH_TEST_ERR`` is returned.

The runtime implementation processes flash sections in configurable chunks (default: ``CONFIG_BIST_FLASH_TEST_CHUNK_SIZE`` bytes) to handle large sections efficiently while maintaining bounded stack usage.

Safety Properties
^^^^^^^^^^^^^^^^^^

- **Algorithm consistency**: The CRC32 table and calculation algorithm are identical in both the build script and runtime code, guaranteeing consistent checksum computation.

- **Memory isolation**: The destination sections (``.crc_section_text`` and ``.crc_section_data``) are placed at addresses that do not overlap with the sections being checksummed, preventing circular dependencies.

- **Build-time verification**: The script verifies successful CRC injection before completing, causing build failures if injection fails.

- **Traceability**: The exact CRC32 values are recorded in the ELF file and can be inspected via linker symbols, supporting safety certification evidence.

This mechanism ensures that the flash integrity check in ESP-BIST validates the image exactly as it was built, supporting safety certification traceability and IEC 60730 compliance.

.. _program-counter-test:

Program Counter Test
--------------------

The Program Counter Test calls functions placed in different memory regions and checks that each function returns its own address. Two implementations are available based on the safety requirements:

- **Static (Single-Core Walk)**: Default implementation running entirely on the executing core (``bist_pc.c``).
- **Reciprocal (Dual-Core Comparison)**: Available on ESP32-P4 (``bist_pc_reciprocal.c``). Both HP cores run the same walk and cross-validate each other's evidence.

Both implementations use functions placed in distinct memory regions via linker sections:

- ``pc_test_0``: IRAM (``.iram0.text``).
- ``pc_test_1`` and ``pc_test_2``: Flash (``.flash.text``), placed with an offset between them to exercise lower PC bits.
- ``pc_test_3``: RTC / LP SRAM.
- ``pc_test_4``: TCM / HP SPM (ESP32-P4 only).

Static Single-Core PC Test
^^^^^^^^^^^^^^^^^^^^^^^^^^

.. blockdiag::
    :scale: 50%
    :caption: Program Counter Test (Static)
    :align: center

    blockdiag {
        orientation = portrait;
        span_height = 40;
        node_width = 220;
        node_height = 55;
        default_fontsize = 11;

        Start -> Init -> Loop;
        Loop -> Call [label = "Next"];
        Call -> Check;
        Check -> Fail [label = "Mismatch"];
        Check -> Next [label = "Match"];
        Next -> Loop;
        Loop -> Success [label = "Done"];
        Fail -> End;
        Success -> End;

        Start [label = "Start", shape = roundedbox];
        Init [label = "Initialize array of N\nPC test functions\n(N=4; N=5 on P4)"];
        Loop [label = "For count=0..N-1", shape = diamond];
        Call [label = "Call function\n(*pcTestFunctions[count])()"];
        Check [label = "Returned address ==\nfunction pointer?", shape = diamond];
        Next [label = "count++"];
        Fail [label = "Return\nBIST_ESP_PC_TEST_ERR"];
        Success [label = "Return BIST_ESP_OK"];
        End [label = "End", shape = roundedbox];
    }

This diagram shows the implementation of the static program counter integrity test. Functions are placed in distinct memory regions by the linker script (IRAM, Flash, RTC memory, and TCM on ESP32-P4) to exercise different PC register bits. The test verifies that each function returns its own address, detecting stuck-at faults in the PC register.

Reciprocal Dual-Core PC Test (ESP32-P4)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. blockdiag::
    :scale: 50%
    :caption: Program Counter Walk Job (Per-Core Execution & Evidence Logging)
    :align: center

    blockdiag {
        orientation = portrait;
        span_height = 35;
        node_width = 260;
        node_height = 55;
        default_fontsize = 11;

        Start -> ClearSlot -> RegionLoop;
        RegionLoop -> CallFunc [label = "Next"];
        CallFunc -> CheckMatch;
        CheckMatch -> Fail [label = "Mismatch"];
        CheckMatch -> RecordEvidence [label = "Match"];
        RecordEvidence -> RegionLoop;
        RegionLoop -> Pass [label = "Done"];

        Start [label = "bist_pc_walk_job(slot)", shape = roundedbox];
        ClearSlot [label = "Clear result slot buffer\nSet status = TEST_ERR"];
        RegionLoop [label = "For each region\nregions 0..4", shape = diamond];
        CallFunc [label = "Call region function\nret = (*func)()"];
        CheckMatch [label = "ret == expected\nfunction address?", shape = diamond];
        RecordEvidence [label = "Record returned address\nand set completion bit"];
        Fail [label = "Leave status = TEST_ERR\nReturn", shape = roundedbox];
        Pass [label = "Set slot status = BIST_ESP_OK\nReturn", shape = roundedbox];
    }

.. blockdiag::
    :scale: 50%
    :caption: Program Counter Test (Reciprocal Cross-Validation Protocol)
    :align: center

    blockdiag {
        orientation = portrait;
        span_height = 40;
        node_width = 260;
        node_height = 55;
        default_fontsize = 11;

        Start -> "Core 0: PC Walk" -> "Core 0: Validate Core 0" -> "Core 1: PC Walk" -> "Core 1: Validate Core 1" -> "Core 1: Validate Core 0" -> "Core 0: Validate Core 1" -> Success;
        "Core 0: PC Walk" -> Error [label = "Fail"];
        "Core 0: Validate Core 0" -> Error [label = "Fail"];
        "Core 1: PC Walk" -> Error [label = "Fail"];
        "Core 1: Validate Core 1" -> Error [label = "Fail"];
        "Core 1: Validate Core 0" -> Error [label = "Fail"];
        "Core 0: Validate Core 1" -> Error [label = "Fail"];

        Start [label = "Start\n(Core 0 caller)", shape = roundedbox];
        "Core 0: PC Walk" [label = "Core 0: Call 5 regions\nWrite results to slot 0"];
        "Core 0: Validate Core 0" [label = "Core 0: Validate slot 0\n(Local check)", shape = diamond];
        "Core 1: PC Walk" [label = "Core 1: Call 5 regions\nWrite results to slot 1 (IPC)"];
        "Core 1: Validate Core 1" [label = "Core 1: Validate slot 1\n(Remote check via IPC)", shape = diamond];
        "Core 1: Validate Core 0" [label = "Core 1: Validate slot 0\n(Cross-check via IPC)", shape = diamond];
        "Core 0: Validate Core 1" [label = "Core 0: Validate slot 1\n(Cross-check local)", shape = diamond];
        Error [label = "Return\nBIST_ESP_PC_TEST_ERR"];
        Success [label = "Return BIST_ESP_OK", shape = roundedbox];
    }

For dual-core reciprocal comparison, the ESP32-P4 PC test utilizes both HP cores to perform mutual cross-validation:

1. **Independent Execution (Core 0)**: Core 0 clears shared slot 0 (``bist_pc_shared_results[0]``), calls the five region functions, and records returned addresses, completion mask, and status.
2. **Local Validation (Core 0 on Core 0)**: Core 0 validates slot 0 against the canonical linked addresses.
3. **Remote Execution (Core 1)**: Core 0 synchronously dispatches the same walk to HP Core 1 via ``bist_cpu_call()``. Core 1 executes the five region functions and writes slot 1 (``bist_pc_shared_results[1]``).
4. **Remote Validation (Core 1 on Core 1)**: Core 0 dispatches validation of slot 1 to Core 1.
5. **Cross-Validation (Core 1 on Core 0)**: Core 0 dispatches validation of slot 0 to Core 1.
6. **Cross-Validation (Core 0 on Core 1)**: Core 0 validates slot 1 directly.

Each validator requires ``status == BIST_ESP_OK`` and a complete ``completion_mask``, then compares every recorded address against the canonical linked address of the corresponding region function. Any walk, dispatch, or validation failure returns ``BIST_ESP_PC_TEST_ERR``.

Fixed-Layout Result Buffer
^^^^^^^^^^^^^^^^^^^^^^^^^^

The reciprocal PC test exchanges evidence using a fixed-layout structure (``bist_pc_result_t``) placed in statically allocated HP SRAM (``bist_pc_shared_results``):

- Exactly 28 bytes per slot (2 slots: Core 0 and Core 1).
- Contains no pointers; returned addresses are stored as ``uint32_t`` values.
- Verified at compile time via ``_Static_assert`` on total structure size and field offsets.
- Contains execution ``status``, a ``completion_mask`` with one bit per region, and five ``returned_address`` entries.

Fault-injection labels are provided at the walk loop (``bist_pc_walk``) and before each cross-validation (``bist_pc_verify_core0_on_core1``, ``bist_pc_verify_core1_on_core0``).

Module API
^^^^^^^^^^

.. metrics-table:: tests/metrics/build/tests/{IDF_TARGET_PATH_NAME}_metrics.json
   :functions: bist_pc_test

Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 30 20 50

   * - Source File
     - Version
     - MD5
   * - ``src/bist/core/cpu/bist_pc.c``
     - v1.1.0
     - 78569f53cddc8fcb74f7e0daaf0cd973
   * - ``src/bist/core/cpu/bist_pc_reciprocal.c``
     - N/A
     - 85f00cd01fb951201c90b2f572eb05d1

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- The PC test uses explicit function placement in different memory regions to exercise specific PC bits. Error handling is explicit: if the return address does not match the expected function pointer, the function returns an explicit error code.
- This test uses linker-defined sections for function placement.
- Uses an array of function pointers to the test functions.
- The public function remains ``bist_pc_test()``; Static mode declares it in ``bist_pc.h`` and Reciprocal mode in ``bist_pc_reciprocal.h``. ``src/bist/cmake/sources_stl.cmake`` selects ``bist_pc.c`` or ``bist_pc_reciprocal.c`` based on ``CONFIG_ESP_BIST_PROGRAM_COUNTER_TEST_STATIC`` or ``CONFIG_ESP_BIST_PROGRAM_COUNTER_TEST_RECIPROCAL``.
- The reciprocal implementation additionally depends on the bare-metal ``bist_cpu_call()`` dispatcher and shared HP SRAM. Only Core 0 initiates dispatch to Core 1, and Core 1 idle wake-up uses a dedicated cross-core software interrupt.
- In reciprocal mode, the walk's call table is ``volatile`` so each call and each immediate comparison reads the stack copy, and the walk job is ``noinline, noclone`` so its fault-injection label is emitted once.
- No dynamic memory is used. Reciprocal mode uses two fixed-size static result slots with no embedded pointers.
- The main function has a single entry and, under normal conditions, a single exit. Early returns are used for error handling.
- Branching is limited to error detection and function pointer checks. No deep nesting or complex logic.
- Loops are bounded by the number of test functions. All loops are finite and predictable.
- Only pointer comparisons and assignments are used. No floating-point or complex arithmetic.
- In static mode, no interrupts are used or manipulated by this test.
- Pointers are used for function pointers and, in reciprocal mode, for the shared result slot passed to each job. All pointer usage is explicit and safe.
- No recursion is used in this test.
- No goto or label-based jumps are used.
- Type conversions are only used for function pointer casting, which is standard and explicit. Reciprocal mode additionally converts returned addresses to ``uint32_t`` through ``uintptr_t`` for pointer-free storage.
- No division operations are present in this test.

.. _interrupt-test:

Interrupt Handling and Execution Test
-------------------------------------

The Interrupt Handling and Execution Test verifies interrupt-matrix routing and ISR delivery for software IRQ sources, and concurrent hardware interrupt delivery via dual timer-group alarms. Two implementations are available based on the safety requirements:

- **Static (Single-Core Walk)**: Default implementation running entirely on the executing core (``bist_interrupt_sw.c``, ``bist_interrupt.c``).
- **Reciprocal (Dual-Core Comparison)**: Available on ESP32-P4 (``bist_interrupt_sw_reciprocal.c``, ``bist_interrupt_reciprocal.c``). Both HP cores run the same walks and cross-validate each other's fixed-layout evidence.

Software Interrupt Source Map Test
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

Static Single-Core Software Interrupt Test
""""""""""""""""""""""""""""""""""""""""""

.. blockdiag::
    :scale: 60%
    :caption: Software Interrupt Source Map Test (Static)
    :align: center

    blockdiag {
        orientation = portrait;
        span_height = 40;
        node_width = 220;
        node_height = 55;
        default_fontsize = 11;

        Start -> Configure -> SrcLoop;
        SrcLoop -> Map [label = "Next"];
        Map -> Enable -> Trigger -> CheckEn;
        CheckEn -> Fail [label = "No"];
        CheckEn -> Teardown [label = "Yes"];
        Teardown -> CheckOk;
        CheckOk -> Fail [label = "No"];
        CheckOk -> SrcLoop [label = "Yes"];
        SrcLoop -> Success [label = "Done"];
        Fail -> End;
        Success -> End;

        Start [label = "Start", shape = roundedbox];
        Configure [label = "Set type/priority\nCPU intr 9"];
        SrcLoop [label = "For each SW source\nCPU_INTR_FROM_CPU_0..3", shape = diamond];
        Map [label = "Route source to\nCPU intr 9"];
        Enable [label = "Enable ISR"];
        Trigger [label = "Trigger interrupt source\nN times"];
        CheckEn [label = "Enable mask\nbit set?", shape = diamond];
        Teardown [label = "Disable and unmap\nCPU intr 9"];
        CheckOk [label = "Mask clear and\nISR count == N?", shape = diamond];
        Fail [label = "Return\nBIST_ESP_INTERRUPT_TEST_ERR"];
        Success [label = "Return BIST_ESP_OK"];
        End [label = "End", shape = roundedbox];
    }

.. blockdiag::
    :scale: 60%
    :caption: Software Interrupt IRQ Callback
    :align: center

    blockdiag {
        orientation = portrait;
        span_height = 40;
        node_width = 220;
        node_height = 55;
        default_fontsize = 11;

        HwAssert -> IrqClear -> IrqCount -> IrqRet;

        HwAssert [label = "IRQ callback", shape = roundedbox];
        IrqClear [label = "Clear interrupt bit"];
        IrqCount [label = "Increment ISR count"];
        IrqRet [label = "Return from ISR", shape = roundedbox];
    }

``bist_interrupt_source_map_test()`` (Static) exercises interrupt-matrix routing and ISR delivery using the four SoC software interrupt sources ``CPU_INTR_FROM_CPU_0`` through ``CPU_INTR_FROM_CPU_3``. These are dedicated software-triggered interrupt sources (not peripheral IRQs): software raises each by writing its ``CPU_INTR_FROM_CPU_n`` register, which asserts that interrupt source into the interrupt matrix. Each source is routed to free CPU interrupt line 9, triggered eight times, then unmapped. The test fails if the enable mask is wrong or the ISR count is not exactly eight. The IRQ callback runs asynchronously when hardware asserts the source; it clears the interrupt request and increments the ISR count used by the test.

Reciprocal Dual-Core Software Interrupt Test (ESP32-P4)
"""""""""""""""""""""""""""""""""""""""""""""""""""""""

For dual-core reciprocal comparison, ESP32-P4 utilizes both HP cores to perform mutual cross-validation:

- Sources ``CPU_INTR_FROM_CPU_0`` through ``CPU_INTR_FROM_CPU_2`` are exercised; ``CPU_INTR_FROM_CPU_3`` is reserved for cross-core IPC wake-up.
- Each core records execution evidence (ISR counts, active enable masks, cleared enable masks, and completion status) into fixed-layout shared memory slots (``bist_interrupt_sw_shared_results[0]`` for Core 0 and ``bist_interrupt_sw_shared_results[1]`` for Core 1).

.. blockdiag::
    :scale: 60%
    :caption: Software Interrupt Walk Job (Per-Core Execution & Evidence Logging)
    :align: center

    blockdiag {
        orientation = portrait;
        span_height = 35;
        node_width = 260;
        node_height = 55;
        default_fontsize = 11;

        Start -> ClearSlot -> SrcLoop;
        SrcLoop -> Route [label = "Next"];
        Route -> Enable -> Trigger -> RecordActive -> Disable -> RecordCleared -> SetBit -> SrcLoop;
        SrcLoop -> Done [label = "Done"];

        Start [label = "bist_interrupt_sw_walk_job(slot)", shape = roundedbox];
        ClearSlot [label = "Clear result slot buffer\nSet status = TEST_ERR"];
        SrcLoop [label = "For each SW source\nsources 0..2", shape = diamond];
        Route [label = "Route source to\nCPU intr 9"];
        Enable [label = "Set handler and\nenable CPU intr 9"];
        Trigger [label = "Trigger source 8 times\n(ISR increments count)"];
        RecordActive [label = "Record enabled_mask_active\nand interrupt_count in slot"];
        Disable [label = "Disable and unmap\nCPU intr 9"];
        RecordCleared [label = "Record enabled_mask_cleared\nin slot"];
        SetBit [label = "Set completion_mask bit\nfor this source"];
        Done [label = "Set slot status = BIST_ESP_OK\nReturn", shape = roundedbox];
    }

.. blockdiag::
    :scale: 60%
    :caption: Software Interrupt Source Map Test (Reciprocal Cross-Validation Protocol)
    :align: center

    blockdiag {
        orientation = portrait;
        span_height = 40;
        node_width = 260;
        node_height = 55;
        default_fontsize = 11;

        Start -> "Core 0: SW Walk" -> "Core 0: Validate Core 0" -> "Core 1: SW Walk" -> "Core 1: Validate Core 1" -> "Core 1: Validate Core 0" -> "Core 0: Validate Core 1" -> Success;
        "Core 0: SW Walk" -> Error [label = "Fail"];
        "Core 0: Validate Core 0" -> Error [label = "Fail"];
        "Core 1: SW Walk" -> Error [label = "Fail"];
        "Core 1: Validate Core 1" -> Error [label = "Fail"];
        "Core 1: Validate Core 0" -> Error [label = "Fail"];
        "Core 0: Validate Core 1" -> Error [label = "Fail"];

        Start [label = "Start\n(Core 0 caller)", shape = roundedbox];
        "Core 0: SW Walk" [label = "Core 0: Map/trigger 3 sources\nWrite results to slot 0"];
        "Core 0: Validate Core 0" [label = "Core 0: Validate slot 0\n(Local check)", shape = diamond];
        "Core 1: SW Walk" [label = "Core 1: Map/trigger 3 sources\nWrite results to slot 1 (IPC)"];
        "Core 1: Validate Core 1" [label = "Core 1: Validate slot 1\n(Remote check via IPC)", shape = diamond];
        "Core 1: Validate Core 0" [label = "Core 1: Validate slot 0\n(Cross-check via IPC)", shape = diamond];
        "Core 0: Validate Core 1" [label = "Core 0: Validate slot 1\n(Cross-check local)", shape = diamond];
        Error [label = "Return\nBIST_ESP_INTERRUPT_TEST_ERR"];
        Success [label = "Return BIST_ESP_OK", shape = roundedbox];
    }

1. **Independent Execution (Core 0)**: Core 0 clears shared slot 0 (``bist_interrupt_sw_shared_results[0]``), maps, triggers, and unmaps software sources ``CPU_INTR_FROM_CPU_0..2``, and records counts and enable masks.
2. **Local Validation (Core 0 on Core 0)**: Core 0 validates slot 0 against expected counts and enable masks.
3. **Remote Execution (Core 1)**: Core 0 synchronously dispatches the walk to HP Core 1 via ``bist_multicore_call()``. Core 1 writes slot 1 (``bist_interrupt_sw_shared_results[1]``).
4. **Remote Validation (Core 1 on Core 1)**: Core 0 dispatches validation of slot 1 to Core 1.
5. **Cross-Validation (Core 1 on Core 0)**: Core 0 dispatches validation of slot 0 to Core 1.
6. **Cross-Validation (Core 0 on Core 1)**: Core 0 validates slot 1 directly.

Each validator requires ``status == BIST_ESP_OK`` and a complete ``completion_mask``, then checks that every ``interrupt_count`` equals eight and that CPU interrupt line 9 is set in ``enabled_mask_active`` and clear in ``enabled_mask_cleared``. Any walk, dispatch, or validation failure returns ``BIST_ESP_INTERRUPT_TEST_ERR``.

Fixed-Layout Result Buffer (Software)
"""""""""""""""""""""""""""""""""""""

The reciprocal software interrupt test exchanges evidence using ``bist_interrupt_sw_result_t`` in statically allocated HP SRAM (``bist_interrupt_sw_shared_results``):

- Exactly 44 bytes per slot (2 slots: Core 0 and Core 1).
- Contains no pointers; counts and masks are stored as ``uint32_t`` values.
- Verified at compile time via ``_Static_assert`` on total structure size and field offsets.
- Contains execution ``status``, a ``completion_mask``, three ``interrupt_count`` entries, and per-source enable masks.

Fault-injection labels are provided at the walk (``bist_interrupt_sw_walk``), after each source trigger loop (``bist_interrupt_source_map_count``), and before each cross-validation (``bist_interrupt_sw_verify_core0_on_core1``, ``bist_interrupt_sw_verify_core1_on_core0``).

Hardware Interrupt Test
^^^^^^^^^^^^^^^^^^^^^^^

Static Single-Core Hardware Interrupt Test
""""""""""""""""""""""""""""""""""""""""""

.. blockdiag::
    :scale: 60%
    :caption: Hardware Interrupt Test (Static)
    :align: center

    blockdiag {
        orientation = portrait;
        span_height = 45;
        node_width = 240;
        node_height = 55;
        default_fontsize = 11;

        Start -> Configure -> Route0 -> Route1 -> Arm -> Poll;
        Poll -> CheckFail;
        CheckFail -> Deinit [label = "Yes"];
        CheckFail -> CheckCounts [label = "No"];
        CheckCounts -> Poll [label = "No"];
        CheckCounts -> Deinit [label = "Yes"];
        Deinit -> CheckResult;
        CheckResult -> Err [label = "Failed"];
        CheckResult -> Ok [label = "Passed"];
        Err -> End;
        Ok -> End;

        Start [label = "Start", shape = roundedbox];
        Configure [label = "Configure TIMG0/TIMG1\n500 us / 1000 us\n(counters stopped)"];
        Route0 [label = "Route TIMG0 to\nCPU intr 9"];
        Route1 [label = "Route TIMG1 to\nCPU intr 10"];
        Arm [label = "Arm both counters\ntogether; clear ISR counts"];
        Poll [label = "Delay 10 us\n(ISR checks 2:1 ratio)"];
        CheckFail [label = "Ratio check failed\nin ISR?", shape = diamond];
        CheckCounts [label = "count1 >= 1000 or\ncount2 >= 1000?", shape = diamond];
        Deinit [label = "Stop timers\nunmap interrupts"];
        CheckResult [label = "hw_interrupt_test_failed?", shape = diamond];
        Err [label = "Return\nBIST_ESP_INTERRUPT_TEST_ERR"];
        Ok [label = "Return BIST_ESP_OK"];
        End [label = "End", shape = roundedbox];
    }

``bist_hardware_interrupt_test()`` (Static) starts GPTimer alarms on TIMG0 (500 µs → CPU interrupt 9) and TIMG1 (1000 µs → CPU interrupt 10). While both ISR counts are below 1000, the ISR path periodically checks that ``|count1 - 2*count2| ≤ 1``. The allowed difference of one count is a tolerance for possible synchronization skew between the two independent timer interrupts. Timers and matrix routes are torn down before returning ``BIST_ESP_OK`` or ``BIST_ESP_INTERRUPT_TEST_ERR``. Requires two timer groups (``TIMG_LL_INST_NUM >= 2``).

Reciprocal Dual-Core Hardware Interrupt Test (ESP32-P4)
"""""""""""""""""""""""""""""""""""""""""""""""""""""""

For dual-core reciprocal comparison, ESP32-P4 runs the hardware timer walk sequentially on each HP core (as TIMG0 and TIMG1 are shared peripherals) and cross-validates evidence:

- Each core independently runs the dual-timer walk, checks that ``|count_1 - 2*count_2| <= 1`` during execution until 1000 interrupts are received, and records final counts into its shared slot.

.. blockdiag::
    :scale: 60%
    :caption: Hardware Interrupt Walk Job (Per-Core Execution & Evidence Logging)
    :align: center

    blockdiag {
        orientation = portrait;
        span_height = 35;
        node_width = 260;
        node_height = 55;
        default_fontsize = 11;

        Start -> ClearSlot -> InitTimers -> Arm -> Poll -> CheckDone;
        CheckDone -> Poll [label = "No"];
        CheckDone -> RecordCounts [label = "Yes"];
        RecordCounts -> Deinit;
        Deinit -> CheckStatus;
        CheckStatus -> Pass [label = "Yes"];
        CheckStatus -> Fail [label = "No"];

        Start [label = "bist_interrupt_hw_walk_job(slot)", shape = roundedbox];
        ClearSlot [label = "Clear result slot buffer\nSet status = TEST_ERR"];
        InitTimers [label = "Route TIMG0/TIMG1 to\nCPU intr 9 and 10"];
        Arm [label = "Arm 500 us / 1000 us timers\nClear ISR counts"];
        Poll [label = "Delay 10 us\n(ISR checks 2:1 ratio)"];
        CheckDone [label = "Ratio failed or\ncount >= 1000?", shape = diamond];
        RecordCounts [label = "Record count_1 and count_2\nin shared slot"];
        Deinit [label = "Stop timers and\nunmap interrupts"];
        CheckStatus [label = "Ratio check passed\nthroughout run?", shape = diamond];
        Pass [label = "Set slot status = BIST_ESP_OK\nReturn", shape = roundedbox];
        Fail [label = "Leave status = TEST_ERR\nReturn", shape = roundedbox];
    }

.. blockdiag::
    :scale: 60%
    :caption: Hardware Interrupt Test (Reciprocal Cross-Validation Protocol)
    :align: center

    blockdiag {
        orientation = portrait;
        span_height = 40;
        node_width = 260;
        node_height = 55;
        default_fontsize = 11;

        Start -> "Core 0: HW Walk" -> "Core 0: Validate Core 0" -> "Core 1: HW Walk" -> "Core 1: Validate Core 1" -> "Core 1: Validate Core 0" -> "Core 0: Validate Core 1" -> Success;
        "Core 0: HW Walk" -> Error [label = "Fail"];
        "Core 0: Validate Core 0" -> Error [label = "Fail"];
        "Core 1: HW Walk" -> Error [label = "Fail"];
        "Core 1: Validate Core 1" -> Error [label = "Fail"];
        "Core 1: Validate Core 0" -> Error [label = "Fail"];
        "Core 0: Validate Core 1" -> Error [label = "Fail"];

        Start [label = "Start\n(Core 0 caller)", shape = roundedbox];
        "Core 0: HW Walk" [label = "Core 0: TIMG0/TIMG1 walk\nWrite results to slot 0"];
        "Core 0: Validate Core 0" [label = "Core 0: Validate slot 0\n(Local check)", shape = diamond];
        "Core 1: HW Walk" [label = "Core 1: TIMG0/TIMG1 walk\nWrite results to slot 1 (IPC)"];
        "Core 1: Validate Core 1" [label = "Core 1: Validate slot 1\n(Remote check via IPC)", shape = diamond];
        "Core 1: Validate Core 0" [label = "Core 1: Validate slot 0\n(Cross-check via IPC)", shape = diamond];
        "Core 0: Validate Core 1" [label = "Core 0: Validate slot 1\n(Cross-check local)", shape = diamond];
        Error [label = "Return\nBIST_ESP_INTERRUPT_TEST_ERR"];
        Success [label = "Return BIST_ESP_OK", shape = roundedbox];
    }

1. **Independent Execution (Core 0)**: Core 0 executes ``bist_interrupt_hw_walk_job()`` on TIMG0/TIMG1, records ISR counts and status into ``bist_interrupt_hw_shared_results[0]``, and deinitializes the timers.
2. **Local Validation (Core 0 on Core 0)**: Core 0 validates slot 0 against expected ratio bounds (``status == BIST_ESP_OK`` and ``|count_1 - 2*count_2| <= 2``).
3. **Remote Execution (Core 1)**: Core 0 synchronously dispatches ``bist_interrupt_hw_walk_job()`` to HP Core 1 via ``bist_multicore_call()``. Core 1 runs the timer walk, records results into ``bist_interrupt_hw_shared_results[1]``, and deinitializes the timers.
4. **Remote Validation (Core 1 on Core 1)**: Core 0 dispatches validation of slot 1 to Core 1.
5. **Cross-Validation (Core 1 on Core 0)**: Core 0 dispatches validation of slot 0 to Core 1.
6. **Cross-Validation (Core 0 on Core 1)**: Core 0 validates slot 1 directly.

Any walk, dispatch, or validation failure returns ``BIST_ESP_INTERRUPT_TEST_ERR``. Exact count values are not compared across cores.

Fixed-Layout Result Buffer (Hardware)
"""""""""""""""""""""""""""""""""""""

The reciprocal hardware interrupt test exchanges evidence using ``bist_interrupt_hw_result_t`` placed in statically allocated HP SRAM (``bist_interrupt_hw_shared_results``):

- Exactly 12 bytes per slot (2 slots: Core 0 and Core 1).
- Contains no pointers; counts and status are stored as ``uint32_t`` values.
- Verified at compile time via ``_Static_assert`` on total structure size and field offsets.
- Contains execution ``status``, ``count_1``, and ``count_2``.

Fault-injection labels are provided at the walk (``bist_interrupt_hw_walk``) and before each cross-validation (``bist_interrupt_hw_verify_core0_on_core1``, ``bist_interrupt_hw_verify_core1_on_core0``).

Module API
^^^^^^^^^^

.. metrics-table:: tests/metrics/build/tests/{IDF_TARGET_PATH_NAME}_metrics.json
   :functions: bist_interrupt_source_map_test, bist_hardware_interrupt_test

.. note::

   Static interrupt test measurements were taken on ESP32-C3 at 160 MHz.
   The hardware interrupt test execution time is dominated by waiting for 1000 timer interrupts.

Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 45 15 40

   * - Source File
     - Version
     - MD5
   * - ``src/bist/core/interrupt/bist_interrupt_sw.c``
     - v1.1.0
     - 3ff1fd697f93435862a902213604a947
   * - ``src/bist/core/interrupt/bist_interrupt.c``
     - v1.1.0
     - cfb8f700c25bd21f8e1420feff585cdd
   * - ``src/bist/core/interrupt/bist_interrupt_sw_reciprocal.c``
     - N/A
     - a07d0e51bed3633d734936c8ddbf47e1
   * - ``src/bist/core/interrupt/bist_interrupt_reciprocal.c``
     - N/A
     - dd2f4b1cb00e82da89642460e1262c59

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- Explicit error handling: any enable-mask, ISR-count, period-ratio, dispatch, or cross-validation failure returns ``BIST_ESP_INTERRUPT_TEST_ERR``.
- Uses ``esp_cpu_intr_*`` and ``esp_rom_route_intr_matrix`` for CPU interrupt control and interrupt-matrix routing; hardware path also uses TIMG HAL/LL (``timer_hal``, ``timer_ll``, ``timg_ll``).
- The public functions remain ``bist_interrupt_source_map_test()`` and ``bist_hardware_interrupt_test()`` (declared in ``bist_interrupt.h``), while ``bist_interrupt_reciprocal.h`` defines the fixed-layout result structures and shared buffers. ``src/bist/cmake/sources_stl.cmake`` selects the static or reciprocal translation units based on ``CONFIG_ESP_BIST_INTERRUPT_TEST_STATIC`` or ``CONFIG_ESP_BIST_INTERRUPT_TEST_RECIPROCAL``.
- The reciprocal implementation depends on ``bist_multicore_call()`` and shared HP SRAM. Only Core 0 initiates dispatch to Core 1. Walks are sequential so shared TIMG peripherals are not owned by both cores at once.
- Static state holds ISR counters and timer contexts; Reciprocal mode additionally uses two fixed-size static result slots with no embedded pointers. No dynamic memory allocation.
- Public APIs have a single entry; early returns are used for error paths. Hardware path always deinitializes timers before exit.
- Branching is limited to setup checks, enable-mask checks, count checks, and the period-ratio check. No deep nesting.
- Only integer comparisons and assignments are used for pass/fail decisions.
- Interrupts are intentionally installed, enabled, and torn down by this test; CPU lines 9 and 10 are used as free test lines.
- Pointers are used for ISR arguments (source register or timer context) and for shared result slots passed to jobs. Usage is explicit and bounded to the test lifetime.
- No recursion is used.
- No goto or label-based jumps are used.
- No division operations are present in the pass/fail logic (ratio check uses multiply-by-two and absolute difference).

.. _clock-test:

Clock Tests
-----------

External 32kHz Crystal
^^^^^^^^^^^^^^^^^^^^^^
.. blockdiag::
    :scale: 50%
    :caption: External 32kHz Crystal Test
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> Register -> Configure -> Init -> InitCheck;
        InitCheck -> Error [label = "No"];
        InitCheck -> Delay [label = "Yes"];
        Delay -> CheckFailed;
        CheckFailed -> Error [label = "Yes"];
        CheckFailed -> Success [label = "No"];

        Start [label = "Start", shape = roundedbox];
        Register [label = "Register XT WDT callback"];
        Configure [label = "Timeout=200 cycles no auto backup"];
        Init [label = "esp_xt_wdt_init"];
        InitCheck [label = "Init OK?", shape = diamond];
        Error [label = "Return BIST_ESP_CLOCK_TEST_ERR"];
        Delay [label = "Wait ~2 ms"];
        CheckFailed [label = "Callback fired?", shape = diamond];
        Success [label = "Return BIST_ESP_OK"];
    }

**External 32kHz Crystal Test:** On SoCs with ``SOC_XT_WDT_SUPPORTED``, uses XT WDT with 200-cycle timeout to detect 32kHz oscillator failure. Waits 2 ms and checks if the callback was triggered (indicating clock failure). If the callback fires during this wait period, it indicates the crystal has failed and the test returns an error. The watchdog is disabled before the function returns, so a later trip cannot interrupt the caller. On SoCs without XT WDT hardware, this test is skipped and returns ``BIST_ESP_OK``.

Main Crystal
^^^^^^^^^^^^
.. blockdiag::
    :scale: 50%
    :caption: Main Crystal Test
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> GetExpected -> CalcRatio -> CheckRatio;
        CheckRatio -> ErrorRatio [label = "Yes"];
        CheckRatio -> CalcXtal [label = "No"];
        CalcXtal -> Deviation -> CheckDev;
        CheckDev -> ErrorDev [label = "Yes"];
        CheckDev -> Success [label = "No"];

        Start [label = "Start", shape = roundedbox];
        GetExpected [label = "rtc_clk_xtal_freq_get()"];
        CalcRatio [label = "rtc_clk_cal()\nCLK_CAL_32K_XTAL 500 cycles"];
        CheckRatio [label = "ratio == 0?", shape = diamond];
        ErrorRatio [label = "Return\nBIST_ESP_CLOCK_TEST_ERR"];
        CalcXtal [label = "xtal_freq\nfrom ratio"];
        Deviation [label = "xtal_deviation_percent()\n|actual-expected|/expected*100"];
        CheckDev [label = "> CONFIG_ESP_BIST\n_CLOCK_PERCENT\n_FREQUENCY_DRIFT?", shape = diamond];
        ErrorDev [label = "Return BIST_ESP_CLOCK_TEST_ERR"];
        Success [label = "Return BIST_ESP_OK"];
    }

Measures the ratio between main XTAL and 32kHz reference clock over 500 cycles, calculates frequency deviation as a percentage, and compares against ``CONFIG_ESP_BIST_CLOCK_PERCENT_FREQUENCY_DRIFT`` (configurable tolerance threshold).

Module API
^^^^^^^^^^

.. only:: esp32c3

   .. list-table::
      :header-rows: 1
      :widths: 30 15 15 20 20

      * - Function name
        - Exec Time
        - Cycles
        - Instruction Count
        - Code size (Bytes)
      * - ``bist_ext_crystal_fail_test``
        - 2.00 ms
        - 320659
        - 320164
        - 128
      * - ``bist_main_crystal_test``
        - 15.29 ms
        - 2446951
        - 2442076
        - 238

.. only:: esp32c5

   .. list-table::
      :header-rows: 1
      :widths: 30 15 15 20 20

      * - Function name
        - Exec Time
        - Cycles
        - Instruction Count
        - Code size (Bytes)
      * - ``bist_ext_crystal_fail_test``
        - 9.11 ms
        - 729167
        - 433486
        - 32
      * - ``bist_main_crystal_test``
        - 15.29 ms
        - 1222976
        - 611711
        - 238

.. only:: esp32c6

   .. list-table::
      :header-rows: 1
      :widths: 30 15 15 20 20

      * - Function name
        - Exec Time
        - Cycles
        - Instruction Count
        - Code size (Bytes)
      * - ``bist_ext_crystal_fail_test``
        - 8.85 ms
        - 1416535
        - 605241
        - 32
      * - ``bist_main_crystal_test``
        - 15.30 ms
        - 2448692
        - 2442672
        - 238

.. only:: esp32c61

   .. list-table::
      :header-rows: 1
      :widths: 30 15 15 20 20

      * - Function name
        - Exec Time
        - Cycles
        - Instruction Count
        - Code size (Bytes)
      * - ``bist_ext_crystal_fail_test``
        - 8.85 ms
        - 1416535
        - 605241
        - 32
      * - ``bist_main_crystal_test``
        - 15.30 ms
        - 2448692
        - 2442672
        - 238

.. only:: esp32h2

   .. list-table::
      :header-rows: 1
      :widths: 30 15 15 20 20

      * - Function name
        - Exec Time
        - Cycles
        - Instruction Count
        - Code size (Bytes)
      * - ``bist_ext_crystal_fail_test``
        - 8.85 ms
        - 849915
        - 371025
        - 32
      * - ``bist_main_crystal_test``
        - 15.29 ms
        - 1468273
        - 1465632
        - 238

.. only:: esp32h4

   .. list-table::
      :header-rows: 1
      :widths: 30 15 15 20 20

      * - Function name
        - Exec Time
        - Cycles
        - Instruction Count
        - Code size (Bytes)
      * - ``bist_ext_crystal_fail_test``
        - 8.85 ms
        - 849915
        - 371025
        - 32
      * - ``bist_main_crystal_test``
        - 15.29 ms
        - 1468273
        - 1465632
        - 238

.. only:: esp32p4

   .. list-table::
      :header-rows: 1
      :widths: 30 15 15 20 20

      * - Function name
        - Exec Time
        - Cycles
        - Instruction Count
        - Code size (Bytes)
      * - ``bist_ext_crystal_fail_test``
        - 9.11 ms
        - 3645472
        - 1168233
        - 32
      * - ``bist_main_crystal_test``
        - 15.28 ms
        - 6112887
        - 3052797
        - 238

Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 30 20 50

   * - Source File
     - Version
     - MD5
   * - ``src/bist/core/clock/bist_clock_fail.c``
     - v1.1.0
     - f82f6e9f77dbb5d5ca162ac694a09a22
   * - ``src/bist/core/clock/include/bist_clock_math.h``
     - v1.1.0
     - 8153c488e300d49914d679ef20fd7b98

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- The clock test uses explicit error handling: if initialization or frequency measurement fails, the function returns an explicit error code. Callback registration is checked, and all error paths are handled.
- The external crystal fail test is conditionally compiled using ``SOC_XT_WDT_SUPPORTED`` from ``soc/soc_caps.h``. On SoCs without this capability, the function returns ``BIST_ESP_OK`` (test skipped).
- This test uses the external crystal watchdog driver (``esp_xt_wdt_*``), RTC clock functions, and linker-defined configuration.
- Uses static variables for test state and callback.
- No dynamic memory is used.
- All configuration is via local variables or linker symbols.
- All functions have a single entry and exit. Early returns are used for error handling.
- Branching is limited to error detection and callback handling. No deep nesting or complex logic.
- Loops are bounded by the number of measurement cycles or wait iterations. All loops are finite and predictable.
- Only integer and floating-point arithmetic for frequency measurement and deviation calculation. The deviation percentage is computed by ``xtal_deviation_percent()`` (``bist_clock_math.h``), a ``static inline`` helper that uses signed subtraction (``(int32_t)actual - (int32_t)expected``) to avoid implementation-defined conversion of an unsigned wrap through ``int``, and returns ``0.0f`` when ``expected == 0``.
- Division is only used for frequency and deviation calculation, and all denominators are checked for zero before use.
- Interrupts are used via the external crystal watchdog callback, which is registered and handled safely.
- Pointers are used for callback registration and configuration structures. All pointer usage is explicit and safe.
- No recursion is used in this test.
- No goto or label-based jumps are used.

.. _windowed-watchdog-operation:

Watchdog Operation Test
-----------------------

Standard WDT
^^^^^^^^^^^^
.. blockdiag::
    :scale: 45%
    :caption: Standard WDT Test
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> Init -> SetupInterrupt -> InitHAL -> Stage0 -> Stage1 -> Enable -> Loop;
        Loop -> FeedCheck;
        FeedCheck -> NoFeed [label = "Yes"];
        FeedCheck -> Feed [label = "No"];
        Feed -> Loop;
        NoFeed -> Timeout;
        Timeout -> ISR -> Clear -> CallCb;
        CallCb -> UserCb [label = "Yes"];
        CallCb -> WaitReset [label = "No"];
        UserCb -> WaitReset;
        WaitReset -> Reset;

        Start [label = "Start", shape = roundedbox];
        Init [label = "wdt_init\ntimeout_us"];
        SetupInterrupt [label = "Setup\nETS_INT_WDT_INUM"];
        InitHAL [label = "wdt_hal_init\nprescaler 40000"];
        Stage0 [label = "STAGE0\ntimeout_us/500\nINT"];
        Stage1 [label = "STAGE1\ntimeout_us/500*2\nRESET"];
        Enable [label = "wdt_hal_enable"];
        Loop [label = "Main loop: wdt_feed"];
        FeedCheck [label = "stop_feed?", shape = diamond];
        NoFeed [label = "Skip feed"];
        Feed [label = "wdt_hal_feed"];
        Timeout [label = "Timeout"];
        ISR [label = "Interrupt"];
        Clear [label = "Clear status"];
        CallCb [label = "callback?", shape = diamond];
        UserCb [label = "Call user callback"];
        WaitReset [label = "Wait reset"];
        Reset [label = "System reset"];
    }

**Standard WDT:** Configured with two stages:

- STAGE0: Interrupt at ``timeout_us / 500`` ticks (where 500 is ``MWDT_DEFAULT_TICKS_PER_US``, the conversion factor from microseconds to watchdog ticks)
- STAGE1: System reset at ``timeout_us / 500 * 2`` ticks (double the STAGE0 timeout)
- Application must call ``wdt_feed()`` periodically within timeout window

Windowed WDT
^^^^^^^^^^^^
.. blockdiag::
    :scale: 50%
    :caption: Windowed WDT Test
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> InitWDT -> InitWin -> CreateTimer -> StartTimer -> Flags -> Loop;
        Loop -> StopCheck;
        StopCheck -> NoFeed [label = "Yes"];
        StopCheck -> WindowCheck [label = "No"];
        WindowCheck -> Underflow [label = "No"];
        WindowCheck -> Feed [label = "Yes"];
        Underflow -> NoFeed;
        Feed -> ResetFlag -> RestartTimer -> Loop;
        NoFeed -> Timeout;
        Timeout -> ISR;

        Start [label = "Start", shape = roundedbox];
        InitWDT [label = "wdt_init\ntimeout_us"];
        InitWin [label = "wdt_init_windowed\nunderflow_timeout_us"];
        CreateTimer [label = "Create ESP\ntimer ISR"];
        StartTimer [label = "Start one-shot\nunderflow_timeout_us"];
        Flags [label = "is_windowed=true\nwindow_open_flag=true"];
        Loop [label = "Main loop: wdt_feed"];
        StopCheck [label = "stop_feed?", shape = diamond];
        NoFeed [label = "Return"];
        WindowCheck [label = "window_open_flag?", shape = diamond];
        Underflow [label = "Log underflow set stop_feed"];
        Feed [label = "wdt_hal_feed"];
        ResetFlag [label = "window_open_flag=false"];
        RestartTimer [label = "Restart timer"];
        Timeout [label = "Overflow timeout"];
        ISR [label = "Interrupt/reset"];
    }

**Windowed WDT:** Adds underflow protection:

- Uses ESP timer to track minimum feed interval (``underflow_timeout_us``)
- ``window_open_flag`` is set to ``true`` after successful init so the first feed is allowed immediately; the timer callback resets it for subsequent windows
- If feed attempted before ``window_open_flag`` is set (too early), sets ``stop_feed=true`` and logs underflow error
- Prevents PC faults (infinite loops, unexpected jumps) from masking as valid operation
- ``wdt_init_windowed()`` commits ``is_windowed = true`` only after every fallible ``esp_timer`` step succeeds. On failure, the timer is deleted and the function returns ``-1`` without leaving ``wdt_feed`` in a poisoned state, so the call can be retried safely.

The windowed WDT behavior is validated by the ``windowed_wdt_test`` application (normal operation within the feed window, underflow detection, consecutive feed cycles). The esp_timer driver (``src/bist/drivers/esp_timer.c``) provides the high-resolution timer used for the underflow window.

Module API
^^^^^^^^^^

- ``bist_wdt_test`` (see :ref:`watchdog-operation-test` for behavior). The first call arms a 10000 µs MWDT timeout and waits 50000 µs, which resets the chip. The second boot checks ``RESET_REASON_CORE_MWDT`` on ESP32-P4 and ``RESET_REASON_CORE_MWDT0`` on the other supported SoCs. That procedure is not a cycle measurement.

``wdt_init_windowed()`` is measured before any feed. The characterization application calls ``wdt_windowed_deinit()`` after the measurement so the underflow timer is not left running.

.. metrics-table:: tests/metrics/build/tests/{IDF_TARGET_PATH_NAME}_metrics.json
   :functions: wdt_init_windowed


Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 30 20 50

   * - Source File
     - Version
     - MD5
   * - ``src/bist/core/wdt/bist_wdt.c``
     - v1.1.0
     - 273bd817f195744625a11304149de6fa

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- The watchdog test checks the reset reason and only proceeds if the reset was not caused by the watchdog. All error paths return explicit error codes.
- This test uses the watchdog driver (``wdt_init``, ``wdt_deinit``) and ROM reset reason functions.
- Uses local variables for configuration and state.
- No dynamic memory is used.
- All configuration is via local variables or linker symbols.
- The main function has a single entry and, under normal conditions, a single exit. Early returns are used for error handling.
- Branching is limited to error detection and reset reason checks. No deep nesting or complex logic.
- Loops are bounded by the timeout and wait period. All loops are finite and predictable.
- Only integer comparisons and assignments are used. No floating-point or complex arithmetic.
- Interrupts are used via the watchdog driver, which is registered and handled safely.
- Pointers are used for configuration and driver calls. All pointer usage is explicit and safe.
- No recursion is used in this test.
- No goto or label-based jumps are used.
- Type conversions are only used for configuration and driver calls, which are explicit and safe.
- No division operations are present in this test.

.. _gpio-plausibility-test:
.. _digital-io-test:

Digital I/O Test
----------------

The Digital I/O test validates GPIO hardware operation and signal integrity:

- **Static (Single-Core Plausibility)**: Tests output drive capability (0 and 1 levels with read-back) and input level plausibility on the executing core.
- **Reciprocal (Dual-Core Comparison)**: Available on dual-core targets (ESP32-P4) using cross-core sampling and mutual verification of digital inputs.

Static GPIO Output Test
^^^^^^^^^^^^^^^^^^^^^^^
.. blockdiag::
    :scale: 100%
    :caption: GPIO Output Test (Static)
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> Validate;
        Validate -> Error [label = "No"];
        Validate -> Reset1 [label = "Yes"];
        Reset1 -> Dir -> Set0 -> Read0 -> Check0;
        Check0 -> Err0 [label = "No"];
        Check0 -> Set1 [label = "Yes"];
        Set1 -> Read1 -> Check1;
        Check1 -> Err1 [label = "No"];
        Check1 -> Reset2 [label = "Yes"];
        Reset2 -> Success;

        Start [label = "Start", shape = roundedbox];
        Validate [label = "GPIO_IS_VALID_GPIO?", shape = diamond];
        Error [label = "Return BIST_ESP_IO_TEST_ERR"];
        Reset1 [label = "gpio_reset_pin"];
        Dir [label = "gpio_set_direction INPUT_OUTPUT"];
        Set0 [label = "gpio_set_level 0"];
        Read0 [label = "gpio_get_level"];
        Check0 [label = "level==0?", shape = diamond];
        Err0 [label = "Return BIST_ESP_IO_TEST_ERR"];
        Set1 [label = "gpio_set_level 1"];
        Read1 [label = "gpio_get_level"];
        Check1 [label = "level==1?", shape = diamond];
        Err1 [label = "Return BIST_ESP_IO_TEST_ERR"];
        Reset2 [label = "gpio_reset_pin"];
        Success [label = "Return BIST_ESP_OK"];
    }

- Validates GPIO pin number with ``GPIO_IS_VALID_GPIO``.
- Resets pin to default state with ``gpio_reset_pin``.
- Configures as input/output with ``gpio_set_direction(gpio_num, GPIO_MODE_INPUT_OUTPUT)``.
- Sets level to 0 and reads back with ``gpio_get_level``.
- Sets level to 1 and reads back.
- Resets pin to default state on exit.
- Returns ``BIST_ESP_IO_TEST_ERR`` on configuration failure or level mismatch.

Static GPIO Input Test
^^^^^^^^^^^^^^^^^^^^^^
.. blockdiag::
    :scale: 50%
    :caption: GPIO Input Test (Static)
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> Validate;
        Validate -> Error [label = "No"];
        Validate -> Reset1 [label = "Yes"];
        Reset1 -> Dir -> Read -> Check;
        Check -> Err [label = "No"];
        Check -> Reset2 [label = "Yes"];
        Reset2 -> Success;

        Start [label = "Start", shape = roundedbox];
        Validate [label = "GPIO_IS_VALID_GPIO?", shape = diamond];
        Error [label = "Return BIST_ESP_IO_TEST_ERR"];
        Reset1 [label = "gpio_reset_pin"];
        Dir [label = "gpio_set_direction INPUT"];
        Read [label = "gpio_get_level"];
        Check [label = "level == expected_level?", shape = diamond];
        Err [label = "Return BIST_ESP_IO_TEST_ERR"];
        Reset2 [label = "gpio_reset_pin"];
        Success [label = "Return BIST_ESP_OK"];
    }

- Validates GPIO pin number.
- Resets pin to default state.
- Configures as input with ``gpio_set_direction(gpio_num, GPIO_MODE_INPUT)``.
- Reads level with ``gpio_get_level`` and compares against ``expected_level``.
- Resets pin on exit.
- Returns ``BIST_ESP_IO_TEST_ERR`` if sampled level differs from expected.

Reciprocal Dual-Core GPIO Input Test (ESP32-P4)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
.. blockdiag::
    :scale: 50%
    :caption: GPIO Input Test (Reciprocal)
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> "Core 0: Sample Input" -> "Core 1: Sample Input" -> "Core 1: Validate Both" -> "Core 0: Validate Both" -> Success;
        "Core 0: Sample Input" -> Error [label = "Fail"];
        "Core 1: Sample Input" -> Error [label = "Fail"];
        "Core 1: Validate Both" -> Error [label = "Fail"];
        "Core 0: Validate Both" -> Error [label = "Fail"];

        Start [label = "Start\n(Core 0 caller)", shape = roundedbox];
        "Core 0: Sample Input" [label = "Core 0: Sample pin\nWrite to slot 0"];
        "Core 1: Sample Input" [label = "Core 1: Sample pin\nWrite to slot 1 (IPC)"];
        "Core 1: Validate Both" [label = "Core 1:\nValidate slots 0 & 1 (IPC)", shape = diamond];
        "Core 0: Validate Both" [label = "Core 0:\nValidate slots 0 & 1", shape = diamond];
        Error [label = "Return\nBIST_ESP_IO_TEST_ERR"];
        Success [label = "Write *level\nReturn BIST_ESP_OK"];
    }

``bist_gpio_read_reciprocal()`` samples one input pin on both HP cores and compares the evidence:

1. **Local Sample (Core 0)**: Core 0 reads the pin level via ``gpio_get_level()`` into shared SRAM slot 0.
2. **Remote Sample (Core 1)**: Core 0 dispatches sampling of the same pin to HP Core 1 into shared SRAM slot 1.
3. **Remote Cross-Validation (Core 1)**: Core 0 dispatches verification to Core 1, which verifies that both slots completed, levels are valid (0 or 1), and levels are equal.
4. **Local Cross-Validation (Core 0)**: Core 0 runs the same verification locally. On success, Core 0's level is written through the caller's ``level`` pointer. A failing return leaves that pointer unchanged.

The runtime reciprocal test is non-invasive: it only reads the pin and does not reset it, change its direction, or drive a level.

Fixed-Layout Result Buffer
^^^^^^^^^^^^^^^^^^^^^^^^^^

The reciprocal test exchanges evidence using a fixed-layout structure (``bist_gpio_input_result_t``) in statically allocated HP SRAM (``bist_gpio_input_shared_results``):

- Exactly 8 bytes per slot (2 slots: Core 0 and Core 1).
- Contains no pointers, verified at compile time with ``_Static_assert`` on total structure size and field offsets.
- Contains execution ``status`` (preset to ``BIST_ESP_IO_TEST_ERR`` before reading) and sampled ``level`` (``int``, 0 or 1).

Module API
^^^^^^^^^^

.. metrics-table:: tests/metrics/build/tests/{IDF_TARGET_PATH_NAME}_metrics.json
   :functions: bist_gpio_output_test, bist_gpio_input_test, bist_gpio_read_reciprocal

Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 30 20 50

   * - Source File
     - Version
     - MD5
   * - ``src/bist/core/io/bist_gpio.c``
     - v1.1.0
     - d525e03929c18f45d4a13bffd1c304d0
   * - ``src/bist/core/io/bist_gpio_reciprocal.c``
     - N/A
     - 08c0ecbdb07622d2882ab9e7adb0925d

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- All GPIO test functions check input parameters with ``GPIO_IS_VALID_GPIO`` and return explicit error codes on failure.
- Static tests configure and restore GPIO pins using the GPIO driver (``gpio_set_direction``, ``gpio_set_level``, ``gpio_get_level``, ``gpio_reset_pin``).
- The reciprocal test only reads pin levels via ``gpio_get_level`` without modifying pin configuration.
- Reciprocal evidence is stored in statically allocated shared HP SRAM with compile-time layout assertions.
- Cross-core dispatch uses ``bist_multicore_call()``; only Core 0 initiates dispatch.
- No dynamic memory allocation is used.
- All functions have a single entry and exit. Early returns handle error conditions.
- Branching is limited to parameter and level checks without deep nesting.
- No loops exist in the reciprocal sample or verification functions.
- Only integer comparisons and assignments are used.
- No interrupts are manipulated by these tests.

.. _adc-plausibility-test:
.. _analog-io-test:

Analog I/O Test
---------------

The Analog I/O test validates ADC peripheral configuration, conversion paths, and reading plausibility. Two implementations are available based on the safety requirements, and ``CONFIG_ESP_BIST_ADC_TEST_TYPE`` selects one implementation:

- **Static (Single-Core Plausibility)**: Default implementation running on the executing core (``bist_adc.c``). Tests internal pull-down, pull-up, and VREF biasing against expected reference levels.
- **Reciprocal (Dual-Core Comparison)**: Available on dual-core targets such as ESP32-P4 (``bist_adc_reciprocal.c``). Samples one configured analog input channel on both HP cores and cross-validates the fixed-layout evidence.

Static ADC Low Level Test
^^^^^^^^^^^^^^^^^^^^^^^^^
.. blockdiag::
    :scale: 80%
    :caption: ADC Low Level Test (Static)
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> NewUnit;
        NewUnit -> Error [label = "Fail"];
        NewUnit -> Config [label = "OK"];
        Config -> Error [label = "Fail"];
        Config -> PullDown [label = "OK"];
        PullDown -> Error [label = "Fail"];
        PullDown -> Delay -> Read;
        Read -> Error [label = "Fail"];
        Read -> Check;
        Check -> Error [label = "out of range"];
        Check -> Cleanup [label = "OK"];
        Cleanup -> Success;

        Start [label = "Start", shape = roundedbox];
        NewUnit [label = "adc_oneshot_new_unit"];
        Config [label = "adc_oneshot_config_channel\nATTEN_DB_12"];
        PullDown [label = "gpio_set_pull_mode PULLDOWN_ONLY"];
        Delay [label = "ets_delay_us 10000"];
        Read [label = "adc_oneshot_read"];
        Check [label = "raw in low range?", shape = diamond];
        Cleanup [label = "gpio_reset_pin\nadc_oneshot_del_unit"];
        Error [label = "Return BIST_ESP_ADC_TEST_ERR"];
        Success [label = "Return BIST_ESP_OK"];
    }

- Creates ADC oneshot unit with ``adc_oneshot_new_unit``.
- Configures channel with 12 dB attenuation and default bitwidth.
- Maps ADC channel to GPIO and enables internal pull-down with ``gpio_set_pull_mode``.
- Waits 10 ms for the pin to settle.
- Reads raw ADC value with ``adc_oneshot_read``.
- Verifies raw value is within tolerance of the SoC-specific low reference (``BIST_ADC_LOW_VAL``).
- Resets GPIO and deletes ADC unit on completion or error.

Static ADC High Level Test
^^^^^^^^^^^^^^^^^^^^^^^^^^
.. blockdiag::
    :scale: 80%
    :caption: ADC High Level Test (Static)
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> NewUnit;
        NewUnit -> Error [label = "Fail"];
        NewUnit -> Config [label = "OK"];
        Config -> Error [label = "Fail"];
        Config -> PullUp [label = "OK"];
        PullUp -> Error [label = "Fail"];
        PullUp -> Delay -> Read;
        Read -> Error [label = "Fail"];
        Read -> Check;
        Check -> Error [label = "raw too low"];
        Check -> Cleanup [label = "OK"];
        Cleanup -> Success;

        Start [label = "Start", shape = roundedbox];
        NewUnit [label = "adc_oneshot_new_unit"];
        Config [label = "adc_oneshot_config_channel\nATTEN_DB_12"];
        PullUp [label = "gpio_set_pull_mode PULLUP_ONLY"];
        Delay [label = "ets_delay_us 10000"];
        Read [label = "adc_oneshot_read"];
        Check [label = "raw >= high - tolerance?", shape = diamond];
        Cleanup [label = "gpio_reset_pin\nadc_oneshot_del_unit"];
        Error [label = "Return BIST_ESP_ADC_TEST_ERR"];
        Success [label = "Return BIST_ESP_OK"];
    }

- Creates and configures ADC oneshot unit with 12 dB attenuation and default bitwidth.
- Maps ADC channel to GPIO and enables internal pull-up with ``gpio_set_pull_mode``.
- Waits 10 ms for the pin to settle.
- Reads raw ADC value with ``adc_oneshot_read``.
- Verifies raw value is within ``CONFIG_ESP_BIST_ADC_PERCENT_DEVIATION`` tolerance of the SoC-specific high reference (``BIST_ADC_HIGH_VAL``).
- Resets GPIO and deletes ADC unit on completion or error.

Static ADC Reference Test (ESP32-C3 only)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
.. blockdiag::
    :scale: 80%
    :caption: ADC Reference Test (ESP32-C3)
    :align: center

    blockdiag {
        orientation = portrait;
        Start -> Validate;
        Validate -> Error [label = "No"];
        Validate -> NewUnit [label = "Yes"];
        NewUnit -> Error [label = "Fail"];
        NewUnit -> Config [label = "OK"];
        Config -> Error [label = "Fail"];
        Config -> Vref [label = "OK"];
        Vref -> Delay -> Read;
        Read -> Error [label = "Fail"];
        Read -> Check;
        Check -> Error [label = "out of range"];
        Check -> Cleanup [label = "OK"];
        Cleanup -> Success;

        Start [label = "Start", shape = roundedbox];
        Validate [label = "valid unit/channel?", shape = diamond];
        NewUnit [label = "adc_oneshot_new_unit"];
        Config [label = "adc_oneshot_config_channel\nATTEN_DB_12"];
        Vref [label = "adc_ll_vref_output enable"];
        Delay [label = "ets_delay_us 10000"];
        Read [label = "adc_oneshot_read"];
        Check [label = "raw in reference range?", shape = diamond];
        Cleanup [label = "gpio_reset_pin\nadc_oneshot_del_unit"];
        Error [label = "Return BIST_ESP_ADC_TEST_ERR"];
        Success [label = "Return BIST_ESP_OK"];
    }

- Validates ADC unit and channel parameters.
- Creates and configures ADC oneshot unit.
- Enables internal VREF output with ``adc_ll_vref_output`` to bias the pin near mid-scale.
- Waits 10 ms, reads raw value, and verifies it is within ``CONFIG_ESP_BIST_ADC_PERCENT_DEVIATION`` tolerance of ``BIST_ADC_REFERENCE`` (1500).
- Detects stuck-at-low or stuck-at-high faults that pass the pull-up/pull-down tests alone.
- Resets GPIO and deletes ADC unit on completion or error.

Reciprocal Dual-Core ADC Input Test (ESP32-P4)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
.. blockdiag::
    :scale: 80%
    :caption: ADC Input Test (Reciprocal)
    :align: center

    blockdiag {
        orientation = portrait;
        default_fontsize = 16;
        node_width = 350;
        node_height = 80;
        span_width = 100;
        span_height = 54;

        Start -> CheckArgs [thick];
        CheckArgs -> Sample0 [label = "Yes", fontsize = 16, thick];
        Sample0 -> Sample1 [thick];
        Sample1 -> Verify1 [thick];
        Verify1 -> Verify0 [thick];
        Verify0 -> Success [label = "Pass", fontsize = 16, thick];

        CheckArgs -> Error [thick];
        Sample0 -> Error [thick];
        Sample1 -> Error [thick];
        Verify1 -> Error [thick];
        Verify0 -> Error [label = "Fail", fontsize = 16, thick];

        Start [label = "bist_adc_read_reciprocal()\n(HP Core 0 caller)", shape = roundedbox, width = 370];
        CheckArgs [label = "Valid raw pointer,\nhandle & channel?", shape = diamond, width = 340, height = 124];
        Sample0 [label = "1. Core 0 Sample\nadc_oneshot_read() -> slot 0"];
        Sample1 [label = "2. Core 1 Sample (IPC)\nadc_oneshot_read() -> slot 1"];
        Verify1 [label = "3. Core 1 Cross-Check (IPC)\n|raw0 - raw1| <= tolerance"];
        Verify0 [label = "4. Core 0 Cross-Check (Local)\n|raw0 - raw1| <= tolerance"];
        Success [label = "Write *raw\nReturn BIST_ESP_OK", shape = roundedbox, height = 68];
        Error [label = "Return\nBIST_ESP_ADC_TEST_ERR", shape = roundedbox, width = 310, height = 78];
    }

``bist_adc_read_reciprocal()`` samples one configured analog input channel on both HP cores and cross-validates the evidence:

1. **Local Sample (Core 0)**: Core 0 reads the configured ADC channel via ``adc_oneshot_read()`` into shared SRAM slot 0 (``bist_adc_input_shared_results[0]``).
2. **Remote Sample (Core 1)**: Core 0 synchronously dispatches sampling of the same channel to HP Core 1 via ``bist_multicore_call()`` into shared SRAM slot 1 (``bist_adc_input_shared_results[1]``).
3. **Remote Cross-Validation (Core 1)**: Core 0 dispatches verification to Core 1 via ``bist_multicore_call()``, which verifies that both slots completed with ``BIST_ESP_OK`` and that the raw conversion values agree within ``CONFIG_ESP_BIST_ADC_PERCENT_DEVIATION`` tolerance of full scale.
4. **Local Cross-Validation (Core 0)**: Core 0 runs the same verification locally. On success, Core 0's raw sample is written through the caller's ``raw`` pointer. A NULL ``raw`` returns ``BIST_ESP_ADC_TEST_ERR``. Any other call sets ``*raw`` to 0 first, and a later failure leaves it at 0.

The runtime reciprocal test is non-invasive: it only reads the channel via ``adc_oneshot_read()`` on the caller's pre-configured oneshot unit and does not reconfigure pulls, change attenuation, or reset the pin.

Fixed-Layout Result Buffer
^^^^^^^^^^^^^^^^^^^^^^^^^^

The reciprocal test exchanges evidence using a fixed-layout structure (``bist_adc_input_result_t``) in statically allocated HP SRAM (``bist_adc_input_shared_results``):

- Exactly 8 bytes per slot (2 slots: Core 0 and Core 1).
- Contains no pointers, verified at compile time with ``_Static_assert`` on total structure size and field offsets.
- Contains execution ``status`` (preset to ``BIST_ESP_ADC_TEST_ERR`` before reading) and sampled ``raw`` conversion value.

Fault-injection labels are provided at sampling (``bist_adc_input_sample``) and before each cross-validation (``bist_adc_input_verify_core0_on_core1``, ``bist_adc_input_verify_core1_on_core0``).

Module API
^^^^^^^^^^

.. metrics-table:: tests/metrics/build/tests/{IDF_TARGET_PATH_NAME}_metrics.json
   :functions: bist_adc_low_level_test, bist_adc_high_level_test, bist_adc_reference_test, bist_adc_read_reciprocal

Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 30 20 50

   * - Source File
     - Version
     - MD5
   * - ``src/bist/core/io/bist_adc.c``
     - v1.1.0
     - e90ca3294486e9d141d2daa0661abe45
   * - ``src/bist/core/io/bist_adc_reciprocal.c``
     - N/A
     - 8668ece03776a665d56909954e39389c

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- Returns ``BIST_ESP_ADC_TEST_ERR`` on invalid parameters, driver setup failure, multicore dispatch failure, incomplete sampling, or out-of-tolerance readings.
- ``bist_adc.h`` declares the static plausibility tests (``bist_adc_low_level_test()``, ``bist_adc_high_level_test()``, and on ESP32-C3 ``bist_adc_reference_test()``), while ``bist_adc_reciprocal.h`` declares ``bist_adc_read_reciprocal()`` and the fixed-layout result structure. ``src/bist/cmake/sources_stl.cmake`` selects ``bist_adc.c`` or ``bist_adc_reciprocal.c`` based on ``CONFIG_ESP_BIST_ADC_TEST_STATIC`` or ``CONFIG_ESP_BIST_ADC_TEST_RECIPROCAL``.
- Static tests configure and restore ADC channels using the oneshot driver (``adc_oneshot_new_unit``, ``adc_oneshot_config_channel``, ``adc_oneshot_read``, ``adc_oneshot_del_unit``), GPIO pull configuration (``gpio_set_pull_mode``, ``gpio_reset_pin``), and on ESP32-C3 the low-level VREF output (``adc_ll_vref_output``), with a fixed 10 ms settling delay before reading.
- Reciprocal mode reads conversion values via ``adc_oneshot_read()`` without modifying unit, channel, or pin configuration.
- Reciprocal mode depends on ``bist_multicore_call()`` and two fixed-layout static result slots in shared HP SRAM with no embedded pointers, verified with compile-time layout assertions. Only Core 0 initiates dispatch to Core 1.
- No dynamic memory allocation is used.
- All functions have a single entry and use early returns for error handling (with a centralized ``cleanup`` label in the static plausibility tests).
- Branching is limited to parameter, dispatch, and reading checks without deep nesting.
- No loops or recursion exist in the static or reciprocal ADC test functions.
- Only integer comparisons, assignments, and integer tolerance arithmetic derived from ``CONFIG_ESP_BIST_ADC_PERCENT_DEVIATION`` (division by bounded constant 100) are used.
- In static mode, no interrupts are used or manipulated; in reciprocal mode, Core 1 idle wake-up uses a dedicated cross-core software interrupt.

Performance Metrics Collection
------------------------------

Overview
^^^^^^^^

The BIST library provides a macro-based API for collecting performance metrics using the custom RISC-V Performance Counter CSRs. These custom CSRs have been implemented in the address space reserved by RISC-V standard for custom use. This utility enables measurement of various microarchitectural events during BIST test execution, including CPU cycles, instruction counts, and hardware hazards.

The metrics collection is designed for low-overhead instrumentation of BIST routines.

Hardware Basis
^^^^^^^^^^^^^^

The metrics system leverages three RISC-V Performance Monitor CSRs on targets with ``SOC_CPU_HAS_CSR_PC`` (ESP32-C3, ESP32-C6, ESP32-H2):

- **PCER:** Performance Counter Event Register - Selects which event to monitor (only one event at a time)
- **PCMR:** Performance Counter Mode Register - Enables the counter and selects saturation behavior
- **PCCR:** Performance Counter Count Register - Holds the counter value

ESP32-C5, ESP32-C61, ESP32-P4, and ESP32-H4 do not implement these custom CSRs (``0x7e1`` is ``mexstatus`` on those chips). On those targets the macros snapshot the standard RISC-V ``cycle`` and ``instret`` counters instead.

Event Modes
^^^^^^^^^^^

The following microarchitectural events can be monitored:

.. list-table::
   :header-rows: 1
   :widths: 30 40 10

   * - Event Mode
     - Description
     - Enum Value
   * - ``BIST_METRICS_MODE_CYCLE``
     - Count CPU cycles (Cycle count does not increment during WFI mode)
     - 0
   * - ``BIST_METRICS_MODE_INST``
     - Count Instructions
     - 1
   * - ``BIST_METRICS_MODE_LD_HAZARDS``
     - Count Load Hazards
     - 2
   * - ``BIST_METRICS_MODE_JMP_HAZARDS``
     - Count Jump Hazards
     - 3
   * - ``BIST_METRICS_MODE_IDLE``
     - Count Idle cycles
     - 4
   * - ``BIST_METRICS_MODE_LOAD``
     - Count Load instructions
     - 5
   * - ``BIST_METRICS_MODE_STORE``
     - Count Store instructions
     - 6
   * - ``BIST_METRICS_MODE_JMP_UNCOND``
     - Count Unconditional jumps
     - 7
   * - ``BIST_METRICS_MODE_BRANCH``
     - Count Branches
     - 8
   * - ``BIST_METRICS_MODE_BRANCH_TAKEN``
     - Count Branches taken
     - 9
   * - ``BIST_METRICS_MODE_INST_COMP``
     - Count Compressed instructions
     - 10

Implementation
^^^^^^^^^^^^^^

The metrics collection API uses four macros that work together to measure code sections:

1. **BIST_METRICS_INIT(mode_)** - Configure the Performance Counter for the target event and reset counter to zero
2. **BIST_METRICS_BEGIN(metrics_)** - Capture starting counter value
3. **BIST_METRICS_END(metrics_)** - Capture ending counter value
4. **BIST_METRICS_PRINT(name_, metrics_)** - Output results to console in CI-parseable format

Data Structure
^^^^^^^^^^^^^^

Measurements are stored in the ``bist_metrics_t`` structure:

- ``start_value``: Counter value at measurement start
- ``end_value``: Counter value at measurement end
- ``valid``: Boolean flag indicating whether a complete measurement was captured

Usage Pattern
^^^^^^^^^^^^^

The typical usage sequence is:

.. code-block:: c

    // 1. Initialize PMU for the event to measure
    BIST_METRICS_INIT(BIST_METRICS_MODE_CYCLE);

    // 2. Create metrics structure
    bist_metrics_t my_metrics;

    // 3. Start collection
    BIST_METRICS_BEGIN(my_metrics);

    // ... code to be measured ...

    // 4. Stop collection
    BIST_METRICS_END(my_metrics);

    // 5. Print results
    BIST_METRICS_PRINT("test_name", my_metrics);

Output Format
^^^^^^^^^^^^^

The ``BIST_METRICS_PRINT`` macro outputs results in a CI-parseable format:

.. code-block:: text

    METRICS: test_name Mode: 0 delta=12345

Where:

- ``test_name`` is the label provided to the macro (or "test" if NULL)
- ``Mode`` is the numeric event mode (0-10)
- ``delta`` is the count of measured events (end_value - start_value)

If metrics are invalid (incomplete measurement), a warning is logged instead.

Design Considerations
^^^^^^^^^^^^^^^^^^^^^

- **Non-intrusive:** Minimal overhead; CSR reads/writes do not significantly impact measured code
- **Single Event at a Time:** Only one microarchitectural event can be monitored per initialization
- **Limited events without CSR_PC:** On ESP32-C5/C61/P4/H4, only ``BIST_METRICS_MODE_CYCLE`` and ``BIST_METRICS_MODE_INST`` are measured. Other modes leave ``valid`` false and print a warning.
- **Counter Overflow:** Counters are 32-bit; overflow is not handled and will cause measurement inaccuracy for very long code sections
- **No Dynamic Memory:** Uses stack-allocated structures only
- **Macro-based:** Inline implementation avoids function call overhead
- **CI Integration:** Output format is designed for easy parsing by continuous integration tools

Source Files
^^^^^^^^^^^^

.. list-table:: Source Files
   :header-rows: 1
   :widths: 30 20 50

   * - Source File
     - Version
     - MD5
   * - ``src/bist/include/bist_metrics.h``
     - v1.1.0
     - 594f60c411bbc561e49ce424dc321cab

Coding and Interfaces
^^^^^^^^^^^^^^^^^^^^^

- The metrics API is purely macro-based with no function calls, minimizing measurement overhead
- CSR access is performed via ``RV_READ_CSR`` and ``RV_WRITE_CSR`` helpers from ``riscv/csr.h``
- Logging is performed via ``ESP_LOGI`` for success and ``ESP_LOGW`` for warnings
- The delta calculation (end_value - start_value) is performed by the print macro
- All operations are statically bounded with no loops or dynamic behavior
- No pointers are dereferenced in the metrics API itself
- Bitwise operations are used only to extract the mode from PCER
- The implementation uses only inline code; no recursion or external function calls (except logging)
- Type conversions are limited to uint32_t arithmetic and logging parameter formatting

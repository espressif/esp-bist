.. _host-diagnostics:

Host Diagnostics
================

**Status:** Architecture and implementation overview (not a certified safety claim)

.. _hd-overview:

Overview and Scope
------------------

ESP-BIST provides a Software Test Library (STL) of Class-B-style diagnostics
(March RAM, flash CRC, CPU register, CSR, stack, clock, watchdog, GPIO, ADC).
On SoCs with a low-power RISC-V core (ESP32-C5, ESP32-C6, ESP32-P4) the
library can run on the LP-CPU as a **safety companion** that self-tests and
then supervises the main application running on the HP-CPU under a QM
(Quality Management) host OS (ESP-IDF, Zephyr).

**Host Diagnostics** is the feature that turns this one-way observer model into
a bidirectional supervision architecture. It adds:

- A **Host Diagnostic Agent (HDA)** on the HP side that auto-starts when the LP
  companion is present, answers Q&A challenges, and executes companion-triggered
  host audits that are enabled in the catalog.
- A shared **supervision protocol** with typed messages, sequence numbers,
  timeouts, and stale-frame rejection.
- **Companion-owned safe-state policy**: the LP companion judges every answer
  and audit result, and forces safe state (stops feeding the LP WDT, which
  resets the system) when the host fails.

.. note::

   Host Diagnostics is **not** a Safety OS. In industry that term means a
   *certified kernel*. The agent is a thin
   collaboration component supervised by the companion.

   The on-die LP core is a valid **software supervisor** but is **not** a fully
   independent safety channel. Shared die, supply, reset, and clock domains
   create common-cause risk that an external Q&A watchdog / PMIC addresses when
   stronger independence claims are required. See :ref:`hd-independence`.

.. _hd-rationale:

Rationale
---------

A self-test library that only proves the *supervisor* is healthy is not
sufficient: a stuck, corrupted, or mis-executing host can still drive hazardous
outputs while the companion has no way to detect or react. Host Diagnostics
gives the companion a bidirectional audit channel so it can continuously
verify that the host is alive, executing the expected code path, and producing
correct computational results.

The companion issues timed Q&A challenges that the host must answer with a
keyed CRC within a configurable window, proving liveness and computational
integrity in every supervision cycle. The same channel carries a catalog of
companion-triggered diagnostics (RAM March on HP DRAM, host image CRC,
CPU/CSR checks, and more -- see :ref:`hd-audit-catalog`) so the
companion can systematically cover the host fault space. If any answer is
wrong, late, or missing, the companion forces safe state without host
cooperation.

.. _hd-independence:

Independence of the On-Die LP Companion
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

The LP companion schedules host audits, judges results, and owns safe-state
policy. That does not make the on-die LP a fully independent safety channel.
Independence is the same physical problem across standards:

.. list-table:: Independent channel vs on-die LP companion
   :header-rows: 1
   :widths: 30 35 35

   * - Property
     - Independent channel / external monitor
     - On-die LP companion (ESP32-C5/C6/P4)
   * - Power / supply
     - Often separate rail or supervised supply
     - Same chip; often shared supply domains
   * - Reset
     - Independent reset path
     - Shared die / chip-level reset coupling
   * - Clock
     - Independent clock supervision
     - Limited independent clock story vs HP
   * - Fault containment
     - HP hang/corruption cannot disable the monitor
     - Shared silicon, buses, and often shared power/debug events
   * - Safe-state actuation
     - Can cut power or hold outputs even if main CPU is dead
     - May still depend on chip-level resources
   * - Safety-case expectation
     - Explicit channel separation arguments (ASIL decomposition, HFT)
     - Harder to claim full independence without extra hardware

**What Host Diagnostics can claim architecturally:**

- LP is the software supervisor of the QM host.
- Companion BIST plus host audits plus companion-owned judgment improve
  diagnostic coverage of the HP OS path.
- Domain roles (companion decides; host collaborates) still apply.

**What must not be claimed without additional hardware and analysis:**

- That LP-on-die alone equals an automotive safety island or a fully
  independent industrial safety channel.
- That LP supervision alone provides the same independence as an external Q&A
  watchdog IC / PMIC or a separate safety MCU.

When a product needs stronger independence, add an external Q&A watchdog /
PMIC above the on-die companion. The LP remains useful for fine-grained host
audits; the external monitor covers common-cause and chip-level failures the LP
cannot independently survive.

.. _hd-terminology:

Terminology
-----------

.. list-table::
   :header-rows: 1
   :widths: 30 70

   * - Term
     - Definition
   * - Safety companion
     - LP-CPU (or external MCU) that supervises the host, schedules diagnostics,
       and owns safe-state policy
   * - QM host OS
     - Main OS on HP (ESP-IDF / Zephyr); not ASIL/SIL-rated by itself;
       treated as a supervised collaborator
   * - Host Diagnostic Agent (HDA)
     - HP-side collaboration component that auto-enables with LP BIST, answers
       challenges, and runs triggered diagnostics
   * - Host audit
     - Temporal and logical proof that the host is alive and executing expected
       code (Q&A, checkpoints, memory/CPU diagnostics)
   * - Companion BIST
     - Companion runs Class-B tests on its own resources (LP CPU, LP RAM, LP
       image, LP WDT)
   * - FTTI
     - Fault Tolerant Time Interval; maximum allowed time from fault occurrence
       to reaching safe state
   * - FFI
     - Freedom From Interference; host faults must not corrupt companion state
       or the HP-LP protocol
   * - Safe state
     - Product-defined fail-safe reaction (reset, de-energize outputs, hold
       critical GPIOs, etc.)
   * - Supervised entity
     - Host software under checkpoint / Q&A supervision

.. _hd-domain-roles:

Domain Roles and Trust Model
-----------------------------

Two domains at different trust levels. The companion owns the safety decision;
the host runs the product and only collaborates.

.. blockdiag::
   :scale: 100%
   :caption: Host Diagnostics Domain Roles
   :align: center

   blockdiag {
       "LP BIST" -> "Host Supervisor";
       "Host Supervisor" -> "Safe State Owner";
       "Application" -> "Host Agent";
       "Host Agent" -> "Diagnostic Hooks";
       "Host Supervisor" -> "Host Agent" [label = "challenge / audit"];
       "Diagnostic Hooks" -> "Host Supervisor" [label = "answers / results"];

       "LP BIST" [shape = roundedbox];
       "Host Supervisor" [shape = box];
       "Safe State Owner" [shape = box];
       "Application" [shape = roundedbox];
       "Host Agent" [shape = box];
       "Diagnostic Hooks" [shape = box];

       group {
           label = "Safety Companion (LP)";
           "LP BIST"; "Host Supervisor"; "Safe State Owner";
       }
       group {
           label = "QM Host OS (HP)";
           "Application"; "Host Agent"; "Diagnostic Hooks";
       }
   }

Companion Responsibilities (LP)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. list-table::
   :header-rows: 1
   :widths: 25 75

   * - Role
     - Responsibility
   * - BIST
     - Run Class-B tests on itself (LP CPU regs/CSR, LP RAM March, LP image
       CRC, LP WDT). Establishes "can I trust the supervisor?"
   * - Host supervision
     - Issue challenges/checkpoints; schedule host audits; check answers and
       reports
   * - Diagnostic schedule
     - Post-boot then periodic runtime cadence sized to the FTTI budget
   * - Safe-state policy
     - On wrong/late answer, failed host diagnostic, or failed companion BIST: force
       safe state. Host must not own this decision
   * - Protocol authority
     - Sequence numbers, timeouts, message validity; reject malformed host
       replies

Host Responsibilities (HP)
^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. list-table::
   :header-rows: 1
   :widths: 25 75

   * - Role
     - Responsibility
   * - Application
     - Product features (connectivity, UI, control loops, etc.)
   * - Host agent
     - Auto-start when LP companion is present; answer challenges inside the
       window; no manual user intervention
   * - Diagnostic collaboration
     - On companion trigger: quiesce as needed, execute the requested
       diagnostic, report results for companion judgment
   * - Reporting only
     - May log PASS/FAIL for tests; must **not** self-declare global safety or
       suppress companion safe-state

Critical Software Placement
^^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. list-table::
   :header-rows: 1
   :widths: 30 70

   * - Placement
     - What belongs there
   * - Must run on companion
     - Supervision, audit schedule, WDT/safe-state, and any function that must
       work when HP is broken
   * - May run on host
     - Normal application, including safety-related logic that is supervised
       (checkpoints / Q&A) rather than trusted alone
   * - Companion or dual-channel
     - Any function with a hard integrity claim that a crashed QM OS must not be
       able to violate alone

.. _hd-architecture:

Architecture
------------

Layering
^^^^^^^^

.. blockdiag::
   :scale: 100%
   :caption: Host Diagnostics Layers
   :align: center

   blockdiag {
       "Companion BIST" -> "Q&A Issuer";
       "Q&A Issuer" -> "Protocol";
       "Diagnostic Scheduler" -> "Protocol";
       "Protocol" -> "Host Agent";
       "Host Agent" -> "Quiesce / Exclude";
       "Quiesce / Exclude" -> "ESP-IDF";
       "Quiesce / Exclude" -> "Zephyr";
       "Q&A Issuer" -> "LP WDT / Safe State";
       "Diagnostic Scheduler" -> "LP WDT / Safe State";

       "Companion BIST" [shape = roundedbox];
       "Q&A Issuer" [shape = box];
       "Diagnostic Scheduler" [shape = box];
       "Protocol" [shape = box];
       "Host Agent" [shape = box];
       "Quiesce / Exclude" [shape = box];
       "LP WDT / Safe State" [shape = box];
       "ESP-IDF" [shape = roundedbox];
       "Zephyr" [shape = roundedbox];

       group {
           label = "Safety Companion";
           "Companion BIST"; "Q&A Issuer"; "Diagnostic Scheduler";
           "LP WDT / Safe State";
       }
       group {
           label = "Supervision Protocol (shared)";
           "Protocol";
       }
       group {
           label = "Host Agent Package";
           "Host Agent"; "Quiesce / Exclude";
       }
       group {
           label = "QM Host OS";
           "ESP-IDF"; "Zephyr";
       }
   }

.. _hd-protocol:

Supervision Protocol
--------------------

The supervision protocol uses typed messages, sequence numbers, and explicit
timeouts to carry companion-to-agent commands and agent-to-companion responses.

Frame Layout
^^^^^^^^^^^^

Two frame shapes exist on the wire:

**AGENT_READY (1 word):**

A single magic word ``0xCAFECAFE`` (``BIST_HD_AGENT_READY_MAGIC``). HP sends
this to LP once at agent start to signal that the host is ready for supervision.

**Typed multi-word frame (4 words):**

All other message types use a 4-word frame:

.. list-table:: Wire frame layout
   :header-rows: 1
   :widths: 15 85

   * - Word
     - Content
   * - word0
     - ``[TAG:8 = 0xB5][type:8][audit_id:8][nwords:8 = 4]``
   * - word1
     - ``[seq:16 in low bits]``
   * - word2
     - Payload: challenge value, answer, status bitmask, or checkpoint id.
       A RAM ``DIAG_REQ`` sends 0; the host marches the whole span
   * - word3
     - ``deadline_ticks``: window end in microseconds (0 if unused)

The tag byte ``0xB5`` distinguishes typed frames from stray data. Transports
use ``bist_hd_frame_nwords()`` on ``word0`` to determine how many words to
read: 1 for ``AGENT_READY``, 4 for tagged frames, 0 for invalid.

Message Types
^^^^^^^^^^^^^

.. list-table::
   :header-rows: 1
   :widths: 22 10 38 30

   * - Message
     - Direction
     - Purpose
     - Status
   * - ``AGENT_READY`` (1)
     - HP to LP
     - Host agent started; ready for supervision
     - Implemented
   * - ``CHALLENGE`` (2)
     - LP to HP
     - Challenge value + sequence + window deadline
     - Implemented
   * - ``ANSWER`` (3)
     - HP to LP
     - ``f(challenge, seq)`` + matching sequence
     - Implemented
   * - ``DIAG_REQ`` (4)
     - LP to HP
     - Request a host-catalog diagnostic (``audit_id`` selects which)
     - Implemented
   * - ``DIAG_RSP`` (5)
     - HP to LP
     - Pass/fail + diagnostic id + sequence
     - Implemented
   * - ``CHECKPOINT`` (6)
     - HP to LP
     - Alive / deadline / logical checkpoint
     - Implemented
   * - ``SAFE_STATE_NOTIFY`` (7)
     - LP to HP
     - Companion already acting; informational only
     - Companion sends; agent ignores
   * - ``LP_STATUS`` (8)
     - LP to HP
     - LP BIST result bitmask (``BIST_HD_BIT_POSTBOOT`` or
       ``BIST_HD_BIT_RUNTIME`` flag set)
     - Implemented

Sequence Number Rules
^^^^^^^^^^^^^^^^^^^^^

- 16-bit sequence in the low bits of word1.
- **Companion side:** monotonic, skips zero. ``bist_hd_seq_check()`` requires an
  exact match between the expected and actual sequence.
- **Agent side:** ``bist_hd_seq_is_stale()`` uses unsigned 16-bit wrap-aware
  distance. Incoming is stale when it is not strictly ahead of the last accepted
  sequence in the forward half of the space (``BIST_HD_SEQ_HALF_RANGE =
  0x8000``). The agent drops stale or duplicate challenges.

Checkpoint ID
^^^^^^^^^^^^^

The checkpoint ID is a private ``uint32_t`` counter inside the agent
(``bist_hd_agent.c``). ``bist_hd_checkpoint_reached()`` takes no argument;
each call increments the counter before sending, so the first payload is 1.
A failed transport send still consumes the ID, guaranteeing the companion
never sees a duplicate even after partial frame errors.

The companion validates the checkpoint ID with a wrap-safe unsigned-distance
check: the ID is rejected when ``diff == 0`` (duplicate) or ``diff > 0x80000000``
(backwards). This handles the ``UINT32_MAX`` wrap correctly.

Timeouts
^^^^^^^^

.. list-table::
   :header-rows: 1
   :widths: 35 35 30

   * - Timeout
     - Kconfig / source
     - Default
   * - Agent ready wait
     - ``CONFIG_ESP_BIST_HD_AGENT_READY_TIMEOUT_US``
     - 1 000 000 us (1 s)
   * - Challenge window
     - ``CONFIG_ESP_BIST_HD_CHALLENGE_WINDOW_US``
     - 10 000 us (10 ms)
   * - Companion mailbox TX
     - ``CONFIG_ESP_BIST_HD_MAILBOX_TX_TIMEOUT_US``
     - 10 000 us (10 ms)
   * - Agent send
     - Hardcoded in ``bist_hd_agent_start()``
     - 10 000 ms
   * - Diagnostic response
     - ``CONFIG_ESP_BIST_HD_DIAG_TIMEOUT_US``
     - 50 000 us (50 ms)
   * - Safe-state WDT tamper recovery
     - ``2 * CONFIG_ESP_BIST_WDT_TIMEOUT_US``
     - 100 000 us (100 ms)
   * - Generic tick compare
     - ``bist_hd_timeout_expired()``
     - Unsigned wrap-safe comparison

``bist_hd_comp_port_send()`` bounds every LP-to-HP mailbox transmission by
``CONFIG_ESP_BIST_HD_MAILBOX_TX_TIMEOUT_US`` (10 ms default) on both ESP-IDF
(``lp_core_mailbox_send()``) and Zephyr (``mbox_send_dt()``). Keeping this
timeout below ``CONFIG_ESP_BIST_WDT_TIMEOUT_US`` ensures that a hung or
warm-resetting HP host that stops draining or acknowledging mailbox frames
cannot deadlock the LP companion and reaches ``bist_hd_safe_state()`` before
the LP watchdog expires.

``CONFIG_ESP_BIST_HD_DIAG_TIMEOUT_US`` is used by the companion when waiting
for ``DIAG_RSP`` after issuing a ``DIAG_REQ``. During the wait, the companion
periodically feeds the LP watchdog to avoid triggering a reset while awaiting
the host response.

Challenge Algorithm
^^^^^^^^^^^^^^^^^^^

The Q&A answer function is:

.. code-block:: none

   f(challenge, seq) = CRC32(LE32(challenge) || LE16(seq) || LE32(key))

where:

- ``challenge`` is a pseudo-random value generated by the companion (xorshift32
  seeded from the LP free-running tick counter).
- ``seq`` is the current 16-bit sequence number.
- ``key`` resolves in order: compile-time ``BIST_HD_CHALLENGE_KEY`` (set via
  ``target_compile_definitions``), then ``CONFIG_ESP_BIST_HD_CHALLENGE_KEY``
  (Kconfig), then the default ``0xA5A5A5A5``. The compile-time path exists
  because the two ends of the wire do not always share one Kconfig namespace.

The CRC-32 uses polynomial ``0x04C11DB7`` reflected. The function is
``bist_hd_challenge_answer()`` in ``src/bist/bist_hd_challenge.c``.

.. _hd-lifecycle:

Supervision Lifecycle
---------------------

Boot and Init (``bist_hd_companion_init``)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. blockdiag::
   :scale: 100%
   :caption: Companion Init Sequence
   :align: center

   blockdiag {
       "Mailbox Init" -> "LP Lockdown";
       "LP Lockdown" -> "Lockdown OK?";
       "Lockdown OK?" -> "Wait AGENT_READY" [label = "yes"];
       "Lockdown OK?" -> "Safe State" [label = "no"];
       "Wait AGENT_READY" -> "Ready OK?";
       "Ready OK?" -> "Post-boot BIST" [label = "yes"];
       "Ready OK?" -> "Safe State" [label = "timeout / bad frame"];
       "Post-boot BIST" -> "BIST Pass?";
       "BIST Pass?" -> "Report LP_STATUS" [label = "yes"];
       "BIST Pass?" -> "Safe State" [label = "no"];
       "Report LP_STATUS" -> "Arm LP WDT";

       "Mailbox Init" [shape = roundedbox];
       "LP Lockdown" [shape = box];
       "Lockdown OK?" [shape = diamond];
       "Wait AGENT_READY" [shape = box];
       "Ready OK?" [shape = diamond];
       "Post-boot BIST" [shape = box];
       "BIST Pass?" [shape = diamond];
       "Report LP_STATUS" [shape = box];
       "Arm LP WDT" [shape = roundedbox];
       "Safe State" [shape = box];
   }

Ordered steps:

#. ``bist_hd_comp_port_init()`` -- mailbox hardware.
#. ``bist_hd_comp_port_lock_lp_protection()`` -- with
   ``CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP`` on ESP32-P4, revoke HP access to
   ``LP_WDT``, ``LP_PERICLKRST``, ``LP_PERI_PMS`` and ``HP2LP_PERI_PMS``
   (see :ref:`hd-hw-ffi-lockdown`). A failure indicates the host already modified
   the permission map; the companion transitions immediately to safe state.
#. (Optional) ``bist_cpu_stack_overflow_init()`` if stack test enabled.
#. Block on ``bist_hd_comp_port_recv()`` until ``AGENT_READY`` arrives or
   ``CONFIG_ESP_BIST_HD_AGENT_READY_TIMEOUT_US`` expires. On timeout or a
   non-``AGENT_READY`` frame: ``bist_hd_safe_state()``.
#. Run post-boot LP BIST (CPU regs, CPU CSR, RAM March-X, flash CRC --
   depending on Kconfig). OR the ``BIST_HD_BIT_POSTBOOT`` flag into the
   result bitmask. Abraham is not part of this schedule.
#. Send ``LP_STATUS`` with the post-boot bitmask. On bounded TX failure:
   ``bist_hd_safe_state()``.
#. Verify that all expected bits are set. If not: ``bist_hd_safe_state()``.
#. **Arm LP WDT** (``lp_wdt_init(CONFIG_ESP_BIST_WDT_TIMEOUT_US)``). If any
   step after ``bist_hd_comp_port_init()`` fails, ``bist_hd_safe_state()``
   likewise arms ``LP_WDT`` immediately so pre-handshake and post-boot
   failures also fail closed via full system reset rather than leaving the SoC
   running unsupervised.

Runtime Loop (``bist_hd_companion_loop``)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. blockdiag::
   :scale: 100%
   :caption: Companion Runtime Loop Sequence
   :align: center

   blockdiag {
       "Check Safe State" -> "Feed LP WDT" [label = "healthy"];
       "Feed LP WDT" -> "Drain Checkpoints";
       "Drain Checkpoints" -> "Ckpt Valid?";
       "Ckpt Valid?" -> "Run Runtime BIST" [label = "yes"];
       "Ckpt Valid?" -> "Safe State" [label = "no / out-of-order"];
       "Run Runtime BIST" -> "Send LP_STATUS";
       "Send LP_STATUS" -> "BIST Pass?";
       "BIST Pass?" -> "Host Q&A Challenge" [label = "yes"];
       "BIST Pass?" -> "Safe State" [label = "no"];
       "Host Q&A Challenge" -> "Q&A Pass?";
       "Q&A Pass?" -> "Check Checkpoint Deadline" [label = "yes"];
       "Q&A Pass?" -> "Safe State" [label = "no / timeout / over-budget"];
       "Check Checkpoint Deadline" -> "Deadline Met?";
       "Deadline Met?" -> "Return Success" [label = "yes"];
       "Deadline Met?" -> "Safe State" [label = "no / missed"];

       "Check Safe State" [shape = diamond];
       "Feed LP WDT" [shape = box];
       "Drain Checkpoints" [shape = box];
       "Ckpt Valid?" [shape = diamond];
       "Run Runtime BIST" [shape = box];
       "Send LP_STATUS" [shape = box];
       "BIST Pass?" [shape = diamond];
       "Host Q&A Challenge" [shape = box];
       "Q&A Pass?" [shape = diamond];
       "Check Checkpoint Deadline" [shape = box];
       "Deadline Met?" [shape = diamond];
       "Return Success" [shape = roundedbox];
       "Safe State" [shape = box];
   }

Each iteration:

#. **Safe-State Check & WDT Tamper Recovery**: If already in safe state
   (``s_in_safe_state`` is set), the companion never calls ``lp_wdt_feed()``.
   Instead, if ``bist_hd_comp_port_elapsed_us(s_safe_state_enter_tick) >=
   2 * CONFIG_ESP_BIST_WDT_TIMEOUT_US`` has elapsed without a chip reset (for
   example, because an illegal HP ``SW_CPU`` warm reboot disarmed ``LP_WDT``
   during ``esp_restart_noos()`` / ``init_disable_rtc_wdt``), it refreshes
   ``s_safe_state_enter_tick`` and re-arms
   ``lp_wdt_init(CONFIG_ESP_BIST_WDT_TIMEOUT_US)`` before returning ``0``.
#. **Feed LP WDT**: ``lp_wdt_feed()`` feeds the hardware watchdog timer.
#. **Drain Checkpoints**: If ``CONFIG_ESP_BIST_HD_AUDIT_CHECKPOINT`` is enabled:
   clear the loop-received flag (``s_checkpoint_received = false``) and drain
   pending checkpoint messages via non-blocking receive (``drain_checkpoints()``).
   Validate each checkpoint ID using wrap-safe unsigned-distance comparison
   (``process_checkpoint()``). If duplicate or out-of-order: ``bist_hd_safe_state()``.
#. **Run Runtime LP BIST**: Execute runtime self-tests (CPU registers, CPU CSR,
   RAM March-A, stack overflow check) and OR the
   ``BIST_HD_BIT_RUNTIME`` flag into the result bitmask.
#. **Send LP_STATUS**: Transmit ``LP_STATUS`` message with the runtime bitmask to
   the HP agent.
#. **Verify Runtime BIST Status**: Verify that all expected runtime bits are set.
   If not: ``bist_hd_safe_state()``.
#. **Host Q&A Challenge & IRQ Latency Audit**: If ``CONFIG_ESP_BIST_HD_AUDIT_QA`` is enabled:

   - Send ``CHALLENGE`` with monotonic sequence number, random payload, and
     deadline window (``CONFIG_ESP_BIST_HD_CHALLENGE_WINDOW_US``).
   - Wait for ``ANSWER`` within the challenge window. If a ``CHECKPOINT`` frame
     arrives during this wait, consume and validate it immediately via
     ``process_checkpoint()``, then continue waiting for the ``ANSWER``.
   - Verify sequence number match, CRC-32 answer value, and that elapsed round-trip
     time does not exceed the challenge window.
   - If ``CONFIG_ESP_BIST_HD_AUDIT_IRQ_LATENCY`` is enabled: after a correct in-window
     answer, additionally check that elapsed round-trip time does not exceed
     ``CONFIG_ESP_BIST_HD_IRQ_LATENCY_BUDGET_US``.
   - If any challenge, value, sequence, timeout, or IRQ latency check fails: ``bist_hd_safe_state()``.
#. **Host Diagnostic Catalog Audits (DIAG_REQ / DIAG_RSP)**: If
   ``CONFIG_ESP_BIST_HD_AUDIT`` is enabled. The schedule executes each
   enabled catalog audit (QA stays on ``CHALLENGE`` / ``ANSWER``).
   For each enabled audit:

   - Send ``DIAG_REQ`` with monotonic sequence number, ``audit_id``, and
     timeout window (``CONFIG_ESP_BIST_HD_DIAG_TIMEOUT_US``).
   - Wait for ``DIAG_RSP`` while periodically feeding the LP WDT.
   - Consume any interleaved ``CHECKPOINT`` frames immediately via
     ``process_checkpoint()``.
   - Validate response frame type, sequence number, ``audit_id``, deadline,
     and payload status (``BIST_HD_STATUS_OK``).
   - On any timeout, bad frame, mismatched sequence, or failed payload:
     ``bist_hd_safe_state()``.
#. **Check Checkpoint Deadline**: If ``CONFIG_ESP_BIST_HD_AUDIT_CHECKPOINT`` is enabled:
   evaluate ``check_checkpoint()``. If a checkpoint was received during this loop
   (in step 3, step 7, or step 8), reset ``s_checkpoint_miss_count = 0`` and arm ID-order
   tracking. Otherwise, increment ``s_checkpoint_miss_count``; if it exceeds
   ``CONFIG_ESP_BIST_HD_CHECKPOINT_PERIOD_LOOPS`` (including a host that never
   reports from boot): ``bist_hd_safe_state()``.

The application-side LP main loop calls ``bist_hd_companion_loop()`` with a
delay between iterations (e.g. ``bist_hd_comp_port_delay_us(10000)``).

Agent Worker (``bist_hd_agent_start``)
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

On the HP side, ``bist_hd_agent_start()`` performs a one-shot setup:

#. ``bist_hd_platform_init()`` -- create the LP-status queue.
#. ``bist_hd_transport_init()`` -- initialize the mailbox transport and create
   the transmission mutex (``s_tx_mutex``).
#. ``bist_hd_transport_flush()`` -- discard mailbox state left over from a
   previous HP session. The LP companion keeps running across an HP reset, so
   pending words or frames that predate ``AGENT_READY`` must be dropped. IDF
   drains with a bounded non-blocking receive loop, and Zephyr purges its RX
   message queue.
#. With ``CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP`` enabled, invoke
   ``bist_hd_platform_lock_lp_protection()``: lock PMP entries over
   ``LP_WDT`` (ESP32-C5/P4), companion LP SRAM (ESP32-C5/P4), and ``LPPERI``
   (ESP32-P4, replicated across HP cores via ``esp_ipc_call_blocking()``),
   demote the HP core to REE0, and configure ``LP_APM0`` to deny companion LP
   SRAM (ESP32-C5/C6). Executing before ``AGENT_READY`` ensures a failed
   lockdown returns immediately without sending ``AGENT_READY`` or
   starting the worker thread, so the companion fails closed on handshake
   timeout.
#. Send ``AGENT_READY`` magic word (``0xCAFECAFE``) to the companion.
#. Start a high-priority worker thread (FreeRTOS task / Zephyr cooperative
   thread).

The worker thread runs an infinite receive loop:

#. Block on ``bist_hd_transport_recv()`` (indefinite timeout).
#. If ``LP_STATUS``: push the bitmask into the platform queue so the
   application can retrieve it via ``bist_hd_agent_wait_lp_status()``.
#. If ``CHALLENGE``: check for stale or duplicate sequence numbers
   (``bist_hd_seq_is_stale()``); if fresh:

   - If ``CONFIG_ESP_BIST_HD_AUDIT_CHECKPOINT`` is enabled and a checkpoint is
     pending from ``bist_hd_checkpoint_reached()``, send the ``CHECKPOINT``
     frame first. Transmitting here guarantees the companion is blocked in its
     receive loop, avoiding mailbox contention with LP-to-HP transmissions.
     This is why checkpoint auditing depends on ``CONFIG_ESP_BIST_HD_AUDIT_QA``:
     without a challenge the host never flushes the pending checkpoint, and
     the companion would still run ``check_checkpoint()`` and enter safe state.
   - Compute the challenge answer via ``bist_hd_challenge_answer()`` and send
     ``ANSWER`` back to the companion.
#. If ``DIAG_REQ``: check for stale or duplicate sequence numbers
   (``bist_hd_seq_is_stale()``); if fresh, dispatch to
   ``bist_hd_audit_handle_diag()`` to execute the requested catalog audit
   and transmit ``DIAG_RSP``. ``BIST_HD_AUDIT_CPU`` runs
   ``bist_cpu_regs_test()``, ``BIST_HD_AUDIT_CSR`` runs
   ``bist_cpu_csr_regs_test()`` (trap CSRs only: the HP OS has already
   locked PMP/PMA, so those entries are not written). CPU and CSR run
   with the OS irq lock held. ``BIST_HD_AUDIT_RAM`` locks the scheduler,
   masks interrupts, and calls ``bist_ram_test_march_a()`` on the live
   span. That is the same March A as the standalone test: it backs up,
   marches, and restores one chunk at a time, and it stays on the safe
   stack until the span is done, so interrupts stay masked for the whole
   call. ``CONFIG_ESP_BIST_HD_RAM_PARTITION_SIZE`` is that backup size.
   The companion keeps ``CONFIG_ESP_BIST_RAM_PARTITION_SIZE``, so a shared
   HP/LP configuration can size the two images separately. A smaller host
   partition makes the call take longer. The scheduler lock leaves
   the agent thread running. Unknown or disabled
   ``audit_id`` values return ``BIST_HD_STATUS_NOT_CONFIGURED``.
   The handler then records that status and the elapsed milliseconds
   in the agent audit context.
   Checkpoints are not flushed here; they ride the Q&A window only.

   The marched span is live HP DRAM. On ESP-IDF it runs from
   ``_bist_hp_ram_start = _data_start`` (or ``_data_start_high`` on
   ESP32-P4 rev < 3) through the end of ``sram_seg``, covering
   ``.dram0.data``, ``.noinit``, ``.dram0.bss``, ``.sbss``, and the general
   internal SRAM heap (including task stacks) in a single contiguous
   linear loop. On Zephyr it runs from the first byte of ``.dram0.noinit``
   to the end of ``sram0_0_seg`` (static stacks, ``.dram0.bss``, and the heap).
   The March backup buffer and safe stack live in ``.dram0.safe_ram``. On
   ESP-IDF, ``.dram0.safe_ram`` is mapped to ``iram0_bss``, placing it
   immediately below ``_data_start`` within the non-executable RW DRAM PMP
   region. Before ``run_on_safe_stack()`` switches ``sp`` to ``ram_test_stack``,
   ``bist_ram_test_march_a()`` destructively tests ``backup_chunk[]`` and
   ``ram_test_stack[]`` using March A steps, ensuring ``backup_chunk[]`` has
   no stuck-at faults before live memory is copied into it.

   To isolate autonomous DMA traffic from the live marched span on ESP-IDF,
   ``CONFIG_ESP_BIST_HD_SAFE_DMA_POOL_SIZE`` allocates a dedicated
   ``MALLOC_CAP_DMA`` heap arena (``s_safe_dma_pool[]``) inside
   ``.dram0.safe_ram``. During startup before ``app_main()``,
   ``bist_hd_init_safe_dma_heap()`` runs a destructive post-boot RAM check on
   ``s_safe_dma_pool[]``, removes ``MALLOC_CAP_DMA`` from the general internal
   heaps, and registers ``s_safe_dma_pool[]`` with ``MALLOC_CAP_DMA``. Active
   Wi-Fi MAC RX/TX rings (``libpp.a``), BLE baseband buffers (``libble_app.a``),
   and peripheral GDMA linked-list descriptors allocate exclusively from this
   pool below ``_data_start``, leaving the live marched span free of concurrent
   DMA traffic. On multicore targets (such as ESP32-P4), the secondary core is
   stalled via ``esp_cpu_stall()`` while interrupts are masked to prevent L1
   cache writebacks during the march. A march mismatch returns
   ``BIST_HD_STATUS_FAIL``.
#. Unsupported or unknown incoming command frames (e.g.
   ``SAFE_STATE_NOTIFY``) are dropped.

On receive errors the worker yields for 1 ms to avoid spinning on a
high-priority thread.

Audit context
^^^^^^^^^^^^^

Each completed ``DIAG_REQ`` is stored in a table owned by the agent, one
slot per ``bist_hd_audit_id_t``. The slot holds the latest
``BIST_HD_STATUS_*`` value and the duration of that run in milliseconds
from ``bist_hd_platform_time_ms()``. CPU and CSR runs are often 0 ms at
that resolution.

``bist_hd_agent_audit_get()`` copies one slot. An audit that has not run
yet is copied with ``valid == 0``. The samples copy the
CPU, CSR, and RAM slots with ``bist_hd_agent_audit_get()`` after the
runtime loop and print ``test_HD_audit_cpu:PASS`` (and the CSR and RAM
lines) from the application thread.

Publish and copy take ``bist_hd_platform_irq_lock()`` after the audit
has released its own irq and preempt locks. That lock is not recursive,
so ``get`` is for application context, not from inside a march.

LP BIST Status Bitmask
^^^^^^^^^^^^^^^^^^^^^^

The companion reports results as a bitmask via ``LP_STATUS`` messages:

.. list-table::
   :header-rows: 1
   :widths: 30 20 50

   * - Bit
     - Value
     - Meaning (bit set = test passed)
   * - ``BIST_HD_BIT_CPU_REG``
     - ``1 << 0``
     - CPU register test passed
   * - ``BIST_HD_BIT_CPU_CSR``
     - ``1 << 1``
     - CPU CSR test passed
   * - ``BIST_HD_BIT_RAM_A``
     - ``1 << 2``
     - RAM March-A test passed (runtime)
   * - ``BIST_HD_BIT_RAM_X``
     - ``1 << 3``
     - RAM March-X test passed (post-boot)
   * - ``BIST_HD_BIT_FLASH``
     - ``1 << 4``
     - Flash CRC test passed
   * - ``BIST_HD_BIT_STACK``
     - ``1 << 5``
     - Stack overflow check passed
   * - ``BIST_HD_BIT_RUNTIME``
     - ``1 << 30``
     - Runtime phase flag
   * - ``BIST_HD_BIT_POSTBOOT``
     - ``1 << 31``
     - Post-boot phase flag

Safe State and LP WDT
^^^^^^^^^^^^^^^^^^^^^^

``bist_hd_safe_state()`` is a weak function. The default implementation:

#. Latches ``s_in_safe_state = true`` (a strict one-way latch: subsequent loop
   iterations never call ``lp_wdt_feed()`` or re-handshake with the host).
#. Records ``s_safe_state_enter_tick = bist_hd_comp_port_tick()`` and
   unconditionally calls ``lp_wdt_init(CONFIG_ESP_BIST_WDT_TIMEOUT_US)`` so
   both pre-handshake/post-boot failures and runtime failures arm the hardware
   system-reset countdown.
#. Sends a best-effort ``SAFE_STATE_NOTIFY`` to HP (bounded by the companion
   mailbox TX timeout so a dead or stalled host cannot block safe-state entry).

Because the loop stops feeding the LP WDT, the watchdog fires
(``WDT_STAGE_ACTION_RESET_RTC``, ``rst:0x10`` ``LP_WDT_SYS`` / ``RTC_WDT_SYS``)
and resets both the HP digital domain and the LP/RTC domain, bringing the
entire chip back to a clean reset state. This is the **fail-closed** mechanism.

**FFI and Prohibition of HP Warm-Restart Re-Handshaking:**

On an HP warm reboot (``SW_CPU`` via ``esp_restart()``), ESP-IDF's
``esp_restart_noos()``, bootloader, and ``init_disable_rtc_wdt`` overwrite and
disable ``LP_WDT`` (``WDT_RWDT``) while the LP core continues running. Allowing
the QM HP host to warm-reset and re-handshake with the companion would violate
**Freedom From Interference (FFI)**: a malfunctioning QM host could repeatedly
warm-reset itself to disarm ``LP_WDT`` or clear companion fault latches.
Therefore, warm-restart re-handshaking is prohibited: ``s_in_safe_state`` is a
one-way latch, and if ``2 * CONFIG_ESP_BIST_WDT_TIMEOUT_US`` elapses in
``bist_hd_companion_loop()`` while ``s_in_safe_state`` is latched, the
companion re-arms ``lp_wdt_init(CONFIG_ESP_BIST_WDT_TIMEOUT_US)`` to escalate
any ``LP_WDT`` tamper into a full ``RTCWDT_SYS_RST`` system reset. Controlled
application reboots must withhold checkpoints/Q&A so the companion performs a
clean full-system ``LP_WDT`` reset.

Triggers for safe state:

- Wrong or late Q&A answer.
- Answer arriving within the challenge window but exceeding the IRQ latency budget (``CONFIG_ESP_BIST_HD_IRQ_LATENCY_BUDGET_US``).
- Missed host checkpoint deadline (exceeding ``CONFIG_ESP_BIST_HD_CHECKPOINT_PERIOD_LOOPS`` consecutive loops without a checkpoint, including a host that never reports).
- Out-of-order or duplicate checkpoint ID (monotonicity violation or non-forward step).
- Post-boot or runtime LP BIST failure.
- Protocol / FFI violation (bad sequence, corrupted frame, or illegal HP warm reboot).
- Bounded mailbox TX timeout or RX timeout during init or runtime.
- ``AGENT_READY`` timeout or wrong frame type during init.
- Denied hardware lockdown at init, i.e. the host already owns the LP
  permission map (see :ref:`hd-hw-ffi-lockdown`).

Applications may override the weak ``bist_hd_safe_state()`` to drive
product-specific cut-offs (GPIO, relay, power) before the WDT reset; any custom
override must ensure ``LP_WDT`` remains armed if a full-chip reset is part of
the product's safe state.

.. _hd-hw-ffi-lockdown:

Hardware FFI Lockdown of LP Memory and LP Peripherals
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

``CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP`` enforces Freedom from Interference (FFI)
at the hardware level using SoC-specific protection units (PMP, PMS, APM).
Unauthorized HP core or DMA accesses to ``LP_WDT`` or companion LP SRAM trigger
access faults or bus errors. Enabled by default.

.. list-table:: Lockdown mechanism per SoC
   :header-rows: 1
   :widths: 12 30 58

   * - SoC
     - Mechanism
     - Enforced Denials
   * - ESP32-P4
     - ``HP2LP_PERI_PMS`` (LP companion), locked hart-local PMP (HP agent)
     - Companion revokes HP access to ``LP_WDT`` (bit 5), ``LP_PERICLKRST`` (bit 8),
       ``LP_PERI_PMS`` (bit 19), ``HP2LP_PERI_PMS`` (bit 20), user-mode ``LP_SRAM``
       (bit 23), and REGDMA LP access. HP agent locks PMP entries (``PMP_L``,
       ``NONE``) over ``LP_WDT``, ``LPPERI``, and companion LP SRAM
       ``[_rtc_ulp_memory_start, _rtc_text_start)`` on Core 0 and Core 1.
       Hardware ``LP_MAILBOX``, ``LP_PMU``, and ``LP_UART`` remain writable.
   * - ESP32-C5
     - Locked hart-local PMP (HP agent), ``LP_APM0`` (HP agent)
     - Boot PMP reserves entries 11-13 and locks entry 14 as a NAPOT allow for
       image loading. After copy, HP agent locks entries 11-12 (TOR ``NONE``) over
       companion LP SRAM ``[SOC_RTC_IRAM_LOW, mailbox)`` and entry 13 (NAPOT ``NONE``,
       1 KiB) over ``DR_REG_LP_WDT_BASE`` (0x600B1C00). Lower PMP index takes
       precedence, faulting M-mode companion SRAM accesses while preserving mailbox
       and host ``.rtc.*`` (``>= _rtc_text_start``) access on entry 14. ``LP_APM0``
       region 1 is locked ``NONE`` for REE0..REE2;
       REGDMA, SDIO, and GDMA masters are locked to REE0.
   * - ESP32-C6
     - ``LP_APM0`` (HP agent)
     - ``LP_APM0`` region 1 is set to ``NONE`` for REE0..REE2 over companion LP SRAM,
       with software mailbox carved out. DMA masters are set to REE0 (unlocked;
       hardware configuration locks are unsupported on C6). Overlapping PMP is
       unsupported; HP M-mode accesses are not filtered by ``LP_APM0``.

Hardware Constraints and Allocation
""""""""""""""""""""""""""""""""""""

- **Multi-Core PMP Replication**:
  PMP registers are hart-local CSRs. On dual-core ESP32-P4, the HP agent
  replicates PMP entries to Core 1 via ``esp_ipc_call_blocking()``.
  Companion-owned ``HP2LP_PERI_PMS`` registers are write-once until chip reset.

- **Privilege Enforcement**:
  Setting ``PMP_L = 1`` binds M-mode and U-mode execution, generating precise
  load/store faults and preventing CSR modification until CPU reset. On
  ESP32-P4, ``HP2LP_PERI_PMS`` access is revoked in both ``COREn_MM`` and
  ``COREn_UM`` registers.

- **Watchdog Protection vs. Reset Recovery**:
  On ESP32-C5, ``LP_TEE`` persists across ``RTC_WDT_SYS``. Denying ``LP_WDT`` via
  ``LP_TEE`` causes reset loops in startup code (``init_disable_rtc_wdt``) and
  panic handlers. Therefore, ``LP_WDT`` denial is enforced exclusively via
  hart-local PMP, which clears on CPU reset.

- **APM Security Modes and Mailbox Carve-Out**:
  ``LP_APM0`` filters REE0..REE2 transactions. The HP core is placed in REE0
  (unlocked to permit reset recovery). Mailbox carve-outs remain accessible:
  - ESP-IDF: 128-byte software mailbox (``ulp__lp_mbox_base``).
  - Zephyr: IPC shared memory tail from ``ipc_shm`` to ``SOC_RTC_IRAM_HIGH``.

Coverage per Framework
"""""""""""""""""""""""

.. list-table:: Lockdown coverage per framework
   :header-rows: 1
   :widths: 14 22 22 22 20

   * - Framework
     - ESP32-P4
     - ESP32-C5
     - ESP32-C6
     - Notes
   * - ESP-IDF
     - ``HP2LP_PERI_PMS`` + ``LP_WDT``/``LPPERI``/LP-SRAM PMP
     - ``LP_WDT`` PMP + LP SRAM TOR + ``LP_APM0``
     - ``LP_APM0`` region and REE0 masters
     - On C5, runtime PMP TOR protects companion SRAM while mailbox stays allowed on entry 14.
   * - Zephyr
     - ``HP2LP_PERI_PMS`` + ``LP_WDT``/LP-SRAM PMP
     - ``LP_WDT`` PMP + LP SRAM TOR + ``LP_APM0``
     - ``LP_APM0`` region and REE0 masters
     - Static PMP covers ``LP_WDT``. ``bist_lp_sram`` is reserved unlocked for image loading, then locked to ``NONE`` at runtime. ``LPPERI`` remains writable for LP core startup.

**Zephyr PMP Integration:**
Zephyr configures its PMP layout during ``z_riscv_pmp_init()`` from iterable
sections before installing the dynamic kernel catch-all.
``src/bist/host/zephyr/bist_hd_zephyr_pmp.c`` defines:

.. code-block:: c

   #if DT_NODE_EXISTS(DT_NODELABEL(ulp_ram))
   PMP_SOC_REGION_DEFINE(bist_lp_sram, (const void *)(uintptr_t)BIST_HD_LP_SRAM_START,
                         (const void *)(uintptr_t)BIST_HD_LP_SRAM_END, PMP_R | PMP_W);
   #endif
   PMP_SOC_REGION_DEFINE(bist_lp_wdt, (const void *)DR_REG_LP_WDT_BASE,
                         (const void *)(DR_REG_LP_WDT_BASE + BIST_HD_LP_WDT_SIZE),
                         PMP_L);

- ``BIST_HD_LP_WDT_SIZE``: 0x400 (1 KiB) on ESP32-C5, 0x1000 (4 KiB) on ESP32-P4.
- ``bist_lp_wdt`` is locked immediately with ``PMP_L`` to bind M-mode.
- ``bist_lp_sram`` starts unlocked (``PMP_R | PMP_W``) for image loading;
  ``bist_hd_zephyr_pmp_lock_lp_sram()`` strips R/W/X and sets ``PMP_L`` before
  sending ``AGENT_READY``.
- ``bist_hd_platform_lock_lp_protection()`` verifies PMP CSR readback at runtime.
- Requires ``CONFIG_RISCV_PMP=y``.

Execution Sequence and Failure Handling
""""""""""""""""""""""""""""""""""""""""

1. **Companion Initialization** (``bist_hd_companion_init()``):
   Executes ``bist_hd_comp_port_lock_lp_protection()`` after mailbox setup.
   If hardware lock fails, companion immediately enters safe state and arms
   ``LP_WDT``.

2. **Host Agent Initialization** (``bist_hd_agent_start()``):
   Executes ``bist_hd_platform_lock_lp_protection()`` before sending
   ``AGENT_READY`` or starting the worker thread. If lockdown fails,
   ``bist_hd_agent_start()`` logs an error and returns ``-1`` without sending
   ``AGENT_READY``, causing the companion to enter safe state on handshake
   timeout.

.. _hd-audit-catalog:

Host Audit Catalog and Implementation Status
---------------------------------------------

The companion schedules host audits from the catalog below. Product integration
enables the required subset via Kconfig.

The **Status** column distinguishes delivered mechanisms from declared
interfaces: a ``Declared`` audit has a protocol enum value. Its Kconfig
selector and companion schedule entry are added when that audit is implemented.

.. list-table::
   :header-rows: 1
   :widths: 20 20 35 25

   * - Audit
     - What it detects
     - Who executes
     - Status
   * - Q&A challenge / window
     - Stuck host, wrong path, compute faults
     - Companion issues; host answers
     - **Implemented** (``BIST_HD_AUDIT_QA``)
   * - Alive / deadline / logical checkpoints
     - Missed tasks, late work, wrong sequence
     - Companion checks; host reports checkpoints
     - **Implemented** (``BIST_HD_AUDIT_CHECKPOINT``)
   * - Host RAM March
     - DRAM bit faults
     - Host under companion trigger
     - **Implemented** (``BIST_HD_AUDIT_RAM``); live HP DRAM,
       ``bist_ram_test_march_a()`` on one ``DIAG_REQ``
   * - Host flash / image CRC
     - Corrupted or wrong firmware
     - Host computes CRC; companion checks golden
     - Declared (``BIST_HD_AUDIT_FLASH``); golden injection not wired
   * - Host CPU register test
     - HP reg stuck-at / coupling
     - Host under companion trigger
     - **Implemented** (``BIST_HD_AUDIT_CPU``)
   * - Host CSR / PMP-PMA config audit
     - Bad privilege / memory protection config
     - Host under trigger
     - **Implemented** (``BIST_HD_AUDIT_CSR``) wired on HP OS
   * - Clock / crystal drift
     - Wrong time base (breaks FTTI)
     - Companion time-slot and/or host measure
     - Declared (``BIST_HD_AUDIT_CLOCK``)
   * - Host WDT path check
     - Soft WDT not armed / not fed correctly
     - Companion observes feed/ack pattern
     - Declared (``BIST_HD_AUDIT_WDT``)
   * - PC / program-flow sample
     - PC in unexpected region
     - Host under trigger
     - Declared (``BIST_HD_AUDIT_PC``)
   * - Interrupt latency / storm bound
     - Host not servicing within budget
     - Companion timestamps challenge IRQ response
     - **Implemented** (``BIST_HD_AUDIT_IRQ_LATENCY``)
   * - Peripheral / GPIO plausibility
     - Hazard outputs in illegal state
     - Companion reads or host reports via callback
     - Declared (``BIST_HD_AUDIT_GPIO``); requires app callback
   * - ADC / supply plausibility
     - Brownout, sensor nonsense
     - Host or companion ADC
     - Declared (``BIST_HD_AUDIT_ADC``); requires app callback
   * - Config / NVM / partition integrity
     - Bad calibration, wrong partition table
     - Host CRC under schedule
     - Declared (``BIST_HD_AUDIT_CONFIG_NVM``)
   * - IPC / shared-mem integrity
     - Corrupted HP-LP channel
     - Companion validates seq/CRC of protocol
     - Declared (``BIST_HD_AUDIT_IPC``)
   * - Secure-boot / image authenticity
     - Untrusted boot
     - Host reports secure-boot state
     - Declared (``BIST_HD_AUDIT_SECURE_BOOT``); requires app callback
   * - Dual-channel output compare
     - HP commanded actuate does not match safe intent
     - Companion compares or owns cut-off
     - Declared (``BIST_HD_AUDIT_DUAL_CHANNEL``); requires app callback

.. _hd-configuration:

Configuration Reference
------------------------

All Host Diagnostics options are in ``src/bist/Kconfig`` under the
``Host Diagnostics`` menu.

Master Enable
^^^^^^^^^^^^^

.. list-table::
   :header-rows: 1
   :widths: 40 10 10 40

   * - Option
     - Type
     - Default
     - Description
   * - ``CONFIG_ESP_BIST_HOST_DIAGNOSTICS``
     - bool
     - n
     - Master enable for companion supervision and the HP agent

Audit Selectors
^^^^^^^^^^^^^^^

Each implemented option enables one entry in the host-audit catalog.
``CONFIG_ESP_BIST_HD_AUDIT`` compiles the ``DIAG_REQ`` / ``DIAG_RSP``
schedule. Individual catalog audit selectors ``select`` that framework option
and compile the matching STL module into the HP image without
``IS_ULP_COCPU``.

Q&A, checkpoint, and IRQ latency stay independent of ``CONFIG_ESP_BIST_HD_AUDIT``.

.. list-table::
   :header-rows: 1
   :widths: 50 50

   * - Option
     - Audit
   * - ``CONFIG_ESP_BIST_HD_AUDIT_QA``
     - Q&A challenge / window
   * - ``CONFIG_ESP_BIST_HD_AUDIT_CHECKPOINT``
     - Alive / deadline / logical checkpoints (depends on ``CONFIG_ESP_BIST_HD_AUDIT_QA``)
   * - ``CONFIG_ESP_BIST_HD_AUDIT_IRQ_LATENCY``
     - Interrupt latency / storm bound (depends on ``CONFIG_ESP_BIST_HD_AUDIT_QA``)
   * - ``CONFIG_ESP_BIST_HD_AUDIT``
     - Master enable for catalog ``DIAG_REQ`` / ``DIAG_RSP`` (selected by
       individual catalog audit options)
   * - ``CONFIG_ESP_BIST_HD_AUDIT_CPU``
     - Host CPU register test (``bist_cpu_regs_test()`` on DIAG_REQ)
   * - ``CONFIG_ESP_BIST_HD_AUDIT_CSR``
     - Host CSR / PMP-PMA test (``bist_cpu_csr_regs_test()`` on DIAG_REQ)
   * - ``CONFIG_ESP_BIST_HD_AUDIT_RAM``
     - Host RAM March (``bist_ram_test_march_a()`` on DIAG_REQ)
   * - ``CONFIG_ESP_BIST_HD_RAM_PARTITION_SIZE``
     - Host March A backup size, in 32-bit words (default 256). The
       companion keeps ``CONFIG_ESP_BIST_RAM_PARTITION_SIZE``. One RAM
       ``DIAG_REQ`` still marches the whole host span. A smaller
       partition makes that call take longer.
   * - ``CONFIG_ESP_BIST_HD_SAFE_DMA_POOL_SIZE``
     - Size in bytes of the dedicated ``MALLOC_CAP_DMA`` internal SRAM heap
       placed in ``.dram0.safe_ram`` below ``_data_start`` (default 16384).
       Strips ``MALLOC_CAP_DMA`` from general internal heaps at startup so
       active Wi-Fi, BLE, and GDMA buffers/descriptors stay outside the live
       marched span. Set to 0 to disable.
   * - ``CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP``
     - Hardware FFI lockdown of LP_WDT, LPPERI, and LP SRAM (default on).
       ESP32-P4: LP companion programs ``HP2LP_PERI_PMS``; HP agent locks PMP
       over ``LP_WDT``, ``LPPERI``, and LP SRAM. ESP32-C5: boot PMP leaves
       entries 11-13 free under a NAPOT allow of LP SRAM; the HP agent then
       locks a TOR ``NONE`` over companion LP SRAM and a NAPOT ``NONE`` over
       ``LP_WDT``. ``LP_APM0`` covers REE-tagged DMA masters.
       ESP32-C6: HP agent configures ``LP_APM0`` over LP SRAM.
       See :ref:`hd-hw-ffi-lockdown`. Requires a full reset to reconfigure.

Timing Parameters
^^^^^^^^^^^^^^^^^

.. list-table::
   :header-rows: 1
   :widths: 45 10 15 30

   * - Option
     - Type
     - Default
     - Description
   * - ``CONFIG_ESP_BIST_HD_CHALLENGE_WINDOW_US``
     - int
     - 10000
     - Max time for host to answer a Q&A challenge (us)
   * - ``CONFIG_ESP_BIST_HD_MAILBOX_TX_TIMEOUT_US``
     - int
     - 10000
     - Max time for the LP companion to wait on an outgoing LP-to-HP mailbox
       transmission before failing closed (us); keep below
       ``CONFIG_ESP_BIST_WDT_TIMEOUT_US``
   * - ``CONFIG_ESP_BIST_HD_DIAG_TIMEOUT_US``
     - int
     - 50000 (1000000 if RAM audit)
     - Max time for ``DIAG_REQ`` to ``DIAG_RSP`` (us). The companion
       feeds the LP WDT during the wait. The RAM audit raises the
       default because one request marches the whole span. That time
       depends on the span and on ``CONFIG_ESP_BIST_HD_RAM_PARTITION_SIZE``.
   * - ``CONFIG_ESP_BIST_HD_IRQ_LATENCY_BUDGET_US``
     - int
     - 5000
     - Max acceptable Q&A round-trip time (us); must be less than the challenge
       window. Exceeding this with a correct answer triggers safe state
   * - ``CONFIG_ESP_BIST_HD_CHECKPOINT_PERIOD_LOOPS``
     - int
     - 1
     - Max consecutive companion loops without a host checkpoint before safe
       state. Applies from the first runtime loop, so a host that never
       reports still fails closed
   * - ``CONFIG_ESP_BIST_HD_AGENT_READY_TIMEOUT_US``
     - int
     - 1000000
     - Companion wait for ``AGENT_READY`` before safe state (us)
   * - ``CONFIG_ESP_BIST_HD_CHALLENGE_KEY``
     - hex
     - 0xA5A5A5A5
     - Secret key mixed into ``bist_hd_challenge_answer()``; override per
       product

Agent Thread / Task
^^^^^^^^^^^^^^^^^^^

.. list-table::
   :header-rows: 1
   :widths: 45 10 10 35

   * - Option
     - Type
     - Default
     - Description
   * - ``CONFIG_ESP_BIST_HD_AGENT_TASK_STACK``
     - int
     - 3072 (4096 if RAM audit)
     - Agent stack size (bytes); all OSes. The March runs on a separate
       256-byte safe stack.
   * - ``CONFIG_ESP_BIST_HD_AGENT_TASK_PRIO``
     - int
     - 23
     - FreeRTOS priority (ESP-IDF only)
   * - ``CONFIG_ESP_BIST_HD_AGENT_THREAD_COOP_PRIO``
     - int
     - 1
     - ``K_PRIO_COOP()`` index (Zephyr only)

.. _hd-verification:

Verification Evidence
---------------------

Off-Target Unit Tests
^^^^^^^^^^^^^^^^^^^^^

**Protocol / challenge unit test** (``tests/unit/hd_protocol/``):

Validates encode/decode round-trip, CRC-32, and the challenge answer function.
Runs host-native via ``cmake`` + ``ctest``; no device required.

**Companion verdict matrix** (``tests/unit/hd_companion/``):

Drives the real ``bist_hd_companion.c`` state machine against a scripted fake
agent. 31 scenarios cover the judgment logic without hardware:

.. list-table::
   :header-rows: 1
   :widths: 35 65

   * - Scenario
     - What it verifies
   * - ``ready``
     - Normal ``AGENT_READY`` handshake accepted
   * - ``no_ready``
     - Timeout when no ``AGENT_READY`` arrives enters safe state and arms ``LP_WDT``
   * - ``lock_denied``
     - A denied hardware lockdown at init (the host already owns the LP
       permission map) enters safe state and arms ``LP_WDT`` instead of
       continuing unsupervised
   * - ``lock_applied_once``
     - The lockdown runs once at init and is not repeated by LP_WDT arming,
       while ``LP_WDT`` is still armed and re-armed normally
   * - ``ready_wrong_type``
     - Non-``AGENT_READY`` first frame enters safe state and arms ``LP_WDT``
   * - ``postboot_fail``
     - Post-boot BIST failure reports failing status, enters safe state, and arms ``LP_WDT``
   * - ``qa_pass``
     - Correct Q&A answer accepted
   * - ``qa_wrong_value``
     - Wrong answer value triggers safe state
   * - ``qa_wrong_seq``
     - Wrong sequence number triggers safe state
   * - ``qa_wrong_type``
     - Non-``ANSWER`` response triggers safe state
   * - ``qa_silent``
     - No response (timeout) triggers safe state
   * - ``qa_late``
     - Answer arrives after window expires
   * - ``safe_state_latched``
     - Once in safe state, no further WDT feeds or challenges
   * - ``safe_state_wdt_rearm``
     - Safe-state entry immediately arms ``LP_WDT``, waits until
       ``2 * CONFIG_ESP_BIST_WDT_TIMEOUT_US``, and re-arms ``LP_WDT`` to
       recover from any illegal HP warm-reboot ``LP_WDT`` disarm
   * - ``send_timeout``
     - Unacknowledged companion mailbox TX failure enters safe state, arms
       ``LP_WDT`` without hanging, and stays latched
   * - ``runtime_fail``
     - Runtime BIST failure triggers safe state
   * - ``checkpoint_pass``
     - Checkpoints arriving every loop keep the companion running
   * - ``checkpoint_missing``
     - Consecutive loops without a checkpoint trigger safe state
   * - ``checkpoint_never``
     - Host that never sends checkpoints triggers safe state on deadline
   * - ``checkpoint_out_of_order``
     - Decreasing checkpoint ID triggers safe state
   * - ``checkpoint_wrap``
     - Checkpoint ID wrapping past ``UINT32_MAX`` is accepted (not a false
       out-of-order)
   * - ``irq_latency_over_budget``
     - Correct answer exceeding the IRQ latency budget triggers safe state
   * - ``diag_ok``
     - Passing ``DIAG_RSP`` accepted across multiple runtime rounds; one
       RAM request per round marches the whole span
   * - ``diag_fail``
     - ``DIAG_RSP`` returning ``STATUS_FAIL`` triggers safe state
   * - ``diag_silent``
     - Missing host response to ``DIAG_REQ`` (timeout) triggers safe state
   * - ``diag_bad_seq``
     - Mismatched sequence number in ``DIAG_RSP`` triggers safe state
   * - ``diag_wrong_type``
     - Non-``DIAG_RSP`` frame on diagnostic request triggers safe state
   * - ``diag_not_configured``
     - ``STATUS_NOT_CONFIGURED`` response triggers safe state
   * - ``diag_late``
     - ``DIAG_RSP`` exceeding the diagnostic timeout window triggers safe state
   * - ``diag_ram_fail``
     - CPU and CSR pass; ``STATUS_FAIL`` on the RAM audit request triggers
       safe state
   * - ``diag_ram_silent``
     - CPU and CSR pass; no ``DIAG_RSP`` for the RAM audit request triggers
       safe state. The companion feeds the LP WDT during the wait

Agent Checkpoint and Audit Dispatch (``tests/unit/hd_agent/``)
~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~

Host-native tests for the HP agent's private checkpoint counter and command
dispatch. Transport and platform adapters are stubbed; only the agent logic is
verified.

.. list-table::
   :header-rows: 1
   :widths: 35 65

   * - Scenario
     - What it proves
   * - ``checkpoint_first_id``
     - First call emits payload 1 (never 0, avoiding confusion with zeroed memory)
   * - ``checkpoint_step_is_one``
     - Five consecutive calls produce payloads whose unsigned step is exactly 1
   * - ``checkpoint_send_failure_consumes_id``
     - A failed transport send still consumes the ID (gap of 2), so no duplicate
       reaches the companion after a partial frame error
   * - ``diag_req_handled``
     - Incoming ``DIAG_REQ`` is dispatched to ``bist_hd_audit_handle_diag()``
   * - ``diag_ram_audit``
     - ``BIST_HD_AUDIT_RAM`` runs the march with the preempt and IRQ locks held,
       releases both, and commits ``STATUS_OK`` then ``STATUS_FAIL``
   * - ``audit_ctx``
     - Audit-context read/commit: invalid ids and NULL out are rejected,
       committed status and duration are what ``bist_hd_agent_audit_get()``
       returns
   * - ``lock_lp_protection``
     - A failed hardware lockdown aborts ``bist_hd_agent_start()`` before
       ``AGENT_READY`` is sent; a succeeding lockdown runs before
       ``AGENT_READY`` and is not repeated by a second ``bist_hd_agent_start()``

On-Target Fail-Closed Tests
^^^^^^^^^^^^^^^^^^^^^^^^^^^^

**ESP-IDF** (``tests/integration/hd_idf/``):

The test application makes the host misbehave; the companion enters safe state;
the LP WDT resets the chip. Five configurations:

- ``hd_key_mismatch``: HP is built with ``BIST_HD_CHALLENGE_KEY=0x5A5A5A5A``
  (a key the LP companion does not share), so the production answer path
  computes a value the companion rejects.
- ``hd_starved_agent``: HP withholds its agent past the challenge window
  (``CONFIG_BIST_HD_TEST_STARVE_AGENT``). The library creates the agent
  unpinned, so the app holds every HP core above the agent priority; on a
  multi-core target, starving one core alone would let the agent answer from
  another.
- ``hd_skip_checkpoint``: HP answers Q&A challenges correctly but never calls
  ``bist_hd_checkpoint_reached()`` (``CONFIG_BIST_HD_TEST_SKIP_CHECKPOINT``).
  The companion's checkpoint deadline is the only path to safe state, proving
  the checkpoint audit alone triggers the fail-closed reaction.
- ``hd_host_sw_reset``: Explicitly disables ``CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP``
  (``=n``) and calls ``esp_restart()`` (``CONFIG_BIST_HD_TEST_HOST_SW_RESET``)
  after supervision is armed. The unauthorized ``SW_CPU`` warm reboot disarms
  ``LP_WDT`` during ``init_disable_rtc_wdt``; the companion refuses
  re-handshaking, recovers via its ``2 * CONFIG_ESP_BIST_WDT_TIMEOUT_US``
  re-arm check, and escalates the tamper into a full ``WDT`` system reset.
- ``hd_lp_lockdown``: Keeps ``CONFIG_ESP_BIST_HD_LOCK_LP_MEM_PMP=y`` (default)
  and runs ``CONFIG_BIST_HD_TEST_LP_LOCKDOWN`` on ESP32-C5 and ESP32-P4:
  non-destructively probes every active hardware barrier (PMP load/store
  access-fault traps over ``LP_WDT`` and companion LP SRAM across all HP cores,
  companion-owned ``HP2LP_PERI_PMS`` self-lock on ESP32-P4, and ``LP_APM0``
  lock bits on ESP32-C5), confirms companion health
  (``test_HD_lp_lockdown:PASS``), and
  then performs an unguarded LP tamper/stall that forces a full ``LP_WDT``
  system reset. ESP32-C6 lacks overlapping PMP and is excluded from this test.

The pytest (``pytest_device_hd_idf.py``) asserts:

#. ``test_HD_agent_ready:PASS``
#. ``test_BIST_postboot:PASS``
#. ``test_HD_safe_dma_pool:PASS``
#. ``test_HD_fail_closed_armed:PASS``
#. ``test_HD_lp_lockdown:PASS`` (on ``hd_lp_lockdown``)
#. ``rst:0x10 (LP_WDT_SYS|RTC_WDT_SYS|CHIP_LP_WDT_RESET)``

Targets: ESP32-C5, ESP32-C6, ESP32-P4 (``hd_lp_lockdown``: ESP32-C5, ESP32-P4).

**Zephyr** (``tests/integration/hd_zephyr/``):

Twister test cases:

- ``bist.hd.selftest`` -- happy path via ztest (includes ``test_hd_lp_lockdown``
  on ESP32-C5 and ESP32-P4; skipped on ESP32-C6).
- ``bist.hd.reset_cause`` -- starvation triggers reboot; second boot checks
  ``hwinfo`` for ``RESET_WATCHDOG``.
- ``bist.hd.key_mismatch`` -- HP key mismatch causes WDT reset.
- ``bist.hd.starved_agent`` -- starvation causes WDT reset (console harness).
- ``bist.hd.skip_checkpoint`` -- HP answers Q&A correctly but never sends
  checkpoints; checkpoint deadline alone causes WDT reset (console harness).
- ``bist.hd.lp_lockdown`` -- probes PMP ``LP_WDT`` and companion LP SRAM deny
  (C5/P4), companion-owned ``HP2LP_PERI_PMS`` self-lock (P4), and ``LP_APM0``
  region and REE0 master locks (C5), logs ``test_HD_lp_lockdown:PASS``, and
  executes an unguarded LP tamper/stall that resets the SoC (console harness;
  ESP32-C6 excluded).

Platforms: ESP32-C5, ESP32-C6, ESP32-P4.

**Fail-closed stimulus lives in the test application, not in the library.** The
shipped library contains no test-only branches: a fail-closed build and a
product build differ only in the test app's code and Kconfig. If a
``CONFIG_*_INJECT_*`` option or an ``inject_fault`` hook reappears under
``src/bist/``, the gate no longer proves anything about the shipped library.

The LP companion image is identical in the samples and in the test apps: it is
the element under test, so it is always built exactly as a product would build
it. Every difference is on the HP side.

Per-Platform Verification Depth
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

.. list-table::
   :header-rows: 1
   :widths: 20 40 40

   * - Platform
     - Device-tested evidence
     - Coverage scope
   * - ESP-IDF
     - pytest happy-path + fail-closed (key mismatch, starved agent, skip
       checkpoint, illegal host ``SW_CPU`` warm reset); targets ESP32-C5, C6, P4
     - Q&A, checkpoint, IRQ latency, CPU/CSR, RAM March, ``LP_WDT`` tamper
       recovery — pass; fail-closed via starve (DIAG timeout), ``esp_restart()``
       escalation, and unit ``diag_fail`` / ``diag_ram_fail``
   * - Zephyr
     - Twister ztest + console harness (selftest, reset_cause, key_mismatch,
       starved_agent, skip_checkpoint); targets ESP32-C5, C6, P4
     - Q&A, checkpoint, IRQ latency, CPU/CSR, RAM March — pass; fail-closed
       via starve (DIAG timeout) and unit ``diag_fail`` / ``diag_ram_fail``

Healthy silicon does not produce a CPU/CSR or RAM ``STATUS_FAIL`` payload,
so device fail-closed for those audits is a missing ``DIAG_RSP`` (the
existing starve configuration). A RAM audit that returns ``STATUS_FAIL``,
or that never answers while earlier audits did, is covered by
``diag_ram_fail`` and ``diag_ram_silent``. Late answers, wrong sequence,
wrong type, and FAIL payload remain unit-only on every platform.

.. _hd-references:

References
----------

Internal
^^^^^^^^

- :doc:`software_architecture` -- standalone-centric architecture overview
- :doc:`module_design_and_coding` -- STL algorithm design (CPU, RAM, flash,
  stack, clock, etc.)
- :doc:`software_safety_requirements` -- IEC 60730 mapping for the library
- ``src/bist/include/bist_hd_protocol.h`` -- shared protocol header
- ``src/bist/bist_hd_challenge.c`` -- Q&A answer function
- ``src/bist/companion/bist_hd_companion.c`` -- companion state machine
- ``src/bist/host/bist_hd_agent.c`` -- agent worker loop
- ``src/bist/Kconfig`` -- Host Diagnostics configuration
- ``samples/idf/`` -- IDF sample
- ``samples/zephyr/`` -- Zephyr sample
- ``tests/integration/hd_idf/`` -- IDF fail-closed validation
- ``tests/integration/hd_zephyr/`` -- Zephyr fail-closed validation
- ``tests/unit/hd_agent/`` -- off-target agent checkpoint counter tests
- ``tests/unit/hd_companion/`` -- off-target companion verdict matrix
- ``tests/unit/hd_protocol/`` -- protocol and challenge unit tests

External
^^^^^^^^

- IEC 60730-1 Annex H -- Class B control themes (program sequence, time-slot,
  variable/invariable memory)
- IEC 61508 -- independent and diverse channels, diagnostic coverage (when
  industrial SIL claims are in scope; used for independence vocabulary)
- ISO 26262 -- FFI and mixed-criticality framing (when automotive claims are in
  scope; used for independence vocabulary)

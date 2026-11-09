API Reference
========================

Main API
--------

.. include-build-file:: inc/bist_esp.inc
.. include-build-file:: inc/bist_core.inc

Error Types & Return Codes
---------------------------

.. include-build-file:: inc/bist_esp_types.inc

CPU Tests
---------

.. include-build-file:: inc/bist_cpu_regs.inc
.. include-build-file:: inc/bist_cpu_regs_reciprocal.inc
.. include-build-file:: inc/bist_cpu_csr_regs.inc
.. include-build-file:: inc/bist_cpu_csr_regs_reciprocal.inc
.. include-build-file:: inc/bist_cpu_instructions.inc
.. include-build-file:: inc/bist_cpu_stack.inc
.. include-build-file:: inc/bist_pc.inc
.. include-build-file:: inc/bist_pc_reciprocal.inc

Interrupt Tests
---------------

.. include-build-file:: inc/bist_interrupt.inc
.. include-build-file:: inc/bist_interrupt_reciprocal.inc

Memory Tests
------------

.. include-build-file:: inc/bist_ram.inc
.. include-build-file:: inc/bist_flash.inc
.. include-build-file:: inc/bist_flash_reciprocal.inc

Clock Tests
-----------

.. include-build-file:: inc/bist_clock_fail.inc

Watchdog Tests
--------------

.. include-build-file:: inc/bist_wdt.inc

GPIO Tests
----------

.. include-build-file:: inc/bist_gpio.inc
.. include-build-file:: inc/bist_gpio_reciprocal.inc

ADC Tests
---------

.. include-build-file:: inc/bist_adc.inc
.. include-build-file:: inc/bist_adc_reciprocal.inc

Utilities & Metrics
-------------------

.. include-build-file:: inc/bist_metrics.inc

Multi-Core Dispatch
-------------------

.. include-build-file:: inc/bist_multicore.inc

Driver Interfaces
-----------------

.. include-build-file:: inc/wdt.inc
.. include-build-file:: inc/gpio.inc
.. include-build-file:: inc/adc_oneshot.inc
.. include-build-file:: inc/esp_timer.inc
.. include-build-file:: inc/bist_log.inc

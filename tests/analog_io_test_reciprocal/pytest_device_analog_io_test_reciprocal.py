import time

import pytest

from tests.idf_targets import pytestmark  # noqa: F401

# CONFIG_ESP_BIST_ADC_PERCENT_DEVIATION defaults to 6, so the agreement window is
# 4095 * 6 / 100 = 245 raw codes. One code more must fail the comparison.
RAW_MISMATCH = "set bist_adc_input_shared_results[1].raw = bist_adc_input_shared_results[0].raw + 246"


def test_adc_input_reciprocal_success(dut, target):
    if target != "esp32p4":
        pytest.skip("Reciprocal ADC input test is ESP32-P4 only")

    tests_names = [
        "test_BIST_Adc_Input_Reciprocal",
        "test_BIST_Adc_Input_Reciprocal_Invalid_Args",
    ]
    expected_outputs = [f"{test}:PASS" for test in tests_names]

    # expect from what esptool.py printed to sys.stdout
    for expected_output in expected_outputs:
        dut.expect(expected_output)


def adc_input_reciprocal_error_test(
    openocd_dut, gdb_instance, dut, test_name, test_bp, inject_cmd
):
    expected_output = "{}:FAIL".format(test_name)
    script = """
    #connect to remote server
    target remote 127.0.0.1:3333
    mon reset halt
    maintenance flush register-cache
    monitor gdb breakpoint_override hard

    # Set a breakpoint at the specific address
    tb {}
    commands
        {}
        monitor step
        monitor resume
    end
    continue
    """.format(test_bp, inject_cmd)
    time.sleep(1)
    with openocd_dut.run():
        gdb_process = gdb_instance.attach(script)
        time.sleep(5)  # Wait for GDB to attach and run the script
        try:
            dut.expect(expected_output, timeout=30)
        finally:
            gdb_instance.stop(gdb_process)


@pytest.mark.injection
def test_adc_input_reciprocal_mismatch_core1_device(
    openocd_dut, gdb_instance, dut, target
):
    """Core 1 compares the slots first and must reject the corrupted sample."""
    if target != "esp32p4":
        pytest.skip("Reciprocal ADC input test is ESP32-P4 only")

    adc_input_reciprocal_error_test(
        openocd_dut,
        gdb_instance,
        dut,
        "test_BIST_Adc_Input_Reciprocal",
        "bist_adc_input_verify_core0_on_core1",
        RAW_MISMATCH,
    )


@pytest.mark.injection
def test_adc_input_reciprocal_mismatch_core0_device(
    openocd_dut, gdb_instance, dut, target
):
    """Corrupt after the Core 1 check so Core 0's own comparison rejects it."""
    if target != "esp32p4":
        pytest.skip("Reciprocal ADC input test is ESP32-P4 only")

    adc_input_reciprocal_error_test(
        openocd_dut,
        gdb_instance,
        dut,
        "test_BIST_Adc_Input_Reciprocal",
        "bist_adc_input_verify_core1_on_core0",
        RAW_MISMATCH,
    )

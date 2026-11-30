import queue

from tests.idf_targets import pytestmark  # noqa: F401


def wdt_test_routine(
    qemu_debug_instance,
    gdb_instance,
    test_name,
    test_bp,
    injected_value,
    expected_output,
):
    qemu, qemu_process, output_queue = qemu_debug_instance
    gdb = gdb_instance
    expected_output = "{}:{}".format(test_name, expected_output)
    output_lines = []
    script = """
    #connect to remote server
    target remote :1234

    # Set a breakpoint at the specific address
    tb {}
    commands
        set wdt_timeout_us={}
        continue
    end
    continue
    """.format(test_bp, injected_value)
    gdb_process = gdb_instance.attach(script)
    try:
        # Attempt to read all current output from QEMU
        while True:
            line = output_queue.get(timeout=10)  # Use a timeout to wait for output
            output_lines.append(line)
            if expected_output in line:
                break
    except queue.Empty:
        print("No more output from QEMU.")

    gdb.stop(gdb_process)
    assert any(expected_output in line for line in output_lines), (
        "Expected output not found in QEMU output"
    )


def test_wdt_error(qemu_debug_instance, gdb_instance, target):
    wdt_test_routine(
        qemu_debug_instance,
        gdb_instance,
        "test_BIST_WDT",
        "bist_test_wdt_timeout",
        "1000000",
        "FAIL",
    )


def test_wdt_success(qemu_debug_instance, gdb_instance, target):
    wdt_test_routine(
        qemu_debug_instance,
        gdb_instance,
        "test_BIST_WDT",
        "bist_test_wdt_timeout",
        "10000",
        "PASS",
    )

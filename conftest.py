"""
Configuration and fixtures for pytest to support QEMU, OpenOCD and GDB testing on RISC-V ESP32 architecture.

This module provides classes and pytest fixtures to manage QEMU emulation, OpenOCD instance
and GDB debugging sessions for ESP32 RISC-V based projects.

Classes:
        QEMU_RISCV: Manages QEMU emulation process for a given target.
        GDB_RISCV: Manages GDB debugging session with script execution.
        OpenOCD: Manages OpenOCD for on-device fault injection (ESP-IDF-inspired).

Fixtures:
        qemu_instance: Provides a running QEMU instance for testing.
        qemu_debug_instance: Provides a running QEMU instance in debug mode (with GDB support).
        gdb_instance: Provides a GDB debugger instance for debugging.
        config / build_dir: ESP-IDF-style multi-config binary resolution
            (build_<target>_<config> → build_<target> → build_<config> → build).
        openocd_instance: OpenOCD session for device JTAG/USB-JTAG.

Command-line Options:
        --executable: Name of the executable file (without extension) to be tested/debugged.
        --injection: Include tests marked ``injection``; they are excluded by default.

QEMU uses the same ``target`` as idf-ci (``@pytest.mark.parametrize`` / ``tests/idf_targets.py``), not a separate CLI flag.
"""

from __future__ import annotations

import contextlib
import logging
import os
import queue
import re
import socket
import subprocess
import threading
import signal
import time
import pexpect

import pytest

OPENOCD_BOARD_CFG = {
    "esp32c3": "board/esp32c3-builtin.cfg",
    "esp32c5": "board/esp32c5-builtin.cfg",
    "esp32c6": "board/esp32c6-builtin.cfg",
    "esp32c61": "board/esp32c61-builtin.cfg",
    "esp32h2": "board/esp32h2-builtin.cfg",
    "esp32p4": "board/esp32p4-builtin.cfg",
    "esp32h4": "board/esp32h4-builtin.cfg",
}

OPENOCD_APPIMAGE_OFFSET = {
    "esp32c3": "0x1000",
    "esp32c5": "0x1000",
    "esp32c6": "0x1000",
    "esp32c61": "0x1000",
    "esp32h2": "0x1000",
    "esp32p4": "0x2000",
    "esp32h4": "0x2000",
}


class QEMU_RISCV(object):
    def __init__(self, directory=None, executable=None, target="esp32c3"):
        if directory is None or not os.path.isdir(directory):
            raise ValueError("Directory must be specified.")
        if executable is None:
            executable = os.path.basename(os.path.normpath(directory))
            drive_path = os.path.join(directory, "build", executable + ".bin")
            if not os.path.isfile(drive_path):
                raise ValueError(
                    f"Executable {drive_path} not found in build directory."
                )
            print(
                f"Executable is not specified. Using the default executable: {executable}"
            )

        self.current_dir = directory
        self.executable = executable
        self.target = target

    def start(self, debug=False):
        """Starts QEMU and returns the process and output queue."""
        qemu_image = "{}_qemu_image.bin".format(self.executable)
        drive = "file={}/build/{},if=mtd,format=raw".format(
            self.current_dir, qemu_image
        )
        qemu_command = [
            "qemu-system-riscv32",
            "-nographic",
            "-icount",
            "3",
            "-machine",
            self.target,
            "-drive",
            drive,
        ]
        if debug:
            qemu_command = [
                "qemu-system-riscv32",
                "-s",
                "-S",
                "-nographic",
                "-icount",
                "3",
                "-machine",
                self.target,
                "-drive",
                drive,
            ]
        print("Starting QEMU with command: " + " ".join(qemu_command))
        qemu_process = subprocess.Popen(
            qemu_command,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
            universal_newlines=True,
        )
        output_queue = queue.Queue()

        # Function to read process output in a separate thread
        def enqueue_output(out, queue):
            for line in iter(out.readline, ""):
                self.log(line)
                queue.put(line)
            out.close()

        # Start threads for reading stdout and stderr
        threading.Thread(
            target=enqueue_output, args=(qemu_process.stdout, output_queue)
        ).start()
        threading.Thread(
            target=enqueue_output, args=(qemu_process.stderr, output_queue)
        ).start()
        return qemu_process, output_queue

    def stop(self, qemu_process):
        """Terminates the QEMU process."""
        print("Terminating QEMU process.")
        # Check if the process is still running
        if qemu_process.poll() is None:
            # Try to terminate the process using SIGTERM
            qemu_process.terminate()
            try:
                # Wait for the process to terminate, giving it a chance to clean up
                qemu_process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                # If the process does not terminate within the timeout, force kill it
                qemu_process.kill()
                qemu_process.wait()  # Wait again to ensure the process has been killed

    def log(self, message):
        """Logs a message."""
        print("QEMU: " + message)


class GDB_RISCV(object):
    TEMP_FILE_NAME = "gdb_script_temp.gdb"

    def __init__(self, directory=None, executable=None):
        if directory is None or not os.path.isdir(directory):
            raise ValueError("Directory must be specified.")
        if executable is None:
            executable = os.path.basename(os.path.normpath(directory))
            drive_path = os.path.join(directory, "build", executable + ".bin")
            if not os.path.isfile(drive_path):
                raise ValueError(
                    f"Executable {drive_path} not found in build directory."
                )
            print(
                f"Executable is not specified. Using the default executable: {executable}"
            )

        self.current_dir = directory
        self.executable = executable
        self.temp_file_path = os.path.join(self.current_dir, self.TEMP_FILE_NAME)
        self._gdb_process = None
        # Set for tests on the shared QEMU: reset it right after connecting.
        self.qemu_reset = False

    def attach(self, script):
        if self.qemu_reset:
            script = re.sub(
                r"^(\s*target remote .*)$",
                r"\1\nmonitor system_reset",
                script,
                count=1,
                flags=re.MULTILINE,
            )
        # Creates a temporary file with script content
        with open(self.temp_file_path, "w") as file:
            file.write(script)
        # Starts GDB and runs the script
        elf_file = "{}.elf".format(self.executable)
        gdb_command = [
            "riscv32-esp-elf-gdb",
            f"{self.current_dir}/build/{elf_file}",
            "-q",
            f"--command={self.temp_file_path}",
        ]
        print("Starting GDB with command: " + " ".join(gdb_command))
        self._gdb_process = subprocess.Popen(gdb_command)
        return self._gdb_process

    def stop(self, gdb_process=None):
        """Terminates the GDB process and removes the temporary script file."""
        proc = gdb_process or self._gdb_process
        if os.path.exists(self.temp_file_path):
            print("Removing temporary files.")
            os.remove(self.temp_file_path)
        if proc is not None:
            print("Terminating GDB process.")
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
        self._gdb_process = None


class OpenOCD(object):
    MAX_RETRIES = 3
    RETRY_DELAY = 1
    GDB_PORT = 3333
    TCL_PORT = 6666
    LOCALHOST = "127.0.0.1"

    def __init__(self, target):
        if target not in OPENOCD_BOARD_CFG:
            raise ValueError(f"No OpenOCD board config mapped for target '{target}'")
        if target not in OPENOCD_APPIMAGE_OFFSET:
            raise ValueError(f"No OpenOCD appimage_offset mapped for target '{target}'")
        self.target = target
        self.board_cfg = OPENOCD_BOARD_CFG[target]
        self.appimage_offset = OPENOCD_APPIMAGE_OFFSET[target]
        self.proc = None

    def __enter__(self):
        return self

    def __exit__(self, exception_type, exception_value, exception_traceback):
        self.kill()

    def run(self):
        """
        Start OpenOCD and return ``self`` for use as a context manager.
        """
        openocd_scripts = os.getenv("OPENOCD_SCRIPTS")
        if not openocd_scripts:
            raise RuntimeError(
                "OPENOCD_SCRIPTS is not set. Source IDF export.sh "
                "(and install openocd-esp32 if needed)."
            )

        args = [
            "-s",
            openocd_scripts,
            "-c",
            "set ESP_RTOS none",
            "-f",
            self.board_cfg,
            "-c",
            "init",
            "-c",
            "halt",
            "-c",
            f"esp appimage_offset {self.appimage_offset}",
            "-c",
            "echo bist_openocd_ready",
        ]
        ocd_env = os.environ.copy()

        for attempt in range(1, self.MAX_RETRIES + 1):
            try:
                print(
                    f"Starting OpenOCD (attempt {attempt}/{self.MAX_RETRIES}): "
                    f"openocd {' '.join(args)}"
                )
                self.proc = pexpect.spawn(
                    command="openocd",
                    args=args,
                    timeout=10,
                    encoding="utf-8",
                    codec_errors="ignore",
                    env=ocd_env,
                )
                if self.proc and self.proc.isalive():
                    self.proc.expect_exact("bist_openocd_ready", timeout=30)
                    self._start_drain()
                    return self
            except Exception as e:
                logging.error("OpenOCD start failed (%s): %s", type(e).__name__, e)
                self.kill()
            time.sleep(self.RETRY_DELAY)

        raise RuntimeError(f"Failed to run OpenOCD after {self.MAX_RETRIES} attempts")

    def _start_drain(self):
        """Read OpenOCD output in the background. Nobody reads the pty after
        startup, and OpenOCD blocks once the pty buffer is full."""
        proc = self.proc
        read_size = 4096

        def drain():
            while True:
                try:
                    proc.read_nonblocking(read_size, timeout=0.5)
                except pexpect.TIMEOUT:
                    continue
                except Exception:
                    return

        threading.Thread(target=drain, daemon=True).start()

    def tcl(self, command, timeout=2):
        """Run ``command`` on the OpenOCD TCL port and return its result."""
        with socket.create_connection((self.LOCALHOST, self.TCL_PORT), timeout) as s:
            s.settimeout(timeout)
            s.sendall(command.encode() + b"\x1a")
            reply = b""
            while not reply.endswith(b"\x1a"):
                chunk = s.recv(4096)
                if not chunk:
                    break
                reply += chunk
        return reply.rstrip(b"\x1a").decode(errors="ignore").strip()

    def is_healthy(self):
        """True if OpenOCD runs and still reaches the target over JTAG."""
        if self.proc is None or not self.proc.isalive():
            return False
        try:
            state = self.tcl("[target current] curstate")
        except OSError:
            return False
        return state in ("running", "halted", "debug-running")

    def kill(self):
        if self.proc is not None and self.proc.isalive():
            print("Terminating OpenOCD process.")
            self.proc.terminate(force=False)
            deadline = time.monotonic() + 5
            while self.proc.isalive() and time.monotonic() < deadline:
                time.sleep(1)
            if self.proc.isalive():
                self.proc.kill(signal.SIGKILL)
        self.proc = None


def _cli_target(request):
    cli_target = request.config.getoption("target", None)
    if not cli_target or cli_target == "auto":
        raise ValueError(
            "OpenOCD injection requires an explicit --target=<soc> "
            "(e.g. --target=esp32c6), not 'auto'"
        )
    return cli_target


@pytest.fixture
def qemu_instance(request, target):
    executable = request.config.getoption("--executable")
    qemu = QEMU_RISCV(
        os.path.dirname(request.fspath), executable=executable, target=target
    )
    qemu_process, output_queue = qemu.start()
    yield qemu, qemu_process, output_queue
    qemu.stop(qemu_process)


class QemuDebugSession(object):
    """One debug QEMU (``-s -S``) for all tests of a module.

    Each test's GDB script resets it with ``monitor system_reset`` right after
    connecting (see ``GDB_RISCV.qemu_reset``). Connecting to the GDB stub
    pauses the VM, so the reset and the breakpoints happen before the app runs.
    """

    GDB_PORT = 1234
    LOCALHOST = "127.0.0.1"

    def __init__(self):
        self.qemu = None
        self.process = None
        self.output_queue = None
        self._key = None

    def get(self, directory, executable, target):
        key = (directory, executable, target)
        if self.process is not None and (
            self.process.poll() is not None or key != self._key
        ):
            print("QEMU exited or the image changed, restarting it.")
            self.stop()
        if self.process is None:
            self.qemu = QEMU_RISCV(directory, executable=executable, target=target)
            self.process, self.output_queue = self.qemu.start(debug=True)
            self._key = key
        else:
            print("Reusing running QEMU.")
            self._drain()
        return self.qemu, self.process, self.output_queue

    def pause(self):
        """Clear the test's breakpoints and pause the VM between tests.

        The test's GDB is killed, not detached, so its breakpoints stay in
        QEMU. A new connection clears them on the first core only, so on
        multi-core targets a later test could stop on one. A detach clears
        them on all cores (and resumes the VM); the second connection pauses
        the VM again. GDB turns on multiprocess mode and QEMU keeps it across
        connections, so the detach names process 1 (``D;1``), which holds
        all cores.
        """
        if self.process is None or self.process.poll() is not None:
            return
        with contextlib.suppress(OSError):
            with socket.create_connection(
                (self.LOCALHOST, self.GDB_PORT), timeout=2
            ) as sock:
                sock.sendall(b"$D;1#b0")
                reply = b""
                while not re.search(rb"\$(OK|E\d\d)#", reply):
                    data = sock.recv(64)
                    if not data:
                        break
                    reply += data
            socket.create_connection((self.LOCALHOST, self.GDB_PORT), timeout=2).close()

    def _drain(self):
        """Drop output the app printed after the previous test finished reading."""
        stale = 0
        while True:
            try:
                self.output_queue.get(timeout=0.05)
                stale += 1
            except queue.Empty:
                break
        if stale:
            print(f"Dropped {stale} QEMU output lines from the previous test.")

    def stop(self):
        if self.process is not None:
            self.qemu.stop(self.process)
        self.qemu = self.process = self.output_queue = self._key = None


@pytest.fixture(scope="module")
def _qemu_debug_session():
    session = QemuDebugSession()
    yield session
    session.stop()


@pytest.fixture
def qemu_debug_instance(request, target, _qemu_debug_session):
    executable = request.config.getoption("--executable")
    yield _qemu_debug_session.get(os.path.dirname(request.fspath), executable, target)
    _qemu_debug_session.pause()


@pytest.fixture
def gdb_instance(request):
    executable = request.config.getoption("--executable")
    gdb = GDB_RISCV(os.path.dirname(request.fspath), executable=executable)
    gdb.qemu_reset = "qemu_debug_instance" in request.fixturenames
    yield gdb
    if gdb._gdb_process is not None:
        gdb.stop()


class OpenOCDSession(object):
    """One OpenOCD for all injection tests of a module.

    ``run()`` reuses the running OpenOCD while it still reaches the target and
    starts a new one otherwise, for example after an RTS reset or flash, which
    also resets the on-chip USB-JTAG. GDB disconnects at the end of each test;
    OpenOCD keeps running until the module ends.
    """

    def __init__(self, target):
        self.target = target
        self.ocd = None

    @contextlib.contextmanager
    def run(self):
        if self.ocd is None or not self.ocd.is_healthy():
            if self.ocd is not None:
                print("OpenOCD lost the target, restarting it.")
                self.ocd.kill()
            self.ocd = OpenOCD(target=self.target).run()
        else:
            print("Reusing running OpenOCD.")
        yield self.ocd

    def kill(self):
        if self.ocd is not None:
            self.ocd.kill()
            self.ocd = None


@pytest.fixture(scope="module")
def _openocd_session(request):
    target = _cli_target(request)
    print(
        f"OpenOCD using CLI --target={target} -> {OPENOCD_BOARD_CFG[target]}, "
        f"appimage_offset {OPENOCD_APPIMAGE_OFFSET[target]}"
    )
    session = OpenOCDSession(target)
    yield session
    session.kill()


@pytest.fixture
def openocd_dut(_openocd_session):
    return _openocd_session


def pytest_addoption(parser):
    """Add custom command-line options for pytest."""
    parser.addoption(
        "--executable",
        action="store",
        help="Name of the executable (without file extension). ",
    )
    parser.addoption(
        "--injection",
        action="store_true",
        default=False,
        help="Include fault-injection tests (excluded by default).",
    )


def pytest_generate_tests(metafunc):
    """Give injection tests a plain serial console."""
    definition = metafunc.definition
    if definition.get_closest_marker("injection") and not definition.get_closest_marker(
        "injection_rts_reset"
    ):
        metafunc.parametrize("embedded_services", ["serial"], indirect=True)


@pytest.fixture
def port(request):
    """``--port``, else ``ESPPORT``. pytest-embedded reads ``ESPPORT`` only for
    the ``esp`` service, and injection tests use plain ``serial``."""
    return request.config.getoption("port", None) or os.getenv("ESPPORT")


def pytest_collection_modifyitems(config, items):
    """Exclude hardware fault-injection tests unless explicitly requested."""
    if config.getoption("--injection"):
        return

    selected = []
    deselected = []
    for item in items:
        if item.get_closest_marker("injection"):
            deselected.append(item)
        else:
            selected.append(item)

    if deselected:
        config.hook.pytest_deselected(items=deselected)
        items[:] = selected


@pytest.fixture
def config(request: pytest.FixtureRequest) -> str | None:
    """sdkconfig.ci.<config> name from @pytest.mark.parametrize('config', ...)."""
    return getattr(request, "param", None)


@pytest.fixture
def build_dir(
    request: pytest.FixtureRequest,
    app_path: str,
    target: str | None,
    config: str | None,
) -> str:
    """
    Resolve a local build directory the same way ESP-IDF examples do:

    1. build_<target>_<config>
    2. build_<target>
    3. build_<config>
    4. build
    """
    check_dirs: list[str] = []
    build_dir_arg = request.config.getoption("build_dir", None)
    if (
        build_dir_arg
        and "{target}" not in str(build_dir_arg)
        and "{config}" not in str(build_dir_arg)
    ):
        check_dirs.append(build_dir_arg)

    if target is not None and config is not None:
        check_dirs.append(f"build_{target}_{config}")
    if target is not None:
        check_dirs.append(f"build_{target}")
    if config is not None:
        check_dirs.append(f"build_{config}")
    check_dirs.append("build")

    for check_dir in check_dirs:
        binary_path = os.path.join(app_path, check_dir)
        if os.path.isdir(binary_path):
            logging.info("found valid binary path: %s", binary_path)
            return check_dir
        logging.warning(
            "checking binary path: %s... missing... try another place", binary_path
        )

    raise ValueError(
        f'no build dir valid. Please build the binary via "idf.py -B {check_dirs[0]} build" '
        f"and run pytest again"
    )

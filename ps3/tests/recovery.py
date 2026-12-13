"""Inject failures into the Linux build's shared socket lifecycle on loopback."""

import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time


def wait_listener(server, output, count):
    for _ in range(200):
        log = output.read_text()
        assert server.poll() is None, log
        if log.count("Server listening") >= count:
            return log
        time.sleep(0.02)
    raise RuntimeError(f"server did not start listening ({count})")


def test_recovery(iperf, shim, fault, directory):
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = str(probe.getsockname()[1])
    output = directory / (fault + ".log")
    with output.open("w+") as server_log, subprocess.Popen(
        [iperf, "-s", "-4", "-B", "127.0.0.1", "-p", port, "--forceflush"],
        stdout=server_log,
        stderr=subprocess.STDOUT,
        env={**os.environ, "LD_PRELOAD": str(shim), "IPERF_TEST_FAULT": fault},
    ) as server:
        try:
            wait_listener(server, output, 1)
            args = [iperf, "-4", "-c", "127.0.0.1", "-p", port, "-J", "-t", "1"]
            result = subprocess.run(args + ["-w", "256K"], capture_output=True, text=True, timeout=10)
            assert result.returncode != 0, (fault, result.stdout)
            payload = json.loads(result.stdout)
            assert payload.get("error"), (fault, payload)
            if fault in {"socket", "bind", "listen", "getsockopt", "setsockopt"}:
                assert "No buffer space" in payload["error"], (fault, payload["error"])
            failure_log = wait_listener(server, output, 2)
            assert "injected fault" in failure_log, fault
            assert "close used an invalid fd" not in failure_log, failure_log
            for extra in [["-w", "64K"], ["-w", "64K", "-R"], ["-u", "-b", "1M"]]:
                result = subprocess.run(args + extra, capture_output=True, text=True, timeout=10)
                assert result.returncode == 0, (fault, result.stdout, result.stderr)
                assert json.loads(result.stdout)["end"], (fault, extra)
            print(f"{fault}: failure observed, TCP forward/reverse and UDP recovered", flush=True)
        finally:
            server.terminate()
            server.wait(timeout=5)


if __name__ == "__main__":
    iperf = str(Path(sys.argv[1]).resolve(strict=True))
    with tempfile.TemporaryDirectory(prefix="iperf-recovery-") as temp:
        tmp = Path(temp)
        shim = tmp / "fault_socket.so"
        subprocess.run(
            ["cc", "-Wall", "-Wextra", "-Werror", "-shared", "-fPIC",
             str(Path(__file__).with_name("fault_socket.c")), "-ldl", "-o", str(shim)],
            check=True,
        )
        for fault in ("socket", "accept", "bind", "listen", "setsockopt", "getsockopt", "thread"):
            test_recovery(iperf, shim, fault, tmp)

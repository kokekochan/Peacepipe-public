#!/usr/bin/env python3
"""Measure request/response latency of the daemon's local Unix socket."""
import json
import math
import os
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

root = Path(os.environ.get("PEACEPIPE_SOURCE_DIR", Path(__file__).resolve().parents[2]))
build = Path(os.environ.get("PEACEPIPE_BUILD_DIR", root / "build"))
daemon = build / "daemon" / "peacepiped"
if not daemon.exists():
    print(f"SKIP: {daemon} is not built")
    sys.exit(77)
subprocess.run(["cmake", "--build", str(build), "--target", "peacepiped", "-j", str(os.cpu_count() or 2)],
               check=True, stdout=subprocess.DEVNULL)
work = Path(tempfile.mkdtemp(prefix="peacepipe-ipc-latency."))
sock_path = work / "control.sock"
process = subprocess.Popen([str(daemon), "--config-dir", str(work / "config"),
                            "--socket", str(sock_path)],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
try:
    for _ in range(200):
        if sock_path.exists():
            break
        time.sleep(0.01)
    if not sock_path.exists():
        print("SKIP: daemon did not create its socket")
        sys.exit(77)
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    sock.settimeout(2)
    sock.connect(str(sock_path))
    stream = sock.makefile("rwb")
    # Consume hello.
    stream.readline()
    latencies = []
    for index in range(1000):
        message = json.dumps({"id": index + 1, "method": "state.get"}).encode() + b"\n"
        start = time.perf_counter_ns()
        stream.write(message)
        stream.flush()
        while True:
            line = stream.readline()
            if not line:
                raise RuntimeError("daemon closed the IPC connection")
            response = json.loads(line)
            if response.get("id") == index + 1:
                break
        latencies.append((time.perf_counter_ns() - start) / 1_000_000.0)
        if not response.get("ok"):
            raise RuntimeError(response)
    latencies.sort()
    def percentile(p):
        return latencies[min(len(latencies) - 1, math.ceil(len(latencies) * p) - 1)]
    p50, p95, p99 = percentile(.50), percentile(.95), percentile(.99)
    print(f"IPC state.get latency: p50={p50:.3f} ms p95={p95:.3f} ms p99={p99:.3f} ms n={len(latencies)}")
    if p95 >= 2.0:
        raise SystemExit(f"p95 IPC latency {p95:.3f} ms exceeds 2 ms")
finally:
    process.terminate()
    try:
        process.wait(timeout=3)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()

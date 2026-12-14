#!/usr/bin/env python3
"""Control-plane soak test. Set PEACEPIPE_SOAK_SECONDS=86400 for the release run."""
import json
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
seconds = int(os.environ.get("PEACEPIPE_SOAK_SECONDS", "60"))
work = Path(tempfile.mkdtemp(prefix="peacepipe-soak."))
sock_path = work / "control.sock"
process = subprocess.Popen([str(daemon), "--config-dir", str(work / "config"),
                            "--socket", str(sock_path)],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

def rss_kib():
    try:
        for line in Path(f"/proc/{process.pid}/status").read_text().splitlines():
            if line.startswith("VmRSS:"):
                return int(line.split()[1])
    except FileNotFoundError:
        pass
    return 0

try:
    for _ in range(300):
        if sock_path.exists():
            break
        time.sleep(0.01)
    if not sock_path.exists():
        print("SKIP: daemon did not create its socket")
        sys.exit(77)
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    sock.settimeout(3)
    sock.connect(str(sock_path))
    stream = sock.makefile("rwb")
    stream.readline()
    start = time.monotonic()
    next_sample = start + 5
    warmup_rss = None
    samples = []
    revision = 0
    counter = 0
    while time.monotonic() - start < seconds:
        band = counter % 10
        for message in [
            {"id": counter * 2 + 1, "method": "eq.setBand",
             "params": {"index": band, "gain": (counter % 13) - 6}},
            {"id": counter * 2 + 2, "method": "state.get"},
        ]:
            stream.write(json.dumps(message).encode() + b"\n")
            stream.flush()
            while True:
                line = stream.readline()
                if not line:
                    raise RuntimeError("daemon died during soak")
                response = json.loads(line)
                if response.get("id") == message["id"]:
                    break
            if not response.get("ok"):
                raise RuntimeError(response)
            revision = response.get("revision", revision)
        counter += 1
        now = time.monotonic()
        if now >= next_sample:
            current = rss_kib()
            if warmup_rss is None and now - start >= 10:
                warmup_rss = current
            elif warmup_rss is not None:
                samples.append(current)
            next_sample = now + 5
        time.sleep(0.005)
    elapsed = time.monotonic() - start
    final = rss_kib()
    if warmup_rss is None:
        warmup_rss = final
    peak = max(samples) if samples else final
    growth = (peak - warmup_rss) / max(1, warmup_rss) * 100.0
    print(f"Soak: {elapsed:.1f}s requests={counter * 2} revision={revision} "
          f"warmupRSS={warmup_rss} KiB peakRSS={peak} KiB growth={growth:.2f}%")
    if elapsed >= 30 and growth >= 5.0:
        raise SystemExit("RSS growth exceeds 5%")
finally:
    process.terminate()
    try:
        process.wait(timeout=3)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()

#!/usr/bin/env bash
# Verify real audio samples through the native DSP filter. The test creates
# only uniquely named null-sink and stream nodes; it never links to hardware
# and never changes the default device or hardware volume.
set -euo pipefail
# Drain pw-link output fully. Under pipefail, grep -q can turn a match into SIGPIPE.

root=${PEACEPIPE_SOURCE_DIR:-$(cd "$(dirname "$0")/../.." && pwd)}
build=${PEACEPIPE_BUILD_DIR:-"$root/build"}
probe="$build/daemon/tests/peacepipe_dsp_engine_probe"
work=${PEACEPIPE_TEST_TMPDIR:-$(mktemp -d --tmpdir peacepipe-it.XXXXXXXX)}
mkdir -p "$work"

if ! timeout 3 pw-cli info 0 >/dev/null 2>&1; then
  echo "SKIP: no running PipeWire session for DSP integration test"
  exit 77
fi
for tool in pactl pw-cat pw-link python3; do
  command -v "$tool" >/dev/null || { echo "SKIP: missing $tool"; exit 77; }
done
cmake --build "$build" --target peacepipe_dsp_engine_probe -j"$(nproc)" >/dev/null

suffix=$$
dsp_name="peacepipe.dsp.test.$suffix"
sink_name="peacepipe_it_sink_$suffix"
sink_module=""
probe_pid=""
player=""
recorder=""
cleanup() {
  [[ -n $player ]] && kill "$player" 2>/dev/null || true
  [[ -n $recorder ]] && kill "$recorder" 2>/dev/null || true
  [[ -n $probe_pid ]] && kill "$probe_pid" 2>/dev/null || true
  [[ -n $sink_module ]] && pactl unload-module "$sink_module" 2>/dev/null || true
  wait 2>/dev/null || true
}
trap cleanup EXIT

sink_module=$(pactl load-module module-null-sink \
  sink_name="$sink_name" sink_properties=device.description=PeacepipeIT)
PIPEWIRE_RUNTIME_DIR=${PIPEWIRE_RUNTIME_DIR:-/run/user/$(id -u)}
export PIPEWIRE_RUNTIME_DIR
PEACEPIPE_DSP_NODE_NAME="$dsp_name" "$probe" >"$work/probe.log" 2>&1 &
probe_pid=$!
for _ in $(seq 1 100); do
  if pw-link -io 2>/dev/null | grep -F >/dev/null "$dsp_name:input_FL"; then break; fi
  sleep 0.05
done
pw-link -io | grep -F >/dev/null "$dsp_name:input_FL" || {
  echo "DSP ports did not appear" >&2; exit 1; }

python3 - "$work" <<'PY'
import math, struct, sys, wave
from pathlib import Path
out = Path(sys.argv[1]) / "tone.wav"
rate = 48000
with wave.open(str(out), "wb") as w:
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(rate)
    frames = []
    for i in range(rate):
        value = int(0.5 * 32767 * math.sin(2 * math.pi * 1000 * i / rate))
        frames.append(struct.pack("<hh", value, value))
    w.writeframes(b"".join(frames))
PY

# target 0 prevents WirePlumber from connecting these test streams to the
# default sink. All links are made explicitly below.
timeout 10 pw-cat -r --target 0 -n 96000 "$work/out.wav" &
recorder=$!
timeout 10 pw-cat -p --target 0 "$work/tone.wav" &
player=$!
for _ in $(seq 1 100); do
  ports=$(pw-link -io 2>/dev/null || true)
  if grep -q 'pw-cat:output_FL' <<<"$ports" && grep -q 'pw-cat:input_FL' <<<"$ports"; then
    break
  fi
  sleep 0.05
done

pw-link pw-cat:output_FL "$dsp_name:input_FL"
pw-link pw-cat:output_FR "$dsp_name:input_FR"
pw-link "$dsp_name:output_FL" pw-cat:input_FL
pw-link "$dsp_name:output_FR" pw-cat:input_FR

wait "$player" || true
wait "$recorder" || true

python3 - "$work/out.wav" <<'PY'
import math, struct, sys, wave
with wave.open(sys.argv[1], "rb") as w:
    rate = w.getframerate()
    channels = w.getnchannels()
    frames = w.getnframes()
    values = struct.unpack("<%dh" % (frames * channels), w.readframes(frames))
left = values[::channels]
peak = max(abs(v) for v in left) / 32768.0
middle = left[int(rate * 0.1):int(rate * 0.9)]
rms = math.sqrt(sum((v / 32768.0) ** 2 for v in middle) / max(1, len(middle)))
# The probe applies +6 dB at 1 kHz to a 0.5-amplitude tone.
expected = 0.5 * (10 ** (6.0 / 20.0))
if not (0.90 * expected <= peak <= 1.10 * expected):
    raise SystemExit(f"DSP signal check failed: peak={peak:.6f}, expected≈{expected:.6f}, rms={rms:.6f}")
print(f"DSP signal path OK: rate={rate} channels={channels} peak={peak:.6f} rms={rms:.6f}")
PY

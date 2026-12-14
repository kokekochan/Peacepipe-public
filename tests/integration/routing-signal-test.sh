#!/usr/bin/env bash
# Verify the application-facing virtual sink, DSP node and physical target
# routing in an isolated PipeWire/WirePlumber instance. This never touches the
# user's audio graph, defaults, hardware volume or legacy EQ.
set -euo pipefail
# Drain pw-link output fully. Under pipefail, grep -q can turn a match into SIGPIPE.

root=${PEACEPIPE_SOURCE_DIR:-$(cd "$(dirname "$0")/../.." && pwd)}
build=${PEACEPIPE_BUILD_DIR:-"$root/build"}
channels=${PEACEPIPE_TEST_CHANNELS:-2}
work=${PEACEPIPE_TEST_TMPDIR:-$(mktemp -d --tmpdir peacepipe-route-it.XXXXXXXX)}
runtime="$work/runtime"
core="peacepipe-it-$$"
mkdir -p "$runtime" "$work/wpcfg" "$work/wpdata" "$work/wpstate"

for tool in pipewire wireplumber pw-cli pw-cat pw-link pw-dump python3; do
  command -v "$tool" >/dev/null || { echo "SKIP: missing $tool"; exit 77; }
done
[[ -r /usr/share/pipewire/minimal.conf ]] || { echo "SKIP: missing minimal PipeWire config"; exit 77; }
cmake --build "$build" --target peacepiped peacepipe-ctl peacepipe_jack_probe -j"$(nproc)" >/dev/null

cat > "$work/pipewire.conf" <<EOF
context.properties = {
    core.daemon = true
    core.name = $core
    default.clock.rate = 48000
    default.clock.quantum = 256
}
context.spa-libs = {
    audio.convert.* = audioconvert/libspa-audioconvert
    audio.adapt     = audioconvert/libspa-audioconvert
    support.*       = support/libspa-support
}
context.modules = [
    { name = libpipewire-module-rt flags = [ ifexists nofail ] }
    { name = libpipewire-module-protocol-native }
    { name = libpipewire-module-profiler }
    { name = libpipewire-module-metadata }
    { name = libpipewire-module-spa-node-factory }
    { name = libpipewire-module-spa-device-factory }
    { name = libpipewire-module-client-node }
    { name = libpipewire-module-client-device }
    { name = libpipewire-module-access }
    { name = libpipewire-module-adapter }
    { name = libpipewire-module-link-factory }
]
context.objects = [
    { factory = spa-node-factory args = { factory.name = support.node.driver node.name = Dummy-Driver node.group = pipewire.dummy priority.driver = 20000 } }
    { factory = spa-node-factory args = { factory.name = support.node.driver node.name = Freewheel-Driver priority.driver = 19000 node.group = pipewire.freewheel node.freewheel = true } }
]
EOF

pw_pid=""
wp_pid=""
daemon_pid=""
player=""
recorder=""
cleanup() {
  [[ -n $player ]] && kill "$player" 2>/dev/null || true
  [[ -n $recorder ]] && kill "$recorder" 2>/dev/null || true
  [[ -n $daemon_pid ]] && kill "$daemon_pid" 2>/dev/null || true
  [[ -n $wp_pid ]] && kill "$wp_pid" 2>/dev/null || true
  [[ -n $pw_pid ]] && kill "$pw_pid" 2>/dev/null || true
  wait 2>/dev/null || true
}
trap cleanup EXIT
export PIPEWIRE_RUNTIME_DIR="$runtime"
export PIPEWIRE_REMOTE="$core"
pipewire -c "$work/pipewire.conf" >"$work/pipewire.log" 2>&1 & pw_pid=$!
for _ in $(seq 1 100); do [[ -S "$runtime/$core" ]] && break; sleep .05; done
[[ -S "$runtime/$core" ]] || { echo "isolated PipeWire did not start"; exit 1; }

XDG_CONFIG_HOME="$work/wpcfg" XDG_DATA_HOME="$work/wpdata" XDG_STATE_HOME="$work/wpstate" \
  wireplumber -p policy >"$work/wireplumber.log" 2>&1 & wp_pid=$!
sleep 2

create_sink() {
  local name=$1 description=$2
  timeout 2 pw-cli -r "$core" create-node adapter \
    "{ factory.name=support.null-audio-sink node.name=$name node.description=$description media.class=Audio/Sink audio.position=[FL FR] card.profile.device=2 object.linger=true }" >/dev/null
}
create_source() {
  local name=$1 description=$2
  timeout 2 pw-cli -r "$core" create-node adapter \
    "{ factory.name=support.null-audio-sink node.name=$name node.description=$description media.class=Audio/Source/Virtual audio.position=[FL FR] object.linger=true }" >/dev/null
}
create_sink peacepipe_route_sink_a TargetA
create_sink peacepipe_route_sink_b TargetB
create_source peacepipe_route_source_a TargetSourceA
sleep 1

# Service-like startup: no target flags. The router must discover and persist
# playback and capture targets from the graph.
"$build/daemon/peacepiped" --dsp-engine --dsp-node-name peacepipe.dsp.test \
  --dsp-channels "$channels" --manage-routing \
  --config-dir "$work/config" --socket "$work/control.sock" >"$work/daemon.log" 2>&1 &
daemon_pid=$!
for _ in $(seq 1 100); do [[ -S "$work/control.sock" ]] && break; sleep .05; done
[[ -S "$work/control.sock" ]] || { echo "peacepiped did not start"; cat "$work/daemon.log"; exit 1; }
for _ in $(seq 1 100); do
  pw-link -io 2>/dev/null | grep -F >/dev/null 'peacepipe.dsp.test:output_FL' && break
  sleep .05
done
pw-link -io 2>/dev/null | grep -F >/dev/null 'peacepipe.dsp.test:output_FL' || {
  echo "DSP ports did not appear"; cat "$work/daemon.log"; exit 1; }

# Measure an intentional +6 dB boost on a low-level probe.
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" set-prevent-clipping 0 >/dev/null
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" set-band 4 6 >/dev/null
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" set-freq 4 1000 >/dev/null

# Node registration precedes port negotiation and default metadata updates.
for _ in $(seq 1 100); do
  "$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph > "$work/graph-before.json"
  if grep -Fq '"playbackReady":true' "$work/graph-before.json" &&
     grep -Fq '"defaultSink":"peacepipe.sink"' "$work/graph-before.json"; then
    break
  fi
  sleep .05
done
python3 - "$work/graph-before.json" "$channels" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
g = d["graph"]
r = d["routing"]
assert r["enabled"] and r["playbackReady"] and r["targetSinkName"] == "peacepipe_route_sink_a", r
assert r["virtualSink"] and not r["diagnostics"], r
assert g["defaultSink"] == "peacepipe.sink", g["defaultSink"]
own = [l for l in g["links"] if l.get("peacepipeOwned")]
assert len(own) >= 8, own
for node in g["nodes"]:
    if node.get("name", "").startswith("peacepipe_route_sink"):
        assert node["id"] == r["targetSink"] or node["id"] != r["virtualSink"]
assert any(n.get("name") == "peacepipe.source" for n in g["nodes"]), "capture source missing"
assert any(n.get("name") == "peacepipe.capture" for n in g["nodes"]), "capture DSP missing"
if int(sys.argv[2]) > 2:
    sink_ports = [p for p in g["ports"] if p["nodeId"] == r["virtualSink"]]
    assert len([p for p in sink_ports if p["direction"] == "in"]) >= int(sys.argv[2]), sink_ports
print("Routing graph OK: virtual sink -> DSP -> target and capture; owned links:", len(own))
PY

# A second daemon must fail to acquire the lifetime socket lock before it
# creates any PipeWire/DSP nodes or touches routing.
if timeout 5 "$build/daemon/peacepiped" --dsp-engine --dsp-node-name peacepipe.dsp.duplicate \
     --manage-routing --config-dir "$work/duplicate" --socket "$work/control.sock" \
     >"$work/duplicate.log" 2>&1; then
  echo "second daemon unexpectedly started"; exit 1
fi
grep -q "already running" "$work/duplicate.log"
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph > "$work/graph-after-duplicate.json"
python3 - "$work/graph-after-duplicate.json" <<'PY'
import json, sys
g = json.load(open(sys.argv[1]))["graph"]
assert sum(1 for n in g["nodes"] if n.get("name") == "peacepipe.sink") == 1
assert not any(n.get("name") == "peacepipe.dsp.duplicate" for n in g["nodes"])
print("Single-instance lock OK")
PY

# A volume property update must produce a small parameter delta, not a full
# topology snapshot.
target_a=$(python3 - "$work/graph-after-duplicate.json" <<'PY'
import json, sys
for node in json.load(open(sys.argv[1]))["graph"]["nodes"]:
    if node.get("name") == "peacepipe_route_sink_a":
        print(node["id"])
        break
PY
)
python3 - "$work/control.sock" "$target_a" <<'PY'
import json, socket, sys, time
path, node = sys.argv[1], int(sys.argv[2])
sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
sock.settimeout(3)
sock.connect(path)
file = sock.makefile("rwb")
file.write((json.dumps({"id": 77, "method": "mixer.setVolume",
                        "params": {"node": node, "value": 0.8}}) + "\n").encode())
file.flush()
deadline = time.time() + 3
saw_delta = False
while time.time() < deadline:
    line = file.readline()
    if not line:
        break
    message = json.loads(line)
    if message.get("id") == 77:
        assert message.get("ok"), message
        continue
    event = message.get("event")
    if event == "graph.parameters":
        assert any(n.get("id") == node and n.get("card.profile.device") == "2"
                   and abs(n.get("volume", 0) - 0.8) < 0.01
                   for n in message.get("nodes", [])), message
        saw_delta = True
        break
    assert event != "graph.changed", "volume update serialized the full graph"
assert saw_delta, "no graph parameter delta received"
print("Parameter updates use graph deltas")
PY

python3 - "$work" <<'PY'
import math, struct, sys, wave
from pathlib import Path
out = Path(sys.argv[1]) / "tone.wav"
rate = 48000
with wave.open(str(out), "wb") as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate)
    values = []
    for i in range(rate):
        sample = int(0.5 * 32767 * math.sin(2 * math.pi * 1000 * i / rate))
        values.append(struct.pack("<hh", sample, sample))
    w.writeframes(b"".join(values))
PY

capture() {
  local label=$1
  local source=${2:-$work/tone.wav}
  local target=${3:-peacepipe_route_sink_a}
  timeout 10 pw-cat -r --target 0 -n 96000 "$work/$label.wav" >"$work/$label-rec.log" 2>&1 & recorder=$!
  timeout 10 pw-cat -p --target peacepipe.sink "$source" >"$work/$label-play.log" 2>&1 & player=$!
  for _ in $(seq 1 100); do
    local ports
    ports=$(pw-link -io 2>/dev/null || true)
    grep -q 'pw-cat:input_FL' <<<"$ports" && break
    sleep .05
  done
  pw-link "$target:monitor_FL" pw-cat:input_FL
  pw-link "$target:monitor_FR" pw-cat:input_FR
  wait "$player" || true
  wait "$recorder" || true
  recorder=""; player=""
}

capture_microphone() {
  local label=$1
  local source=${2:-peacepipe_route_source_a}
  timeout 10 pw-cat -r --target 0 -n 96000 "$work/$label.wav" >"$work/$label-rec.log" 2>&1 & recorder=$!
  timeout 10 pw-cat -p --target 0 "$work/tone.wav" >"$work/$label-play.log" 2>&1 & player=$!
  for _ in $(seq 1 100); do
    local ports
    ports=$(pw-link -io 2>/dev/null || true)
    grep -q 'pw-cat:output_FL' <<<"$ports" && grep -q 'pw-cat:input_FL' <<<"$ports" \
      && grep -q 'peacepipe.source:capture_FL' <<<"$ports" && break
    sleep .05
  done
  if ! pw-link -io 2>/dev/null | grep -F >/dev/null 'peacepipe.source:capture_FL'; then
    echo "capture source ports missing"; pw-link -io 2>/dev/null | grep -E 'peacepipe|pw-cat' || true
    return 1
  fi
  pw-link pw-cat:output_FL "$source:input_FL"
  pw-link pw-cat:output_FR "$source:input_FR"
  pw-link peacepipe.source:capture_FL pw-cat:input_FL
  pw-link peacepipe.source:capture_FR pw-cat:input_FR
  wait "$player" || true
  wait "$recorder" || true
  recorder=""; player=""
}

check_capture() {
  python3 - "$1" <<'PY'
import math, struct, sys, wave
with wave.open(sys.argv[1], "rb") as w:
    rate = w.getframerate(); channels = w.getnchannels(); frames = w.getnframes()
    values = struct.unpack("<%dh" % (frames * channels), w.readframes(frames))
assert channels == 2, channels
expected = 0.5 * 10 ** (6 / 20)
for side in range(channels):
    samples = values[side::channels]
    peak = max(abs(v) for v in samples) / 32768.0
    middle = samples[int(rate * .1):int(rate * .9)]
    rms = math.sqrt(sum((v / 32768.0) ** 2 for v in middle) / max(1, len(middle)))
    # A duplicate route saturates to the same PCM peak. RMS distinguishes it.
    if not (.9 * expected <= peak <= 1.1 * expected and 0.55 < rms < 0.75):
        raise SystemExit(f"channel {side} failed: peak={peak:.6f} expected≈{expected:.6f} rms={rms:.6f}")
    print(f"Routed DSP signal OK: rate={rate} channel={side} peak={peak:.6f} rms={rms:.6f}")
PY
}

ipc() {
  python3 "$root/tests/integration/daemon_ipc.py" "$work/control.sock" "$1" "$2"
}

check_peak() {
  python3 - "$1" "$2" "$3" <<'PY'
import math, struct, sys, wave
with wave.open(sys.argv[1], "rb") as w:
    rate = w.getframerate(); channels = w.getnchannels(); frames = w.getnframes()
    values = struct.unpack("<%dh" % (frames * channels), w.readframes(frames))
left = values[::channels]
peak = max(abs(v) for v in left[int(rate * .15):]) / 32768.0
expected = float(sys.argv[2]); tolerance = float(sys.argv[3])
if abs(peak - expected) > tolerance:
    raise SystemExit(f"effect signal check failed: peak={peak:.6f} expected={expected:.6f} ±{tolerance}")
print(f"Captured effect signal OK: peak={peak:.6f} expected={expected:.6f}")
PY
}

# User-created virtual nodes and a passive pinned link must be recreated from
# persisted intent after a daemon restart.
ipc routing.createVirtualSource '{"name":"peacepipe.user.probe_source","description":"ProbeSource","channels":2}'
ipc routing.createVirtualSink '{"name":"peacepipe.user.probe_sink","description":"ProbeSink","channels":2}'
intent_nodes_ready=false
for _ in $(seq 1 100); do
  "$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph > "$work/intent-nodes.json"
  if python3 - "$work/intent-nodes.json" <<'PY'
import json, sys
g = json.load(open(sys.argv[1]))["graph"]
nodes = {n.get("name"): n for n in g["nodes"]}
source = nodes.get("peacepipe.user.probe_source")
sink = nodes.get("peacepipe.user.probe_sink")
assert source and sink, (source, sink)
ports = g["ports"]
assert any(p["nodeId"] == source["id"] and p["direction"] == "out" for p in ports)
assert any(p["nodeId"] == sink["id"] and p["direction"] == "in" for p in ports)
PY
  then intent_nodes_ready=true; break; fi
  sleep .05
done
$intent_nodes_ready || { echo "user virtual nodes did not appear"; exit 1; }
read -r probe_source probe_sink < <(python3 - "$work/intent-nodes.json" <<'PY'
import json, sys
nodes = {n.get("name"): n["id"] for n in json.load(open(sys.argv[1]))["graph"]["nodes"]}
print(nodes["peacepipe.user.probe_source"], nodes["peacepipe.user.probe_sink"])
PY
)
ipc routing.connect "$(python3 -c 'import json,sys; print(json.dumps({"outputNode":int(sys.argv[1]),"inputNode":int(sys.argv[2]),"pin":True,"active":False}))' "$probe_source" "$probe_sink")"
intent_link_ready=false
for _ in $(seq 1 100); do
  "$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph > "$work/intent-link.json"
  if python3 - "$work/intent-link.json" "$probe_source" "$probe_sink" <<'PY'
import json, sys
g = json.load(open(sys.argv[1]))["graph"]
source, sink = int(sys.argv[2]), int(sys.argv[3])
assert any(l.get("peacepipeOwned")
           and l["outputNode"] == source and l["inputNode"] == sink
           for l in g["links"]), g["links"]
PY
  then intent_link_ready=true; break; fi
  sleep .05
done
$intent_link_ready || { echo "pinned passive link did not appear"; exit 1; }
echo "Pinned passive routing intent OK"

capture first
check_capture "$work/first.wav"

capture_microphone microphone
check_capture "$work/microphone.wav"

# The EQ stage has its own bypass, independent of the global EQ switch.
ipc effects.setEnabled '{"id":"eq","enabled":false}'
capture eq-stage-off
check_peak "$work/eq-stage-off.wav" 0.5 0.02
ipc effects.setEnabled '{"id":"eq","enabled":true}'

# A real look-ahead limiter must reduce the captured signal, not merely expose
# a parameter in the state.
ipc effects.add '{"type":"limiter"}'
ipc effects.setParams '{"id":"limiter","params":{"ceilingDb":-12.0,"attackMs":0.1,"releaseMs":50.0,"lookaheadMs":5.0}}'
latency_ok=false
for _ in $(seq 1 50); do
  pw-dump > "$work/latency.json" 2>/dev/null || true
  if python3 - "$work/latency.json" <<'PY'
import json, sys
for node in json.load(open(sys.argv[1])):
    if node.get("type") != "PipeWire:Interface:Node":
        continue
    info = node.get("info", {})
    if info.get("props", {}).get("node.name") != "peacepipe.dsp.test":
        continue
    latency = info.get("params", {}).get("ProcessLatency", [])
    if latency and latency[0].get("ns") == 5000000:
        raise SystemExit(0)
raise SystemExit(1)
PY
  then latency_ok=true; break; fi
  sleep .05
done
$latency_ok || { echo "limiter latency was not published"; exit 1; }
echo "Graph-visible limiter latency OK: 5 ms"
capture limited
check_peak "$work/limited.wav" "$(python3 -c 'print(0.5 * 10 ** (6 / 20) * 10 ** (-12 / 20))')" 0.03
ipc effects.remove '{"id":"limiter"}'

# Convolution uses a real IR file and the native partitioned FFT convolver.
python3 - "$work" <<'PY'
import struct, sys, wave
from pathlib import Path
path = Path(sys.argv[1]) / "half-gain.wav"
with wave.open(str(path), "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(48000)
    w.writeframes(struct.pack("<h", 16384))
PY
ipc effects.add '{"type":"convolution"}'
ipc effects.setConvolutionIr "$(python3 -c 'import json,sys; print(json.dumps({"id":"convolution","path":sys.argv[1]}))' "$work/half-gain.wav")"
capture convolved
check_peak "$work/convolved.wav" "$(python3 -c 'print(0.5 * 10 ** (6 / 20) * 0.5)')" 0.03

# Restarting the daemon must restore the persisted IR, not silently bypass
# the convolution effect.
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" shutdown >/dev/null
wait "$daemon_pid" || true
# No --target-sink/--target-source here: routing intent must come from the
# persisted state written before the restart.
"$build/daemon/peacepiped" --dsp-engine --dsp-node-name peacepipe.dsp.test \
  --dsp-channels "$channels" --manage-routing \
  --config-dir "$work/config" --socket "$work/control.sock" >"$work/daemon-restart.log" 2>&1 &
daemon_pid=$!
for _ in $(seq 1 100); do [[ -S "$work/control.sock" ]] && break; sleep .05; done
for _ in $(seq 1 100); do
  pw-link -io 2>/dev/null | grep -F >/dev/null 'peacepipe.dsp.test:output_FL' && break
  sleep .05
done
intent_restored=false
for _ in $(seq 1 100); do
  "$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph > "$work/intent-restart.json"
  if python3 - "$work/intent-restart.json" <<'PY'
import json, sys
g = json.load(open(sys.argv[1]))["graph"]
nodes = {n.get("name"): n["id"] for n in g["nodes"]}
source = nodes.get("peacepipe.user.probe_source")
sink = nodes.get("peacepipe.user.probe_sink")
assert source and sink, nodes
assert any(l.get("peacepipeOwned")
           and l["outputNode"] == source and l["inputNode"] == sink
           for l in g["links"]), g["links"]
PY
  then intent_restored=true; break; fi
  sleep .05
done
$intent_restored || { echo "persisted virtual nodes/pin did not survive daemon restart"; exit 1; }
echo "Daemon restart restored virtual nodes and pinned link"
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph > "$work/graph-restart.json"
python3 - "$work/graph-restart.json" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
assert d["routing"]["enabled"], d["routing"]
assert d["routing"]["ownedLinks"] >= 4, d["routing"]
effects = d["state"]["effects"]
assert any(e["type"] == "convolution" and e["params"].get("irFrames") == 1 for e in effects), effects
print("Restart restored routing and convolution metadata")
PY
capture restored
check_peak "$work/restored.wav" "$(python3 -c 'print(0.5 * 10 ** (6 / 20) * 0.5)')" 0.03
ipc effects.remove '{"id":"convolution"}'

# IR slots are positional. Removing a different effect before a convolver
# shifts the convolver, so its IR must follow it to the new slot.
ipc effects.add '{"type":"limiter"}'
ipc effects.add '{"type":"convolution"}'
ipc effects.setConvolutionIr "$(python3 -c 'import json,sys; print(json.dumps({"id":"convolution","path":sys.argv[1]}))' "$work/half-gain.wav")"
ipc effects.remove '{"id":"limiter"}'
capture convolution-shifted
check_peak "$work/convolution-shifted.wav" "$(python3 -c 'print(0.5 * 10 ** (6 / 20) * 0.5)')" 0.03
ipc effects.remove '{"id":"convolution"}'

# Two convolvers have independent, distinct IRs. Reordering them must not
# duplicate one IR into both slots.
python3 - "$work" <<'PY'
import struct, sys, wave
from pathlib import Path
path = Path(sys.argv[1]) / "quarter-gain.wav"
with wave.open(str(path), "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(48000)
    w.writeframes(struct.pack("<h", 8192))
PY
ipc effects.add '{"type":"convolution"}'
ipc effects.setConvolutionIr "$(python3 -c 'import json,sys; print(json.dumps({"id":"convolution","path":sys.argv[1]}))' "$work/half-gain.wav")"
ipc effects.add '{"type":"convolution"}'
ipc effects.setConvolutionIr "$(python3 -c 'import json,sys; print(json.dumps({"id":"convolution-2","path":sys.argv[1]}))' "$work/quarter-gain.wav")"
ipc effects.move '{"id":"convolution-2","index":1}'
capture convolution-reordered
check_peak "$work/convolution-reordered.wav" "$(python3 -c 'print(0.5 * 10 ** (6 / 20) * 0.5 * 0.25)')" 0.02
ipc effects.remove '{"id":"convolution"}'
ipc effects.remove '{"id":"convolution-2"}'

# Re-enabling a convolver after another topology change must reload its IR:
# reconciliation intentionally skips disabled convolvers.
ipc effects.add '{"type":"convolution"}'
ipc effects.setConvolutionIr "$(python3 -c 'import json,sys; print(json.dumps({"id":"convolution","path":sys.argv[1]}))' "$work/half-gain.wav")"
ipc effects.setEnabled '{"id":"convolution","enabled":false}'
ipc effects.add '{"type":"limiter"}'
ipc effects.remove '{"id":"limiter"}'
ipc effects.setEnabled '{"id":"convolution","enabled":true}'
capture convolution-reenabled
check_peak "$work/convolution-reenabled.wav" "$(python3 -c 'print(0.5 * 10 ** (6 / 20) * 0.5)')" 0.03
ipc effects.remove '{"id":"convolution"}'
echo "Convolution IR slot reconciliation OK"

# Dynamics, channel and stereo effects are exercised through the same real
# graph, not only in offline unit tests.
ipc effects.add '{"type":"compressor"}'
ipc effects.setParams '{"id":"compressor","params":{"thresholdDb":-24.0,"ratio":6.0,"attackMs":0.5,"releaseMs":30.0,"kneeDb":0.0}}'
capture compressed
python3 - "$work/compressed.wav" <<'PY'
import math, struct, sys, wave
with wave.open(sys.argv[1], "rb") as w:
    rate=w.getframerate(); ch=w.getnchannels(); frames=w.getnframes()
    v=struct.unpack("<%dh"%(frames*ch),w.readframes(frames))
left=v[::ch]
peak=max(abs(x) for x in left[int(rate*.15):])/32768.0
assert 0.1 < peak < 0.85, peak
print("Captured compressor signal OK: peak=%.6f" % peak)
PY
ipc effects.remove '{"id":"compressor"}'

python3 - "$work" <<'PY'
import math, struct, sys, wave
from pathlib import Path
path=Path(sys.argv[1])/"stereo-tone.wav"; rate=48000
with wave.open(str(path),"wb") as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate)
    values=[]
    for i in range(rate):
        sample=int(0.5*32767*math.sin(2*math.pi*1000*i/rate))
        values.append(struct.pack("<hh",sample,-sample))
    w.writeframes(b"".join(values))
PY
ipc effects.add '{"type":"channel"}'
ipc effects.setParams '{"id":"channel","params":{"gainsDb":[-6.0,0.0]}}'
capture channel "$work/stereo-tone.wav"
check_peak "$work/channel.wav" "$(python3 -c 'print(0.5 * 10 ** (6 / 20) * 10 ** (-6 / 20))')" 0.04
ipc effects.remove '{"id":"channel"}'

ipc effects.add '{"type":"stereo"}'
ipc effects.setParams '{"id":"stereo","params":{"width":0.0}}'
capture stereo-capture "$work/stereo-tone.wav"
check_peak "$work/stereo-capture.wav" 0 0.02
ipc effects.remove '{"id":"stereo"}'

# Real STFT noise suppression must reduce captured noise, not just report a
# parameter change.
python3 - "$work" <<'PY'
import math, random, struct, sys, wave
from pathlib import Path
path=Path(sys.argv[1])/"noise.wav"; rate=48000
random.seed(7)
with wave.open(str(path),"wb") as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate)
    values=[]
    for i in range(rate):
        sample=int(0.12*32767*random.uniform(-1,1))
        values.append(struct.pack("<hh",sample,sample))
    w.writeframes(b"".join(values))
PY
capture noise-before "$work/noise.wav"
ipc effects.add '{"type":"noiseSuppression"}'
ipc effects.setParams '{"id":"noiseSuppression","params":{"reductionDb":24.0,"thresholdDb":-45.0,"attackMs":1.0,"releaseMs":50.0}}'
capture noise-after "$work/noise.wav"
python3 - "$work/noise-before.wav" "$work/noise-after.wav" <<'PY'
import math, struct, sys, wave
def rms(path):
    with wave.open(path,"rb") as w:
        ch=w.getnchannels(); frames=w.getnframes(); rate=w.getframerate()
        values=struct.unpack("<%dh"%(frames*ch),w.readframes(frames))
    left=values[::ch][int(rate*.25):]
    return math.sqrt(sum((v/32768.0)**2 for v in left)/max(1,len(left)))
before=rms(sys.argv[1]); after=rms(sys.argv[2])
assert after < before * 0.8, (before, after)
print("Captured noise suppression OK: rms %.6f -> %.6f" % (before, after))
PY
ipc effects.remove '{"id":"noiseSuppression"}'

# User-level output selection changes only the DSP target, never the physical
# session default and never a hardware volume.
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph > "$work/graph-switch.json"
target_b=$(python3 - "$work/graph-switch.json" <<'PY'
import json, sys
for node in json.load(open(sys.argv[1]))["graph"]["nodes"]:
    if node.get("name") == "peacepipe_route_sink_b":
        print(node["id"])
        break
PY
)
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" route-sink "$target_b" >/dev/null
sleep 1
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph > "$work/graph-after.json"
python3 - "$work/graph-after.json" "$target_b" <<'PY'
import json, sys
d = json.load(open(sys.argv[1])); g = d["graph"]; r = d["routing"]
assert r["targetSink"] == int(sys.argv[2]), r
assert r["targetSinkName"] == "peacepipe_route_sink_b", r
assert g["defaultSink"] == "peacepipe.sink", g["defaultSink"]
owned = [l for l in g["links"] if l.get("peacepipeOwned")]
target_links = [l for l in owned if l["inputNode"] == int(sys.argv[2])]
assert len(target_links) == 2, target_links
print("Output switching OK: target", r["targetSinkName"], "default remains", g["defaultSink"])
PY

# Restart only the daemon without target flags: the non-default target must be
# loaded from disk, not inherited from the original command line.
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" shutdown >/dev/null
wait "$daemon_pid" || true
"$build/daemon/peacepiped" --dsp-engine --dsp-node-name peacepipe.dsp.test \
  --dsp-channels "$channels" --manage-routing \
  --config-dir "$work/config" --socket "$work/control.sock" >"$work/daemon-target-restart.log" 2>&1 &
daemon_pid=$!
for _ in $(seq 1 100); do [[ -S "$work/control.sock" ]] && break; sleep .05; done
target_restored=false
for _ in $(seq 1 200); do
  "$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph > "$work/graph-target-restart.json" 2>/dev/null || true
  if python3 - "$work/graph-target-restart.json" "$target_b" <<'PY'
import json, sys
d = json.load(open(sys.argv[1])); r = d["routing"]
assert r["targetSink"] == int(sys.argv[2]), r
assert r["targetSinkName"] == "peacepipe_route_sink_b", r
assert r["diagnostics"] == [], r
PY
  then target_restored=true; break; fi
  sleep .05
done
$target_restored || { echo "target B was not restored from persisted state"; cat "$work/daemon-target-restart.log"; exit 1; }
echo "Daemon restart restored persisted target B"

# Restart the isolated PipeWire/WirePlumber pair. The daemon must recreate its
# graph, DSP engines and managed routing without being restarted itself.
kill "$wp_pid" "$pw_pid" 2>/dev/null || true
wait "$wp_pid" "$pw_pid" 2>/dev/null || true
wp_pid=""; pw_pid=""
pipewire -c "$work/pipewire.conf" >"$work/pipewire-restart.log" 2>&1 & pw_pid=$!
for _ in $(seq 1 100); do [[ -S "$runtime/$core" ]] && break; sleep .05; done
[[ -S "$runtime/$core" ]] || { echo "isolated PipeWire did not restart"; exit 1; }
XDG_CONFIG_HOME="$work/wpcfg" XDG_DATA_HOME="$work/wpdata" \
  wireplumber -p policy >"$work/wireplumber-restart.log" 2>&1 & wp_pid=$!
sleep 2
create_sink peacepipe_route_sink_a TargetA
create_sink peacepipe_route_sink_b TargetB
create_source peacepipe_route_source_a TargetSourceA
routing_ready=false
for _ in $(seq 1 600); do
  routing=$("$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph-routing 2>/dev/null || true)
  if [[ $routing == *'"enabled":true'* \
        && $routing == *'"targetSinkName":"peacepipe_route_sink_b"'* \
        && $routing == *'"playbackReady":true'* \
        && $routing == *'"diagnostics":[]'* \
        && $routing == *'"ownedLinks":'[1-9]* \
        && $routing == *'"virtualSink":'[1-9]* \
        && $routing == *'"virtualSource":'[1-9]* ]]; then
    routing_ready=true
    break
  fi
  sleep .1
done
$routing_ready || { echo "routing did not recover after PipeWire restart"; echo "$routing"; exit 1; }
capture reconnected "$work/tone.wav" peacepipe_route_sink_b
check_capture "$work/reconnected.wav"
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph > "$work/graph-reconnect.json"
python3 - "$work/graph-reconnect.json" <<'PY'
import json, sys
g = json.load(open(sys.argv[1]))["graph"]
nodes = {n.get("name"): n["id"] for n in g["nodes"]}
source = nodes.get("peacepipe.user.probe_source")
sink = nodes.get("peacepipe.user.probe_sink")
assert source and sink, nodes
assert any(l.get("peacepipeOwned")
           and l["outputNode"] == source and l["inputNode"] == sink
           for l in g["links"]), g["links"]
ports = {p["id"]: p["name"] for p in g["ports"]}
pairs = sorted((ports[l["outputPort"]], ports[l["inputPort"]]) for l in g["links"]
               if l["outputNode"] == nodes["peacepipe.dsp.test"]
               and l["inputNode"] == nodes["peacepipe_route_sink_b"])
assert pairs == [("output_FL", "playback_FL"), ("output_FR", "playback_FR")], pairs
print("Reconnect restored the exact stereo pair, virtual nodes and pinned link")
PY
capture_microphone microphone-reconnected
check_capture "$work/microphone-reconnected.wav"
echo "PipeWire/WirePlumber reconnect recovery OK"

wait_capture_target_links() {
  local target_name=$1
  for _ in $(seq 1 200); do
    "$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph-routing \
      > "$work/capture-routing-check.json" 2>/dev/null || true
    "$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph \
      > "$work/capture-graph-check.json" 2>/dev/null || true
    if python3 - "$work/capture-routing-check.json" "$work/capture-graph-check.json" \
         "$target_name" <<'PY'
import json, sys
r = json.load(open(sys.argv[1]))["routing"]
assert r["targetSourceName"] == sys.argv[3], r
assert r["diagnostics"] == [], r
g = json.load(open(sys.argv[2]))["graph"]
nodes = {n.get("name"): n["id"] for n in g["nodes"]}
assert sys.argv[3] in nodes, nodes
capture_dsp = nodes["peacepipe.capture"]
target = nodes[sys.argv[3]]
owned = [l for l in g["links"] if l.get("peacepipeOwned")
         and l["inputNode"] == capture_dsp]
assert owned, g["links"]
stale = [l for l in owned if l["outputNode"] != target]
assert not stale, stale
PY
    then return 0; fi
    sleep .05
  done
  return 1
}

# Losing the selected capture source must fail over to another physical
# source without a restart or manual re-selection.
create_source peacepipe_route_source_b HotplugSource
old_source=$(python3 - "$work/graph-reconnect.json" <<'PY'
import json, sys
for node in json.load(open(sys.argv[1]))["graph"]["nodes"]:
    if node.get("name") == "peacepipe_route_source_a":
        print(node["id"])
        break
PY
)
timeout 2 pw-cli -r "$core" destroy "$old_source" >/dev/null
source_hotplug_ready=false
for _ in $(seq 1 200); do
  "$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph-routing > "$work/source-hotplug-routing.json" 2>/dev/null || true
  if python3 - "$work/source-hotplug-routing.json" <<'PY'
import json, sys
r = json.load(open(sys.argv[1]))["routing"]
assert r["targetSourceName"] == "peacepipe_route_source_b", r
assert r["diagnostics"] == [], r
PY
  then source_hotplug_ready=true; break; fi
  sleep .05
done
$source_hotplug_ready || { echo "capture target did not fail over to the hotplugged source"; cat "$work/source-hotplug-routing.json"; exit 1; }
capture_microphone hotplugged-source peacepipe_route_source_b
check_capture "$work/hotplugged-source.wav"
echo "Capture source hotplug failover OK"

# Switching between live sources must remove the previous source's links,
# not leave both microphones mixed into the capture DSP.
create_source peacepipe_route_source_c SwitchSource
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph > "$work/source-switch-graph.json"
read -r source_b source_c < <(python3 - "$work/source-switch-graph.json" <<'PY'
import json, sys
nodes = {n.get("name"): n["id"] for n in json.load(open(sys.argv[1]))["graph"]["nodes"]}
print(nodes["peacepipe_route_source_b"], nodes["peacepipe_route_source_c"])
PY
)
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" route-source "$source_c" >/dev/null
wait_capture_target_links peacepipe_route_source_c || { echo "capture links did not switch to source C"; exit 1; }
capture_microphone switched-source peacepipe_route_source_c
check_capture "$work/switched-source.wav"
"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" route-source "$source_b" >/dev/null
wait_capture_target_links peacepipe_route_source_b || { echo "capture links did not switch back to source B"; exit 1; }
capture_microphone switched-back-source peacepipe_route_source_b
check_capture "$work/switched-back-source.wav"
echo "Capture source switching removes stale links"

# Removing and re-adding a source must leave exactly one active source path.
timeout 2 pw-cli -r "$core" destroy "$source_b" >/dev/null
wait_capture_target_links peacepipe_route_source_c || { echo "capture links did not fail over after source removal"; exit 1; }
create_source peacepipe_route_source_b HotplugSource
wait_capture_target_links peacepipe_route_source_b || { echo "capture links did not recover after source re-add"; exit 1; }
capture_microphone readded-source peacepipe_route_source_b
check_capture "$work/readded-source.wav"
echo "Capture source removal and re-add OK"

# Automatic profile rules must run against already-present streams when the
# rules are installed, not only for future graph events.
python3 - "$work" <<'PY'
import math, struct, sys, wave
from pathlib import Path
path = Path(sys.argv[1]) / "auto-tone.wav"
rate = 48000
with wave.open(str(path), "wb") as w:
    w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate)
    chunk = b"".join(struct.pack("<hh", int(0.2 * 32767 * math.sin(2 * math.pi * 440 * i / rate)),
                                  int(0.2 * 32767 * math.sin(2 * math.pi * 440 * i / rate)))
                     for i in range(rate))
    for _ in range(12):
        w.writeframes(chunk)
PY
timeout 15 pw-cat -p --target peacepipe.sink \
  --properties '{ application.name=AutoProfileProbe media.name=AutoProfileProbe }' \
  "$work/auto-tone.wav" >"$work/auto-play.log" 2>&1 & player=$!
auto_stream_ready=false
for _ in $(seq 1 100); do
  "$build/daemon/peacepipe-ctl" --socket "$work/control.sock" graph > "$work/auto-stream.json"
  if python3 - "$work/auto-stream.json" <<'PY'
import json, sys
g = json.load(open(sys.argv[1]))["graph"]
assert any(n.get("applicationName") == "AutoProfileProbe" for n in g["nodes"]), g["nodes"]
PY
  then auto_stream_ready=true; break; fi
  sleep .05
done
$auto_stream_ready || { echo "automatic profile probe stream did not appear"; cat "$work/auto-play.log"; exit 1; }
ipc eq.selectPreset '{"name":"Rock"}'
ipc profiles.setAutoProfiles '{"rules":[{"contains":"autoprofileprobe","preset":"Flat","enabled":true}]}'
auto_profile_ready=false
for _ in $(seq 1 100); do
  "$build/daemon/peacepipe-ctl" --socket "$work/control.sock" get > "$work/auto-state.json"
  if python3 - "$work/auto-state.json" <<'PY'
import json, sys
state = json.load(open(sys.argv[1]))
assert state.get("preset") == "Flat", state.get("preset")
PY
  then auto_profile_ready=true; break; fi
  sleep .05
done
$auto_profile_ready || { echo "automatic profile did not switch to Flat"; exit 1; }
ipc profiles.setAutoProfiles '{"rules":[]}'
kill "$player" 2>/dev/null || true
wait "$player" 2>/dev/null || true
player=""
echo "Automatic application profile OK"

PEACEPIPE_TEST_CHANNELS="$channels" python3 -B "$root/tests/integration/playback.py" \
  "$build/daemon/peacepipe-ctl" "$work"

"$build/daemon/peacepipe-ctl" --socket "$work/control.sock" shutdown >/dev/null
wait "$daemon_pid" || true
daemon_pid=""
if grep -Eqi 'assert|segmentation|addresssanitizer' "$work/daemon.log"; then
  cat "$work/daemon.log"
  exit 1
fi
echo "Managed routing integration test passed"

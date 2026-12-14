#!/usr/bin/env bash
# Exercise staging, activation, widget activation and rollback against a fake
# HOME/XDG tree. All systemctl/wpctl/omarchy calls are mocked; the only real
# process is peacepiped on a private socket. The user's audio and services are
# never touched.
set -euo pipefail

root=${PEACEPIPE_SOURCE_DIR:-$(cd "$(dirname "$0")/../.." && pwd)}
build=${PEACEPIPE_BUILD_DIR:-"$root/build"}
if [[ ! -x "$build/daemon/peacepiped" || ! -x "$build/daemon/peacepipe-ctl" ]]; then
  echo "SKIP: daemon binaries are not built"
  exit 77
fi
work=$(mktemp -d --tmpdir peacepipe-install-it.XXXXXXXX)
home="$work/home"
prefix="$work/prefix"
config_home="$work/config"
state_home="$work/state"
runtime="$work/runtime"
mkdir -p "$home" "$config_home/systemd/user" "$config_home/pipewire/pipewire.conf.d" \
         "$state_home" "$runtime" "$work/bin" "$work/mock-state"
chmod 700 "$runtime"

cat > "$work/bin/systemctl" <<'EOF'
#!/usr/bin/env bash
set -e
state=${MOCK_STATE:?}
log=${MOCK_LOG:?}
printf 'systemctl %s\n' "$*" >> "$log"
unit=${*: -1}
case " $* " in
  *" is-active "*) [[ -f "$state/active.$unit" ]] && exit 0 || exit 3 ;;
  *" is-enabled "*) [[ -f "$state/enabled.$unit" ]] && exit 0 || exit 1 ;;
  *" enable "*) : > "$state/enabled.$unit" ;;
  *" disable "*) rm -f "$state/enabled.$unit" ;;
  *" stop "*)
    rm -f "$state/active.$unit"
    if [[ $unit == peacepipe.service && -f "$state/daemon.pid" ]]; then
      kill "$(cat "$state/daemon.pid")" 2>/dev/null || true
      rm -f "$state/daemon.pid"
    fi
    ;;
  *" restart "*|*" start "*)
    : > "$state/active.$unit"
    if [[ $unit == peacepipe.service ]]; then
      if [[ ${MOCK_FAIL_SERVICE:-0} == immediate && " $* " == *" restart "* ]]; then
        exit 1
      fi
      if [[ -f "$state/daemon.pid" ]]; then
        kill "$(cat "$state/daemon.pid")" 2>/dev/null || true
        rm -f "$state/daemon.pid"
      fi
      if [[ ${MOCK_FAIL_SERVICE:-0} != 1 ]]; then
        "$PEACEPIPE_PREFIX/bin/peacepiped" --dsp-engine --manage-routing \
          >>"$MOCK_LOG.daemon" 2>&1 &
        echo $! > "$state/daemon.pid"
      fi
    fi
    : > "$state/last-restart"
    ;;
  *" daemon-reload "*) : > "$state/last-restart" ;;
esac
exit 0
EOF
cat > "$work/bin/wpctl" <<'EOF'
#!/usr/bin/env bash
echo "mock wpctl status"
EOF
cat > "$work/bin/omarchy" <<'EOF'
#!/usr/bin/env bash
echo "mock omarchy $*"
EOF
chmod +x "$work/bin/systemctl" "$work/bin/wpctl" "$work/bin/omarchy"

cat > "$config_home/systemd/user/equalizerapo-restore.service" <<'EOF'
[Unit]
Description=legacy
[Service]
ExecStart=/bin/true
EOF
cat > "$config_home/pipewire/pipewire.conf.d/50-equalizer-apo.conf" <<'EOF'
# legacy filter chain
EOF
: > "$work/mock-state/active.equalizerapo-restore.service"
: > "$work/mock-state/enabled.equalizerapo-restore.service"

export HOME="$home"
export XDG_CONFIG_HOME="$config_home"
export XDG_STATE_HOME="$state_home"
export XDG_RUNTIME_DIR="$runtime"
export MOCK_STATE="$work/mock-state"
export MOCK_LOG="$work/systemctl.log"
export PATH="$work/bin:$PATH"
export PEACEPIPE_PREFIX="$prefix"
export MOCK_FAIL_SERVICE=0

# An isolated PipeWire/WirePlumber pair makes the mock service launch the real
# daemon without touching the user's audio graph.
cat > "$work/pipewire.conf" <<EOF
context.properties = {
    core.daemon = true
    core.name = peacepipe-install-$$
    default.clock.rate = 48000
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
export PIPEWIRE_RUNTIME_DIR="$runtime"
export PIPEWIRE_REMOTE="peacepipe-install-$$"
# Neither a malformed preset nor an absent server should end the daemon.
mkdir -p "$work/early"
printf '{damaged' > "$work/early/state.json"
early_ctl=("$build/daemon/peacepipe-ctl" --socket "$work/early.sock")
"$build/daemon/peacepiped" --dsp-engine --manage-routing --dsp-channels 1 --socket "$work/early.sock" \
  --config-dir "$work/early" >"$work/early.log" 2>&1 & early_pid=$!
trap 'kill "$early_pid" ${pw_pid:+"$pw_pid"} ${wp_pid:+"$wp_pid"} 2>/dev/null || true' EXIT
for _ in $(seq 1 100); do [[ -S "$work/early.sock" ]] && break; sleep .05; done
"${early_ctl[@]}" ping | grep -q '"connected":false'
"${early_ctl[@]}" get | grep -q '"recovery":true'
"${early_ctl[@]}" set-band 0 -3 >/dev/null
pipewire -c "$work/pipewire.conf" >"$work/pipewire.log" 2>&1 & pw_pid=$!
for _ in $(seq 1 100); do [[ -S "$runtime/$PIPEWIRE_REMOTE" ]] && break; sleep .05; done
[[ -S "$runtime/$PIPEWIRE_REMOTE" ]]
XDG_CONFIG_HOME="$work/wpcfg" XDG_DATA_HOME="$work/wpdata" XDG_STATE_HOME="$work/wpstate" \
  wireplumber -p policy >"$work/wireplumber.log" 2>&1 & wp_pid=$!
sleep 2
timeout 2 pw-cli -r "$PIPEWIRE_REMOTE" create-node adapter \
  '{ factory.name=support.null-audio-sink node.name=peacepipe_test_target node.description=TestTarget media.class=Audio/Sink audio.position=[FL FR] object.linger=true }' >/dev/null
# No microphone: playback must still activate.
for _ in $(seq 1 100); do
  status=$("${early_ctl[@]}" graph-routing)
  [[ $status == *'"playbackReady":true'* ]] && break
  sleep .1
done
[[ $status == *'"playbackReady":true'* ]] || { cat "$work/early.log"; exit 1; }
# The virtual mono monitor must reach both front channels of a stereo device.
"${early_ctl[@]}" graph > "$work/mono.json"
python3 - "$work/mono.json" "${early_ctl[@]}" <<'PYTHON'
import json, subprocess, sys, time
d = json.load(open(sys.argv[1]))
g, r = d["graph"], d["routing"]
ports = {p["id"]: p["name"] for p in g["ports"]}
pairs = {(ports[l["outputPort"]], ports[l["inputPort"]])
         for l in g["links"] if l["peacepipeOwned"]}
assert {("monitor_MONO", "input_MONO"), ("output_MONO", "playback_FL"),
        ("output_MONO", "playback_FR")} <= pairs, pairs

# Dropping a filter or the managed sink does not disconnect the PipeWire core.
# Check serials, as a freed registry ID can immediately be reused.
for name in ("peacepipe.sink", "peacepipe.dsp", "peacepipe.capture"):
    playback = next(n["serial"] for n in d["graph"]["nodes"] if n["name"] == "peacepipe.dsp")
    old = next(n for n in d["graph"]["nodes"] if n["name"] == name)
    subprocess.run(["pw-cli", "destroy", str(old["id"])], check=True, timeout=3)
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        d = json.loads(subprocess.check_output([*sys.argv[2:], "graph"], timeout=3))
        matches = [n for n in d["graph"]["nodes"] if n["name"] == name]
        if name == "peacepipe.capture":
            assert d["routing"]["playbackReady"]
            assert any(n["serial"] == playback for n in d["graph"]["nodes"])
        if (len(matches) == 1 and matches[0]["serial"] != old["serial"]
                and d["routing"]["playbackReady"] and d["graph"]["defaultSink"] == "peacepipe.sink"):
            break
        time.sleep(.04)
    else:
        raise AssertionError((name, matches, d["routing"]))
PYTHON
"${early_ctl[@]}" shutdown >/dev/null
wait "$early_pid"
[[ $(cat "$work/early/state.json") == '{damaged' ]]
python3 - "$work/early/state.recovery.json" <<'PYTHON'
import json, sys
assert json.load(open(sys.argv[1]))["bands"][0]["gain"] == -3
PYTHON

cleanup() {
  if [[ -f "$work/mock-state/daemon.pid" ]]; then
    kill "$(cat "$work/mock-state/daemon.pid")" 2>/dev/null || true
  fi
  kill "$wp_pid" "$pw_pid" 2>/dev/null || true
  wait 2>/dev/null || true
}
trap cleanup EXIT
mkdir -p "$prefix/bin"
echo legacy-controller > "$prefix/bin/eapo-ctl"

"$root/install-peacepipe" --stage --no-build >/dev/null
[[ -x "$prefix/bin/peacepiped" ]]
[[ -f "$config_home/peacepipe/state.json" ]]
[[ -f "$prefix/share/peacepipe/staged-lucia.audio/Panel.qml" ]]

"$root/install-peacepipe" --activate --replace-legacy --activate-widget >/dev/null
[[ -f "$config_home/systemd/user/peacepipe.service" ]]
[[ ! -e "$config_home/pipewire/pipewire.conf.d/50-equalizer-apo.conf" ]]
[[ -f "$work/mock-state/active.peacepipe.service" ]]
grep -q 'restart pipewire.service wireplumber.service' "$MOCK_LOG"
"$prefix/bin/peacepipe-ctl" graph-routing > "$work/playback.json"
python3 - "$work/playback.json" <<'PYTHON'
import json, sys
response = json.load(open(sys.argv[1]))
routing = response["routing"]
assert routing["playbackReady"] and routing["targetSource"] == 0, routing
assert response["state"]["engine"] == "dsp"
PYTHON
[[ -f "$prefix/bin/eapo-ctl" ]]
grep -Fq "ExecStart=\"$prefix/bin/peacepiped\" --dsp-engine --manage-routing" "$config_home/systemd/user/peacepipe.service"
grep -Fq "ExecStop=\"$prefix/bin/peacepipe-ctl\" shutdown" "$config_home/systemd/user/peacepipe.service"

[[ -f "$config_home/omarchy/plugins/lucia.audio/Panel.qml" ]]

: > "$work/mock-state/active.pipewire-pulse.service"
"$root/install-peacepipe" --rollback >/dev/null
grep -q 'restart pipewire.service wireplumber.service pipewire-pulse.service' "$MOCK_LOG"
[[ ! -e "$config_home/systemd/user/peacepipe.service" ]]
[[ -f "$config_home/pipewire/pipewire.conf.d/50-equalizer-apo.conf" ]]
[[ -f "$work/mock-state/active.equalizerapo-restore.service" ]]
[[ -f "$work/mock-state/enabled.equalizerapo-restore.service" ]]
[[ ! -e "$config_home/omarchy/plugins/lucia.audio" ]]

grep -q legacy-controller "$prefix/bin/eapo-ctl"

# A failed update must restore the working native service, including its
# original unit and enablement. Uninstall still recovers the first controller.
"$root/install-peacepipe" --stage --no-build >/dev/null
"$root/install-peacepipe" --activate --replace-legacy --activate-widget >/dev/null
echo '# previous native unit' >> "$config_home/systemd/user/peacepipe.service"
"$root/install-peacepipe" --stage --no-build >/dev/null
if MOCK_FAIL_SERVICE=immediate "$root/install-peacepipe" --activate >/dev/null 2>&1; then
  echo "activation ignored an unsuccessful systemctl restart" >&2
  exit 1
fi
grep -q 'previous native unit' "$config_home/systemd/user/peacepipe.service"
[[ -f "$work/mock-state/enabled.peacepipe.service" ]]
[[ -f "$work/mock-state/active.peacepipe.service" ]]
for _ in $(seq 1 50); do
  status=$("$prefix/bin/peacepipe-ctl" graph-routing 2>/dev/null || true)
  [[ $status == *'"playbackReady":true'* ]] && break
  sleep .1
done
[[ $status == *'"playbackReady":true'* ]]
"$root/install-peacepipe" --uninstall >/dev/null
[[ ! -e "$config_home/systemd/user/peacepipe.service" ]]
[[ ! -e "$prefix/lib/systemd/user/peacepipe.service" ]]
[[ ! -e "$prefix/share/icons/hicolor/64x64/apps/peacepipe.png" ]]
[[ ! -e "$config_home/omarchy/plugins/lucia.audio" ]]
[[ -f "$config_home/peacepipe/state.json" ]]
grep -q legacy-controller "$prefix/bin/eapo-ctl"

# Failure path: a service that never starts must not leave the native service
# or widget installed, and must restore the legacy configuration.
export MOCK_FAIL_SERVICE=1
"$root/install-peacepipe" --stage --no-build >/dev/null
if "$root/install-peacepipe" --activate --replace-legacy >/dev/null 2>&1; then
  echo "activation unexpectedly succeeded with a broken service" >&2
  exit 1
fi
[[ ! -e "$config_home/systemd/user/peacepipe.service" ]]
[[ -f "$config_home/pipewire/pipewire.conf.d/50-equalizer-apo.conf" ]]
[[ -f "$work/mock-state/active.equalizerapo-restore.service" ]]

echo "Installer lifecycle OK: stage, activate, activate-widget, rollback, failure recovery"

"""Exercise REC, stream policy, clock changes and a shared jack on the private PipeWire server created by routing-signal-test."""
import json
import math
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys
import time
import wave

from daemon_ipc import request

ctl, work = sys.argv[1], Path(sys.argv[2])
remote = os.environ.get("PIPEWIRE_REMOTE", "")
if not remote.startswith("peacepipe-it-") or Path(os.environ["PIPEWIRE_RUNTIME_DIR"]) != work / "runtime":
    raise RuntimeError("Playback tests require a private PipeWire server")


def call(*args, ok=True):
    result = subprocess.run([ctl, "--socket", str(work / "control.sock"), *args],
                            timeout=5, capture_output=True, text=True)
    message = json.loads(result.stdout)
    assert message["ok"] == ok and (result.returncode == 0) == ok, message.get("error")
    return message


def wait_for(predicate):
    for _ in range(80):
        result = call("get")
        if predicate(result):
            return result
        time.sleep(0.04)
    links = [(link["outputNode"], link["inputNode"], link["state"]) for link in result["graph"]["links"]]
    raise AssertionError((result["state"]["recording"], result["routing"], links))


def monitor_linked(result):
    graph = result["graph"]
    recorder = next((n["id"] for n in graph["nodes"] if n["name"] == "peacepipe.recorder"), None)
    if recorder is None:
        return False
    links = [link for link in graph["links"] if link["inputNode"] == recorder]
    # The test graph has a microphone. Never link to it or to the pre-EQ sink.
    assert all(link["outputNode"] == result["routing"]["targetSink"] for link in links), links
    return len(links) == 2


def other_output(current):
    return next(n["id"] for n in current["graph"]["nodes"]
                if n["name"].startswith("peacepipe_route_sink_") and n["id"] != current["routing"]["targetSink"])


def test_recording():
    folder = work / "Takes #1 – stereo"
    folder.mkdir(exist_ok=True)
    # Regression for overlapping 4/8 kHz bands with legacy Anti-Clip enabled.
    call("set-preset", "Rock")
    call("set-preamp", "-4.5")
    call("set-prevent-clipping", "1")
    state = call("set-headroom", "legacy")["state"]
    assert -5.6 <= state["effectivePreamp"] <= -5.3, state["effectivePreamp"]
    assert max(state["responseDb"]) <= 0.0
    rate = state["sampleRate"]
    tone = work / "recording-probe.wav"
    with wave.open(str(tone), "wb") as wav:
        wav.setparams((2, 2, rate, 0, "NONE", ""))
        wav.writeframes(b"".join(struct.pack("<hh", int(31456 * x), int(15728 * x))
                                 for x in (math.sin(2 * math.pi * 7850 * i / rate) for i in range(rate))))

    call("record", ok=False)
    call("record", str(work / "missing"), ok=False)
    assert call("get")["state"]["recording"]["needsFolder"]
    first = call("record", str(folder))["state"]["recording"]
    assert first["active"] and not first["needsFolder"]
    call("record", ok=False)
    wait_for(monitor_linked)
    call("mode", "advanced")
    subprocess.run(["pw-cat", "-p", "--target", "peacepipe.sink", str(tone)], check=True, timeout=6)
    call("mode", "normal")
    call("stop-recording")
    saved = wait_for(lambda result: not result["state"]["recording"]["active"])["state"]["recording"]
    assert not saved["error"], saved
    file = Path(saved["file"])
    assert file.parent == folder and file.stat().st_mode & 0o077 == 0
    with wave.open(str(file), "rb") as wav:
        assert (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) == (rate, 2, 3)
        raw = wav.readframes(wav.getnframes())
    peaks = [max(abs(int.from_bytes(raw[i:i + 3], "little", signed=True))
                 for i in range(offset, len(raw), 6)) / 2**23 for offset in (0, 3)]
    assert 0.92 < peaks[0] < 0.98 and 0.46 < peaks[1] < 0.50, peaks

    # The next take reuses the folder. Switching hardware must stop the capture.
    other = call("record")["state"]["recording"]
    assert Path(other["file"]).parent == folder and other["file"] != saved["file"]
    current = wait_for(monitor_linked)
    target = other_output(current)
    call("route-sink", str(target))
    wait_for(lambda result: not result["state"]["recording"]["active"])
    print("Post-EQ stereo WAV, remembered folder and output switch OK", peaks)


def player_id(result):
    return next((n["id"] for n in result["graph"]["nodes"] if n["name"] == "rate-probe"), None)


def stereo_active(result, output=None):
    if output is None:
        if not result["routing"]["playbackReady"]:
            return False
        output = result["routing"]["virtualSink"]
    app = player_id(result)
    links = [link for link in result["graph"]["links"] if link["outputNode"] == app]
    return len(links) == 2 and all(link["state"] == "active" and link["inputNode"] == output
                                  for link in links)


def force_rate(rate):
    subprocess.run(["pw-metadata", "-r", remote, "-n", "settings", "0", "clock.force-rate", str(rate)],
                   timeout=3, check=True, stdout=subprocess.DEVNULL)


def test_live_output():
    current = call("get")
    # A direct output choice must survive re-enabling the equalizer. Reject
    # routing the output to the microphone or back into Peacepipe itself.
    original = current["routing"]["targetSink"]
    target = other_output(current)
    source = current["routing"]["targetSource"]
    call("route-sink", str(source), ok=False)
    call("route-sink", str(current["routing"]["virtualSink"]), ok=False)
    call("default-source", str(original), ok=False)
    original_name = current["routing"]["targetSinkName"]
    call("route-sink", str(target))
    wait_for(lambda result: result["routing"]["playbackReady"] and result["routing"]["targetSink"] == target)

    # Keep one 44.1 kHz app playing through direct mode, an explicit output
    # change, re-enabling the EQ and clock changes. Test actual links as well
    # as the default. WirePlumber can restore a stream target by media role.
    with open("/dev/zero", "rb") as silence:
        player = subprocess.Popen(["pw-cat", "--playback", "--raw", "--rate", "44100", "--format", "s16",
                                   "--channels", "2", "-P", "{node.name=rate-probe media.role=Production}", "-"],
                                  stdin=silence)
    try:
        attached = wait_for(stereo_active)
        app = str(player_id(attached))
        call("move-stream", app, str(attached["routing"]["virtualSink"]))
        call("routing-enable", "off")
        direct = wait_for(lambda result: stereo_active(result, target)
                          and not any(link.get("peacepipe.automatic") == "true"
                                      for link in result["graph"]["links"]))
        assert not direct["routing"]["virtualSink"] and not direct["routing"]["virtualSource"]
        call("default-sink", str(original))
        wait_for(lambda result: result["graph"]["defaultSink"] == original_name and stereo_active(result, original))
        call("routing-enable", "on")
        wait_for(lambda result: stereo_active(result) and result["routing"]["targetSink"] == original
                 and result["graph"]["defaultSink"] == "peacepipe.sink")
        print("Live stereo output retained across direct and managed playback", original_name)
        call("move-stream", app, str(target))
        wait_for(lambda result: stereo_active(result, target))
        call("move-stream", app, "default")
        wait_for(stereo_active)
        print("Explicit application target and return to session default OK")

        # The sink's advertised format can stay at 48 kHz. Only the negotiated
        # DSP clock is authoritative.
        if shutil.which("pw-metadata"):
            try:
                for rate in (44100, 48000, 96000, 48000):
                    force_rate(rate)
                    wait_for(lambda result: result["state"]["sampleRate"] == rate and stereo_active(result))
                    assert player.poll() is None
                    print("Live stereo playback at DSP rate", rate)
            finally:
                force_rate(0)
    finally:
        player.terminate()
        player.wait(timeout=3)


def test_shared_jack():
    probe = subprocess.Popen([Path(ctl).parent / "tests" / "peacepipe_jack_probe"])

    def card(state):
        return next((d for d in state["graph"]["devices"] if d["name"] == "jack-probe"), {})

    def ports(state):
        return card(state).get("selectableRoutes", [])

    def active(state, index):
        return any(port["active"] and port["index"] == index for port in ports(state))

    def sink(state):
        return next((n for n in state["graph"]["nodes"] if n["name"] == "shared-jack"), {})

    try:
        device = card(wait_for(card))["id"]
        subprocess.run(["pw-cli", "-r", remote, "create-node", "adapter",
                        "{ factory.name=support.null-audio-sink node.name=shared-jack "
                        f"device.id={device} card.profile.device=2 media.class=Audio/Sink "
                        "audio.position=[FL FR] object.linger=true }"], timeout=3, check=True)
        initial = wait_for(lambda result: active(result, 6) and len(ports(result)) == 1)
        node = sink(initial)["id"]
        probe.send_signal(signal.SIGUSR1)
        both = wait_for(lambda result: len(ports(result)) == 2)
        assert sorted((p["index"], p["device"], p["node"]) for p in ports(both)) == [(5, 2, node), (6, 2, node)]

        for index in (6, 5):
            request(work / "control.sock", "devices.setRoute",
                    {"device": device, "index": index, "node": node, "direction": "output", "selectOutput": True})
            wait_for(lambda result: active(result, index) and result["routing"]["targetSink"] == node
                     and result["routing"]["playbackReady"])

        # Set an external hardware level. The shared software node stays at
        # unity so this cannot pass by reading or writing its Props instead.
        subprocess.run(["pw-cli", "-r", remote, "set-param", str(device), "Route",
                        "{index:5, device:2, props:{mute:true, channelVolumes:[1.5, 0.75]}}"],
                       timeout=3, check=True, stdout=subprocess.DEVNULL)
        wait_for(lambda result: sink(result)["muted"] and sink(result)["volume"] == 1.5)
        call("mute", str(node), "0")
        call("volume", str(node), "1")
        after = wait_for(lambda result: not sink(result)["muted"] and sink(result)["channelVolumes"] == [1, 0.5])
        assert active(after, 5)
        assert card(after)["currentRoute"]["props"]["channelVolumes"] == [1, 0.5]
        probe.send_signal(signal.SIGUSR1)
        wait_for(lambda result: active(result, 6) and len(ports(result)) == 1 and result["routing"]["playbackReady"])
        print("Shared jack detection, selection, route volume, mute and unplug OK")
    finally:
        probe.terminate()
        probe.wait(timeout=3)


def test_surround(count):
    # A stereo receiver cannot catch a missing rear or side speaker.
    speakers = ["FL", "FR", "FC", "RL", "RR", "SL", "SR"][:count]
    subprocess.run(["pw-cli", "-r", remote, "create-node", "adapter",
                    "{factory.name=support.null-audio-sink media.class=Audio/Sink node.name=test_home "
                    "audio.position=[" + " ".join(speakers) + "] object.linger=true}"], check=True, timeout=4)

    def home(result):
        return next((node["id"] for node in result["graph"]["nodes"] if node["name"] == "test_home"), 0)

    sink = home(wait_for(home))
    call("route-sink", str(sink))
    current = wait_for(lambda result: result["routing"]["targetSink"] == sink
                       and result["routing"]["playbackReady"])
    assert current["state"]["channelPositions"] == speakers
    assert current["state"]["channelIndices"] == [0, 1, 2, 4, 5, 6, 7][:count]
    graph = current["graph"]
    ports = {p["id"]: p["name"] for p in graph["ports"]}
    pairs = sorted((ports[l["outputPort"]], ports[l["inputPort"]])
                   for l in graph["links"] if l["inputNode"] == sink)
    assert pairs == sorted(("output_" + ch, "playback_" + ch) for ch in speakers), pairs

    # Target the final speaker with a named APO filter and measure every
    # channel of the physical monitor independently. No default remixing.
    preset = work / "last-channel.txt"
    preset.write_text(f"Channel: {speakers[-1]}\nFilter 1: ON PK Fc 1000 Hz Gain 6 dB Q 1.41\n")
    call("set-prevent-clipping", "0")
    call("import-file", str(preset))
    rate = 48000
    args = ["pw-cat", "--raw", "--rate", str(rate), "--format", "s16",
            "--channels", str(count), "--channel-map", ",".join(speakers)]
    frame = struct.Struct("<" + "h" * count)
    levels = [2048 * i for i in range(1, count + 1)]
    period = b"".join(frame.pack(*(int(vol * math.sin(i * math.pi / 24)) for vol in levels)) for i in range(48))
    out = work / "surround.pcm"
    with out.open("wb") as file:
        recorder = subprocess.Popen([*args, "-r", "--target", "test_home", "-n", str(2 * rate),
                                     "-P", "{stream.capture.sink=true stream.dont-remix=true}", "-"],
                                    stdout=file, stderr=subprocess.PIPE)
        try:
            wait_for(lambda result: sum(link["outputNode"] == sink and link["state"] == "active"
                                        for link in result["graph"]["links"]) == count)
            subprocess.run([*args, "-p", "--target", "peacepipe.sink", "-P", "{stream.dont-remix=true}", "-"],
                           input=period * 700, timeout=5, check=True)
            # pw-cat 1.6 sets success on drain. A capture that reaches
            # its sample limit with no drain returns 1 and no diagnostic.
            _, detail = recorder.communicate(timeout=5)
            assert recorder.returncode == 0 or (recorder.returncode == 1 and not detail), detail
        finally:
            if recorder.poll() is None:
                recorder.terminate()
                recorder.wait(timeout=3)
    samples = out.read_bytes()
    assert len(samples) == 2 * rate * frame.size, len(samples)
    peaks = [max(abs(sample[i]) for sample in frame.iter_unpack(samples)) for i in range(count)]
    levels[-1] *= 10 ** (6 / 20)
    assert all(abs(actual - expected) < 70 for actual, expected in zip(peaks, levels)), (speakers, peaks, levels)
    print("Full speaker pairs and single-channel APO gain OK", speakers, peaks)


channels = int(os.environ.get("PEACEPIPE_TEST_CHANNELS", "2"))
if channels == 2:
    if shutil.which("pw-record"):
        test_recording()
    test_live_output()
    test_shared_jack()
elif channels in (5, 7):
    test_surround(channels)

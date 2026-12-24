#!/usr/bin/env bash
# Live-path smoke test: `ratsnest play` against a real, headless PipeWire.
#
# Starts a private PipeWire + WirePlumber (null sink, no hardware, its own
# runtime dir), then checks what offline tests cannot reach: the output
# stream really plays, a saved edit hot-reloads, a bad save keeps the last
# good graph playing, MIDI from another PipeWire client sounds on pitch, a
# PipeWire restart brings every port back, Ctrl-C exits cleanly, and a kill or
# logout still writes `rec` takes. Skips (exit 77) where PipeWire is not installed.
#
# usage: live_smoke.sh <ratsnest binary>
set -u

ratsnest=$(realpath "$1")
for tool in pipewire wireplumber pw-cli pw-link pw-record pw-cat dbus-run-session python3; do
  if ! command -v "$tool" >/dev/null; then
    echo "skip: $tool is not installed"
    exit 77
  fi
done

# WirePlumber wants a session bus; give it a private one.
if [ -z "${LIVE_SMOKE_IN_DBUS:-}" ]; then
  LIVE_SMOKE_IN_DBUS=1 exec dbus-run-session -- bash "$0" "$@"
fi

work=$(mktemp -d)
export XDG_RUNTIME_DIR=$work/run XDG_CONFIG_HOME=$work/config
export PIPEWIRE_RUNTIME_DIR=$XDG_RUNTIME_DIR
mkdir -p "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME/pipewire/pipewire.conf.d" \
  "$XDG_CONFIG_HOME/wireplumber/wireplumber.conf.d" \
  "$XDG_CONFIG_HOME/wireplumber/main.lua.d" "$XDG_CONFIG_HOME/wireplumber/bluetooth.lua.d"
chmod 700 "$XDG_RUNTIME_DIR"

# One stereo null sink that drives the graph, like a sound card would.
cat >"$XDG_CONFIG_HOME/pipewire/pipewire.conf.d/smoke.conf" <<'EOF'
context.properties = { default.clock.rate = 48000 }
context.objects = [
  { factory = adapter
    args = { factory.name = support.null-audio-sink node.name = "smoke-sink"
             media.class = "Audio/Sink" audio.position = [ FL FR ]
             node.driver = true priority.session = 2000 } }
]
EOF
# No hardware, no logind or bluetooth in a container: switch those off for
# WirePlumber 0.4 (Lua) and 0.5 (profiles), or it exits on startup.
echo 'alsa_monitor.enabled = false' >"$XDG_CONFIG_HOME/wireplumber/main.lua.d/80-smoke.lua"
echo 'bluez_monitor.enabled = false' >"$XDG_CONFIG_HOME/wireplumber/bluetooth.lua.d/80-smoke.lua"
cat >"$XDG_CONFIG_HOME/wireplumber/wireplumber.conf.d/80-smoke.conf" <<'EOF'
wireplumber.profiles = {
  main = {
    monitor.alsa = disabled
    monitor.alsa-midi = disabled
    monitor.bluez = disabled
    monitor.bluez-midi = disabled
    monitor.libcamera = disabled
    monitor.v4l2 = disabled
    support.logind = disabled
    support.portal-permissionstore = disabled
    support.reserve-device = disabled
  }
}
EOF

start_server() {
  pipewire >>"$work/pipewire.log" 2>&1 &
  server=$!
  pids+=($server)
  wait_for 5 pw-cli info 0 || { echo "FAIL  pipewire did not start"; cat "$work/pipewire.log"; exit 1; }
  wireplumber >>"$work/wireplumber.log" 2>&1 &
  manager=$!
  pids+=($manager)
  wait_for 5 sink_up || { echo "FAIL  null sink missing"; cat "$work/wireplumber.log"; exit 1; }
}

pids=()
cleanup() {
  for p in "${pids[@]}"; do kill "$p" 2>/dev/null; done
  wait 2>/dev/null
  rm -rf "$work"
}
trap cleanup EXIT

fail=0
pass() { echo "ok    $1"; }
bad() { echo "FAIL  $1"; fail=1; }

# wait_for <seconds> <command...>: poll until the command succeeds.
wait_for() {
  local tries=$(($1 * 10)); shift
  while ((tries-- > 0)); do
    "$@" >/dev/null 2>&1 && return 0
    sleep 0.1
  done
  return 1
}

sink_up() { pw-link -i | grep -q '^smoke-sink:playback_FL$'; }
start_server

# measure <label>: record a second of the sink and print "peak hz".
measure() {
  local wav=$work/$1.wav
  timeout -s INT 1.2 pw-record --target smoke-sink --rate 48000 --channels 2 \
    --format s16 "$wav" >/dev/null 2>&1
  python3 -I - "$wav" <<'EOF'
import array, sys, wave
w = wave.open(sys.argv[1])
s = array.array("h"); s.frombytes(w.readframes(w.getnframes()))
left = [x / 32768 for x in s[0::2]][4800:]  # skip the first 100 ms
if not left:
    print("0 0"); sys.exit()
peak = max(abs(x) for x in left)
ups = [i for i in range(1, len(left)) if left[i - 1] < 0 <= left[i]]
hz = (len(ups) - 1) * 48000 / (ups[-1] - ups[0]) if len(ups) > 2 else 0
print(f"{peak:.4f} {hz:.1f}")
EOF
}

# check <label> <peak_min> <peak_max> <hz> : the sink holds that sound.
check() {
  local got peak hz
  got=$(measure "$1"); read -r peak hz <<<"$got"
  if python3 -I -c "import sys; p,h,lo,hi,want=map(float,sys.argv[1:]); \
sys.exit(not (lo <= p <= hi and (want == 0 or abs(h - want) < want * 0.02)))" \
      "$peak" "$hz" "$2" "$3" "$4"; then
    pass "$1 (peak $peak, $hz Hz)"
  else
    bad "$1 (peak $peak, $hz Hz; want peak $2..$3, ${4} Hz)"
  fi
}

linked() { pw-link -l | grep -q "ratsnest:output_FL"; }

# --- audio out, hot reload, bad save, clean exit ------------------------------
patch=$work/tone.patch
printf 'osc = vco { freq: 220hz }\nosc -> out.in : 0.5\n' >"$patch"
"$ratsnest" play "$patch" 2>"$work/play.log" &
play=$!
pids+=($play)
if wait_for 5 linked; then pass "play connects its output to the sink"; else bad "play never linked"; fi
sleep 0.3
check "plays the patch" 0.3 0.6 220

sleep 1  # file mtimes have one-second resolution on some filesystems
printf 'osc = vco { freq: 440hz }\nosc -> out.in : 0.5\n' >"$patch"
sleep 1
check "hot-reloads a saved edit" 0.3 0.6 440

printf 'osc = vco { freq: 440hz }\nosc -> nowhere.in\n' >"$patch"
sleep 1
check "a bad save keeps the last good graph playing" 0.3 0.6 440
if grep -q 'tone.patch:2:[0-9]*: error' "$work/play.log"; then
  pass "the bad save is reported with line:col"
else
  bad "no line:col error for the bad save"
fi

printf 'osc = vco { freq: 330hz }\nosc -> out.ch3 : 0.5\nosc -> out.ch4 : 0.5\n' >"$patch"
if wait_for 5 grep -q "now playing 4 channels" "$work/play.log" && wait_for 5 linked; then
  pass "a save with four channels reopens the output"
else
  bad "four channels never opened"
fi
sleep 0.5
check "rear channels reach a stereo sink, mixed down" 0.1 0.6 330

kill -INT "$play"
if wait "$play"; then pass "Ctrl-C exits cleanly"; else bad "play exited $? on Ctrl-C"; fi

# --- kill and logout end the session cleanly: a `rec` take is written -----------
for sig in TERM HUP; do
  patch=$work/rec-$sig.patch
  printf 'osc = vco { freq: 220hz }\nr = rec { file: "%s" }\nosc -> r.in_l\nosc -> out.in : 0.5\n' \
    "$work/take-$sig.wav" >"$patch"
  "$ratsnest" play "$patch" 2>"$work/play-rec.log" &
  play=$!
  pids+=($play)
  wait_for 5 linked || bad "rec patch never connected"
  sleep 0.5
  kill -"$sig" "$play"
  if wait "$play" && [ -s "$work/take-$sig.wav" ]; then pass "SIG$sig writes the take"; else bad "SIG$sig lost the take"; fi
done

# --- MIDI in --------------------------------------------------------------------
patch=$work/keys.patch
cat >"$patch" <<'EOF'
mid = midi { voices: 1 }
osc = vco { freq: 220hz }
amp = vca { gain: 0 }
mid.voct1 -> osc.v_oct
osc -> amp.in
mid.gate1 -> amp.cv : 0.5
amp -> out.in
EOF
# One note, A4 (MIDI 69 = 440 Hz here, A3 = 220), held five seconds.
python3 -I - "$work/a4.mid" <<'EOF'
import struct, sys
# 96 ticks per quarter at the default 120 BPM: 0x87 0x40 = 960 ticks = 5 s.
track = bytes([0x00, 0x90, 69, 100, 0x87, 0x40, 0x80, 69, 0, 0x00, 0xFF, 0x2F, 0x00])
data = b"MThd" + struct.pack(">IHHH", 6, 0, 1, 96) + b"MTrk" + struct.pack(">I", len(track)) + track
open(sys.argv[1], "wb").write(data)
EOF
"$ratsnest" play "$patch" 2>"$work/play-midi.log" &
play=$!
pids+=($play)
midi_port() { pw-link -i | grep -q '^ratsnest-midi:midi-in$'; }
wait_for 5 linked && wait_for 5 midi_port || bad "MIDI patch never connected"
sleep 0.3
check "silent before any MIDI arrives" 0 0.001 0

pw-cat --playback --midi "$work/a4.mid" -P '{ node.autoconnect = false }' \
  >"$work/pw-cat.log" 2>&1 &
pids+=($!)
cat_port() { pw-link -o | grep -q '^pw-cat:output_1$'; }
if wait_for 5 cat_port && pw-link pw-cat:output_1 ratsnest-midi:midi-in; then
  sleep 0.5
  check "a MIDI note from another client plays on pitch" 0.3 0.6 440
else
  bad "could not link a MIDI client to ratsnest-midi:midi-in"
fi

# --- PipeWire restart ------------------------------------------------------------
kill "$manager" "$server"
wait "$manager" "$server" 2>/dev/null
start_server
if wait_for 15 linked; then pass "output reconnects after PipeWire restarts"; else bad "output never came back"; fi
if wait_for 5 midi_port; then pass "MIDI input reconnects too"; else bad "MIDI input never came back"; fi
capture_port() { pw-link -i | grep -q '^ratsnest-capture:'; }
if wait_for 5 capture_port; then pass "audio capture reconnects too"; else bad "capture never came back"; fi

kill -INT "$play"
wait "$play" || bad "MIDI play exited $? on Ctrl-C"

if ((fail)); then
  echo "--- play.log";      tr '\r' '\n' <"$work/play.log" | grep -v '^ *L |' | head -n 150
  echo "--- play-midi.log"; tr '\r' '\n' <"$work/play-midi.log" | grep -v '^ *L |' | head -n 150
  echo "--- wireplumber.log"; tail -n 20 "$work/wireplumber.log"
fi
exit $fail

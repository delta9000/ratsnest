# The browser compiler

A patch is source code. Compile it to a stereo WAV, listen, then edit
and compile again. The browser runs the same graph compiler, DSP modules,
engine and float WAV writer as the native renderer. No audio is streamed.

## Run locally

Use Emscripten 4.0.23 with its environment active, CMake 3.25 or newer,
Ninja, Node and Python 3. From the repository root run

```sh
bash web/build.sh
python3 -m http.server 8183 --bind 127.0.0.1 --directory build-web/site
```

Open [the local playground](http://127.0.0.1:8183/). Choose a piece,
edit any of its tabs and press Compile or Ctrl/Cmd + Enter. Press Play
to listen. Click the waveform to seek, or focus it and use the arrow, Page Up,
Page Down, Home and End keys. WAV saves
the 48 kHz float render. Edits live in memory until the page closes or reloads.

In **Borrowed Downbeat**, change the first `.5` in the `edits` sequence
to `0`. Compile again and listen at eight seconds. Removing the half turn
puts the low pluck back under the high tick.

## Scope

Each compile gets a fresh worker and in-memory filesystem. Cancel discards
the worker. Render lengths are whole seconds from 1 through 90 to limit
memory use. The worker sees only the current program and its bundled
text files. There is no file upload, live MIDI, microphone or PipeWire.
Floating-point math can differ slightly between native and WASM builds.

[examples.py](examples.py) selects sources and dependencies from the
repository. [test.cjs](test.cjs) renders two seconds of every example
and checks a deliberate compiler error. The build script runs it before
deployment. Build output lives in the ignored `build-web/site` directory.

The [Pages workflow](../.github/workflows/pages.yml) builds on pull
requests and deploys from `main` on push or manual dispatch when GitHub
Actions is the Pages source. Serve the whole site directory over HTTP,
including the WASM file and third-party notices.

## Diagnostics

After 450 ms without an edit, a worker checks the current patch and its
score and subpatch files. This uses the WASM compiler directly. It needs
no language server and generates no audio. Compile still renders explicitly.

A marked tab and line number identify the source. Click the location to
select the offending text. When the compiler suggests a matching name,
the replacement button applies it and checks the result again. The panel
shows up to 50 diagnostics per check. A failed compile leaves the last
successful WAV available until another render succeeds or you switch
examples.

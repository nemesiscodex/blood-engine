# Build a game for the web

Run these commands from the engine root with Blood 0.0.30, Clang and LLVM's
`wasm-ld` on PATH. Set `WASM_LD` to the linker executable if it has another name.
The build needs no SDL, shader compiler or JavaScript package manager.

```sh
./host/web/build
python3 -m http.server 8000 --bind 127.0.0.1 --directory host/target/web
```

Open [the viewer](http://127.0.0.1:8000/). The orange solid hides part of
the teal one. Space swaps which one covers the center. Escape stops the
session. Reload to start again.

Serve the contents of `host/target/web` together, at any URL prefix on HTTPS or
loopback. Serve `.mjs` as JavaScript. The page reports a missing WebGPU adapter
or lost device. On Linux, if Chrome offers no adapter, check hardware acceleration.
On a Vulkan desktop, launching Chrome with `--enable-features=Vulkan --use-angle=vulkan`
worked in testing.

## Build your package

Keep an engine checkout for the web tools. From your own Blood workspace,
run the build script with your package name. For example, with the engine
in a sibling directory and the package named `game`, run

```sh
../blood-engine/host/web/build game
python3 -m http.server 8000 --bind 127.0.0.1 --directory target/web
```

Add [gpu](../README.md#use-gpu-in-another-blood-app) from the same revision with
`allow_ffi: true`. Use the [viewer manifest](../viewer/package.blood) and
[web entry points](../viewer/web.blood) as a template. Declare
`ffi: Ffi { symbols: ["web_*"] }` in your package and put the four exports
there. Native `main` can stay alongside them.

```text
browser loads game.wasm
  web_start() -> u64              open a windowed target and return a state handle
  each animation frame
    web_step(handle) -> bool      poll input and advance one tick, zero or more times
    web_draw(handle) -> bool      draw once without advancing the simulation
  web_stop(handle)                release the GPU session and state
```

Use a nonzero `std.hot` box handle. Zero at startup or false from draw reports
a failure. False from step stops normally. Keep game decisions in Blood.
The browser drives 60 ticks per second, skips hidden time and runs at most
five catch-up ticks per frame. A browser can discard a page without calling
stop. Avoid relying on it to save data. If an export throws, discard the
instance without calling back into it, even for cleanup. Reload to start fresh.

## Supported calls

- `Gpu.open` uploads a static list of [Vertex](../gpu/gpu.blood) triangles.
  For moving geometry use `Gpu.reserve` and `Gpu.update`. The host copies
  each upload before the call returns. Reuse the buffer between frames.
- Use `window: true`, a solid target with 1 or 4 samples and an empty RGB
  slice for `Gpu.frame`. The canvas keeps the target aspect ratio. Depth
  uses a 16-bit buffer. Both modes cull clockwise faces.
- `Gpu.poll`, `poll_input`, `keys`, `pressed`, `pointer_x` and `pointer_y`
  read keyboard and mouse input. Pointer positions use target pixels.
  Wheel events give a direction per poll. Browser shortcuts may take priority.
- `gpu.error_text()` reads the latest synchronous rejection. Browser device
  errors can arrive after a call returns and stop the session.
  `Gpu.close` releases the scene.

The [linker list](imports) restricts the solid viewer's imports. An unsupported
service fails at link time. The browser has no direct access to native files.

## Programmable surface sessions

Use [surface.mjs](surface.mjs) in a dedicated worker for indexed surfaces.
A game provides its own entry points, asset bundle and file service. Build the
same SPIR-V modules as for the native host, then translate them offline with
SPIRV-Tools (including the combined sampler split pass), Node.js 22+ and Naga
CLI 31.0.1. Naga is available under MIT or Apache-2.0 and SPIRV-Tools under
Apache-2.0. These are build tools only.

```sh
cargo install naga-cli --version 31.0.1 --locked
host=../blood-engine/host/web
cat "$host/surface-imports" my-file-imports >target/imports
BLOOD_WEB_IMPORTS="$PWD/target/imports" "$host/build" game
node "$host/translate.mjs" target/web/shaders target/*.spv
```

Set `NAGA` to the compiler path if needed. Supply a worker instead of the
viewer's default entry point. Pass the exported memory lazily because the
imports must exist before instantiation.

```js
const gpu = surface(device, canvas, () => game.memory, name => shaders.get(name))
const {instance} = await WebAssembly.instantiate(wasm, {env: {...gpu, ...files}})
const game = instance.exports
```

The canvas is an OffscreenCanvas. Shader map keys omit the final `.wgsl`.
After each successful frame call, await `gpu.present()` before advancing.
It waits for the submitted frame. For interactive loops, `await gpu.present(true)`
allows one frame of overlap with the CPU. The first frame still waits for completion.

Call `Gpu.prepare` with the scene's pipeline list after uploading meshes and
textures. Check `gpu.gpu_prepared()` from JavaScript between event loop turns
to show progress from 0 to 1. A frame waits for the pipelines it uses. An
unlisted variant compiles on first use and can stall that frame. Multiple
preparation calls share pending work. Terminate the worker and
release the device when finished. [audio.mjs](audio.mjs) accepts blocks of
signed 16-bit stereo PCM at 48 kHz after user interaction. An AudioWorklet buffers up to
100 ms before playback and fades to silence if the simulation stalls.

This profile covers shared indexed geometry, rigid and skinned instances,
D16 point shadows, texture arrays with BC compression, uniform and storage
buffers, compute passes on extra images, HDR with two outputs, prefilter,
post, polish and overlay. Request features for BC textures, clip distances,
filterable float32 and renderable RG11B10 as used by the shaders. A request
for two samples uses four on WebGPU. Use one or four for an exact match.

It requires the full post chain, D16 shadows and full scale. Native window
management, capture, depth prepass, half layers, compute reads of scene
outputs, upscaling and switching scenes in place are outside this profile.
Unsupported target options fail to open. Use trusted shaders and validated
asset data. The browser backend does not implement every native rejection
check. Bindings 31 and 32–63 are reserved for immutable tables and samplers.

## Verify

Run `./host/web/check` from the engine root with Node.js 22 or newer. It
builds the viewer and runs the WebAssembly against a test device. It checks
the uploaded data, input, depth selection, rejected calls and memory reuse.
For a real device, open the page above at 960 × 640. Compare the center
pixel in both modes with the [native captures](../README.md#check-occlusion).
Expect orange with depth, teal without it and identical silhouettes.

For the surface translator run `cd host && node web/shader-check.mjs` with
the shader tools on PATH. This checks sample masks, sampler splitting,
constant tables, depth gathers and invalid bindings.

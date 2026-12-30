# Build a game for the web

Run these commands from the engine root with Blood 0.0.23, Clang and LLVM's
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
stop. Avoid relying on it to save data.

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

The [linker list](imports) restricts GPU imports. Missing exports and calls to
unsupported services fail at link time. Programmable surfaces, textures,
instancing, overlays, audio and native file access need separate browser
implementations. This build does not package external game assets.
The same package can use the audio mixer in both builds. Keep SDL device
calls in the native entry point. The browser host does not play audio.

## Verify

Run `./host/web/check` from the engine root with Node.js 22 or newer. It
builds the viewer and runs the WebAssembly against a test device. It checks
the uploaded data, input, depth selection, rejected calls and memory reuse.
For a real device, open the page above at 960 × 640. Compare the center
pixel in both modes with the [native captures](../README.md#check-occlusion).
Expect orange with depth, teal without it and identical silhouettes.

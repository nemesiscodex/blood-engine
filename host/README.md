# Optional SDL3 host

This standalone Blood 0.0.23 workspace renders two closed, faceted solids.
The engine workspace has no graphics dependency. Blood builds the mesh, shades
the faces, projects each vertex with an oblique orthographic camera and handles
input. C owns SDL events, GPU resources, presentation and pixel readback.

## Build and run

Use Clang and the system SDL3 development files (3.2 or newer, zlib license).
Linux needs a Vulkan device and shaderc's `glslc` (Apache-2.0) to compile GLSL
into SPIR-V. macOS uses Metal and compiles the MSL source at runtime.
The host ships neither dependency. Windows is unverified.

Run `./host/check` with jq installed for the automated offscreen check. For a manual run from the repository root, use these commands.

```sh
cd host
./build.sh
blood test
blood check
blood lint
target/viewer --offscreen target/on.ppm
target/viewer --no-depth --offscreen target/off.ppm
```

Keep the generated shaders beside the executable. Offscreen rendering needs
a GPU but opens no window. On Linux it uses SDL's offscreen video driver.
To try a desktop window, run `target/viewer --smoke` for three frames or
`target/viewer` for interactive use. Space toggles depth. Escape and the
window close button exit. Invalid arguments return 2. GPU or file errors
return 1.

## Check occlusion

The orange solid is nearer and submitted first. Both runs use the same static
vertices, draw order, camera and 960 × 640 target. With depth testing and
writes enabled, the center pixel is orange. With both disabled, the later
teal solid covers it. The background and silhouettes should stay fixed.

Check the RGB bytes at (480, 320) after the 15-byte binary PPM header.
Red should exceed green in the first file and fall below it in the second.
Allow for rounding across drivers.

```sh
od -An -tu1 -j 923055 -N3 target/on.ppm
od -An -tu1 -j 923055 -N3 target/off.ppm
```

## Supply another static scene

Use `viewer.Gpu` from the main thread with one open session at a time.

- `open(vertices, target, window)` uploads a nonempty triangle list once.
  Each `Vertex` contains six f32 values. X and Y range from −1 to 1 with Y up,
  Z runs from 0 (near) to 1 (far), and RGB ranges from 0 to 1. Counterclockwise
  faces are visible. `Target` sets pixel dimensions and background RGB.
- `poll()` drains window events and returns 0 for no change, 1 for close or
  Escape, or 2 for an odd number of Space presses. Key repeats are ignored.
- `frame(depth, mut rgb)` draws with the selected pipeline. Pass an empty
  slice for the window or exactly `width * height * 3` bytes for top-to-bottom
  packed RGB readback. Only readback waits for a GPU fence.
- Check the boolean results of `open` and `frame`. After a successful open,
  use `defer Gpu.close()` to release the session on every exit.

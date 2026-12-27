# Optional SDL3 host

This standalone Blood 0.0.23 workspace contains the [gpu package](gpu/gpu.blood),
a [viewer](viewer/main.blood) and an [offscreen upload probe](probe/main.blood).
The engine workspace has no graphics dependency. The viewer builds two closed,
faceted solids, shades the faces, projects each vertex with an oblique orthographic
camera and handles input in Blood. C owns SDL events, GPU resources, presentation
and pixel readback.

## Build and run

Use Clang and the system SDL3 development files (3.2 or newer, zlib license).
Linux needs a Vulkan device and shaderc's `glslc` (Apache-2.0) to compile GLSL
into SPIR-V. macOS uses Metal and compiles the MSL source at runtime.
The host ships neither dependency. Windows is unverified.

Run `./host/check` with jq and glslc installed. On macOS the programmable
probe also uses SPIRV-Cross (Apache-2.0) to generate MSL. Install it with
`brew install shaderc spirv-cross`. The probe reads a pixel after replacing
triangles and checks texture layers, repeat sampling, mip levels and uniforms.
The solid viewer alone does not need either shader tool on macOS.
For a manual run from the repository root, use these commands.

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

## Use gpu in another Blood app

Add a direct dependency to your package. Replace `REVISION` with the full
commit ID of the version you reviewed. The package uses native SDL3 code.

```blood
deps: [Dep {
    name: "gpu"
    source: .Git {
        url: "https://github.com/nemesiscodex/blood-engine.git"
        rev: "REVISION"
        path: "host/gpu"
    }
    allow_ffi: true
}]
```

Run these commands in the app workspace. Change `app.main` to your entry
point. The script takes the fetched package directory and the directory
where you build the executable. Run it with `sh` because fetched files can
lack execute permissions.

```sh
blood pkg lock
blood pkg fetch
src=$(blood --json pkg info gpu | jq -er .cache_path)
sh "$src/shaders.sh" "$src" target
blood build app.main --release -o target/app
```

Use `provide { gpu.Gpu }` in `main`. Keep one session on the main thread.
Call `defer gpu.Gpu.close()` after a successful `open` or `reserve`.
The GPU host initializes SDL video for the session. It copies the vertices before returning.

- `open(vertices, target, window)` uploads a nonempty triangle list.
  Each `gpu.Vertex` contains six f32 values. X and Y range from −1 to 1 with Y up,
  Z runs from 0 (near) to 1 (far), and RGB ranges from 0 to 1. Counterclockwise
  faces are visible. `gpu.Target` sets pixel dimensions and background RGB.
- `reserve(capacity, target, window)` opens without uploading. Capacity counts
  vertices. Reserve at least 3. The buffer size in bytes, `capacity * 24`,
  must fit in a u32. Call `update` before the first frame.
- `update(vertices)` replaces the list in reusable buffers. Empty lists,
  partial triangles and lists longer than the initial vertex count or reserved
  capacity return false and leave the previous list intact.
- `frame(depth, mut rgb)` draws the latest list. In a window, pass an empty
  slice to present or exactly `width * height * 3` bytes to present and capture
  the same frame. Offscreen draws always require that buffer. Readback waits
  for a GPU fence and returns top-to-bottom RGB24 at the target resolution.
  Check each result and stop on a device error.

Opening a solid or surface session loads the shaders. Each `frame` creates
only the main pipelines it needs for the requested depth setting and the
selected blend and culling modes. The session caches them until `close`.
If creation fails, `frame` returns false before acquiring a command buffer.
The selection stays intact and a retry reuses any completed pipelines.

Run `./host/target/probe --window` after `./host/check` in a desktop session to
compare captured pixels with offscreen pixels. See [Record gameplay](RECORD.md)
to stream those frames and game sound to an MP4.

## Read keyboard, mouse and elapsed time

Call either `gpu.Gpu.poll()` or `gpu.Gpu.poll_input()` once per frame before
reading the masks and mouse motion.

- `poll()` drains window events and returns 0 for no change, 1 for close or
  Escape, or 2 for an odd number of Space presses. Key repeats are ignored.
- Use `poll_input()` when Escape controls a menu. It returns 1 only for quit
  or window close and keeps the same Space behavior. Check
  `(gpu.Gpu.pressed() & gpu.KEY_ESCAPE) != 0` to handle Escape once per press.
- `(gpu.Gpu.keys() & gpu.KEY_LEFT) != 0` tests whether Left is held.
- `(gpu.Gpu.pressed() & gpu.KEY_F) != 0` catches a press even if the user
  released F before the poll. The next poll replaces both masks.
- `gpu.MOUSE_PRIMARY` (left) and `gpu.MOUSE_SECONDARY` (right) work in both
  masks whether relative mode is on or off.
- `(gpu.Gpu.pressed() & gpu.MOUSE_WHEEL_UP) != 0` catches a wheel step away from
  the user. `gpu.MOUSE_WHEEL_DOWN` is the opposite step. Both ignore the
  system's natural scrolling setting. A poll reports each direction at most
  once, however many steps it drains. `keys()` never contains them.

The `gpu.KEY_*` constants use physical positions on a US keyboard. They cover
the arrows, W, A, S, D, Q, R, F, G, C, E, J, T, P, 1 to 4 on the main row,
Tab, Space, Escape, Enter and either Shift.
For monotonic nanoseconds, use `std.sys.Clock.now()` inside
`provide { std.sys.Host, gpu.Gpu }`.

Relative mouse mode starts off. Call `gpu.Gpu.relative(true)` after opening
a window to hide the pointer while focused and keep receiving motion at the
edges. Call `gpu.Gpu.relative(false)` to release it. Both return false without
a window or if SDL rejects the change.

`gpu.Gpu.mouse_dx()` and `gpu.Gpu.mouse_dy()` return the last poll's summed SDL
motion in relative units, positive right and down. Reading them twice returns
the same values. Apply each sum once, without multiplying by frame time.
Changing modes, losing or regaining focus, and closing the window clear both
axes. A poll containing a focus change discards all motion. Repeating the
current mode preserves the sums.

Run `./host/target/probe --window` from the repository root after `./host/check`
to exercise mode changes and closing a window with relative mode enabled.
Run `./host/target/probe --input` there to check digit, Tab and wheel events
from SDL's queue. On Linux, `./host/check` runs it without a desktop.

## Smooth edges

Set `samples: 4` in `gpu.Target` for four coverage samples per pixel. The
host resolves the result before presentation or RGB readback. The default
is 1. Opening a session fails for other counts or if the requested count
is unavailable for color or depth. The probe checks partial edge coverage
and full color inside a triangle.

## Draw with custom shaders

Use [the probe](probe/main.blood) and its [vertex](probe/surface.vert) and
[fragment](probe/surface.frag) shaders as a minimal contract. Select
`gpu.Gpu.surface` instead of `open` or `reserve`. Provide two linear RGBA8
texture arrays. Each array holds 2 to 128 layers of equal dimensions, packed
top to bottom without padding. The arrays may differ in size and layer count.
Both surface modes reject partial layers and arrays larger than 2^32 − 1 bytes.
Samplers repeat with trilinear filtering. Run `./host/check` from the repository
root to verify that both samplers can read layer 127 (zero-based).
Upload triangle lists with `gpu.Gpu.upload` once, then move the camera or
change lights with `gpu.Gpu.params` without replacing geometry.

`gpu.Gpu.surface` culls clockwise triangles. To draw both windings, call
`gpu.Gpu.surface_no_cull` with the same arguments. Counterclockwise triangles
remain front-facing.

Both surface modes use D32_FLOAT for the main depth buffer and shadow maps.
This keeps nearby depths distinct even near the far end of a perspective
projection. The solid viewer uses D16_UNORM. Opening fails if the device
cannot supply the format at the requested sample count.

After a surface upload, use `gpu.Gpu.spans` to draw selected triangles without
uploading the vertices again. This draws the first and third triangles. With
`surface_no_cull`, only the first uses hardware backface culling.

```blood
assert gpu.Gpu.spans([
    gpu.Span { first: 0, count: 3, cull_back: 1 },
    gpu.Span { first: 6, count: 3 },
])
```

`first` is a zero-based vertex index. Both it and the positive vertex `count`
must be multiples of three. Spans must be in ascending order, may touch and
must fit within the uploaded list without overlapping. `cull_back` accepts
0 (session default) or 1 (cull clockwise triangles).

For translucent geometry, upload the opaque triangles first, then the
transparent ones in back-to-front order. Set `premultiplied: 1` on each
transparent span. The shader supplies RGB multiplied by opacity and the
opacity in alpha. The GPU adds that RGB to the background scaled by
`1 - opacity`. To add light without dimming the background, output the
light in RGB and zero in alpha.

The depth test still follows the frame setting. Blending preserves depth,
destination alpha and all four channels of the optional second output.
The default is `premultiplied: 0` for opaque geometry. Values above 1 are
invalid.
Run `./host/blend-check` to verify the result with one or two outputs.

The session copies the selection and reuses its storage. Invalid calls return
false and preserve the selection. `gpu.Gpu.spans([])` clears the frame without
drawing triangles. Each successful upload restores the full list and default
culling. Run `./host/check` to check the three pixels with depth on and off,
including opposite selections, mixed culling and a shorter replacement upload.

To change a few triangles per frame, use `gpu.Gpu.patch` instead of uploading
the whole list again. This replaces the second and third triangles with the
96 values in `moved`.

```blood
assert gpu.Gpu.patch(3, moved)
```

`first` is a zero-based vertex index and must be a multiple of three. `moved`
holds 16 values per vertex and one or more whole triangles. The range must end
within the last successful upload. The list length, all other vertices and the
selected spans stay the same. Invalid calls return false and change nothing.

Patches apply in call order to later frames. Frames already submitted keep the
old vertices. A patch copies only its own bytes and does not wait for the GPU.
Its staging storage is created by the first patch, reused, and grown for larger
ones. Each call submits one GPU copy, so combine neighboring triangles into one
patch. Use `upload` to change the length or most of the list.

Each vertex contains four consecutive float4 values at locations 0 through 3.
Both stages receive the same float4 uniforms at binding 0, set 1 for vertex and
set 3 for fragment. There are eight unless you
[choose a longer block](#size-the-uniform-block). Fragment samplers occupy set 2,
bindings 0 and 1.
The shader decides what each value means. Supply trusted shaders beside the
executable. On Linux compile `surface.vert.spv` and `surface.frag.spv` with
entry point `main`. On macOS translate to `surface.vert.metal` and
`surface.frag.metal` with entry point `main0`. Pass `--msl-decoration-binding`
to SPIRV-Cross for surface, prefilter and post shaders. Otherwise reading texture 1
first can assign it to Metal slot 0. See [check](check) for commands.

## Size the uniform block

`Target.uniform_vec4s` sets how many float4 values `gpu.Gpu.params` copies to
the shaders. The default is 8. A surface session accepts any count from 8
through 16. Other counts, and anything but 8 on a solid session, fail to open.

```blood
let target = gpu.Target {
    width: 960, height: 640, r: 0.0, g: 0.0, b: 0.0, uniform_vec4s: 12,
}
```

This session needs exactly 48 floats per `params` call, four for each float4.
Any other length returns false and keeps the previous values. All values are
zero until the first successful call. The count stays fixed until `close`.

Declare the same array length, here `vec4 data[12]`, in every shader that reads
the block. The host cannot check this. A mismatch in `shadow.vert` reads the
face index from the wrong place. `./host/check` compiles the
[shadow](probe/shadow.vert) and [post](probe/post.frag) probe shaders for 8, 9
and 16 values and checks that the last one reaches every stage.

Rebuild the Blood package and its C host together when updating because the
target structure has grown.

## Cast shadows from a point light

Set `Target.shadow_size` to the side of one square face in pixels (1 through
2048) on a surface session. Zero skips the pass and needs no extra shaders.
At 1024 the two single-sample atlas attachments total 48 MiB.

Supply `shadow.vert` and `shadow.frag` alongside the surface shaders with
the same platform suffixes. The vertex shader receives the surface attributes
and a uniform block at set 1 binding 0 with `vec4 state[8]` from `Gpu.params`
and `vec4 face` containing the face index in x and zeros elsewhere. Replace 8
with `Target.uniform_vec4s` if you changed it. `face` always comes next.
Choose the six view transforms in the shader. The fragment shader takes no uniforms or
samplers. Write a float such as distance divided by light range. Both windings
draw with a D32_FLOAT depth test (less, clear 1).

Read the R32_FLOAT atlas from the surface fragment shader with a nearest
clamped `sampler2D` at set 2 binding 2. Tile 0 is at top left. Tiles run
across three columns then down two rows. Keep filter taps inside the intended
tile or remap them onto the adjacent face.

After upload, select casters independently of camera visibility. For example,
to draw the first triangle into faces 0 and 2, even when it is offscreen, use

```blood
assert gpu.Gpu.casters([gpu.Caster { first: 0, count: 3, faces: 5 }])
```

Omit `faces` for all six. Ranges must be ascending, disjoint whole triangles.
An invalid selection leaves the previous one intact. A patch preserves it.
A full upload or `Gpu.casters([])` leaves the atlas clear (1) on the next frame.
See `probe/shadow.blood` for a complete readback test.

## Process the frame before display and capture

Set `post: 1` in `gpu.Target` for either surface session. The default
(`post: 0`) keeps the single RGBA8 output and requires no extra shaders.
Solid sessions accept only the default.

1. Write two RGBA16_FLOAT outputs in the [surface fragment shader](probe/hdr.frag).
   Location 0 starts with the target clear color and alpha 1. Location 1
   starts at zero. Values above 1 survive until the final pass.
2. Generate a triangle from the vertex index in [post.vert](probe/post.vert).
   This pass has no vertex inputs, depth test or face culling.
3. Read the two outputs in [post.frag](probe/post.frag) at set 2, bindings 0
   and 1. Both use nearest sampling and clamp at the edges. With four samples
   per pixel, each input is the average of its four samples. The fragment
   stage also receives the same `Gpu.params` at set 3, binding 0.
4. Write the final RGBA8 color at location 0. Uncovered pixels stay opaque
   black. Both the window and RGB capture use this result.

Compile the post shaders beside the executable with the same suffixes and
entry points as the surface shaders. Run `./host/check` from the repository
root to build and run the [three-row pixel test](probe/post.blood).

### Sample a half-resolution HDR pyramid

Set `prefilter: 1` together with `post: 1` on either surface session. Opening
fails for other nonzero values or without post. The default `prefilter: 0`
loads no extra shader and adds no GPU resources or passes.

Supply [prefilter.frag](probe/prefilter.frag) beside the post shaders. It runs
with `post.vert` after MSAA resolve and reads the same two nearest, clamped
inputs and `Gpu.params` as the final pass. Write one RGBA16_FLOAT output at
location 0. Each side is half the target size, rounded up. The host builds
mip levels down to 1×1 each frame. A 7×3 target gives 4×2, 2×1 and 1×1.

In `post.frag`, keep bindings 0 and 1 and read the pyramid with a `sampler2D`
at set 2, binding 2. Sampling clamps to the edges and interpolates linearly
within and between levels. See [the probe's post shader](probe/composite.frag)
for explicit level selection with `textureLod`.

The session reuses one texture, sampler and pipeline. At 1920×1080 the mip
chain takes about 5.3 MiB before driver padding. Each frame adds one
half-resolution draw and mip generation. Run `./host/check` to verify the
[pixel values](probe/prefilter.blood) with 1 and 4 samples per pixel.

## Draw a 2D overlay

For an open surface, compile the overlay shaders beside the executable. From
the host directory run `sh gpu/shaders.sh gpu target overlay`. For a Git
dependency use the same GPU source path as for the solid shaders. Linux uses
glslc and macOS also uses spirv-cross. Apps that omit the overlay need no
extra shaders, texture or vertex buffer.

Call `gpu.Gpu.atlas(size, rgba, capacity)` once per session. Supply one
top-down RGBA8 image with each side between 1 and 4096 pixels. Reserve six
vertices per rectangle. The device copies the image and samples it with
linear filtering and clamped edges. Leave a gutter between sprites.

Pass a list of `gpu.OverlayVertex` triangles to `gpu.Gpu.overlay` before
`frame`. Both positions in target pixels and normalized UVs start at the top
left. The vertex tint defaults to white. Use straight alpha for both tint
and image. Triangles draw in submission order over the finished frame, after
multisample resolve and any post-processing. Readback and display see the
same result. The list persists until replaced. Pass `[]` to clear it.

The [overlay probe](probe/overlay.blood) draws two overlapping shapes and
checks the resulting RGB bytes with and without post-processing.

## Play short sounds

For sound alone, point a dependency named `audio` at `host/audio` with
`allow_ffi: true`. It links SDL3 and needs no shader tools. Inside
`provide { audio.Output }`, call `audio.Output.open()` on the main thread.
If it succeeds, use `defer audio.Output.close()`. Video and audio sessions
can close in either order.

Supply signed 16-bit little-endian PCM at 48 kHz without a file header. A cue
lasts up to three seconds.

- `audio.Output.play(bytes)` copies one to 144,000 mono samples and plays them
  equally in both channels.
- `audio.Output.play_stereo(bytes)` copies one to 144,000 stereo frames. Each
  frame is four bytes, the left sample then the right.

Four cues of either kind can overlap at one eighth gain each. Both calls return
false for malformed input, a closed device, four busy voices or a queue error.
Closing discards queued sound. `./host/check` exercises this with a silent SDL
driver.

### Mix the same sounds offline

`audio.Mix` applies the same limits and gain without a device. Keep the bank of
cues unchanged while they play. Start each cue with the method that matches its
data, because the bank does not record a channel count.

```blood
let mix = audio.Mix.new()
let pcm = Vec.filled<u8>(3200, 0)
let started = mix.play(0, bank) && mix.play_stereo(1, bank)
let rendered = mix.render_stereo(bank, mut pcm)
```

At 60 Hz, one tick is 800 frames. That is 3,200 bytes for `render_stereo` and
1,600 bytes for `render`. Either method accepts any mix of voices:

| Voice | `render_stereo` | `render` |
| --- | --- | --- |
| Mono | The same samples in both channels | The samples |
| Stereo | Left and right stay separate | The average of left and right |

You can alternate the two methods. Each advances every voice by the time it
renders. A false result leaves the output and all voices unchanged.

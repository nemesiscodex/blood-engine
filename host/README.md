# Optional SDL3 host

This standalone Blood 0.0.23 workspace contains the [gpu package](gpu/gpu.blood),
a [viewer](viewer/main.blood), an [offscreen upload probe](probe/main.blood), an
[instancing example](instances/main.blood), a
[scene switching example](scenes/main.blood), a
[texture layer example](layers/main.blood), an
[example of fog, fire and bloom](effects/main.blood), the
[tool that compresses layers](compress/main.blood), the
[checks and measurements of lean frames](lean/main.blood) and a
[layered sound example](sound/main.blood). The [MP4 recorder](record/main.blood) is
there too, with its [guide](RECORD.md).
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
Call `defer gpu.Gpu.close()` after the first successful `open`, `reserve`, `surface` or `surface_layers`.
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
compare captured pixels with offscreen pixels and to reload a window's scene. See [Record gameplay](RECORD.md)
to stream those frames and game sound to an MP4.

## Replace the scene without closing the window

A scene is everything `open`, `reserve`, `surface`, `surface_no_cull` or
`surface_layers` creates, plus what you upload into it. `close` destroys the window with the scene, which
leaves the screen empty for seconds. Call `unload` instead, then load the next
scene with any of those calls. The new scene may differ in every way:
target size and options, textures, capacities, culling and solid or surface.

```blood
let none = std.bytes.Bytes.new()
assert gpu.Gpu.unload()
let one = gpu.ImageSize { width: 1, height: 1 }
let bar = gpu.Rect { x: 120, y: 560, width: 240, height: 12 }
assert gpu.Gpu.loading_paint(bar, one, [255, 255, 255, 255])
assert gpu.Gpu.loading_frame(mut none.slice_mut(0, 0))
if gpu.Gpu.poll_input() == 1 { return }
// Read and decode files here. Then load, and repeat the three calls between steps.
if !gpu.Gpu.surface(capacity, target, true, size, pattern, size, tint) {
    // The window and loading picture stay. Load something else or close.
    std.sys.Stdio.eprintln(gpu.error_text())
}
```

**What survives.** The window keeps its size, position, focus, fullscreen state
and relative mouse mode. Queued events stay queued, and the last poll's masks
and motion stay readable. A new target size does not resize the window. Frames
scale to fill it. An offscreen session works the same way. Pass the same
`window` value as before, because a session cannot gain or lose its window.

**GPU memory.** `unload` releases the whole scene, including the image of `atlas`,
and waits for the GPU before it returns. The old and new scenes never need to
fit together. Only the loading picture stays, at four bytes per pixel.

**The loading picture.** After `unload` it starts as the last frame that `frame` drew, at the
old target size. A scene that never drew one keeps the earlier picture, or
starts with its background color.

- `loading_paint` copies an RGBA8 image into a rectangle of the picture, scaled.
  Pixels replace what is there, without alpha blending. A full rectangle makes
  a still picture or plain background. A 1x1 image makes a progress line.
- `loading_frame` presents it and pumps events. Pass `width * height * 3` bytes
  to capture it, which offscreen sessions must do.
- Both work until the next scene draws its first frame, so also between
  `surface` and `upload` or `meshes`. They need no shaders.
- A session that opens with `surface_layers` has a loading picture from the start,
  in the target's background color.

**While loading.** Call `loading_frame` and `poll_input` (or `poll`) between
steps. A close request reaches that poll. One call that runs for several seconds,
such as a huge texture upload, can still make the desktop report the program as
frozen. [Fill texture layers one at a time](#load-texture-layers-one-at-a-time) to
avoid that. Call `atlas` again after loading if the new scene draws an overlay, or
keep its images with [overlay sheets](#draw-a-2d-overlay).

**Failures.** A failed load after `unload` returns false and leaves the session
unloaded. Read `gpu.error_text()`, then load again or call `close`. Shaders are
read again from beside the executable, under the same names, so all scenes of
one program share a shader set unless it replaces those files.

See [the example](scenes/main.blood). It switches between two scenes ten times,
each about 200 MB, and checks that GPU memory returns to the same level.

```sh
sh host/scenes/build.sh
host/target/scenes/scenes
host/target/scenes/scenes --offscreen
```

It reads GPU memory from `/proc/self/fdinfo`, which amdgpu provides. Where the
driver reports nothing there, including macOS, it says so and skips that check.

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

**Any key.** The masks name a fixed set of keys. A game that lets players choose
their own reads `gpu.Gpu.pressed_codes(mut codes)` for everything that went down in
the last poll and `gpu.Gpu.code_held(code)` for what is held. Codes are USB usage
numbers for keys, and `gpu.CODE_MOUSE + 1` and up for mouse buttons.

**Menus.** `gpu.Gpu.pointer_x()` and `pointer_y()` give the pointer in target pixels.
After `gpu.Gpu.typing(true)`, `gpu.Gpu.typed(mut text)` returns the UTF-8 text of the
last poll in the player's layout, with a byte 8 for each Backspace. `copy` and
`paste` reach the clipboard. `title` names the window, `window(size, fullscreen)`
sizes it or covers the display, where frames keep their shape between black bars, and `window_size` and `display_size` return
`width * 65536 + height`.

**Gamepads.** Call `gpu.Gpu.pads(true)` once a window is open. Then
`gpu.Gpu.pad_held()` and `pad_pressed()` work like `keys` and `pressed` with the
`gpu.PAD_*` masks, and `gpu.Gpu.pad_axes(mut axes)` fills six axes. The triggers
also press like buttons. Sticks have no dead zone. That is for the game to choose.
Pads can be plugged in and pulled out at any time.

Run `./host/target/probe --window` from the repository root after `./host/check`
to exercise mode changes and closing a window with relative mode enabled.
Run `./host/target/probe --input` there to check digit, Tab, wheel, text and
code events from SDL's queue, and every control of a virtual gamepad. On Linux, `./host/check` runs it without a desktop.

## Keep going while nobody can see the window

`frame` waits until the desktop has shown an earlier frame. A window that is covered,
minimized or on another workspace can wait until somebody looks at it again, and the
program stands still with it. A program that keeps time, plays sound or answers a network
calls `keep_pace` once after opening the window:

```blood
if !gpu.Gpu.keep_pace(true) { std.sys.Stdio.eprintln(gpu.error_text()) }
loop {
    if gpu.Gpu.poll_input() == 1 { break }
    step_once() // Everything but the picture.
    if gpu.Gpu.in_sight() { draw_and_call_frame() }
    sleep_until_the_next_step()
}
```

- It asks for the mailbox present mode, where a newer frame replaces one that was not
  shown. Frames stay whole, but nothing holds the program back any more, so it needs a
  clock of its own.
- `in_sight()` is false when the desktop says that nobody can see the window. `frame` then
  takes over the uploads and returns without drawing. Sway does not say so. There the
  frames are drawn unseen, and the program keeps its pace all the same.
- Metal has no mailbox. Frames keep the display's pace there, and `in_sight()` alone
  prevents the wait. One frame can still wait up to a second when the window disappears
  between a poll and a frame. This was not measured on a Mac.

A window without the option behaves as before. `./host/pace-check` moves both kinds to
another workspace of a private sway on Linux and prints the frames of each second.

## Smooth edges

Set `samples: 4` in `gpu.Target` for four coverage samples per pixel, or 2 for
half the memory and rougher edges. The host resolves the result before
presentation or RGB readback. The default is 1. Opening a session fails for other counts or if the requested count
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
The default is `premultiplied: 0` for opaque geometry. `gpu.BLEND_HALF` (2)
[draws at half size](#draw-soft-effects-at-half-size). Other values are invalid.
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
patch, or [send them all with the frame](#copy-less). Use `upload` to change the length or most of the list.

Each vertex contains four consecutive float4 values at locations 0 through 3.
Both stages receive the same float4 uniforms at binding 0, set 1 for vertex and
set 3 for fragment. There are eight unless you
[choose a longer block](#size-the-uniform-block). Fragment samplers occupy set 2,
bindings 0 and 1, or up to three arrays [with `surface_layers`](#keep-some-layers-exact).
The shader decides what each value means. Supply trusted shaders beside the
executable. On Linux compile `surface.vert.spv` and `surface.frag.spv` with
entry point `main`. On macOS translate to `surface.vert.metal` and
`surface.frag.metal` with entry point `main0`. Pass `--msl-decoration-binding`
to SPIRV-Cross for surface, prefilter and post shaders. Otherwise reading texture 1
first can assign it to Metal slot 0. See [check](check) for commands.

### Keep the main shader small

A span or mesh can name its own fragment shader. `shader: 3` draws with `surface_3.frag` from beside the
executable. 0 follows `gpu.Gpu.shade(n)`, which picks the shader for the whole scene, such as one built for
the place it shows. All of them share the inputs, textures and uniform block of `surface.frag`, so one source
with `#ifdef` can build them all.

- **Move `discard` out.** Apple's GPUs skip surfaces hidden behind others, but only for shaders that cannot
  discard. One rare effect with a `discard` in the main shader makes every hidden layer of the scene pay. Give
  surfaces with holes their own shader. A blended effect can write zeros instead.
- **Leave out what a scene cannot show.** Constants let the compiler drop whole branches.
- **Compile them while loading.** The first frame with a new shader compiles it, which can take a second. Name
  all of them in `gpu.Gpu.prepare` once the textures, tables and meshes are in place. It compiles on several
  threads, in that order, and a frame waits only for the shaders it draws with. To keep a loading picture
  moving instead, draw it until `gpu.Gpu.prepared()` is 1. Then a second call can name what comes later, and
  compile it behind the scene that is already drawn.

  ```blood
  assert gpu.Gpu.prepare([
      gpu.Pipeline { shader: 1 }, gpu.Pipeline { shader: 1, cull_back: 1 },
      gpu.Pipeline { shader: 3, input: gpu.INPUT_SKINNED },
  ])
  while gpu.Gpu.prepared() < 1.0 {
      if gpu.Gpu.poll() == 1 { return }
      // A window needs no copy of the picture. Paint it with loading_paint to show how far it is.
      assert gpu.Gpu.loading_frame(mut none.slice_mut(0, 0))
  }
  ```
- **Say what a copy never draws.** A copy for one kind of surface needs fewer registers, so the GPU runs more
  pixels at once. This counts for more than the instructions it saves, most of all on a tile GPU.

## Size the uniform block

`Target.uniform_vec4s` sets how many float4 values `gpu.Gpu.params` copies to
the shaders. The default is 8. A surface session accepts any count from 8
through 32. Other counts, and anything but 8 on a solid session, fail to open.

```blood
let target = gpu.Target {
    width: 960, height: 640, r: 0.0, g: 0.0, b: 0.0, uniform_vec4s: 12,
}
```

This session needs exactly 48 floats per `params` call, four for each float4.
Any other length returns false and keeps the previous values. All values are
zero until the first successful call. The count stays fixed until `close`.

Declare the same array length, here `vec4 data[12]`, in the shaders that read
the block. One that needs only the first values may declare a shorter array,
except `shadow.vert`. The host cannot check this. A mismatch in `shadow.vert` reads the
face index from the wrong place. `./host/check` compiles the
[shadow](probe/shadow.vert) and [post](probe/post.frag) probe shaders for 8, 9
and 32 values and checks that the last one reaches every stage.

Rebuild the Blood package and its C host together when updating because the
target structure has grown.

## Load texture layers one at a time

`surface` takes every layer of two arrays in two RGBA8 buffers. That is simple, but
scenes that share layers need a full copy each, and one call uploads all of it.
`surface_layers` describes the arrays instead. `layer` then fills one layer from its
own slice, so each layer is one file, loaded only by the scenes that use it.

```blood
let size = gpu.ImageSize { width: 2048, height: 2048 }
let arrays = [
    gpu.TextureArray { size, layers: 60, format: gpu.FORMAT_BC7, levels: 12 },
    gpu.TextureArray { size, layers: 25, format: gpu.FORMAT_BC5, levels: 12 },
    gpu.TextureArray { size, layers: 5, levels: 1 }, // RGBA8, exact
]
if !gpu.Gpu.surface_layers(capacity, target, true, true, arrays) {
    std.sys.Stdio.eprintln(gpu.error_text())
}
for i in 0u32..60 {
    let bytes = std.sys.Fs.read(color_path(i))?
    let file = gpu.layer_file(bytes)?
    assert gpu.Gpu.layer(0, i, bytes[file.first..])
    if gpu.Gpu.poll_input() == 1 { return }
    // Call loading_frame here, at most once per display frame.
}
```

- **Order.** Any order works, also with `upload`, `meshes` and `params` in between.
  `frame` returns false until every layer is filled, for example with
  `frame needs every layer: array 1 layer 3 is empty, 12 in total`.
- **Checks.** Sizes, formats, layer counts and mip counts are checked before a device
  opens. Each `layer` call checks both indices, the byte count and that the layer is
  still empty. A rejected call changes nothing.
- **Steps.** `layer` copies its data and returns while the GPU still reads the copy.
  The host keeps at most three copies, so it needs little memory beside the textures.
  `loading_frame` waits for the display in a window. Call it when about 16 ms have
  passed, as [the example](layers/main.blood) does, not after every layer.

### Choose a format

| Format | Bytes for 2048 x 2048 with mips | Mip levels | Use it for |
| --- | --- | --- | --- |
| `FORMAT_RGBA8` | 22.4 MB on the GPU, 16.8 MB passed | Host (`levels: 0`) or caller | Exact data, or no support for the others |
| `FORMAT_BC7` | 5.6 MB | Caller | Color, with or without alpha |
| `FORMAT_BC5` | 5.6 MB | Caller | Two independent channels, such as normal x and y |

All three are linear: a shader reads the stored values, as with `surface`. BC7 and BC5
sides must be multiples of four. A BC5 shader computes the third normal component from
the other two. See [the example's shader](layers/scene.frag).

A device that cannot sample a format makes `surface_layers` return false before a
window opens, with `GPU does not support BC7 textures (array 0)`. Call it again with
`FORMAT_RGBA8` and `levels: 0` for that array, and pass uncompressed layers. The host
asks SDL, which asks Vulkan for the format and Metal for
`supportsBCTextureCompression`. `./host/check` hides both formats from the probe on
Linux to test this path.

### Keep some layers exact

Compression changes values slightly, and filtering blends neighbors. Neither may happen
to depths packed into color bytes. Put such layers in a third array with
`FORMAT_RGBA8` and `levels: 1`, and read it with `texelFetch`.

| Array | GLSL and Vulkan | Metal | Without this array |
| --- | --- | --- | --- |
| 0 | `set=2, binding=0` | `texture(0)`, `sampler(0)` | always present |
| 1 | `set=2, binding=1` | `texture(1)`, `sampler(1)` | always present |
| Shadow atlas | `set=2, binding=2` | `texture(2)`, `sampler(2)` | slot unused |
| 2 | `set=2, binding=3` | `texture(3)`, `sampler(3)` | slot unused |

The third array stays at binding 3 with and without shadows. Do not declare binding 2
in a session without shadows. Existing shaders work unchanged, because sessions with
two arrays bind exactly what they did before.

### Compress a layer

[The tool](compress/main.blood) turns one RGBA8 layer into a DDS file that
`gpu.layer_file` and ImageMagick read. It is a build step. No app links it.
Raw input is what `surface` takes, so `--layer` can pick from an existing buffer file.

```sh
cd host
blood build compress.main --release -o target/compress
magick stone.png -depth 8 rgba:stone.rgba
target/compress --size 2048x2048 stone.rgba stone.dds
target/compress --size 2048x2048 --format bc5 --quality best stone-normal.rgba stone-normal.dds
target/compress --size 2048x2048 --layer 7 all-layers.rgba seventh.dds
target/compress --decode stone.dds shown.rgba
```

It prints one JSON line with the peak signal-to-noise ratio of red, green, blue and
alpha in decibels. Higher is closer, and `null` means exact or not stored. Mip levels
average the stored values, like those from the host. A test allows two steps of 255
between them.

`--quality` is `fast`, `normal` or `best`. On a noisy picture, `best` stored red 0.4 dB
closer to the source than `fast`. The tool encodes on every core, and `BLOOD_THREADS=1`
keeps it to one. A 2048 x 2048 BC7 layer of random noise took 0.18, 0.25 and 0.45
seconds on a 12-core desktop CPU, and 1.0, 1.9 and 4.5 seconds on one of its cores.

The same input gives the same file. Compare these SHA-256 sums after `./host/check` to
see whether another machine agrees. They come from Linux on x86-64.

```text
770d87e75c99e0592cfc7c74d897e6e7cbb05700db31651129948b570691e3e3  host/target/layers3/bc7.dds
00602e338b12d5343b83dc96eb8c436892469570ae5a0209c46612e7dd4f9de7  host/target/layers3/bc5.dds
```

BC7 comes from [bc7enc_rdo](https://github.com/richgel999/bc7enc_rdo) at commit
`b9438627eef73a1157e84201b6fa6eb2ffd6d9f0`, by Richard Geldreich, Jr., under the MIT
license or public domain. [The encoder](compress/bc7_encode.blood), its
[endpoint search](compress/bc7_fit.blood) and [the decoder](compress/bc7_decode.blood)
are Blood ports of its `bc7enc` and `bc7decomp`. They store and unpack blocks as the C++
did, so a cache of compressed layers stays valid. [The license](compress/bc7enc/LICENSE)
is kept here. It also names parts of that repository that are not included.

### Move from two buffers to layers

1. Leave the shaders alone. Arrays 0 and 1 keep their bindings.
2. Write each layer to its own file with the tool. Keep the layer numbers, or let each
   scene number only the layers it uses and change them in its vertex data.
3. Replace `surface(capacity, target, window, size, first, size, second)` with
   `surface_layers(capacity, target, window, true, arrays)`. Pass `false` for
   `surface_no_cull`. Then call `layer` once per file.
4. Call `poll_input` between layers, and `loading_frame` once per display frame.
5. Move layers that must stay exact to a third array, and read them at binding 3. The
   layers after them in arrays 0 and 1 move up, so update the layer numbers you use.
6. Decide what to load where BC7 is missing. To switch in small steps, start with
   `FORMAT_RGBA8` and `levels: 0` everywhere. That draws the same pixels as `surface`.

`./host/check` compares every texel of both paths. The example keeps twelve materials
on disk and loads six per scene. Space switches scenes.

```sh
sh host/layers/build.sh
host/target/layers/layers host/target/layers/materials
```

### Measure both ways

`./host/layers-measure` loads 90 layers of 2048 x 2048 from two buffers and from 90
files in fresh processes, in about a minute. It needs 1.6 GB of disk and deletes its
files. This is one Linux desktop with a Radeon RX 6800 series GPU that other programs
also used. Each value is the median of ten runs with the lowest and highest.

| | Two RGBA8 buffers | 90 BC7 and BC5 layers |
| --- | --- | --- |
| On disk | 1510 MB | 503 MB |
| GPU memory | 2148 MB | 542 MB (542 to 548) |
| First file to first frame, read from disk | 2295 ms (1820 to 2834) | 390 ms (317 to 520) |
| The same with cached files | 1586 ms (1421 to 2011) | 88 ms (74 to 101) |
| Longest step, read from disk | 827 ms (664 to 1145) | 12 ms (5 to 27) |
| Longest step with cached files | 553 ms (476 to 965) | 2.4 ms (2.2 to 3.7) |

`surface_layers` allocates every texture at once. It usually takes a few milliseconds,
but one run in an earlier pass took 355 ms on this shared GPU.

## Read more textures

The surface arrays hold materials. `textures` adds up to 24 others to a surface session:
baked light, a volume, a sky cube or an image that a compute pass writes. Each has its own
shape, format, mip levels, filter and wrap mode. Sessions that never call it bind exactly
what they did before.

```blood
let volume = gpu.ExtraTexture {
    size: gpu.ImageSize { width: 64, height: 64 }, layers: 32, shape: gpu.SHAPE_3D,
    format: gpu.FORMAT_RGBA16F, wrap: gpu.WRAP_CLAMP,
}
let sky = gpu.ExtraTexture {
    size: gpu.ImageSize { width: 256, height: 256 }, layers: 6, shape: gpu.SHAPE_CUBE,
    format: gpu.FORMAT_BC6H, levels: 7,
}
assert gpu.Gpu.textures([volume, sky])
for slice in 0u32..32 { assert gpu.Gpu.texture_layer(0, slice, light_slice(slice)) }
for face in 0u32..6 { assert gpu.Gpu.texture_layer(1, face, sky_face(face)) }
```

Call `textures` once, after opening the surface and before the first frame. It makes that
frame load the fragment shaders again, because their sampler slots change.
`frame` returns false until every layer is filled. Unlike `layer`, `texture_layer` can fill
a layer again later, for example to stream or change baked light.

| Shape | GLSL | Layers for `texture_layer` | Bytes in one call |
| --- | --- | --- | --- |
| `SHAPE_2D` | `sampler2D` | 1 | All mip levels |
| `SHAPE_ARRAY` | `sampler2DArray` | 1 to 256 images | All mip levels of one image |
| `SHAPE_CUBE` | `samplerCube` | 6 faces: +X, −X, +Y, −Y, +Z, −Z | All mip levels of one face |
| `SHAPE_3D` | `sampler3D` | Slices of level 0, then those of level 1 and so on | One slice of one level |

`gpu.texture_layers` counts the calls and `gpu.texture_layer_bytes` gives the length of each.

| Format | Bytes per pixel | Read as |
| --- | --- | --- |
| `FORMAT_R8`, `FORMAT_RG8`, `FORMAT_RGBA8` | 1, 2, 4 | 0 to 1 |
| `FORMAT_RGBA16F` | 8 | Four half floats |
| `FORMAT_R11G11B10F` | 4 | Three small floats, never negative |
| `FORMAT_D16` | 2 | Red from 0 to 1, other channels undefined. The shader compares depths itself |
| `FORMAT_BC4` | 0.5 | Red from 0 to 1 |
| `FORMAT_BC5`, `FORMAT_BC7` | 1 | As in [surface arrays](#choose-a-format) |
| `FORMAT_BC6H` | 1 | Three half floats, never negative |

The host never makes mip levels here. A format that the device lacks fails with a message
such as `GPU does not support BC6H textures (texture 1, cube)`.

Include [bindings.glsl](gpu/bindings.glsl) for the binding numbers. The first eight textures
are visible to `surface.frag`, its numbered variants and `post.frag`, all others only to
compute passes.

```glsl
#version 450
#include "bindings.glsl"
layout(set=2, binding=EXTRA(0)) uniform sampler3D light;
layout(set=2, binding=EXTRA(1)) uniform samplerCube sky;
```

| | GLSL and Vulkan | Metal |
| --- | --- | --- |
| `EXTRA(n)`, n from 0 to 7 | `set=2, binding=4+n` | `texture(4+n)`, `sampler(4+n)` |
| `SHADOW_COMPARE`, instead of `EXTRA(7)` | `set=2, binding=11` | `texture(11)`, `sampler(11)` |

| `TABLE(n)`, n from 0 to 3 | `set=2, binding=12+n` | `buffer(1+n)` |

The numbers stay the same with and without shadows, a third array, post or prefilter.

**With `SHADOW_D16`** the [comparison sampler](#draw-shadow-faces-as-depth-only) takes the slot of
`EXTRA(7)`, so fragment shaders can read seven extra textures. `textures` refuses a list whose
texture 7 does not say `compute_only: 1`, the promise that no fragment shader reads it. Compute
passes can use it as before, and all later ones without the promise.

[compile.sh](gpu/compile.sh) compiles one shader for the current platform and finds the
include file.

```sh
sh "$src/compile.sh" "$src" shaders/surface.frag target/surface.frag
```

On macOS it passes `-DMSL`, which selects the Metal numbers of the tables.

**Never pass `-O` to `glslc` before `spirv-cross`.** Optimize SPIR-V for Vulkan only. On an M1 Max,
one large fragment shader compiled with `-O` first gave twice as much Metal source and frames 19
times slower, 271 instead of 14 ms. Metal's own compiler optimizes the plain translation well. No
script here passes `-O`. If you add it for Linux, leave it out when `uname -s` prints `Darwin`.

`./host/effects-check` reads every shape and format back. On a shared machine compile first
with `--build` and then hold a lock only for `--run`.

## Move constant tables out of shaders

A shader with a large constant array compiles slowly, and drivers may keep the array in
registers or rebuild it for every pixel. Put such data in a storage buffer instead. The
session uploads it once and every fragment shader reads it.

1. Reserve up to four tables while loading. Lengths count 32-bit values, and all of them
   start as zero.

   ```blood
   // 256 colors of four floats, and 1000 numbers.
   assert gpu.Gpu.tables([1024, 1000])
   assert gpu.Gpu.table(0, 0, colors)
   assert gpu.Gpu.table_words(1, 0, offsets)
   ```

2. Replace the constant array in the shader. The binding numbers are in the table above.

   ```glsl
   #include "bindings.glsl"
   layout(std430, set=2, binding=TABLE(0)) readonly buffer Colors { vec4 colors[]; };
   layout(std430, set=2, binding=TABLE(1)) readonly buffer Offsets { uint offsets[]; };
   ```

3. Call `table` or `table_words` again to change part of a table for later frames.

In std430 a `vec4` or `vec3` element takes four values, a `vec2` two, and a `float` or `uint`
one. The host does not check indices in the shader.

## Work effects out in compute passes

Fog, sky and bloom change slowly across the screen or over time. A compute pass works them
out once per cell and stores them in a texture. The surface shader then needs one lookup.

```blood
let cells = gpu.ExtraTexture {
    size: gpu.ImageSize { width: 160, height: 90 }, layers: 64, shape: gpu.SHAPE_3D,
    format: gpu.FORMAT_RGBA16F, wrap: gpu.WRAP_CLAMP, written: 1,
}
assert gpu.Gpu.textures([cells, cells])
let fill = gpu.Pass { groups: [40, 23, 16], group_size: [4, 4, 4], vec4s: 2 }
let sum = gpu.Pass { groups: [20, 12, 1], group_size: [8, 8, 1] }
assert gpu.Gpu.pass("fog_fill", fill, [], [gpu.Output { texture: 0 }])
assert gpu.Gpu.pass("fog_sum", sum, [0], [gpu.Output { texture: 1 }])
assert gpu.Gpu.pass_params(0, fog_numbers) // 8 floats
```

This loads `fog_fill.comp` and `fog_sum.comp` from beside the executable. Call `textures`
and `tables` first, then add the passes while loading.

**Order.** A frame does this. Passes on the same side of the main pass run in the order you
added them, and each sees what earlier ones wrote.

```text
shadow faces -> passes with after: 0 -> main pass -> passes with after: 1 -> prefilter -> post -> overlay
```

**When.** A pass runs with every frame by default. With `every_frame: 0` it runs only with the
frame after `gpu.Gpu.run(pass)`. Its result stays, so data that changes slowly costs nothing in
between. To switch an effect off now and then, add its passes that way and call `run` before each
frame that needs them.

**Inputs.** Up to eight, each an extra texture with its own filter, or one of these.

| Input | Holds | Needs |
| --- | --- | --- |
| `SCENE_COLOR` | The main pass, before post and overlay | `after: 1` |
| `SCENE_SECOND` | The second surface output | `after: 1`, `post: 1` |
| `SCENE_DEPTH` | Depth from 0 near to 1 far | `after: 1`, and [a source](#read-the-depth-of-a-multisampled-scene) with 2 or 4 samples |
| `SHADOW_ATLAS` | The six shadow faces of this frame | `shadow_size` |

The scene inputs have `gpu.scene_size` pixels, fewer than the target when `Target.scale` is below 1,
and passes see them before any upscaling. Use `textureSize` in the shader.

**Outputs.** Up to eight textures with `written: 1`, 2D or 3D, each at one mip level. They start
as zeros. A pass cannot read a texture that it writes, so use two. Without `post`, only later
frames can show what a pass with `after: 1` wrote.

**Shader.** Say how many inputs the pass has before including the file.

```glsl
#version 450
#define INPUTS 1
#include "bindings.glsl"
layout(local_size_x=8, local_size_y=8) in;                                  // Pass.group_size
layout(set=0, binding=INPUT(0)) uniform sampler3D cells;
layout(set=1, binding=OUTPUT(0), rgba16f) uniform writeonly image3D sums;
layout(std430, set=0, binding=TABLE(0)) readonly buffer Lights { vec4 lights[]; }; // Pass.tables
layout(set=2, binding=0) uniform Params { vec4 data[8]; };                  // Gpu.params
layout(set=2, binding=1) uniform Own { vec4 own[2]; };                      // Gpu.pass_params
```

| In `NAME.comp` | GLSL and Vulkan | Metal |
| --- | --- | --- |
| `INPUT(n)` | `set=0, binding=n` | `texture(n)`, `sampler(n)` |
| `OUTPUT(n)` | `set=1, binding=n` | `texture(INPUTS+n)` |
| `TABLE(n)` | `set=0, binding=INPUTS+n` | `buffer(2+n)` |
| `Gpu.params`, own values | `set=2`, bindings 0 and 1 | `buffer(0)`, `buffer(1)` |

The image format in the shader must match the texture: `r8`, `rg8`, `rgba8`, `rgba16f` or
`r11f_g11f_b10f`. Use `textureLod` or `texelFetch`, because compute shaders have no automatic mip
level. On Vulkan `pass` compares the local size and the binding numbers with your call and names
the first difference. Metal cannot be checked this way, so run the program on Linux too.

```sh
sh "$src/compile.sh" "$src" shaders/fog_fill.comp target/fog_fill.comp
```

## Draw soft effects at half size

Flames, smoke and glow have no fine detail, but cost a lot because they cover the screen in
several blended layers. The half-size layer shades a quarter of the pixels for them.

1. Compile its shaders beside the executable: `sh "$src/shaders.sh" "$src" target half`.
2. Reserve the layer while loading, before spans or meshes use it.

   ```blood
   assert gpu.Gpu.half_layer(gpu.HALF_EDGE)
   ```

3. Set `premultiplied: gpu.BLEND_HALF` on a span or mesh instead of 1.

   ```blood
   assert gpu.Gpu.spans([gpu.Span { first: 0, count: 300 },
       gpu.Span { first: 300, count: 6, premultiplied: gpu.BLEND_HALF, shader: 1 }])
   ```

After the main pass the host does three things, and none of them in a frame where no such
geometry is visible.

```text
reduce the depth to half size -> draw the layer, tested against it -> blend the layer over the scene
```

**Edges.** Neighboring texels of the reduced depth take the farthest and the nearest of their
four pixels in turn, so both sides of a silhouette survive. The upscale blends the four
texels around a pixel, but only those at about the pixel's own distance. Color from behind an
object therefore stays behind it, down to poles one pixel wide. A lone pixel in front of a flame
can still take the flame's color. The argument of `half_layer` is the difference in distance that
counts as an edge, as a fraction. A larger value is smoother on steep ground, a smaller one
separates closer objects. It expects a perspective projection, where `1 - depth` shrinks with
distance.

**Limits**

- With 2 or 4 samples it needs [a source for the depth](#read-the-depth-of-a-multisampled-scene).
- The layer covers the whole main pass. A span with `premultiplied: 1` in front of a flame ends
  up behind it. Draw both the same way.
- `gl_FragCoord` counts half-size pixels in the layer, and only output 0 is kept.
- With `Target.scale` below 1 the layer has half of the scaled sides.
- The layer takes 12 bytes per half-size pixel, 11 MB at 2560 x 1440.

`./host/effects-check` compares both sizes around edges and poles at every offset, with depth on
and off, one and two outputs, spans and meshes, and allows a difference of 1 in 255.

### Read the depth of a multisampled scene

The half-size layer and passes with `SCENE_DEPTH` need a depth they can read. SDL neither
resolves nor samples a depth buffer with several samples. It does resolve the second output of
the surface shader, so let that carry the distance and name its channel.

1. Write one over the distance to the camera. With a perspective projection that is
   `gl_FragCoord.w`.

   ```glsl
   layout(location=1) out vec4 second;
   // ...
   second.a = gl_FragCoord.w;
   ```

2. Name it before `half_layer` and `pass`, with the near and far distance of your projection.
   Use `far: 0.0` for an infinite one.

   ```blood
   assert gpu.Gpu.depth_source(gpu.DepthSource { channel: 3, near: 0.1, far: 200.0 })
   ```

3. Compile the half-size shaders, also if only passes read the depth.

With `samples: 1` the call changes nothing, so the same program works at every sample count. A
frame that needs the depth converts it once, at full size.

**Why the inverse.** Pixels that nothing covers keep the clear value 0, which is infinitely far.
The average of two surfaces is also an exact mix, so the upscale works out how much of an edge
pixel each side covers and blends the flame into that share. Pass `linear: 1` if the shader
already writes the distance itself. Then draw something behind every pixel, such as a sky.

**What is lost.** A pixel with one surface matches full-size blending exactly. In a pixel that
an edge crosses:

| Case | Difference from full size |
| --- | --- |
| A shape that fills at least one pixel across | None for light without opacity. With opacity `a`, at most `a / 4` of the contrast between both sides, because the scene is already resolved |
| A shape too thin to fill any pixel | The flame covers all or nothing of the pixel, so up to its whole strength is wrong in the split pixels |
| The outermost row or column | The same, because the other side is off the screen |

`SCENE_DEPTH` holds the same average, so an edge pixel reads a distance between both surfaces.
The channel must hold floats: any of `TARGET_RGBA16F`, or red and green of `TARGET_RG16F`, exact
to about 0.1%. `TARGET_RGBA8` cannot carry a distance.

### See the parts together

[The effects example](effects/main.blood) shows fog, two fires and bloom in a row of pillars.

| Part | How |
| --- | --- |
| Fog | One pass works out light and density for 160 x 90 x 64 cells, a second sums them away from the camera. The surface shader reads one filtered value per pixel |
| Fire | Eight sheets of noise in the half-size layer |
| Bloom | Nine passes halve the scene five times and add the results up again, for one lookup in `post.frag` |
| Light of the fires | A table that both the fog pass and the surface shader read, patched every frame |

From the repository root:

```sh
sh host/effects/build.sh
host/target/fx/effects
host/target/fx/effects --offscreen host/target/fx/one.ppm 1920x1080 4-samples
```

In the window, 1 switches the fog, 2 the size of the fire and 3 the bloom. Offscreen pictures take
names such as `marched-fog`, which works out the same fog in the surface shader for every pixel.
The two pictures differ by 0.03 of 255 steps on average.

### Measure GPU time

`./host/effects-measure` prints what each part adds at 2560 x 1440, or at a size you pass, in about
half a minute. SDL has no GPU timestamps, so it uses two calls that any program can use:

- `frame_hidden` draws a frame without showing or capturing it.
- `finish` waits until the GPU is done.

Call `finish`, read the clock, draw many frames, call `finish` and read the clock again. Then do
the same without the part and subtract. To repeat one unchanged frame,
[`time_frames`](#measure-before-you-choose) is a single call. These two let the program run passes
or change uniforms between frames.

```blood
assert gpu.Gpu.finish()
let start = std.sys.Clock.now()
for _ in 0..30 { assert gpu.Gpu.frame_hidden(true) }
assert gpu.Gpu.finish()
let nanoseconds = (std.sys.Clock.now() - start) / 30
```

These are medians of nine rounds in milliseconds, from one Linux desktop with a Radeon RX 6800 series GPU. The
range within a run was mostly below 0.01, and up to 0.04 while the GPU changed its clock. Two and
four samples came out alike.

| Part at 2560 x 1440 | 1 sample | 4 samples |
| --- | --- | --- |
| Scene alone | 0.14 | 0.19 |
| Fog from two passes | 0.04 | 0.04 |
| Fog lookup while the passes rest | below 0.01 | 0.01 |
| The same fog, 64 steps in every pixel | 5.46 | 5.54 |
| Bloom | 0.08 | 0.08 |
| Close fire, about half of the picture, full size | 0.69 | 0.69 |
| Close fire, half size | 0.24 | 0.30 |
| Distant fires, full size | 0.06 | 0.07 |
| Distant fires, half size | 0.08 | 0.15 |
| Depth from the second output | not needed | 0.06 |

**The half-size layer has a price of its own**, about 0.06 ms here with one sample and 0.13 ms with
more, because it reads the depth of the whole picture. It pays off for fire or smoke that covers
much of the screen in several sheets, not for a few distant torches. A program can choose per
frame, because `premultiplied` may change with every `spans` call.

**Constants or a table.** 1024 colors cost the same per frame both ways, 0.13 ms. But the first
frame with the constants took 100 ms and with the table 3 ms, because the driver compiles the
constants into the shader. Compiled shaders were not kept on disk for this comparison.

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
See `probe/shadow.blood` for a complete readback test. For a quarter of the memory and faces
that stay from the last frame, see [Draw shadow faces as depth only](#draw-shadow-faces-as-depth-only).

## Share vertices between triangles

A smooth mesh uses each vertex in about six triangles. `upload` stores it six times and the GPU
runs the vertex shader six times. Give the same list to `share_corners` first and nothing else
changes: spans, casters and patches keep counting triangle corners.

```blood
// What a later patch replaces keeps its own vertices.
let corners = gpu.share_corners(mut data, [gpu.CornerRange { first: figure, count: 900 }])?
assert gpu.Gpu.upload_shared(data, corners)
```

A patch over shared vertices is rejected, because it would bend other triangles too.

## Draw many copies and skinned figures

`upload` stores every triangle corner of every copy. For repeated scenery and
animated figures, upload each mesh once with indices and place copies of it.
The GPU then applies the transforms and joints, in the main pass and in every
shadow face. Old and new calls work side by side in one frame, so you can move
one mesh at a time.

| Call | When | What it sends |
| --- | --- | --- |
| `meshes` | Once per scene | Vertices, indices, joint weights and room for instances |
| `instances` | When the scene changes | One transform, mesh and four numbers per copy |
| `patch_instances` | When a copy moves | Only the copies you pass |
| `joints` | Every animated frame | 12 floats per joint you pass |
| `visible` | When the camera view changes | Indices of the copies to draw |
| `visible_casters` | When the light or copies move | Indices with a face mask |

Uploads travel with the next `frame`. A frame without changes sends nothing.
Every call returns false for bad input and changes nothing. Read the reason
right away with `gpu.error_text()`, for example
`mesh 3 index 40 is 25, but the mesh has 24 vertices`.

See [the example](instances/main.blood) for 7,000 copies of 200 meshes and four
skinned figures. From the repository root:

```sh
sh host/instances/build.sh
host/target/scene/instances
host/target/scene/instances --offscreen host/target/scene/one.ppm
```

Without arguments it opens a window. Escape closes it. `--smoke` stops after
three frames.

### Move one mesh from upload to instances

1. **Shader inputs.** Include [instance.glsl](gpu/instance.glsl) after
   `#version` in a copy of your surface vertex shader. Locations 0 to 3, the
   uniform block and all outputs stay the same, so the fragment shader does not
   change. Replace world positions with the instance transform.

   ```glsl
   #version 450
   #include "instance.glsl"
   layout(location=0) in vec4 position;
   layout(location=1) in vec4 normal;
   layout(set=1,binding=0) uniform Params { vec4 data[8]; };

   void main() {
       mat3x4 m = instance_transform();
       vec3 world = vec4(position.xyz, 1) * m;
       vec3 facing = normalize(instance_normal(m, normal.xyz));
       vec4 numbers = instance_values();
       // Continue as before with world and facing.
   }
   ```

   Do the same for `shadow.vert` if the session has shadows. The include file
   adds one `uint` at location 4. With `SKINNED` it adds joints at location 5
   and weights at location 6. Instances and joints are storage buffers in set 0,
   bindings 0 and 1. Do not use those locations or set 0 yourself.
2. **Compile.** One command builds the rigid and the skinned variant for the
   current platform. Run it for the surface and, with shadows, for the shadow
   shader. Extra arguments go to glslc.

   ```sh
   sh "$src/instance.sh" "$src" surface shaders/placed.vert target
   sh "$src/instance.sh" "$src" shadow shaders/shadow_placed.vert target
   ```

   This writes `instanced.vert`, `skinned.vert`, `shadow_instanced.vert` and
   `shadow_skinned.vert` with the platform suffix. The host loads only the
   variants your meshes need. On macOS the script passes `-DMSL`, which moves
   the storage buffers behind the uniform buffer.
3. **Geometry.** Take the triangle list in model space, before you apply the
   copy's transform. `index_vertices` merges equal vertices.

   ```blood
   let shape = gpu.index_vertices(triangles)?
   let mesh = gpu.Mesh {
       first_index: 0, index_count: shape.indices.len().to_u32(),
       first_vertex: 0, vertex_count: (shape.vertices.len() / 16).to_u32(),
   }
   assert gpu.Gpu.meshes([mesh], shape.vertices, shape.indices, [], 100, 0)
   ```

   All meshes share one vertex list and one index list. A mesh's indices start
   at zero for its own `first_vertex`. Pass every mesh in one call, because the
   next call replaces them.
4. **Copies.** Give each copy its transform, three rows of four with the
   translation last. `values` carries what used to differ per copy in the vertex
   data, such as a tint or texture layer.

   ```blood
   let copies = [gpu.Instance {
       transform: [1.0,0.0,0.0,x, 0.0,1.0,0.0,0.0, 0.0,0.0,1.0,z], mesh: 0,
   }]
   assert gpu.Gpu.instances(copies)
   ```

5. **Selection.** `instances` shows everything and casts nothing. Choose copies
   per frame instead of spans and casters. Neither call uploads vertices.

   ```blood
   assert gpu.Gpu.visible([0, 4, 5])
   assert gpu.Gpu.visible_casters([gpu.InstanceCaster { instance: 4, faces: 5 }])
   ```

   Keep copies of one mesh next to each other. Each run of neighbors becomes one
   draw call.
6. **Remove the old copy** from the uploaded list. A session without any
   uploaded list can open with a capacity of 3.

### Animate a skinned mesh

Set `Mesh.joints` and pass one `gpu.Skin` per vertex. Skins belong to the first
vertices of the list, so put skinned meshes first. `gpu.skin` rounds four weights
to the stored form. Reserve joints for every figure in `meshes`. Figures can share
a mesh with different joints, or share joints by using the same `first_joint`.

Each frame, pass `joint * inverse_bind` for each joint, laid out like an instance
transform. This moves the second of two figures with 57 joints each.

```blood
assert gpu.Gpu.joints(57, pose)
```

The vertex shader skins once per pass that draws the figure. The alternative, a
compute pass that writes posed vertices, needs 64 bytes per vertex and figure and
one more shader. On a desktop GPU four figures in seven views add well under a
millisecond without it.

### Order and limits

- Opaque instances draw after the opaque spans that come first and before the
  first premultiplied span. The first premultiplied instance and all after it
  draw after every span. Blended spans and blended instances cannot be sorted
  into each other.
- `cull_back` and `premultiplied` belong to a mesh. For a model with opaque and
  transparent parts, use two meshes and two instances with the same transform.
- A mirrored transform reverses the winding. Store a mirrored mesh instead.
- The limits are 2^20 instances, 2^20 joints in total and 256 joints per mesh.
- Vertices keep 16 floats and indices are 32 bits wide.
- The host does not check that transforms and joints are finite numbers.

### Measure both paths

`./host/instances-measure` builds the example and draws the same two scenes
through `upload` and through instances at 1920 × 1080. It prints time, memory and
the number of differing pixels for three passes in about half a minute. Frame
times include the picture readback, which the empty frame shows alone. When the
empty frame's 90% value is far above its 10% value, another program used the GPU.
Then compare the values marked quiet, or close that program and repeat.

Each pass ends with the host's own CPU time for a frame of 2,000 copies that is not
shown, with and without a new selection, and the heap allocations Blood made meanwhile.
On one Linux desktop that was 0.050 ms with a new selection, 0.039 ms without one and
no allocations.

A few silhouette pixels can differ because the CPU and GPU round transforms
differently. `./host/check` compares scenes whose transforms are exact and
requires identical bytes.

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

### Read the finished picture once more

Soft edges, film grain and motion blur need the final colors of neighboring pixels, which post is
still working out. Set `polish: 1` together with `post: 1`, and one more pass reads them.

```text
main pass -> prefilter -> post -> polish -> overlay
```

Put `polish.frag` beside the post shaders. It runs with `post.vert` at the size of the target.

| In `polish.frag` | Holds |
| --- | --- |
| `set=2, binding=0` | The picture that post wrote, linear and clamped |
| `set=2, binding=1` | Output 1 of the scene, nearest and clamped, at the scene's size |
| `set=3, binding=0` | `Gpu.params` |
| `set=3, binding=1` | `vec4 own[8]`, the values of `Gpu.polish_with` |

```blood
// polish_1.frag for frames that move, polish.frag for the others
assert gpu.Gpu.polish_with(1, [blur_x, blur_y])
```

Post writes ten bits per color for it, so a slow gradient keeps its steps small. The image takes four bytes
per pixel. Without `polish` nothing is loaded, allocated or drawn. Run `./host/check` for the
[pixel test](probe/polish.blood).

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

## Draw with less memory traffic and hidden work

These options of `gpu.Target` are all off by default. Leave them out and a session draws
the same pixels as before.

| Option | What it saves | Worth it on |
| --- | --- | --- |
| `scene_format`, `second_format`, `samples` | Bytes per pixel in the main pass | Every GPU |
| `prepass` | Shading of hidden surfaces | Desktop GPUs with costly shaders. Measure first |
| `scale`, `upscale` | Scene pixels, at some loss of detail | Every GPU, for costly shaders |
| `fewer_copies` | One submission per patch and a full copy of the frame to the window | Every GPU |
| `shadow_format`, `keep_faces` | Three quarters of the shadow memory, redrawn faces | Every GPU |

`./host/lean-check` reads back pixels for each option. `./host/check` runs it too.

### Measure before you choose

```sh
./host/lean-measure
./host/lean-measure --pictures
```

This draws one heavy scene at 2560 x 1440 with each option and prints GPU milliseconds per
frame: eight covered layers with a costly shader, 8,000 blades about a pixel wide, and six
shadow faces. The pictures let you compare edges by eye.

SDL's GPU API has no timestamps. `gpu.Gpu.time_frames(depth, frames)` submits equal frames
back to back, waits for one fence and returns nanoseconds. Use it on your own scene in the
same way.

- It measures how fast the GPU finishes frames, not how long one frame takes from start to
  end. Work of neighboring frames may overlap, as it does in a running game.
- On a Linux desktop with a Radeon RX 6800 series GPU, one run gave these medians in
  milliseconds. The highest and lowest of five rounds were at most 0.13 apart.

  | Session | GPU ms per frame | Target memory |
  | --- | --- | --- |
  | Defaults, 4 samples | 3.09 | 404 MB |
  | Small formats | 2.83 | 256 MB |
  | 2 samples | 2.92 | 256 MB |
  | 1 sample | 2.68 | 124 MB |
  | Pre-pass | 1.75 | 404 MB |
  | D16 shadows with hardware comparison | 2.65 | 366 MB |
  | The same, five or six faces kept | 2.43 or 2.38 | 366 MB |
  | Scale 0.67 | 1.83 | 209 MB |
  | Scale 0.67 with the sharp upscale | 2.25 | 268 MB |
  | Small formats, 2 samples, pre-pass, D16, five faces kept | 0.82 | 130 MB |
  | The same without the pre-pass | 2.13 | 130 MB |
  | The same with the pre-pass, scale and upscale | 0.85 | 95 MB |

  The sharp upscale costs a fixed 0.4 ms here. Once the pre-pass has removed the hidden work, a
  smaller scene no longer pays for it in this test. Your shaders decide. 200 patches and a tiny
  frame took 2.67 ms, and 0.51 ms with `fewer_copies`.
- The command prints the fixed cost of one measurement. Spread over a batch it is below 0.01 ms
  per frame. Compare the ranges of five rounds before you trust a smaller difference than that.
- It says nothing about one pass alone. Compare two sessions that differ in one option.
- When frames cost less than about 0.1 ms, recording them on the CPU can take longer than
  drawing them, and the result is CPU time.
- Showing the frame in a window is not included.

### Choose smaller targets

A session with `post` draws into two outputs and depth. With the defaults and four samples
that is 80 bytes per pixel, or 295 MB at 2560 x 1440. This takes 48 bytes, or 177 MB:

```blood
let target = gpu.Target {
    width: 2560, height: 1440, r: 0.0, g: 0.0, b: 0.0, post: 1, samples: 4,
    scene_format: gpu.TARGET_RG11B10F, second_format: gpu.TARGET_RGBA8,
}
```

| `samples` | Defaults | RG11B10F and a 4-byte second output |
| --- | --- | --- |
| 1 | 20 bytes | 12 bytes |
| 2 | 40 bytes | 24 bytes |
| 4 | 80 bytes | 48 bytes |

With 2 or 4 samples, the two resolved images that post reads add 16 bytes per pixel with the
defaults and 8 with the small formats.

- `TARGET_RG11B10F` keeps values above 1 up to about 65,000, but no alpha and nothing below 0.
  It holds about 64 steps per doubling of brightness in red and green and 32 in blue. Dither in
  post if a dark gradient shows bands. Some desktop GPUs round down when they store it, which
  darkens a picture by about half a percent.
- `second_format` can be `TARGET_RGBA8` for four values from 0 to 1, or `TARGET_RG16F` for two
  floats such as motion. `TARGET_RG16F` reads blue 0 and alpha 1.
- No shader changes. Post reads both outputs at the same bindings.
- The host always resolves inside the render pass and discards the samples. A tile GPU
  therefore never writes them out. SDL has no memoryless textures, so they still take memory there.

### Draw depth first

A desktop GPU shades every opaque surface that is nearest so far, so a scene drawn back to
front shades each pixel many times. `prepass: 1` draws all opaque triangles into depth first,
without color, and then shades only the visible ones.

1. Add `invariant gl_Position;` to every surface vertex shader, also to the one you give to
   `instance.sh`. Both passes must compute the same depth to the last bit. The host reads the
   shader and refuses the session without it.
2. Compile the empty fragment shader: `sh "$src/shaders.sh" "$src" target depth`.
3. On macOS pass `--msl-version 20100` to SPIRV-Cross for those vertex shaders.
   `instance.sh` does that by itself.
4. Set `prepass: 1`.

- **Holes stay out.** The host looks for `discard`, `gl_FragDepth` and `gl_SampleMask` in each
  fragment shader. Spans and meshes with such a shader draw as before, after the pre-pass. One
  `discard` in the main shader keeps the whole scene out, even in a branch that never runs.
  [Give holes their own shader](#keep-the-main-shader-small) and use `#if` for the variants.
- **Blending** stays out too and sees the finished depth.
- **Equal depths.** Without the pre-pass the first of two surfaces at the same depth shows,
  with it the last.
- **Cost.** All opaque vertices run twice. A tile GPU already hides covered surfaces by itself,
  so expect a loss there.
- **Metal.** SDL compiles shaders without the option that makes `invariant` binding there. Run
  `./host/lean-check` on the Mac you target. If its pre-pass step fails, leave this off.

### Draw shadow faces as depth only

By default `shadow.frag` writes a number into an R32_FLOAT atlas with a D32_FLOAT depth buffer
beside it, eight bytes per texel. With `shadow_format: gpu.SHADOW_D16` the atlas is the depth
buffer itself, two bytes per texel, and no shadow fragment shader runs.

1. Compile `depth.frag` and `cover.vert`: `sh "$src/shaders.sh" "$src" target depth`. Keep your
   shadow vertex shaders. `shadow.frag` is no longer read.
2. Change what the receiver compares. The atlas now holds `gl_Position.z / gl_Position.w` of the
   shadow vertex shader. For a face with near distance `n` and far distance `f`, that is

   ```glsl
   float stored_depth(float along_axis) { return f / (f - n) * (1.0 - n / along_axis); }
   ```

   where `along_axis` is the receiver's distance along the axis of the face, not the length of the
   light vector. Subtract a small bias as before. D16 has 65,535 steps, most of them near the
   light, so choose `n` as large as the scene allows.
3. Read plain depth at binding 2 as before, or let the hardware compare and blend 2 x 2 texels:

   ```glsl
   #include "bindings.glsl"
   layout(set=2, binding=SHADOW_COMPARE) uniform sampler2DShadow compared;
   // ...
   float light = textureLod(compared, vec3(atlas_uv, stored_depth(d) - bias), 0);
   ```

   Compile it with [compile.sh](#read-more-textures), which finds the include file.

| Binding in set 2 | `SHADOW_R32F` | `SHADOW_D16` |
| --- | --- | --- |
| 2 | `sampler2D`, the number from `shadow.frag` | `sampler2D`, stored depth |
| 3 | Third texture array, if any | The same |
| 4 to 10 | [Extra textures 0 to 6](#read-more-textures), if any | The same |
| 11, `SHADOW_COMPARE` | Extra texture 7, if any | `sampler2DShadow` on the same atlas |

On Metal these are the same texture and sampler indices.

The comparison clamps to the whole atlas, not to one face. Keep its footprint half a texel
inside the tile.

**Keep faces.** `gpu.Gpu.keep_faces(mask)` leaves faces as the last frame drew them, with the
same bits as `Caster.faces`. This redraws only faces 1 and 4:

```blood
assert gpu.Gpu.keep_faces(63 & ~((1 << 1) | (1 << 4)))
```

- The mask stays until you change it. The host cannot see that a caster, joint, light or
  uniform moved, so clear the bit of every face such a change can reach.
- `keep_faces(63)` skips the shadow pass. Any other nonzero mask makes a tile GPU read the whole
  atlas and write it back, 12 MB each at 1024. That still saves the vertex work.
- `upload`, `meshes` and `instances` replace the casters and set the mask to 0.

### Draw the scene smaller and upscale it

`scale: 0.67` draws the scene, its depth and both outputs with 0.67 of the width and height,
45% of the pixels. Post, overlay, capture and window keep the full size.

```blood
let target = gpu.Target {
    width: 2560, height: 1440, r: 0.0, g: 0.0, b: 0.0, post: 1, samples: 4,
    scale: 0.67, upscale: gpu.UPSCALE_SHARP,
}
let scene = gpu.scene_size(target) // 1715 x 965
```

| | `UPSCALE_NONE` | `UPSCALE_SHARP` |
| --- | --- | --- |
| Post binding 0 | The scene at its own size | The scene at full size, enlarged along its edges and sharpened |
| Post binding 1 | The second output at scene size | The same |
| Prefilter | Reads scene size, writes half of it | The same |
| Extra shaders | None | `sh "$src/shaders.sh" "$src" target upscale` |

- **Post.** Binding numbers stay. Read binding 1 with normalized coordinates, such as
  `gl_FragCoord.xy / full_size`, not with `texelFetch`. With `UPSCALE_NONE` the same holds for
  binding 0, which has nearest sampling and shows square pixels until your shader blends them.
- **Surface shaders.** `gl_FragCoord` counts scene pixels. Divide it by `gpu.scene_size`.
- **Edges.** Keep 2 or 4 samples. The upscaler sharpens jagged edges as well.
- **Film grain, dithering and text** belong after upscaling, in post or the overlay.
- `sharpness` runs from 0 to 1. High values can leave a thin halo beside hard edges.
- The filter works best when the exposed picture lies around 1. It handles values up to 60,000.
- **Mip levels.** The surface arrays use the mip levels of the full size. SDL ignores this on
  Metal. Add `log2(scale)` as the bias argument of `texture` in your shader there.

The two passes are EASU and RCAS from
[FidelityFX Super Resolution 1](https://github.com/GPUOpen-Effects/FidelityFX-FSR), v1.20210629, by
Advanced Micro Devices, Inc., under the MIT license. [The adapted code](gpu/fsr1.glsl) carries the
license text.

**Room for an upscaler over time.** `upscale` 2 is refused today and stays free for one that also
reads earlier frames. It needs three things that have a place already: the second output for
motion (`TARGET_RG16F`), a sub-pixel shift per frame, which is a value in `Gpu.params` that the
surface vertex shaders add to `gl_Position.xy`, and a history image at the target size next to
the two images that `UPSCALE_SHARP` uses. The host has no history image yet.

### Copy less

`fewer_copies: 1` changes when data moves, not what you see.

- **One copy pass per frame.** `patch` and `overlay` keep your data on the CPU until the next
  `frame`, which sends it together with instances and joints. Without the option each of those
  calls is a GPU submission of its own. Patches still apply in call order, a failed frame keeps
  them for the next one, and `upload` still replaces the list at once and drops them.
- **No copy to the window.** With `post`, a frame that nobody captures draws post and overlay into
  the window's image directly. This needs a window of exactly `width` x `height` pixels, for
  example fullscreen at the display's size. Other sizes, captures and sessions without `post`
  copy the finished frame as before.
- `patch` and `overlay` still check their input at once. Only a device error can surface later,
  in `frame`.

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

For more pictures than one image holds, or an overlay that many scenes share, call
`gpu.Gpu.overlay_sheets(size, sheets, capacity)` in place of `atlas`. It opens up to
16 images of one size. Fill each with `gpu.Gpu.overlay_sheet(sheet, rgba)` when you
have it, and name it in `OverlayVertex.sheet`. One list can mix them freely, because
they are layers of one texture and need no extra draw. Sheets stay through `unload`
and every later scene until `close`, so read and upload them once. Four bytes per
pixel stay in use: 64 MiB for each sheet of 4096 by 4096.

The [overlay probe](probe/overlay.blood) draws two overlapping shapes and
checks the resulting RGB bytes with and without post-processing.

## Play sound

For sound alone, point a dependency named `audio` at `host/audio` with
`allow_ffi: true`. It links SDL3 and needs no shader tools. In your main function,
replace `audio.Output`, `audio.Input` or both in the `provide` list with
`audio.Devices`. Keep the other providers. For example, a game can use this line.

```blood
provide { std.sys.Host, gpu.Gpu, audio.Devices, std.tasks.PoolTasks } {
```

The scope owns both sessions and closes any left open on exit. Providing
them opens neither device. Keep `needs { audio.Output }` and
`needs { audio.Input }` on functions that use them.

Call `audio.Output.open()` on the main thread.
If it succeeds, use `defer audio.Output.close()`. Video and audio sessions
can close in either order.

Supply signed 16-bit little-endian PCM at 48 kHz without a file header.

There are two ways to play it. `audio.Output.play` starts a short cue at a fixed
gain in one call. `audio.Mix` has loops, long cues, a gain for each side and a
handle to every voice, and can also run without a device.

### Play a short cue

A cue lasts up to three seconds.

- `audio.Output.play(bytes)` copies one to 144,000 mono samples and plays them
  equally in both channels.
- `audio.Output.play_stereo(bytes)` copies one to 144,000 stereo frames. Each
  frame is four bytes, the left sample then the right.

Four cues of either kind can overlap at one eighth gain each. Both calls return
false for malformed input, a closed device, four busy voices or a queue error.
Closing discards queued sound. `./host/check` exercises this with a silent SDL
driver.

### Mix loops, long cues and moving sources

Load every cue once into a `Vec<std.bytes.Bytes>`, the bank. Your game owns it
and passes it to each call. The mixer reads the bank and never copies a cue, so
starting a 60-second one costs the same as a click. Append to the bank at any
time, but keep playing cues unchanged at their indexes.

```blood
let mix = audio.Mix.new()
let rain = mix.start(RAIN, bank, audio.Playback {
    gain: audio.Gain.pan(0.5, 0.0), stereo: true, loops: true,
})
let motor = mix.start(MOTOR, bank, audio.Playback { gain: audio.Gain.pan(0.3, -1.0), loops: true })
let _ = mix.start(DOOR, bank, audio.Playback { gain: audio.Gain { left: 0.2, right: 0.6 } })

// Once per tick: move a source, then keep 50 ms of sound ready.
if motor is .Some(voice) { let _ = mix.set_gain(voice, audio.Gain.pan(0.3, position)) }
let playing = mix.feed(bank, 2400)

// Leaving the rain.
if rain is .Some(voice) { let _ = mix.stop(voice) }
```

- `start(index, bank, playback)` returns a handle, or none for an unusable cue or
  when all 32 voices are busy. Set `stereo` to match the cue's data, because the
  bank does not record a channel count.
- `set_gain(voice, gain)` moves in a straight line over 256 frames (5.3 ms), so
  it does not click. Gains run from 0 to 1. `audio.Gain.pan(level, position)`
  keeps the nearer side at `level` and lowers the other one.
- `stop(voice)` fades over the same 256 frames. The voice is free after them.
- `playing(voice)` tells whether the voice still runs.

A handle goes stale when its voice ends or is stopped. From then on every call
with it returns false and does nothing, also after a new voice took its place.

`feed` runs on the main thread. It mixes blocks of up to 256 frames until
`lead` frames wait, and SDL's audio thread only takes finished blocks. A change
is heard after the frames that already wait. If the next `feed` comes later than
they last, there is a gap of silence. That call then hands over the whole lead in
one piece, as the first one does, and the sound goes on where it stopped. Raise
the lead once before you load a scene, up to ten seconds.
`feed` returns false without an open session and then no voice advances. If game
logic waits for `playing`, call `render_stereo` once per tick instead.

Voices add up, so choose gains that leave room. A sum that stays below three
quarters of full scale is untouched. A louder one is turned down as a whole,
approaches full scale without clipping, and recovers over about a tenth of a
second. Both sides are turned down together, which keeps positions.

The [example](sound/scene.blood) runs a scene of ten seconds. Build it from `host`.

```sh
blood build sound.main --release -o target/sound
target/sound --play
target/sound
target/sound --measure
```

The first run plays the scene. The second mixes it offline and prints a hash,
which must be `58b2204771c0226d` on every platform. The third times a tick with
32 voices. On a Linux desktop CPU, one 800-frame tick took a median of 42 µs with
steady gains and 55 µs with all gains moving and the limiter at work. That is
0.3% of a 60 Hz tick. `./host/check` compares the hash and also plays into SDL's
disk driver, whose capture must equal the offline mix byte for byte.

### Record speech and send it

`audio.Input` records from a microphone as 16 kHz mono. Nothing opens one but
`Input.open`, so ask your user first, show that it is open, and close it when it is
not needed.

```blood
if !audio.Input.open([]) { return } // The system's default microphone.
let encoder = audio.SpeechEncoder.new()
let waiting: Vec<i16> = []

// Once per tick at the speaker's end.
let bytes = Vec.filled<u8>(3200, 0)
let count = audio.Input.read(mut bytes)
if count > 0 { for i in 0..count.to_u64() / 2 { waiting.push(std.bytes.load_i16_le(bytes, 2 * i)) } }
while waiting.len() >= audio.SPEECH_FRAME {
    send(number, encoder.encode(waiting[..audio.SPEECH_FRAME]))
    number += 1
    waiting = waiting.slice(audio.SPEECH_FRAME, waiting.len())
}

// Once per tick at the listener's end, with one line for each speaker.
if received is .Some((number, frame)) { let _ = line.push(number, frame) }
let sound = Vec.filled<f32>(800, 0.0)
if line.pull(mut sound) { add_to_the_mix(sound) }
```

- A frame is 20 ms in 163 bytes, 4 bits a sample (IMA ADPCM), about 65 kbit/s. It
  carries what its decoder needs, so any frame can be lost.
- Count the number up for every 20 ms, also while you send nothing. The line then
  knows a pause from a lost frame.
- `SpeechLine` starts to speak with three frames in hand, 60 ms. It puts frames in
  order and drops what comes twice or too late. A missing one fades out over 10 ms
  and the voice rises again over 5 ms, without a click. A line that falls 200 ms
  behind jumps ahead.
- A count that starts again ten seconds or more behind is a speaker who started again.
- `push` refuses bytes that no encoder wrote. What it takes can only make noise.
- `decode_speech` gives the samples of one frame if you need no line.

Every test uses made-up signals. SDL's disk driver stands in for a microphone:

```sh
SDL_AUDIO_DRIVER=disk SDL_AUDIO_DISK_INPUT_FILE=speech.raw target/sound --input speech.raw
```

### Mix the same sounds offline

A `Mix` needs no device. `render_stereo` returns the bytes that `feed` would queue
for the same calls at the same frames, whatever the block sizes. To record what
you play, call `render_stereo` yourself, keep the block and pass it to
`audio.Output.queue`.

`play` and `play_stereo` apply the limits and gain of `audio.Output.play`. They
have four voices of their own, take cues of up to three seconds and return no
handle. Start each cue with the method that matches its data.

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
renders. A false result leaves the output and all voices unchanged. The average
of a mono block is taken after each side's gain.

## What is written in what

The engine is Blood where it can be. This command, run from the repository root, counts
lines with their comments and blank lines.

```sh
count() { name=$1; shift; printf '%-15s %6d\n' "$name" "$(git ls-files -z -- "$@" | xargs -0 cat | wc -l)"; }
count Blood '*.blood'
count C '*.c' '*.h'
count 'GLSL and Metal' '*.glsl' '*.vert' '*.frag' '*.comp' '*.metal'
count Shell '*.sh' check host/check 'host/*-check' 'host/*-measure'
count Python '*.py'
```

At the commit that wrote this section it printed:

```text
Blood            15489
C                 4823
GLSL and Metal    1655
Shell              861
Python             254
```

- **Blood** is the engine, the texture tool, sound (which calls SDL3 directly), the
  recorder, the examples and their tests.
- **C** is the GPU host in [gpu](gpu), and in [probe](probe) and [lean](lean) the
  synthetic events and preloaded libraries of the checks.
- **GLSL and Metal** run on the GPU.
- **Shell** builds, runs checks and compares their results.
- **Python** is `gpu/record.py`, which stays until apps use the
  [Blood recorder](RECORD.md).

The GPU host stays in C for three reasons:

- It holds SDL's GPU handles and fills SDL's structures. A copy of those written by hand
  in Blood would have nothing to check it against SDL's headers.
- It also loads shaders on threads of its own. Calling Blood from them would make every
  app grant callbacks.
- Its checks of ranges and instance lists could be Blood, but `gpu.Gpu` is an extern
  service. A Blood layer in front of it has to implement every operation, so each one
  would be declared three times: in the public service, in a private extern service and
  in a line that forwards it.

One language feature would remove the third reason: a layer that forwards the operations
it does not name.

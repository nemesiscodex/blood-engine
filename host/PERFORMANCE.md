# Make a game fast

Rules for games on the [GPU host](README.md), with what each one gained. Read [how to find what is
slow](#find-what-is-slow) before you change anything.

**Where the numbers come from.** A line with a command was measured with this repository, and you
can repeat it. A line that says "a game" was measured in one game: long surface shaders, up to two
million triangles in view, and a lamp in the player's hand that casts moving shadows. Your
numbers will differ, and a small effect may turn around.

| Short name | Machine | Picture, unless a line says otherwise |
| --- | --- | --- |
| RX 6800 | Linux desktop, Radeon RX 6800 series, Mesa | 2560 x 1440 |
| Mac | Apple M1 Max | 1920 x 1080 |

All times are GPU milliseconds per frame, unless a line says otherwise. "Moving" means that the camera
walks and turns with the lamp lit.

## Find what is slow

1. **Take a thing out and time that before you make it cheaper.** The difference is the most that
   any work on it can gain. Useful cuts are a shader that returns one flat color, no shadow casters, no
   fire, no fog.
2. **Time two builds in turn, in one session.** Use the order old, new, new, old, on the same views, and
   believe a difference only when every round agrees. A warm Mac drew the same code up to 20% slower.
   [compare_builds.py](TOOLS.md#tell-a-real-change-from-noise) does this with a program of yours.
3. **Time every view standing still and moving.** Drawing closed solids from the front only cost one view
   2.3 ms at 1280 x 720 standing still. In the same view it gained 1.1 ms at 2560 x 1440 moving (a
   game, RX 6800).
4. **Change one thing at a time**, and keep a switch for it until you have decided.
5. **Time a Mac by itself.** A desktop GPU does not predict it, not even which of two versions is faster. A
   [loop over fixed lamps](#keep-moving-lamps-as-data-and-fixed-lamps-in-the-code) was faster on Linux
   and 36% slower on the Mac.
6. **Compare the pictures too.** Capture the same frame from both builds and count the pixels that differ.

What such cuts said:

- With one flat color the scene of `./host/lean-measure` takes 0.33 ms instead of 0.82 on the RX 6800. No
  better shader can save more than 0.49. On the Mac it takes 0.56 instead of 2.88, so there the shader is
  four fifths of the frame.
- An indoor view of a game with 1.5 million triangles took 3.0 ms, and 1.8 with one flat color (RX 6800).
  It needed fewer triangles, not better shading.
- A lit figure close to the camera cost a game 3.5 ms (Mac). Half of that was the room in the light of
  the figure's torch, not the figure.

Savings overlap, so they do not add up to the frame.

**Ask which shader really draws a thing before you shorten it.** In a game every player's body went
through the long shader of another figure, because both used the same meshes and the number belongs to
the mesh.

**Look at the processor on its own.** A game posed and sent a figure that stood hidden behind houses. That
took 2.8 ms of processor time and 13.8 MB per frame, and leaving it out changed no GPU time.

### Time frames

SDL's GPU API has no timestamps. Two ways need none:

- `gpu.Gpu.time_frames(depth, frames)` submits one unchanged frame again and again, waits for one
  fence and returns nanoseconds.
- `frame_hidden` draws without showing or capturing, and `finish` waits for the GPU. Use them when
  uniforms or passes change between frames.

  ```blood
  assert gpu.Gpu.finish()
  let start = std.sys.Clock.now()
  for _ in 0..30 { assert gpu.Gpu.frame_hidden(true) }
  assert gpu.Gpu.finish()
  let nanoseconds = (std.sys.Clock.now() - start) / 30
  ```

Keep in mind:

- Draw a few frames first. Uploads, new pipelines and a sleeping GPU count too.
- Time at least 100 ms at once. `./host/lean-measure` prints the fixed cost of one measurement. Spread
  over a batch it is below 0.01 ms per frame.
- This measures how fast the GPU finishes frames, not how long one takes from start to end. Work of
  neighboring frames may overlap, as it does in a running game.
- Below about 0.1 ms, recording a frame on the CPU can take longer than drawing it. The result is CPU
  time then.
- Showing the frame in a window is not included.
- To time one part, compare two sessions that differ only in it.

## What pays

### Give each frame the shortest shader that can draw it

**Compile one source several times and pick the copy for the frame.** A shader pays for code that it
skips, most of all on Apple's GPUs: a copy with less code needs fewer registers, so the GPU
runs more pixels at once.

1. Split by kind of surface: walls, water, sky, bodies. Let `#ifdef` or constants drop the rest.
2. Split by what shines: one copy with the lamps of moving things, one without.
3. Name the long copy in the span or mesh, and let the short one stand in for it while the frame allows it.
   A mesh keeps its number, so this needs no new upload.

   ```blood
   // surface_1 knows every lamp. surface_2 is the same source without the moving ones.
   assert gpu.Gpu.stand_in(1, if lamp_in_view { 1 } else { 2 })
   ```

4. When in doubt, choose the long one. Ask whether the lamp's reach touches anything that the camera
   can see, not whether the lamp is in the picture.
5. Name every copy that can come up in [`prepare`](README.md#keep-the-main-shader-small), or it compiles
   in the middle of play. There are 127 numbers beside `surface.frag`.

| In a game | Mac | RX 6800 |
| --- | --- | --- |
| A copy for walls and floors, taken out of one shader for everything | 1 to 3.7 ms | about 0.3 ms |
| Then copies for water, sky, distance, hands and bodies | 0.2 to 0.9 ms | 0.02 to 0.2 ms |
| Then a copy without the lamps of moving things | 9% in two views | not recorded |
| The same for a room lit by another player's torch | 0.8 to 0.9 ms | not recorded |

`./host/lean-measure` has a row with twelve lamps that no pixel reaches. On the RX 6800 they cost
nothing: 0.82 ms with and without them. On the Mac they cost 0.07 ms, 2.95 instead of 2.88. That shader is
short. The table above shows what the same thing does to a long one.

**Give a rare full-screen effect its own copy** of `post.frag` or `polish.frag`, with `finish_with` and
`polish_with`. These passes touch every pixel.

### Keep `discard` out of the main shader

**Give surfaces with holes a shader of their own.** Even a `discard` that never runs stops the GPU from
skipping hidden surfaces. Blended effects can write zeros instead.

- RX 6800, `./host/lean-measure`: 0.82 ms without and 2.19 with an unreached `discard`. The host has to
  leave such a shader out of the [depth pre-pass](README.md#draw-depth-first).
- Apple's GPUs hide covered surfaces by themselves, but only for shaders that cannot discard. In the same
  test the Mac lost 0.1 ms, 2.88 to 2.98.

### Lay depth first on a desktop GPU

**Set `prepass: 1` on Linux and leave it off on a Mac**, which already does this in hardware.

- RX 6800, `./host/lean-measure`: 3.12 to 1.78 ms, and 2.12 to 0.82 with small targets.
- Mac, the same test: 3.41 ms with and without it, and 2.88 and 2.87 with small targets.
- A game, RX 6800, thirty views: 5.5 to 3.7 ms on average, although every opaque vertex runs twice.

### Call a long function once

**Work out the arguments in the branches and call the function after them.** A second call costs as much
as the first, even in a branch that no pixel takes. In a game two kinds of fire marched through the same
function from two places. One call for both took 0.5 ms off a fire up close (Mac).

### Keep moving lamps as data and fixed lamps in the code

- **Moving lamps: one loop over a list.** About thirty written-out lamps of moving things became one sum.
  That gained 9% in an outdoor view of a game (Mac).
- **Fixed lamps of a place: written out with their constants.** A loop over the lanterns of a wooden deck
  was faster on the RX 6800 and made that view 36% slower on the Mac. The same change to other fixed
  lamps, the sun and the moon lost 2 to 4%.
- **Put a long list in a [table](README.md#move-constant-tables-out-of-shaders)**, not in a constant array.

### Put tables in storage buffers

**Never leave a large constant array in a shader.** A driver may copy it to scratch memory for every
pixel, and nothing in the source or the SPIR-V shows it. One harmless edit did this to the lamps of a
game: 22 ms instead of 4 (RX 6800). Tables in storage buffers cannot do it.
[scratch_check.py](TOOLS.md#find-shaders-that-use-scratch-memory) fails when a shader does.

They also compile faster. With 1024 colors, `./host/effects-measure` shows the same 0.13 ms per frame both
ways, but the first frame took 100 ms with constants and 3 ms with the table, without a shader cache.

### Draw fewer and larger triangles

A GPU shades at least four pixels for every triangle that touches one. Triangles smaller than a pixel or
two therefore cost more than their corners.

- **Use shorter lists further off.** Make them over the same vertices, so that weights and texture
  coordinates stay. Store the largest error of each list, and take the shortest whose error is under half
  a pixel at that distance. A game did this for bodies of 75,000 to 90,000 triangles, with errors of 1, 2,
  4 and 8 mm. The first list starts 1.9 m away. For three bodies it took off 0.4 ms standing still and about
  1 ms moving (Mac). [triangle_lists.py](TOOLS.md#draw-fewer-triangles-from-further-away) makes the lists
  and puts them in the order of the next point.
- **Order triangles so that neighbors follow each other.** The GPU remembers the last few vertices. In
  a good order it ran each vertex of those bodies 1.15 times, not 1.7. [Tipsify](https://doi.org/10.1145/1276377.1276489)
  is one method. This gain was not timed alone.
- **Share vertices.** [`share_corners`](README.md#share-vertices-between-triangles) took up to 0.35 ms and
  130 to 320 MB of GPU memory off the scenes of a game, for 0.1 to 0.2 s while loading (RX 6800).
- **Leave out what cannot be seen from here.** A game cut two places into pieces of 256 triangles and baked
  which pieces each 2 x 2 m cell of the floor can see. A frame sends 0.2 to 0.6 million triangles instead
  of 2 and takes a quarter to half less time (RX 6800). Whatever moves is always drawn.
- **Delete what can never be seen.** One large figure lost 58% of its triangles that way, and its view went
  from 5.0 to 3.8 ms (RX 6800).
- **Cut a card to the shape on it.** Every pixel of a card with fire runs the whole march. A cone took a
  third of the square's area in a game. This was not timed alone.
- **Put spans with the same `cull_back` together.** A change starts a new draw. Closed solids drawn from the
  front only split 130 draws of one view into 1045. Where two surfaces lie in the same place, keep their
  order.

### Let the GPU place and bend figures

**Use [meshes, instances and joints](README.md#draw-many-copies-and-skinned-figures)** instead of new
triangles every frame. With four lit players at 1920 x 1080 a game went from 15.6–19.9 to 1.1–1.3 ms
of processor time, and from 18.1–18.8 to 8.9–9.4 ms on the GPU (RX 6800).

### Take powers and roots out of inner loops

**Replace powers, roots, divisions and hyperbolic functions** in code that runs for every pixel or every
lamp. In a game on the Mac:

- 7% in an outdoor view, from the function that lights a surface by one lamp.
- 3 to 7% in every view, from `post.frag`.

### Work out once what many pixels share

**What is the same for all pixels belongs on the processor. What changes slowly belongs in a small
[compute pass](README.md#work-effects-out-in-compute-passes).**

| Moved | Gain | Lost |
| --- | --- | --- |
| Fog into 160 x 90 x 64 cells, `./host/effects-measure` | 5.46 to 0.04 ms (RX 6800) | 0.03 of 255 steps on average |
| Fog of a game into as many cells | 0.4 to 8.2 ms (RX 6800) | Detail finer than a cell |
| The sky that water and wet floors mirror, into one map | 0.3 to 0.8 ms, 1.5 to 1.9 on a wet deck (RX 6800) | Glints of single stars |
| A film curve into a table of 64 x 64 x 64 colors | Not timed alone | A tenth of a grey step on average, up to 11 of 255 in pure yellow |

### Spend shadow reads where the player looks

- **Give lamps of others a cheaper lookup than the player's own.** Three more lamps with 4 reads instead of
  48 took a game from 4.77 to 3.57 ms moving (RX 6800). It now spends 12 reads for about the same time.
- **Stop when the first reads find nothing in the way.**
- **Use [D16 faces](README.md#draw-shadow-faces-as-depth-only).** With them and a shorter lookup a game gained
  0.75 to 1.3 ms moving (RX 6800).
- **For lamps of others, leave out casters whose shadow falls beside the picture.** That was 4 of 10 casters
  in one room and 0.05 to 0.16 ms (Mac), without one changed pixel.

### Draw soft effects at half size when they are large

`./host/effects-measure` on the RX 6800, medians of nine rounds:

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

The [half-size layer](README.md#draw-soft-effects-at-half-size) costs about 0.06 ms with one sample and
0.13 with more, because it reads the depth of the whole picture. It pays off for fire or smoke that covers
much of the screen in several sheets, not for a few distant torches. A program can choose per frame,
because `premultiplied` may change with every `spans` call.

### Choose the options of the target

`./host/lean-measure` draws eight covered layers with a costly shader, 8,000 blades about a pixel wide and
six shadow faces. GPU milliseconds per frame, medians of five rounds. On the RX 6800 they were at most 0.12
apart, with other programs open, and a second run agreed within 0.02. The Mac ran once, at most 0.33 apart.

| Session | RX 6800 | Mac, also 2560 x 1440 | Target memory |
| --- | --- | --- | --- |
| Defaults, 4 samples | 3.12 | 3.41 | 404 MB |
| Small formats | 2.83 | 3.36 | 256 MB |
| 2 samples | 2.92 | 3.16 | 256 MB |
| 1 sample | 2.68 | 2.96 | 124 MB |
| Pre-pass | 1.78 | 3.41 | 404 MB |
| D16 shadows with hardware comparison | 2.66 | 3.33 | 366 MB |
| The same, five or six faces kept | 2.44 or 2.38 | 3.19 or 3.13 | 366 MB |
| Scale 0.67 | 1.83 | 2.10 | 209 MB |
| Scale 0.67 with the sharp upscale | 2.26 | 3.02 | 268 MB |
| Small formats, 2 samples, pre-pass, D16, five faces kept | 0.82 | 2.88 | 130 MB |
| The same without the pre-pass | 2.12 | 2.87 | 130 MB |
| The same with the pre-pass, scale and upscale | 0.85 | 2.61 | 95 MB |
| The row with 0.82, in one flat color | 0.33 | 0.56 | 130 MB |
| The row with 0.82 and a `discard` that never runs | 2.19 | 2.98 | 130 MB |
| The row with 0.82 and twelve lamps that never run | 0.82 | 2.95 | 130 MB |

The sharp upscale costs a fixed 0.4 ms here. Once the pre-pass has removed the hidden work, a smaller scene
no longer pays for it in this test. Your shaders decide.

What saves half of the frame on one card does little on the other: the pre-pass and the small targets are
for the RX 6800, fewer pixels for the Mac.

200 patches and a tiny frame took 2.67 ms, and 0.51 ms with [`fewer_copies`](README.md#copy-less). On the Mac
it was 4.91 and 0.50.

### Compile for Metal without `-O`

[Never pass `-O` to `glslc` before `spirv-cross`.](README.md#read-more-textures) On the Mac it made
frames 19 times slower.

## What did not pay

All in a game, unless a line names a command. Pairs are standing still and moving. A minus is faster.

| Tried | Result |
| --- | --- |
| Shadow of the player's own body from a list with fewer triangles | Mac: −0.01 ms, at best −0.07, and it changes pixels |
| Leaving casters out of the map of the player's own lamp when their shadow falls beside the picture | Mac, four views: +0.05 / +0.05, −0.03 / −0.03, −0.06 / −0.01, +0.01 / +0.03 ms |
| Ending a shadow lookup when its first four reads are all blocked | Mac: −0.06 / −0.01 ms with one lamp, −0.02 / −0.13 with three, and it changes pixels |
| Looping over the lamps that burn instead of always three | Mac: −0.03 / −0.01 ms with one, +0.08 / +0.04 with three. A shader with code for one lamp gained 0.15 to 0.18, but a loop without a known end cost as much |
| A first loop that looks for the next lamp in reach | Mac: it did not pay. The size was not recorded |
| A copy of the solid world with merged corners for the depth pre-pass | RX 6800, thirty views: 4.1 ms on average, 3.7 with the engine's pre-pass, 5.5 with neither. Both together cost more than the engine's alone |
| Drawing only the shadow faces that changed | A flame in the hand wanders, so a face stays right for two or three frames, and only while the player stands still |
| Leaving out shadow faces behind the camera | Over 400 cameras only 7% of the faces lit nothing in the picture |
| Small target formats, for speed | RX 6800: 8.04 instead of 7.92 ms outdoors. They gain 0.3 ms in `./host/lean-measure`, and they save memory everywhere |
| Drawing the scene at 61% and enlarging it | RX 6800: 50 to 81% of the time, plus 0.3 to 0.4 ms for the sharp upscale. Ropes and bars showed steps, so it stayed off. After a pre-pass it gains nothing in `./host/lean-measure` |
| Painting an eighth of the mirrored sky per frame | RX 6800: no faster than all of it |
| Baking the sun onto surfaces for sixteen moments of an evening | RX 6800: a little faster, but soft where the shadow should be crisp |
| Compressed textures, for speed | RX 6800, five views: no difference beyond noise. They pay in memory and loading |

## Load quickly

- **Start with the largest file.** One file stays on one thread. If a long one begins last, everybody
  waits for it.
- **Give sound enough threads beside the scene.** The first tick needs every cue, and 600 of them were
  three to four seconds of work for one core in a game. Three threads took longer than the scene, so it
  uses eight, on a processor with 24 threads. Leave a core for the thread that puts the scene together.
  On the Mac, with ten cores, eight threads instead of three brought the first tick of three places from
  2.7–2.9 to 1.7–1.9 s after the start.
- **Read the textures while the mesh is still being made.** That game reads with six threads until the mesh
  is ready and with sixteen after that. The thread that owns the window hands over
  [one layer at a time](README.md#load-texture-layers-one-at-a-time).
- **Open the session before you know the size of the mesh.** `vertex_room` sets it later, before the first
  upload.

  ```blood
  assert gpu.Gpu.surface_layers(3, target, true, true, arrays)
  // Fill the layers here while another thread puts the mesh together.
  assert gpu.Gpu.vertex_room(mesh.len() / 16)
  assert gpu.Gpu.upload(mesh)
  ```

- **Load the next place while the player is still in this one.** Then only the GPU calls are left for the
  switch. In a game the time from the switch to a ready scene fell from 1.0–1.8 to 0.5–0.8 s, and frames
  before it stayed at 16.7 ms (RX 6800).
- **Take a finished scene out of a channel with `recv`.** A `match` on `try_recv` borrows the result, so
  keeping the scene copies every vertex. That took half a second.
- **Compile shaders while a cover shows.** The first start after an update compiles all of them, which was
  over a hundred seconds of work in a game, spread over several threads. Call
  [`prepare`](README.md#keep-the-main-shader-small) with what the first scene needs, show the
  [loading picture](README.md#replace-the-scene-without-closing-the-window) until `prepared()` is 1, then
  call it for the next scene behind the one on screen. With an empty cache the title ran after 7.8 s and
  the next scene after 15.2 (RX 6800).

`./host/layers-measure` compares [two ways to load textures](README.md#measure-both-ways).

## Use less memory

Loading fills large buffers and drops them again. The allocator may keep them for the program.

- **macOS: start the game with `MallocLargeCache=0`.** After loading one place, a game had a footprint of
  2.1 GB instead of 3.6 (M1 Max). The start took 0.1 to 0.6 s longer. `malloc_zone_pressure_relief` does
  not give this memory back.
- **Linux with glibc: start it with `MALLOC_ARENA_MAX=1`.** Threads otherwise keep arenas of their own.
- **glibc: give large temporary buffers a capacity above 32 MB**, such as 34,000,000 bytes. Such a buffer has
  a mapping of its own and goes back to the system when dropped. Only pages that you write take memory.
  Without this and the line above, a game kept about 400 MB that nobody needed.

The allocator reads both variables when the process starts, so set them in the script that starts the game:

```sh
export MallocLargeCache=0 MALLOC_ARENA_MAX=1
exec "$(dirname "$0")/game" "$@"
```

For GPU memory, [compress the textures](README.md#choose-a-format),
[share vertices](README.md#share-vertices-between-triangles) and
[choose smaller targets](README.md#choose-smaller-targets).

## Tools

| Command | Compares |
| --- | --- |
| `./host/lean-measure` | Target options, and what a flat, a discarding and a longer shader do |
| `./host/effects-measure` | Fog, fire, bloom and tables |
| `./host/instances-measure` | Uploaded triangles with instances |
| `./host/layers-measure` | Two texture buffers with one file per layer |

[Tools for your own game](TOOLS.md):

| Tool | What it does |
| --- | --- |
| [scratch_check.py](TOOLS.md#find-shaders-that-use-scratch-memory) | Finds shaders that use scratch memory and prints how long each one is |
| [triangle_lists.py](TOOLS.md#draw-fewer-triangles-from-further-away) | Orders a mesh's triangles and makes shorter lists for further off |
| [compare_builds.py](TOOLS.md#tell-a-real-change-from-noise) | Times two builds in turn and says which change is real |
| [build_store.py](TOOLS.md#build-each-step-once-for-all-checkouts) | Shares finished build steps between checkouts |

## Small installs

[Compress a layer](README.md#compress-a-layer) with the engine's own tool. It takes a quarter of the space
of RGBA8.

Then [pack every file](PACK.md). The game reads each by its old name.

| File | Takes, packed | One core loads it in |
| --- | --- | --- |
| Mesh in a `.glb`, 6.5 MB | 9% | 2.4 ms |
| BC7 picture of 2048 pixels, 5.6 MB | 66% | 5.5 ms |
| The same picture, packed smaller for a slower start | 49% | 86 ms |
| RGBA8 picture of 2048 pixels, 17 MB | 15% | 16 ms |
| 30 seconds of music in stereo, 5.8 MB, as Vorbis | 12% | 65 ms |

`./host/pack-check --measure` prints this table for files that it makes itself (Ryzen 9 5900X, Linux).

- **Unpack on several threads, the largest file first.** A game with 2.6 GB of files came down to 1.1 GB. Its scenes
  then started 0.4 to 0.7 s sooner from a cold disk and up to 0.2 s later from memory (RX 6800).
- **Leave out what the game can work out while it loads.** The same game draws the shadow maps of its fixed
  lights again from the meshes, and keeps only the few texels that differ. With points that came twice kept
  once, that took 163 MB off.

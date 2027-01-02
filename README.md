# Blood Engine

A small game engine in [Blood](https://github.com/anomalyco/blood) for repeatable simulation and fast, headless tests.

The first release handles fixed ticks, ordered player inputs, and checked deadlines. The example replays a seeded pair of dice. Each player rolls once per tick. Inspect the running totals without a window or graphics driver.

## Run it

Use Blood 0.0.30, jq, and Clang (16+ on x86-64 Linux, Apple Clang 17+ or upstream Clang 18+ on Apple Silicon). The [workspace](workspace.blood) pins the compiler. Native targets are Apple Silicon macOS and x86-64 Linux. Windows is planned and untested. The [web host](host/web/README.md) runs Blood compiled to WebAssembly and draws solid triangles with WebGPU.

```sh
./check
./target/example --seed 42 --tick 12
```

```json
{"seed":42,"tick":12,"counters":[39,29]}
```

Change the seed or tick without compiling again. Tick zero shows the initial state. A malformed request writes a diagnostic to stderr and exits with status 2.

## Assemble scenery from one mesh

[One Stone](host/stone/README.md) builds a windbreak from nine copies of one
chipped stone. The [placement and collision API](engine/assembly.blood) works
without a graphics device. Run `blood test engine/assembly_tests.blood` to
check placement, bounds, separation and movement on both vertical axes.

### Reuse the mesh along a route

Keep one ordered list of pieces and one local bound for the source mesh.
Group neighboring pieces into contiguous ranges so that opening the debug
view separates each group around its own center. For example, with 120
pieces in three stretches of a route, allocate the two output buffers once
and refill them when placements or debug settings change.

```blood
let clusters = [
    engine.Cluster { first: 0, count: 48 },
    engine.Cluster { first: 48, count: 32, anchor: .Some([30.0,0.0,6.0]) },
    engine.Cluster { first: 80, count: 40 }
]
let rows: [[f32;12];120] = [[0.0;12];120]
let spheres = [engine.WorldSphere { center: [0.0;3], radius: 0.0 };120]
let view = engine.Explode { amount: 0.5, up: .Y }
engine.cluster_transforms(pieces, clusters, view, mut rows)?
engine.assembly_spheres(pieces, local, clusters, view, mut spheres)?
```

Draw piece `i` with `rows[i]` and use `spheres[i]` for camera and light
culling. The fan and lift restart at zero in each range. Each range uses
its own anchor in world metres, then `view.anchor` if supplied, otherwise
its centroid. Set `amount` to zero to restore the original placements exactly.
Collision proxies stay fixed.

An empty cluster list uses one assembly. Otherwise every range must be
nonempty, start where the previous range ended and cover the whole list
together, starting at zero. Each output needs one slot per piece. A bad
layout or length returns `AssemblyError.Shape` before writing. Piece errors
use the index in the full list and can leave earlier slots filled.

## Match a pose to motion

Use [`engine.match_pose`](engine/motion.blood) for a small, exact search at a
simulation tick. Give each sampled pose one row of numbers. For example, use
forward travel over the next quarter second and the current right foot offset,
both in local metres. Keep clip IDs, frame times and poses alongside the rows.

```blood
let rows: [f32; 6] = [0.0, 0.0, 1.0, 0.25, 2.0, -0.25]
let query: [f32; 2] = [2.0, 0.25]
let hit = engine.match_pose(rows, query, [1.0, 8.0], .None, 0.0)?
```

Row 1 wins because preserving the foot position matters more at these weights.
On later ticks pass the expected next row and a cost for switching. The caller
predicts travel, samples and blends the winning pose, and decides when gameplay
requires a specific action. Search scans every feature once and borrows the
table. Keep channel scales comparable and group large libraries by action.

Run `blood test engine/motion_tests.blood` for weights, continuity, ties and
malformed input. Inspect the API with `blood show --docs engine.match_pose`.

## Find the first replay difference

```sh
./target/example --record --seed 42 --tick 600 >target/trace.json
./target/example --verify <target/trace.json
```

The verifier reruns the seed in a fresh process and compares every roll and total in order. A difference returns exit status 1 and identifies the first tick, player, field and values on stderr. Invalid input returns 2. Version 1 accepts at most 10,000 ticks and 4 MiB of input. See [the trace API](engine/trace.blood) to record your own observations.

## Check a saved play

A play saves the inputs and the conditions the game must meet. Keep the replay
and its fields in the game. Use [`Expectation.check`](engine/expectation.blood)
at a checkpoint, or `engine.first_mismatch` after each step for conditions that
must keep holding. Supply the tick of the observed state, starting at zero for
the initial state. A mismatch gives the source line, tick, field and both values.
The shared [replay runner](engine/replay.sh) can repeat the play and save a PNG
from the game's camera at that tick.

Try the [one-room starter](example/room/main.blood). Give `@` directions to
reach `+`. The [saved play](example/room/cross.play) checks that the
character made it to the goal. Remove one move and it prints the room and the
first failure.

```sh
mkdir -p target
blood build room.main --release -o target/room
./target/room east south
./target/room --play example/room/cross.play
```

To use the runner in a game, pin the engine package and get its directory with
`blood --json pkg info engine | jq -er .cache_path`. Run
`sh "$engine/replay.sh" [--capture FOLDER] -- ./game PLAY_ARGS...`.
The same command works against an engine checkout by setting `engine=engine`.

The game supplies two commands. See [the room adapter](example/room/replay)
for a complete example.

- `./game replay-check PLAY_ARGS...` runs headlessly. Return 0 for a pass and
  1 for an assertion failure. Print the `Mismatch` JSON on the last line of
  stderr on an assertion failure. Preserve any other diagnostics and exit codes.
- `./game replay-frame MISMATCH_JSON OUTPUT.ppm PLAY_ARGS...` replays the same
  inputs. Check the same assertion and tick before writing a single PPM to
  the requested path. Return a failure if the result differs.

With `--capture`, the runner uses jq to read the failed tick and FFmpeg to save
`FOLDER/TICK.png`. Capture ticks are whole numbers from 0 through 2⁵³−1.
The game still returns 1 when a play fails, even if the frame was saved.

## Read static geometry

Pass binary glTF bytes to `engine.decode_glb`. The [decoder](engine/glb.blood) accepts one untransformed mesh with indexed triangles, floating-point positions and normals, and opaque material colors. It bounds output sizes and returns a typed error for unsupported features or malformed input. File access and rendering stay with the caller. Run `blood test engine/glb_tests.blood` for self-contained examples.

## Try the optional GPU viewer

For the browser, install LLVM's `wasm-ld` and run these commands from the repository root.

```sh
./host/web/build
python3 -m http.server 8000 --bind 127.0.0.1 --directory host/target/web
```

Open [the viewer](http://127.0.0.1:8000/) in a WebGPU browser. Space toggles depth and Escape stops the viewer. See [build a game for the web](host/web/README.md) for the entry points and supported GPU calls.

Run `./host/check` to render a depth test offscreen with Metal on macOS or Vulkan on Linux. Run `./host/target/viewer` to see it in a window. Space toggles depth and Escape exits. See [the host guide](host/README.md) for SDL3 and shader requirements. The core checks need neither SDL nor a GPU.

Read [Make a game fast](host/PERFORMANCE.md) before you build a scene on it. It has the rules for shaders, triangles, loading and memory, with what each one gained and what did not pay.

## Record gameplay

Stream frames and game sound to the [optional MP4 recorder](host/RECORD.md).
Record while playing or render a fixed-tick replay without waiting for the wall clock.
The new recorder is written in Blood, and `gpu/record.py` stays until apps have
switched. Run `./host/record-check` with FFmpeg, ffprobe, Python 3 and jq to test
the full encode and decode path of both. Games that never record need none of those
tools.

## Make a game small

The [pack package](host/PACK.md) reads packed files by their old names, and its scripts pack them: meshes and
tables, pictures for the card, sounds. They also put a game in one folder, or a Mac app, that starts by itself.
Reading needs no window and no graphics card. Run `./host/pack-check` with uv and FFmpeg to test both sides.

## Make a game and its build faster

The [tools](host/TOOLS.md) find shaders that use scratch memory, leave out triangles
too small to see, tell a real change in frame time from noise, and share finished
build steps between checkouts. A game that uses none of them needs neither Python nor uv.

## Use the library

The [engine package](engine/package.blood) needs no host capabilities. An application creates one timeline with a fixed number of players and supplies one ordered batch per tick. After the entire batch passes validation, the application applies its actions in order. A rejected batch advances neither time nor sequence counters.

- [Input validation](engine/timeline.blood) checks tick, player, and sequence. Each player's sequence begins at one and continues across idle ticks.
- [Timing](engine/time.blood) rounds millisecond delays up to the first eligible tick and reports overflow.
- [The example](example/counters.blood) keeps game state outside the engine. Replaying a seed reruns its inputs from the start.

Run `blood --json map --sig 'engine.*'` for the current API. See [the agent workflow](.agents/skills/blood-engine/SKILL.md) to reproduce a change and [the contributor guide](AGENTS.md) for verification and public release rules.

## License

[MIT](LICENSE). The optional [texture tool](host/README.md#compress-a-layer) includes a Blood
port of the BC7 encoder bc7enc under its own [MIT or public domain license](host/compress/bc7enc/LICENSE).
The optional upscaler adapts AMD's FidelityFX Super Resolution 1 under
[its MIT license](host/gpu/fsr1.glsl).

The optional [pack package](host/PACK.md#what-a-game-has-to-ship) has parts by others too. Its picture
reader is based in part on the work of the Independent JPEG Group: it ports pieces of libjpeg-turbo 3.1.0
under the IJG license, and the Huffman tables follow Sean Barrett's stb_image under the MIT license. Its sound reader follows
his stb_vorbis in the codebooks, also under the MIT license. It shares BC7's tables with the texture tool.

**A game that ships the engine has to ship [one file with all of these notices](host/pack/NOTICES.txt)**, and the
notices of Blood's own toolchain. `make_folder.py` puts both into the game's folder.

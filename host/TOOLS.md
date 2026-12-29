# Tools for a faster game and a faster build

These live in [tools](tools). Each runs alone and explains itself with `--help`.
They are in Python 3.9 or newer, because a wheel does the work or because they only
start other programs. `./host/check` runs their tests through `./host/tools-check`,
which names what it skips where a driver, a wheel or a program is missing.
[uv](https://docs.astral.sh/uv/) (Apache-2.0 or MIT) brings the wheels. The engine
ships none of them.

A game gets the tools as a package. Pin the commit you reviewed:

```blood
deps: [Dep { name: "tools", source: .Git {
    url: "https://github.com/nemesiscodex/blood-engine.git"
    rev: "REVISION"
    path: "host/tools"
} }]
```

Then run the copy that Blood fetched. Leave no compiled Python in it, because its
folder is named by what it holds:

```sh
export PYTHONDONTWRITEBYTECODE=1
tools=$(blood --json pkg info tools | jq -er .cache_path)
python3 "$tools/build_store.py" --help
```

## Find shaders that use scratch memory

A driver may copy a constant array to memory for every pixel because a loop reads
it. The picture stays right and the frame gets several times slower, and neither the
source nor the SPIR-V shows it. [scratch_check.py](tools/scratch_check.py) compiles
fragment shaders for a Radeon RX 6800 with Mesa's driver, prints how long each one is
and exits with 1 if one needs scratch memory.

```sh
sh host/instances/build.sh
uv run --with vulkan python3 host/tools/scratch_check.py \
    --vertex host/target/scene/surface.vert.spv host/target/scene/surface.frag.spv
```

```text
ok      surface.frag.spv       0 bytes of scratch, 153 instructions
```

Give the vertex shader that the others are drawn after. The driver compiles for the
formats too, so name one `--color` for each output and the `--samples` of the
target. A session with `post` and small formats at two samples takes
`--samples 2 --color B10G11R11_UFLOAT_PACK32 --color R16G16_SFLOAT`. The inputs and the
textures, blocks and tables come from the shaders themselves.

Fix a shader that fails by moving its array to
[a table](README.md#move-constant-tables-out-of-shaders), which never lands in
scratch memory. The number of instructions also tells whether an edit made a shader
shorter, before you measure. It counts each instruction once, not how often it runs.

This needs Linux with Mesa's Radeon driver, but no Radeon: the driver compiles for a
card that is not there. The wheel is `vulkan` (Apache-2.0).

## Draw fewer triangles from further away

A triangle of a pixel or two costs as much as one of several pixels and shows
nothing. [triangle_lists.py](tools/triangle_lists.py) makes shorter lists over the
same vertices, so one vertex buffer, one skeleton and one set of pictures serve all
of them. Each list says how far a surface may have moved, in metres. It also puts the
triangles in an order in which a graphics card works out most vertices only once.

The vertices are rows of 32-bit floats. Say how long a row is and where in it the
place (three floats), the normal (three) and the place on the picture (two) begin.
For 16 floats with the place first, the normal at 4 and the picture at 8:

```sh
uv run --with numpy --with scipy --with meshoptimizer python3 host/tools/triangle_lists.py \
    mesh.f32 mesh.u32 mesh.lists --stride 16 --place 0 --normal 4 --paint 8 --errors 0 .001 .002 .004
```

- An error of 0 is the whole mesh in its better order. Leave it out if the mesh is
  in that order already.
- `--tail FIRST` keeps the indices from FIRST on apart and last in every list, for a
  part that can be left undrawn, such as something in a hand.
- Edges that lie within half a millimetre of each other count as one, so a mesh cut
  along its seams does not open up.
- A script can import `ordered`, `coarsen` and `write` instead, for example to leave
  a part out of the shorter lists.

The package `tools` has the Blood for the other end. Load the file as 32-bit numbers,
upload each list as a mesh over the same vertices, and pick one for every frame:

```blood
let lists = tools.read_triangle_lists(words, vertex_count)?
// Half a pixel at the nearest point of the mesh is an error that nobody sees.
let slack = 0.5 * tools.pixel_metres(distance, target.height, zoom)
let i = tools.coarsest(lists.len(), slack) { i => lists[i].error } ?? 0
```

`zoom` is what the projection multiplies y / z by. `read_triangle_lists` refuses a
file that does not fit the mesh. The wheels are `meshoptimizer` (MIT), `numpy` and
`scipy` (BSD-3-Clause). Pin them with `UV_EXCLUDE_NEWER` or versions if the lists must
come out the same later.

## Tell a real change from noise

A machine that warms up draws the same code slower, often by more than an edit gains.
[compare_builds.py](tools/compare_builds.py) loads two builds and times each view with
them in turns: before, after, after, before, and so on.

```sh
python3 host/tools/compare_builds.py --views eels,field OLD/instances NEW/instances -- --timed
```

```text
| GPU ms | Before | After | Change |   in % |       Rounds | Real |
| ------ | -----: | ----: | -----: | -----: | -----------: | ---: |
| eels   |   0.27 |  0.27 |  +0.00 | +0.2 % | -3.8 to +0.3 |   no |
| field  |   0.29 |  0.29 |  -0.00 | -0.0 % | -0.8 to +0.0 |   no |
```

Both builds were the same here, so nothing is real. A change is real when every
round agrees on its direction, in at least four rounds. Five rounds of pure noise
still agree one time in sixteen, so take `--rounds 9` before you believe a small
change or one of many views. One build against itself has shown 0.5% with every
round agreeing, so read less than that as nothing. On Linux it also names other
programs that used the card, which spoils the timing.

Your game supplies the program. It takes any arguments after `--` and does this:

1. Load, then print one line of JSON.
2. Read the name of a view from a line of its input.
3. Draw that view with [`time_frames`](PERFORMANCE.md#time-frames), a few
   frames untimed first, and print `{"ms": 1.25}` on a line.
4. Go back to 2 until the input ends.

[timed.blood](instances/timed.blood) does it for the instance example in 45 lines.
Which views there are is up to the program. `--json FILE` keeps every timing.

## Build each step once for all checkouts

Worktrees and clones of one game bake the same light and compile the same shaders
again. [build_store.py](tools/build_store.py) runs a step of a build, keeps what it
wrote, and gives those files to every other checkout of the same user that has the
same inputs.

```sh
cd my-game
python3 "$tools/build_store.py" run light --reads bake.py level.json --writes target/light.rgba -- \
    uv run --with numpy python3 bake.py
python3 "$tools/build_store.py" shader target/surface.frag.spv -- glslc -O surface.frag
```

The first checkout runs the step. The next one prints `store: light from the store`.
The key is a hash of the step's name and command, of the versions of its tools, and
of the name and contents of every file it reads. Two checkouts that need the same step
at once do the work once.

**A wrong file is worse than a slow build**, so a result is kept only when the inputs
were named in full. A step is a command that runs Python, and every Python in it notes
[which files it opens](tools/witness/sitecustomize.py). If `bake.py` also reads
`sky.json`, the build goes on and says so, and nothing is kept:

```text
store: light was not kept. It read sky.json, which its inputs do not name
```

Name it in `--reads`. The store cannot see what other programs read. Name those
programs with `--tools`, and look after their inputs yourself. glslc lists the files a
shader includes, so `shader` needs no names.

The files are copies that share disk blocks where the file system can, never links, so
a later write in one checkout reaches no other. Each is checked against its hash on the
way out.

| Setting | Meaning |
| --- | --- |
| `BUILD_STORE` | The store's folder, `build-store` in `~/.cache` if unset. `off` builds without it |
| `BUILD_STORE_GB` | How large it may grow, 30 if unset. What was used longest ago goes first |
| `BUILD_STORE_STRICT=1` | Stop when a result is not kept. Use it in a test of your build |
| `BUILD_STORE_FROM` | The store of the machine whose results count for steps with `--anywhere` |

`report` shows what the store holds, and `target/steps.log` what each step took and
whether it was made or kept. `--help` lists the rest: steps with lists of further
files, sounds, and steps whose result must come from one machine.

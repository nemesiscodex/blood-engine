# Make a game small

The [pack package](pack/format.blood) reads files that take less room, by the names they always had. Its
Python scripts pack them and put the game in one folder that starts by itself. Neither the reader nor the
packer needs a window or a graphics card.

- [Pack a game](#pack-a-game)
- [What each kind of file gains and costs](#what-each-kind-of-file-gains-and-costs)
- [Load many files at once](#load-many-files-at-once)
- [Make a folder that starts by itself](#make-a-folder-that-starts-by-itself)
- [Damaged files](#damaged-files)
- [What a game has to ship](#what-a-game-has-to-ship)

## Pack a game

1. Add the dependency. It has no native code. Replace `REVISION` with a full commit ID.

   ```blood
   Dep {
       name: "pack"
       caps: [.Fs, .Stdio, .Scheduler]
       source: .Git {
           url: "https://github.com/nemesiscodex/blood-engine.git"
           rev: "REVISION"
           path: "host/pack"
       }
   }
   ```

   If your workspace has a package at its root with `caps`, that one needs `.Scheduler` too. Unpacking on
   several cores asks for it.

2. Put `pack.Unpacking` over the system's files in `main`. Nothing else in the program changes: a file
   that is not packed reads as it is.

   ```blood
   provide { std.sys.Host, std.tasks.PoolTasks, pack.Unpacking } {
   ```

3. Hand two words to `pack.tool`, so that your own reader checks what the packer wrote:

   ```blood
   let args = std.os.args()
   if args.len() > 0 && args[0] == "pack" { return pack.tool(args[1..]) ?? 1 }
   ```

4. List the files that the game opens, one in every line, and pack them. Behind a tab stands what the
   packer cannot see in a file itself.

   ```text
   art/level.glb
   art/wall.dds
   art/sheet.rgba	wide=4096
   sound/song.pcm	channels=2
   sound/wind.pcm	channels=1 loops
   ```

   ```sh
   blood pkg lock && blood pkg fetch
   src=$(blood --json pkg info pack | jq -er .cache_path)
   uv run --with numpy --with zstandard python3 "$src/pack_files.py" files.txt \
       --kept target/packed --rows target/packed.rows >target/packed.json
   target/game pack check target/packed.rows
   ```

`target/packed.json` says where each packed file lies. `pack check` reads every one of them and compares it
with what went in, by its SHA-256. A sound is compared with its samples, because Vorbis loses a little.
It names the first file that does not come back and exits with status 1.

`target/packed` keeps what was packed once, by its contents. The packer tries many ways to lay out each
file and takes about a minute of one core for 40 MB, so only the first time is slow. `--cores 4` packs four
files at once, with up to 300 MB of memory for each. From a script of your own, `pack_files.Kept(folder, around)` asks
`around` for what the folder lacks. A [store that several checkouts share](TOOLS.md) can answer there.

What to know about single files:

- **A mesh in a `.glb`** gets its tables put side by side by their type. The file that comes back has them
  in that order, and its JSON says so. Every accessor reads the same numbers as before.
- **Sounds** are samples of 16 bits at 48 kHz without a header. From 50 KB on they become Vorbis, at
  libvorbis's quality 6. Shorter ones lose nothing. `loops` lets a sound go round without a step.
  Encoding needs an FFmpeg with libvorbis. Homebrew's has none. There, add `--with imageio-ffmpeg` to
  `uv run`, which brings one.
- **Shaders** stay as they are, because the gpu package opens them itself. So does whatever goes by a file
  descriptor. Read files with `std.sys.Fs.read` or `mmap_ro_os`.
- **One file** may have up to 256 MB.

## What each kind of file gains and costs

Measured with `./host/pack-check --measure` on a Ryzen 9 5900X (12 cores), Linux, from memory. The files are
made by the script. The time is the best of nine. "zstd alone" is the whole file at level 19.

| File | Unpacked | zstd alone | Packed | One core | All cores |
| --- | --- | --- | --- | --- | --- |
| Mesh in a .glb, 300 x 300 points | 6.45 MB | 1.83 MB | 0.58 MB | 2.4 ms | 2.5 ms |
| BC7 picture of 2048 pixels, all levels | 5.59 MB | 3.50 MB | 3.67 MB | 5.5 ms | 2.9 ms |
| The same, as tiles | 5.59 MB | 3.50 MB | 2.74 MB | 85.5 ms | 85.6 ms |
| RGBA8 picture of 2048 pixels | 16.78 MB | 2.95 MB | 2.44 MB | 16.3 ms | 7.1 ms |
| Four such pictures, as the JPEG file they were cut from | 67.11 MB | 6.80 MB | 1.26 MB | 86.9 ms | 112.3 ms |
| 30 seconds of music in stereo | 5.76 MB | 5.39 MB | 0.70 MB | 64.5 ms | 64.6 ms |

- **Numbers in rows** (meshes, tables, raw pictures) gain the most over zstd alone. The packer takes the
  differences from row to row or from pixel to pixel, and puts bytes of one kind together.
- **BC7 pictures** lose about a third, and one core unpacks a gigabyte of them in a second. A file is cut
  into pieces of 1 MB that unpack side by side, which costs a few percent of its size.
- **Tiles** pack the same pictures to about three quarters of that, bit for bit, but take fifteen times as
  long on one core. That is for downloads that matter more than the wait. Ask for them with
  `--smaller --tool target/game pack`. They take only opaque square pictures with every mip level, and
  only where they save 400 KB. Pictures with changing alpha stay with zstd.
- **A JPEG file** can stand for four RGBA8 layers that have to reach the card uncompressed, if they were cut from
  it. [`pack_layers.py`](pack/pack_layers.py) says how. The pixels are exactly those of libjpeg-turbo, which
  Pillow uses.
- **Vorbis** takes an eighth of the samples. One second of stereo costs 2 ms of one core.

In a game with 2.6 GB of files, packing them this way left 1.2 GB, and 1.1 GB with the long sounds as Vorbis:
226 MB of samples took 27. With its files fetched on many threads, packed scenes started 0.4 to 0.7 s sooner than
unpacked ones from a cold disk, and up to 0.2 s later when the files were in memory already (the same
machine, 1.6 to 2.9 s in all).

## Load many files at once

A scene of packed files is seconds of work for one core. Three ways to spread it:

- **`pack.unpack` and the layer** unpack one large file on all cores, in pieces of 1 MB.
- **`pack.fetch(paths, threads)`** reads a list of files on several threads. Put its result under
  `pack.Fetched`, and the code that loads the scene one file after another finds each of them ready. Put the
  largest first (`pack.largest_first`): the last one to begin keeps everybody waiting. All of them are in
  memory at once. To learn which files a scene reads, load it once under `pack.Noted`, which prints them.
- **`pack.Unpacker`** is for threads of your own. Each keeps one and reads file after file into buffers that
  it uses again. That suits pictures that go to the card one by one.

```blood
let files = pack.fetch(pack.largest_first(pack.listed("scene.files"))?, 16)
provide { pack.Fetched(move files) } { load_scene()? }
```

`pack.File` opens a file as it lies on the disk. Its `piece` unpacks a few megabytes of a large file and
leaves the rest.

Memory: glibc keeps a heap for every thread, and the large buffers of a load stay in them. The starter below
sets `MALLOC_ARENA_MAX=1` and, for macOS, `MallocLargeCache=0`. `pack.large_buffer` gives memory back
that is thrown away soon.

## Make a folder that starts by itself

```sh
cc=$(python3 "$src/older_system.py" target/older-system)
BLOOD_CC=$cc blood build app.main --release -o target/game
sdl=target/older-system/usr/lib/x86_64-linux-gnu/libSDL3.so.0  # On a Mac usr/lib/libSDL3.0.dylib
python3 "$src/make_folder.py" --name "Two Dice" --out dist --program target/game \
    --files target/packed.json --sdl "$sdl" --sdl-license target/older-system/LICENSE-SDL.txt --saves-in DICE_SAVES
```

`dist/two-dice-linux-x86_64` has the starter `two-dice`, the program with its files in `game`, SDL in `lib`
and the `licenses`. On a Mac the folder has `Two Dice.app`. The program starts in the folder that holds its
files, so it opens them by the same names as in the checkout. `--saves-in` names the variable that tells it
where to keep what a player makes, because the folder itself should not change.

- **[`older_system.py`](pack/older_system.py)** has what to build against so that the game starts on older systems.
  On Linux that is Steam's runtime 3 with glibc 2.31, fetched once with podman or docker. The program looks
  for SDL two folders up in `lib`. On both systems it builds SDL from its pinned source. It takes a
  few minutes the first time.
- **[`make_folder.py`](pack/make_folder.py)** also has its steps as functions, for a game that needs more than this:
  `Place`, `copy`, `starter`, `join_sdl`, `seal` and `finish`.
- **On a Mac** the program is pointed at the SDL in the app and both are sealed again without a name, because
  an Apple chip starts nothing whose seal is broken. The app is not registered with Apple, so the first
  start needs a click with the right mouse button and Open. A program that runs before it lies in the
  app finds SDL through `make_folder.frugal(sdl)`.
- **[`pack_folder.py`](pack/pack_folder.py)** makes one `.tar.xz` of a folder. It takes packed files as they are.

Each system makes its own folder. Windows is not supported yet.

## Damaged files

`pack.unpack` fails with `pack.Damaged`, and through the layer a read fails with kind `.Invalid`. Every size and
place in a file is checked before memory is set aside for it, and nothing is read past its end.

There is no checksum. A wrong value deep in a picture or a sound can come out as a wrong pixel or a click. Parts,
tiles and JPEG files notice most damage and every missing end. Whoever sends a game somewhere should
send the archive with its hash.

A packed file begins with `BPACK`, the version of the format and its kind. A reader refuses another
version by name. When the format changes, pack again: the kept files of an older one are never mixed in.
The layout stands at the head of [format](pack/format.blood), [parts](pack/parts.blood), [tiles](pack/tiles.blood),
[sound](pack/sound.blood) and [jpeg](pack/jpeg.blood).

## What a game has to ship

`make_folder.py` puts these into `licenses`. A game that makes its folder in another way has to add them itself.

- [`NOTICES.txt`](pack/NOTICES.txt), one file with every notice of this engine. It has the sentence
  that the Independent JPEG Group asks for: "This software is based in part on the work of the Independent JPEG Group."
- `LICENSE-Blood.txt`, `NOTICES-Blood.txt` and `LICENSE-Unicode.txt`. These are `LICENSE`, `THIRD-PARTY-NOTICES.md`
  and `UNICODE-LICENSE.txt` of the pinned toolchain. Blood's standard library is part of every program.
- SDL's license, when SDL goes along.

Where the readers come from:

| Part | From | License |
| --- | --- | --- |
| JPEG: transform, smoothing of halved colors, rounding | libjpeg-turbo 3.1.0: `jidctint.c`, `jdsample.c`, `jdcolor.c`, ported and changed | IJG |
| JPEG: Huffman tables | `stb_image.h` 2.34 by Sean Barrett, ported and changed | MIT |
| Vorbis: codes of the codebooks | `stb_vorbis.c` 1.25 by Sean Barrett, ported and changed | MIT |
| Vorbis: the rest | the public Vorbis I specification of the Xiph.Org Foundation | |
| Tiles: BC7's tables | bc7enc_rdo by Richard Geldreich, Jr., shared with the [texture tool](README.md#compress-a-layer) | MIT |
| Tiles: rANS | the method of Jarek Duda's paper of 2013 | |

## Check it

`blood test` in the repository root runs the readers' tests, without SDL. They spoil every kind of file
in thousands of ways. `./host/pack-check` packs files with the scripts, reads them back and starts a program from a
folder of its own. It needs uv and an FFmpeg with libvorbis.

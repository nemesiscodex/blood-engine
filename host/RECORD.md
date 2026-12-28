# Record gameplay

A recorder runs a command that renders frames and samples, and writes an MP4 with
H.264 video and AAC audio. It encodes while the command runs, so raw frames never
reach the disk. You need FFmpeg with `ffprobe` and libx264 on `PATH`.

There are two recorders with the same options, packets and results:

- [record](record/main.blood) is the new one, written in Blood. Use it for new work.
- [gpu/record.py](gpu/record.py) is the first one. It needs Python 3.9 or newer and
  stays until apps have switched.

Build the new one from a checkout of the engine, then run it from anywhere:

```sh
(cd host && blood build record.main --release -o target/record)
host/target/record --size 1280x720 --fps 30 --out play.mp4 -- target/app --record
```

An app that fetches the engine can build it from the fetched copy. Give it a
package of its own in an empty directory, and pin the commit that the app pins.
This is its whole `package.blood`:

```blood
Package {
    name: "tools"
    deps: [Dep { name: "record", source: .Git { url: "https://github.com/nemesiscodex/blood-engine.git", rev: "COMMIT", path: "host/record" } }]
}
```

Then, in that directory:

```sh
blood pkg lock
out=$PWD/record
(cd "$(blood --json pkg info record | jq -er .cache_path)" && blood build record.main --release -o "$out")
```

Keep this package apart from the app's. `blood check` in a package that depends on
`record` refuses the recorder's `main`, which asks for the whole machine. The same
holds for the [texture tool](README.md#compress-a-layer), package `compress`.

`record.py` ships inside the `gpu` package. An app that depends on `gpu` can run
the copy that Blood fetched. Use `python3` because fetched files can lack
execute permissions.

```sh
src=$(blood --json pkg info gpu | jq -er .cache_path)
python3 "$src/record.py" --size 1280x720 --fps 30 --out play.mp4 -- target/app --record <script.txt
```

`target/app --record` stands for your own command. It inherits stdin, so you can
pipe a playback script to it. Its stderr passes through.

For stereo, pass `--channels 2` before `--` and have the command write interleaved
left and right samples. The recorder defaults to mono.

```sh
python3 host/gpu/record.py --size 1280x720 --fps 30 --channels 2 --out play.mp4 -- target/app --record
```

## Write packets to stdout

Write one packet per frame and nothing else. Exit with status 0 after the last one.

1. `width * height * 3` bytes of packed RGB, 8 bits per channel, top row first.
   This is the layout that `gpu.Gpu.frame` reads back.
2. `48000 / fps` samples **per channel** at 48 kHz, signed 16-bit little-endian
   PCM. Send zeros for silence. Mono takes two bytes per sample. Stereo takes
   four bytes per pair in the order `L0 R0 L1 R1 …`.

At 1280 × 720 and 30 fps, each packet has 2,764,800 image bytes followed by
3,200 mono or 6,400 stereo bytes. The stream has no headers, so the producer
and recorder must agree on the channel count. Step the game by `1 / fps`
seconds per packet so playback speed stays independent of rendering time.

## Mix sound

Create one `audio.Mix.new()` and keep the bank of PCM byte buffers unchanged
while cues play. Choose the play method by cue format and the render method
by recorder output. Check the result of every call.

| Format | Start a cue | Render one tick |
| --- | --- | --- |
| Mono | `mix.play(index, bank)` | `mix.render(bank, mut pcm)` |
| Stereo | `mix.play_stereo(index, bank)` | `mix.render_stereo(bank, mut pcm)` |

`audio.Mix.play_stereo` shares four voices with `play`. Mono output averages
each stereo cue's channels. `audio.Mix.render_stereo` sends mono cues to both
channels. For loops, longer cues, gains and handles, start voices with
`audio.Mix.start` and render them with the same two methods. See
[the sound guide](README.md#mix-loops-long-cues-and-moving-sources).

At 60 Hz each tick needs 800 samples per channel. Give the mixer a 1,600-byte
mono buffer or a 3,200-byte stereo buffer. At 30 fps, concatenate two ticks
of sound after each image.

## Options and results

- `--size` takes even dimensions, because the video stores color at half resolution.
  The new recorder takes sides of at most 32768.
- `--fps` takes a whole number that divides 48000, such as 24, 30, 48, 50 or 60.
- `--channels` takes `1` for mono by default or `2` for stereo.
- `--out` names an `.mp4` file in an existing directory.

Success atomically replaces the destination. The recorder prints one JSON line to stdout and returns 0. `seconds` is the movie
length. `elapsed_seconds` covers the command, encoding and the final checks.

```json
{"path": "play.mp4", "frames": 900, "seconds": 30.0, "elapsed_seconds": 2.6}
```

Invalid options return 2. A failed or missing command, a partial packet, no
packets, or an encoder error returns 1 with the reason on stderr. A failure
leaves any earlier file at `--out` untouched. After the last packet, each
remaining step may take 10 seconds plus the movie length before it counts as failed.
SIGINT, SIGTERM and SIGHUP stop the command and FFmpeg, remove the unfinished files
and exit with 128 plus the signal's number.

## Check it

`./host/record-check` runs [the tests](recordcheck/record_tests.blood) against both
recorders. They record and decode synthetic clips, and check frame order, color,
audio duration, left and right timing and the failures above. It also needs `jq`.
`./host/record-check --bench` times 30-second 720p recordings at 30 and 60 fps with
each. Its producer sends prepared images, so the result excludes the cost of
rendering a game.

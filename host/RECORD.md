# Record gameplay

[gpu/record.py](gpu/record.py) runs a command that renders frames and samples,
and writes an MP4 with H.264 video and AAC audio. It encodes while the command
runs, so raw frames never reach the disk. You need Python 3.9 or newer, and
FFmpeg with `ffprobe` and libx264 on `PATH`.

```sh
python3 host/gpu/record.py --size 1280x720 --fps 30 --out play.mp4 -- target/app --record
```

The script ships inside the `gpu` package. An app that depends on `gpu` can run
the copy that Blood fetched. Use `python3` because fetched files can lack
execute permissions.

```sh
src=$(blood --json pkg info gpu | jq -er .cache_path)
python3 "$src/record.py" --size 1280x720 --fps 30 --out play.mp4 -- target/app --record <script.txt
```

`target/app --record` stands for your own command. It inherits stdin, so you can
pipe a playback script to it. Its stderr passes through.

## Write packets to stdout

Write one packet per frame and nothing else. Exit with status 0 after the last one.

1. `width * height * 3` bytes of packed RGB, 8 bits per channel, top row first.
   This is the layout that `gpu.Gpu.frame` reads back.
2. `48000 / fps` mono samples at 48 kHz, signed 16-bit little-endian. Send
   zeros for silence. To mix short cues, create one `audio.Mix.new()` and keep a
   bank of PCM byte buffers unchanged. At each tick call `mix.play(index, bank)`
   for each cue, then `mix.render(bank, mut pcm)` for that tick. Check both
   results. At 60 Hz, render 800 samples per tick. At 30 fps, concatenate two
   ticks of sound after each image.

At 1280 × 720 and 30 fps a packet is 2,764,800 + 3,200 bytes. Step the game by
`1 / fps` seconds per packet instead of reading a clock. The movie then plays at
the right speed however fast the command runs.

## Options and results

- `--size` takes even dimensions, because the video stores color at half resolution.
- `--fps` takes a whole number that divides 48000, such as 24, 30, 48, 50 or 60.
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

## Check it

`./host/record-check` records small synthetic clips. It checks frame order, color,
sound timing and every failure above. `./host/record-check --bench` times 30-second
720p recordings at 30 and 60 fps. Its producer sends prepared images, so the
result excludes the cost of rendering a game.

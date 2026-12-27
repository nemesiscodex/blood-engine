"""Record a command's raw frames and samples to an MP4. See host/RECORD.md."""
import argparse
import contextlib
import json
import os
import re
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path

SAMPLE_RATE = 48000
CHUNK = 1 << 20
FFMPEG = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin", "-y"]


class RecordError(Exception):
    """A failed recording. Nothing is published."""


def frame_size(text):
    match = re.fullmatch(r"([1-9]\d*)x([1-9]\d*)", text, re.ASCII)
    if not match:
        raise argparse.ArgumentTypeError(f"expected WIDTHxHEIGHT, got {text!r}")
    width, height = int(match[1]), int(match[2])
    if width % 2 or height % 2:
        raise argparse.ArgumentTypeError(f"width and height must be even, got {text}")
    return width, height


def frame_rate(text):
    if not re.fullmatch(r"[1-9]\d*", text, re.ASCII) or SAMPLE_RATE % int(text):
        raise argparse.ArgumentTypeError(f"expected a divisor of {SAMPLE_RATE}, got {text!r}")
    return int(text)


def output_path(text):
    path = Path(text)
    if path.suffix != ".mp4" or path.is_dir():
        raise argparse.ArgumentTypeError(f"expected an .mp4 file, got {text!r}")
    if not path.parent.is_dir():
        raise argparse.ArgumentTypeError(f"directory {str(path.parent)!r} does not exist")
    return path


def parse(argv):
    split = argv.index("--") if "--" in argv else len(argv)
    parser = argparse.ArgumentParser(
        prog="record.py",
        usage="python3 record.py --size WIDTHxHEIGHT --fps FPS [--channels {1,2}] --out FILE.mp4 -- COMMAND [ARGS ...]",
        allow_abbrev=False,
    )
    parser.add_argument("--size", type=frame_size, required=True, help="even pixel dimensions")
    parser.add_argument("--fps", type=frame_rate, required=True, help="divisor of 48000")
    parser.add_argument(
        "--channels", type=int, choices=(1, 2), default=1,
        help="48 kHz s16le audio: 1 for mono (default), 2 for interleaved left/right",
    )
    parser.add_argument("--out", type=output_path, required=True, help="replaced on success only")
    options = parser.parse_args(argv[:split])
    options.command = argv[split + 1 :]
    if not options.command:
        parser.error("expected -- COMMAND after the options")
    return options


def start(command, **pipes):
    # A session per child lets a failure stop everything the command started.
    try:
        return subprocess.Popen(command, start_new_session=True, **pipes)
    except OSError as error:
        raise RecordError(f"cannot run {command[0]}: {error.strerror}") from error


def stop(process):
    if process.poll() is None:
        # The process can exit on its own before the signal arrives.
        with contextlib.suppress(ProcessLookupError, PermissionError):
            os.killpg(process.pid, signal.SIGKILL)
        process.wait()


def finish(process, name, limit):
    try:
        status = process.wait(limit)
    except subprocess.TimeoutExpired:
        raise RecordError(f"{name} did not finish within {limit:.0f} seconds") from None
    if status:
        raise RecordError(f"{name} failed with status {status}")


def copy(source, sink, count, buffer):
    """Forward up to count bytes as they arrive and return how many came before end of file."""
    copied = 0
    while copied < count:
        size = source.readinto(buffer[: count - copied])
        if not size:
            break
        sent = 0
        while sent < size:
            sent += sink.write(buffer[sent:size])
        copied += size
    return copied


def wait_limit(options, frames):
    """Seconds a child may take to finish once its input is complete."""
    return 10 + frames / options.fps


def encode(options, video, audio):
    """Stream video to the encoder, spool audio and return the frame count."""
    width, height = options.size
    video_bytes = width * height * 3
    audio_bytes = SAMPLE_RATE // options.fps * options.channels * 2
    encoder = start(
        # fmt: off
        FFMPEG + [
            "-f", "rawvideo", "-pixel_format", "rgb24", "-video_size", f"{width}x{height}",
            "-framerate", str(options.fps), "-i", "pipe:0",
            "-vf", "scale=out_color_matrix=bt709:out_range=tv,format=yuv420p",
            "-c:v", "libx264", "-preset", "veryfast", "-crf", "16",
            "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709",
            "-color_range", "tv", str(video),
        ],
        # fmt: on
        stdin=subprocess.PIPE,
        bufsize=0,
    )
    frames = partial = 0
    try:
        # The command inherits stdin, so a script can be piped to it.
        producer = start(options.command, stdout=subprocess.PIPE, bufsize=0)
        try:
            buffer = memoryview(bytearray(CHUNK))
            with open(audio, "wb") as pcm:
                while True:
                    partial = copy(producer.stdout, encoder.stdin, video_bytes, buffer)
                    if partial == video_bytes:
                        partial += copy(producer.stdout, pcm, audio_bytes, buffer)
                    if partial < video_bytes + audio_bytes:
                        break
                    frames += 1
            encoder.stdin.close()
            limit = wait_limit(options, frames)
            finish(producer, "producer", limit)
            if partial:
                raise RecordError(
                    f"packet {frames} is truncated:"
                    f" got {partial} of {video_bytes + audio_bytes} bytes"
                )
            if not frames:
                raise RecordError("producer wrote no frames")
            finish(encoder, "video encoder", limit)
        except BrokenPipeError as error:
            finish(encoder, "video encoder", wait_limit(options, frames))
            raise RecordError("video encoder stopped reading") from error
        finally:
            stop(producer)
    finally:
        stop(encoder)
    return frames


def mux(video, audio, movie, channels, limit):
    # FFmpeg 9.1's other AAC coders can loop forever at this rate on a sound after silence.
    muxer = start(
        # fmt: off
        FFMPEG + [
            "-i", str(video),
            "-f", "s16le", "-ar", str(SAMPLE_RATE), "-ac", str(channels), "-i", str(audio),
            "-map", "0:v", "-map", "1:a", "-c:v", "copy",
            "-c:a", "aac", "-aac_coder", "fast", "-b:a", "192k",
            "-movflags", "+faststart", str(movie),
        ],
        # fmt: on
        stdin=subprocess.DEVNULL,
    )
    try:
        finish(muxer, "audio encoder", limit)
    finally:
        stop(muxer)


def verify(movie, options, frames, limit):
    """Reject a movie whose streams differ from what the producer sent."""
    entries = "stream=codec_name,width,height,pix_fmt,nb_frames,sample_rate,channels,duration"
    probe = start(
        ["ffprobe", "-v", "error", "-show_entries", entries, "-of", "json", str(movie)],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
    )
    try:
        # The report is far smaller than a pipe buffer, so it is safe to read after the exit.
        finish(probe, "ffprobe", limit)
        report = probe.stdout.read()
    finally:
        stop(probe)
    streams = json.loads(report)["streams"]
    if len(streams) != 2:
        raise RecordError(f"expected one video and one audio stream: {streams}")
    video, audio = streams
    found = (video.get("codec_name"), video.get("pix_fmt"), video.get("width"), video.get("height"))
    if found != ("h264", "yuv420p", *options.size) or int(video.get("nb_frames", 0)) != frames:
        raise RecordError(f"encoded video does not match {frames} input frames: {video}")
    found = (audio.get("codec_name"), audio.get("sample_rate"), audio.get("channels"))
    if found != ("aac", str(SAMPLE_RATE), options.channels) or int(audio.get("nb_frames", 0)) < 1:
        raise RecordError(f"expected {options.channels}-channel AAC at {SAMPLE_RATE} Hz: {audio}")
    # MP4 edit lists can round to the nearest millisecond.
    seconds = frames / options.fps
    if abs(float(audio.get("duration", -1)) - seconds) > 0.001:
        raise RecordError(f"encoded audio does not match {seconds} seconds: {audio}")


def record(options):
    started = time.monotonic()
    # Working beside the output keeps the final rename on one filesystem.
    with tempfile.TemporaryDirectory(prefix=".record-", dir=options.out.parent) as scratch:
        names = ("video.mp4", "audio.pcm", "out.mp4")
        video, audio, movie = (Path(scratch, name) for name in names)
        frames = encode(options, video, audio)
        limit = wait_limit(options, frames)
        mux(video, audio, movie, options.channels, limit)
        verify(movie, options, frames, limit)
        os.replace(movie, options.out)
    return {
        "path": str(options.out),
        "frames": frames,
        "seconds": round(frames / options.fps, 3),
        "elapsed_seconds": round(time.monotonic() - started, 3),
    }


def interrupted(number, _):
    # SystemExit unwinds through the cleanup that a default signal would skip.
    sys.exit(128 + number)


def main():
    options = parse(sys.argv[1:])
    for number in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(number, interrupted)
    try:
        print(json.dumps(record(options)))
    except (RecordError, OSError) as error:
        print(f"record: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

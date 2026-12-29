"""Pack 16-bit samples as Vorbis. sound.blood reads the result.

libvorbis encodes them, through ffmpeg, and only what a decoder needs is kept of its file. A sound that goes round is
encoded with its own end before it and its own start behind it. Those are left out again, so that it goes round without a step.
"""
import functools
import struct
import subprocess

MAGIC = b"BPACK1VO"
# libvorbis's own scale. At 6 a pair of channels takes some 190 kbit/s, and one alone 100.
QUALITY = 6
# Below this many bytes a sound is better packed without loss: a step or a click gains little here and could smear.
LEAST = 50_000
AROUND = 16_384


@functools.cache
def encoder():
    """An ffmpeg that has libvorbis. Homebrew's has none, so there `uv run --with imageio-ffmpeg` brings one."""
    try:
        has = subprocess.run(["ffmpeg", "-hide_banner", "-encoders"], capture_output=True, text=True, check=True).stdout
        if " libvorbis " in has:
            return "ffmpeg"
    except FileNotFoundError:
        pass
    try:
        import imageio_ffmpeg
    except ImportError:
        raise SystemExit("pack_sound: no ffmpeg with libvorbis. Install one, or run with `uv run --with imageio-ffmpeg`") from None
    return imageio_ffmpeg.get_ffmpeg_exe()


def packets_of(ogg):
    """The packets in an Ogg file of one stream."""
    out, part, at = [], b"", 0
    while at < len(ogg):
        assert ogg[at:at + 4] == b"OggS"
        count = ogg[at + 26]
        lacing = ogg[at + 27:at + 27 + count]
        at += 27 + count
        for size in lacing:
            part += ogg[at:at + size]
            at += size
            if size < 255:
                out.append(part)
                part = b""
    return out


def packed_sound(data, channels, loops=False, rate=48_000, quality=QUALITY):
    """The packed file of these samples, 16 bits each, little-endian, one or two channels in turns."""
    frame = 2 * channels
    if channels not in (1, 2) or not data or len(data) % frame:
        raise ValueError(f"{len(data)} bytes are not samples of {channels} channels")
    frames = len(data) // frame
    if loops:
        rounds = data * (AROUND // frames + 1)
        around = rounds[-AROUND * frame:], rounds[:AROUND * frame]
    else:
        around = bytes(AROUND * frame), bytes(AROUND * frame)
    ogg = subprocess.run([encoder(), "-nostdin", "-v", "error", "-f", "s16le", "-ar", str(rate), "-ac", str(channels), "-i", "-", "-c:a", "libvorbis",
                          "-q:a", str(quality), "-bitexact", "-f", "ogg", "-"], input=around[0] + data + around[1], check=True, stdout=subprocess.PIPE).stdout
    packets = packets_of(ogg)
    # The comments are nobody's business.
    packets[1] = b"\x03vorbis"
    return (MAGIC + struct.pack("<QIIII", len(data), channels, frames, AROUND, len(packets)) + struct.pack(f"<{len(packets)}H", *map(len, packets))
            + b"".join(packets))

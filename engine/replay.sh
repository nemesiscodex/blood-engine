#!/bin/sh
# A game's adapter runs the play and reproduces a failed assertion as one PPM.
set -eu

output=
if [ "${1:-}" = --capture ] && [ "$#" -ge 2 ] && [ -n "$2" ]; then
    output=$2
    shift 2
fi
if [ "${1:-}" != -- ] || [ "$#" -lt 2 ]; then
    printf 'Usage: sh replay.sh [--capture FOLDER] -- ADAPTER [PLAY_ARGS...]\n' >&2
    exit 2
fi
shift
adapter=$1
shift

if [ -z "$output" ]; then exec "$adapter" replay-check "$@"; fi

report_dir=$(mktemp -d)
frame_dir=
trap 'rm -rf "$report_dir"; if [ -n "$frame_dir" ]; then rm -rf "$frame_dir"; fi' EXIT
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

status=0
"$adapter" replay-check "$@" 2>"$report_dir/stderr" || status=$?
cat "$report_dir/stderr" >&2
if [ "$status" != 1 ]; then exit "$status"; fi
if ! command -v jq >/dev/null; then
    printf 'Could not read the replay failure. jq is required.\n' >&2
    exit "$status"
fi

failure=$(tail -n 1 "$report_dir/stderr")
# Keep the original JSON for the renderer. jq only reads the tick for the filename.
tick=$(printf '%s\n' "$failure" | jq -er '
    objects | select(has("field") and has("expected") and has("actual")
        and (.line | type == "number" and . >= 0 and . == floor))
        | .tick | select(type == "number" and . >= 0 and . <= 9007199254740991 and . == floor)
' 2>/dev/null) || exit "$status"

if ! command -v ffmpeg >/dev/null; then
    printf 'Could not capture tick %s. FFmpeg is required.\n' "$tick" >&2
    exit "$status"
fi

case "$output" in
    /*) folder=$output ;;
    *) folder=$PWD/$output ;;
esac
if mkdir -p "$folder" && [ ! -d "$folder/$tick.png" ] && frame_dir=$(mktemp -d "$folder/.replay.XXXXXXXX") &&
    "$adapter" replay-frame "$failure" "$frame_dir/frame.ppm" "$@" >&2 &&
    ffmpeg -loglevel error -nostdin -i "$frame_dir/frame.ppm" -frames:v 1 "$frame_dir/frame.png" &&
    [ -s "$frame_dir/frame.png" ] && mv -f "$frame_dir/frame.png" "$folder/$tick.png"; then
    printf 'Failure frame: %s/%s.png\n' "$output" "$tick" >&2
else
    printf 'Could not capture tick %s\n' "$tick" >&2
fi
exit "$status"

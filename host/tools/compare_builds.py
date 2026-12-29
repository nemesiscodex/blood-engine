#!/usr/bin/env python3
"""Time two builds of a program in turns, and say which change is real and which is noise.

A machine that warms up, or that somebody else uses, draws the same code slower. So a timing now and one from yesterday do not
tell a change of a few percent. This loads both builds and times each view with one, the other, the other, the one, and so on. A
change is real when every round agrees on its direction, in at least four rounds. Five rounds of nothing but noise agree one time
in sixteen, so take more rounds before you believe a small change.

Both programs start with the ARGS after `--`. A program loads, draws each view once if its shaders need that, and prints a line of
JSON. Then it reads the name of a view from a line of its input, draws that view and prints how long the graphics card took, such
as {"ms": 1.25}, again and again until its input ends. Nothing else may go to its output. On Linux this also names other programs
that used the card meanwhile. Close them and run it again.
"""
# Python, because this starts programs and reads what they print, like the build scripts.
import argparse
import contextlib
import json
import os
import re
import statistics
import subprocess
import sys
import threading
import time
from pathlib import Path


class Watch(threading.Thread):
    """What programs other than these ask of the card meanwhile, in percent of the time. Linux only."""

    def __init__(self, *pids):
        super().__init__(daemon=True)
        self.over, self.pids, self.others = threading.Event(), {str(pid) for pid in pids}, {}

    def spent(self):
        used, seen = {}, set()
        for entry in os.scandir("/proc"):
            if not entry.name.isdigit() or entry.name in self.pids:
                continue
            try:
                handles = [f.name for f in os.scandir(f"{entry.path}/fd") if "/dev/dri/" in os.readlink(f.path)]
                name = Path(entry.path, "comm").read_text().strip()
                for handle in handles:
                    info = Path(entry.path, "fdinfo", handle).read_text()
                    client = re.search(r"drm-client-id:\s*(\d+)", info)
                    if client and client[1] not in seen:
                        seen.add(client[1])
                        used[name] = used.get(name, 0) + sum(int(n) for n in re.findall(r"drm-engine-(?:gfx|compute):\s*(\d+) ns", info))
            except OSError:
                continue
        return used

    def run(self):
        if sys.platform != "linux":
            return
        start, before = time.monotonic(), self.spent()
        self.over.wait()
        now, took = self.spent(), time.monotonic() - start
        self.others = {n: round(100 * (ns - before.get(n, ns)) / 1e9 / took, 1) for n, ns in now.items()
                       if ns - before.get(n, ns) > .01e9 * took}


def take_turns(programs, views, rounds, read=lambda row: row["ms"]):
    """Time two programs, each a command and the folder it runs in. Returns two lists of milliseconds for each view, and what else
    used the card. `read` takes them from a program's answer."""
    found, jobs = {view: ([], []) for view in views}, []

    def answer(i):
        line = jobs[i].stdout.readline()
        if not line:
            sys.exit(f"{programs[i][0][0]} stopped with status {jobs[i].wait()}")
        return json.loads(line)

    try:
        for command, folder in programs:
            jobs.append(subprocess.Popen([str(word) for word in command], cwd=folder, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True))
        for i in (0, 1):
            answer(i)
        watch = Watch(*(job.pid for job in jobs))
        watch.start()
        for view, pair in found.items():
            for k in range(rounds):
                # First one and then the other goes first, so that a steady drift costs both the same.
                for i in ((0, 1) if k % 2 == 0 else (1, 0)):
                    with contextlib.suppress(BrokenPipeError):
                        jobs[i].stdin.write(f"{view}\n")
                        jobs[i].stdin.flush()
                    pair[i].append(read(answer(i)))
        watch.over.set()
        watch.join(5)
        return found, watch.others
    finally:
        for job in jobs:
            job.kill()
            job.wait()


def verdict(before, after):
    """(change in percent, lowest, highest, whether it is real) from two lists of milliseconds."""
    # Each round compares two timings that lie a moment apart.
    change = sorted(100 * (b / a - 1) for a, b in zip(before, after))
    agree = max(sum(c > 0 for c in change), sum(c < 0 for c in change))
    return statistics.median(change), change[0], change[-1], agree == len(change) and len(change) > 3


def table(headings, rows):
    """As Markdown, which also reads well in a terminal. The first column is text and the others are numbers."""
    widths = [max(len(str(r[i])) for r in [headings, *rows]) for i in range(len(headings))]
    lines = ["| " + " | ".join(str(c).ljust(w) if i == 0 else str(c).rjust(w) for i, (c, w) in enumerate(zip(r, widths))) + " |" for r in [headings, *rows]]
    lines.insert(1, "| " + " | ".join("-" * w if i == 0 else "-" * (w - 1) + ":" for i, w in enumerate(widths)) + " |")
    return "\n".join(lines)


def told(found, others, names=("Before", "After"), what="GPU ms"):
    """The result as a table, with a warning when the card was shared."""
    rows = []
    for view, (before, after) in found.items():
        a, b, (change, low, high, real) = statistics.median(before), statistics.median(after), verdict(before, after)
        rows.append([view, f"{a:.2f}", f"{b:.2f}", f"{b - a:+.2f}", f"{change:+.1f} %", f"{low:+.1f} to {high:+.1f}", "yes" if real else "no"])
    text = table([what, *names, "Change", "in %", "Rounds", "Real"], rows)
    if others:
        text += "\n\nNOT ALONE: " + ", ".join(f"{n} used {s} % of the card" for n, s in others.items()) + ". Run this again."
    return text


def main():
    words = sys.argv[1:]
    at = words.index("--") if "--" in words else len(words)
    parser = argparse.ArgumentParser(usage="%(prog)s [-h] --views NAME[,NAME...] [--rounds N] [--json FILE] BEFORE AFTER [-- ARGS...]",
                                     description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("before", type=Path, metavar="BEFORE", help="the program of one build")
    parser.add_argument("after", type=Path, metavar="AFTER", help="the program of the other")
    parser.add_argument("--views", required=True, type=lambda text: [v for v in text.split(",") if v], help="what to draw, by the program's own names")
    parser.add_argument("--rounds", type=int, default=5, help="timings of each view with each build (default 5)")
    parser.add_argument("--json", type=Path, metavar="FILE", help="keep every timing here")
    args = parser.parse_args(words[:at])
    if args.rounds < 1 or not args.views:
        parser.error("name a view and take a round at least")
    for program in (args.before, args.after):
        if not os.access(program, os.X_OK) or program.is_dir():
            parser.error(f"{program} is not a program")
    found, others = take_turns([([program.resolve(), *words[at + 1:]], None) for program in (args.before, args.after)], args.views, args.rounds)
    print(told(found, others))
    if args.json:
        rows = [{"view": view, "before": a, "after": b, "change": round(verdict(a, b)[0], 2), "real": verdict(a, b)[3]} for view, (a, b) in found.items()]
        args.json.write_text(json.dumps({"rows": rows, "others": others}, indent=1) + "\n")


if __name__ == "__main__":
    main()

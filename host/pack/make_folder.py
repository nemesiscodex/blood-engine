"""Put a game in one folder that starts by itself, without a compiler, a checkout or an installed SDL. On a Mac it holds an app.

    python3 make_folder.py --name "Two Dice" --out dist --program target/game --files packed.json --sdl libSDL3.so.0 --sdl-license FILE

packed.json has {the name under which the program opens a file: where it lies now}, as pack_files.py prints it. The program finds its
files by the same names as in the checkout, because it starts in the folder that holds them.

    dist/two-dice-linux-x86_64/         dist/two-dice-macos-arm64/
        two-dice    the starter             Two Dice.app/Contents/MacOS/Two Dice
        game/       program and files       Two Dice.app/Contents/Resources/game/
        lib/        SDL                     Two Dice.app/Contents/Frameworks/
        licenses/                           licenses/

Build the program with older_system.py's compiler, or SDL has to be installed where the game runs. Each system makes its own folder.
Nobody's name signs it. On a Mac both files are sealed again after they changed, without a name, because an Apple chip starts nothing
whose seal is broken.
"""
import argparse
import json
import os
from pathlib import Path
import platform
import plistlib
import re
import shutil
import subprocess
import sys

MAC = platform.system() == "Darwin"
# What every game with packed files has to ship, and what every program built with Blood has to: its standard library, with
# parts by others, is in each.
NOTICES = Path(__file__).resolve().parent / "NOTICES.txt"
BLOOD_NOTICES = {"LICENSE": "LICENSE-Blood.txt", "THIRD-PARTY-NOTICES.md": "NOTICES-Blood.txt", "UNICODE-LICENSE.txt": "LICENSE-Unicode.txt"}

STARTER = '''#!/bin/sh
# Starts {title}.{note}
self=$0
if [ -L "$self" ]; then self=$(readlink -f "$self"); fi
here=${{self%/*}}
[ "$here" != "$self" ] || here=.
here=$(CDPATH="" cd "$here" && pwd -P) || exit 1
{settings}# Many threads load a scene. With a heap each, glibc would keep hundreds of megabytes that nobody needs any more.
export MALLOC_ARENA_MAX=1
# And macOS the large buffers that were given back.
export MallocLargeCache=0
cd "$here/{game}" || exit 1
exec {program}{words} "$@"
'''


def ran(*command):
    return subprocess.run([str(word) for word in command], check=True, capture_output=True, text=True).stdout


def plain_name(title):
    """The name for a folder and a command."""
    return re.sub(r"[^a-z0-9]+", "-", title.lower()).strip("-")


class Place:
    """Where everything goes in the folder of a game: `starter`, `game` with the program and its files, `lib` with SDL, `licenses`,
    and on a Mac `contents` of the app."""

    def __init__(self, out, title):
        if not re.fullmatch(r"[A-Za-z0-9][\w .,!&()-]*", title):
            sys.exit(f"make_folder: {title!r} has characters that a folder or the starter cannot hold")
        self.title, self.command = title, plain_name(title)
        self.folder = Path(out) / f"{self.command}-{'macos' if MAC else 'linux'}-{platform.machine()}"
        self.licenses = self.folder / "licenses"
        if MAC:
            self.contents = self.folder / f"{title}.app/Contents"
            self.starter, self.game, self.lib = self.contents / f"MacOS/{title}", self.contents / "Resources/game", self.contents / "Frameworks"
        else:
            self.contents = None
            self.starter, self.game, self.lib = self.folder / self.command, self.folder / "game", self.folder / "lib"

    def clear(self):
        if self.folder.exists():
            shutil.rmtree(self.folder)
        self.folder.mkdir(parents=True)


def copy(source, target, runs=False):
    """A copy that everybody may read, and run if it `runs`. A file system that can share the blocks takes no second copy of them."""
    target = Path(target)
    target.parent.mkdir(parents=True, exist_ok=True)
    subprocess.run(["cp", *(["-cL"] if MAC else ["--reflink=auto", "-L"]), str(source), str(target)], check=True)
    target.chmod(0o755 if runs else 0o644)


def script(path, text):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text)
    path.chmod(0o755)


def starter(title, game, program, words="", variable=None, saves=None):
    """The text of the script that starts the game. `game` leads from the starter to the folder it runs in, and `program` from there to
    the program, which gets `words` before the player's own. `variable` tells it where to keep what a player makes, `saves` unless the
    player names another place there: a word for the shell, such as $HOME/.local/share/two-dice."""
    settings = f"{variable}=\"${{{variable}:-{saves}}}\"\nexport {variable}\n" if variable else ""
    note = f" What a player makes goes to {saves}, or to {variable}." if variable else ""
    return STARTER.format(title=title, note=note, settings=settings, game=game, program=program, words=f" {words}" if words else "")


def seal(file):
    """Sign without a name. An Apple chip starts nothing without a seal, and any change breaks the one that the linker gave."""
    ran("codesign", "--force", "--sign", "-", file)


def join_sdl(program, sdl):
    """Point a Mac's program at the SDL beside it, and seal both again. Both have to lie in the app already."""
    named = re.search(r"^\s*(\S*libSDL3\S*) \(", ran("otool", "-L", program), re.M)
    if not named:
        sys.exit(f"make_folder: no SDL in {program}")
    beside = "@executable_path/" + os.path.relpath(sdl, Path(program).parent)
    ran("install_name_tool", "-change", named[1], beside, program)
    ran("install_name_tool", "-id", beside, sdl)
    for file in (sdl, program):
        seal(file)


def least_macos(*files):
    """The oldest macOS that all of these run on."""
    found = [re.search(r"minos ([\d.]+)", ran("otool", "-l", file)) for file in files]
    return ".".join(map(str, max(tuple(map(int, one[1].split("."))) for one in found)))


def newest_libc(*files):
    """The oldest glibc that can run these."""
    needed = {tuple(map(int, v.split("."))) for file in files for v in re.findall(r"GLIBC_([\d.]+)", ran("objdump", "-T", file))}
    return ".".join(map(str, max(needed)))


def blood_notices(workspace="."):
    """Where the toolchain that a workspace pins keeps its notices, by the names they get in the game's folder."""
    version = subprocess.run(["blood", "--version"], cwd=workspace, check=True, capture_output=True, text=True).stdout.split()[1]
    for folder in (Path.home() / f".blood/toolchains/v{version}", Path(os.path.realpath(shutil.which("blood"))).parent):
        if all((folder / name).is_file() for name in BLOOD_NOTICES):
            return {there: folder / name for name, there in BLOOD_NOTICES.items()}
    sys.exit(f"make_folder: Blood {version} is installed without {', '.join(BLOOD_NOTICES)}. A game has to ship them")


def frugal(sdl=None):
    """The environment for running the game's program while the folder is made: with the starter's memory settings, and on a Mac with
    the folder of an SDL that the program finds nowhere else until it lies in the app."""
    env = {**os.environ, "MALLOC_ARENA_MAX": "1", "MallocLargeCache": "0"}
    if MAC and sdl:
        env["DYLD_FALLBACK_LIBRARY_PATH"] = str(Path(sdl).parent)
    return env


def finish(place, program, sdl, sdl_license=None, words="", variable=None, saves=None, version="1", identifier=None, also=(), asks=None, workspace="."):
    """Add what makes the folder start: SDL, the starter, the notices and on a Mac the app's own list. The program and its files are in
    `place.game` already, the program under the name `program`. `also` are other programs there that must run on the same systems, and
    `asks` the sentences that macOS shows when the app wants something, such as {"NSMicrophoneUsageDescription": ...}. `workspace` is
    the one that the program was built in. Returns the oldest macOS or glibc that it starts on."""
    beside = place.lib / Path(sdl).name
    copy(sdl, beside)
    copy(NOTICES, place.licenses / NOTICES.name)
    for name, there in blood_notices(workspace).items():
        copy(there, place.licenses / name)
    if sdl_license:
        copy(sdl_license, place.licenses / "LICENSE-SDL.txt")
    own = place.game / program
    own.chmod(0o755)
    script(place.starter, starter(place.title, os.path.relpath(place.game, place.starter.parent), program, words, variable, saves))
    if not MAC:
        return newest_libc(own, beside, *also)
    join_sdl(own, beside)
    least = least_macos(own, beside, *also)
    about = {"CFBundleName": place.title, "CFBundleExecutable": place.title, "CFBundleIdentifier": identifier or f"local.{place.command}",
             "CFBundlePackageType": "APPL", "CFBundleShortVersionString": version, "LSMinimumSystemVersion": least, "NSHighResolutionCapable": True}
    (place.contents / "Info.plist").write_bytes(plistlib.dumps({**about, **(asks or {})}, sort_keys=False))
    return least


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--name", required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--program", type=Path, required=True)
    parser.add_argument("--files", type=Path, required=True)
    parser.add_argument("--sdl", type=Path, required=True)
    parser.add_argument("--sdl-license", type=Path)
    parser.add_argument("--words", default="", help="what the program gets before the player's own words")
    parser.add_argument("--saves-in", metavar="VARIABLE", help="the variable that tells the program where to keep what a player makes")
    parser.add_argument("--version", default="1")
    options = parser.parse_args()
    place = Place(options.out, options.name)
    files = json.loads(options.files.read_text())
    place.clear()
    for name, there in files.items():
        if Path(name).is_absolute() or ".." in Path(name).parts:
            sys.exit(f"make_folder: {name} does not lie in the game's folder")
        copy(there, place.game / name)
    # Two folders down, which is where older_system.py's compiler expects it.
    program = f"target/{options.program.name}"
    copy(options.program, place.game / program, runs=True)
    saves = f"$HOME/Library/Application Support/{options.name}" if MAC else f"${{XDG_DATA_HOME:-$HOME/.local/share}}/{place.command}"
    least = finish(place, program, options.sdl, options.sdl_license, options.words, options.saves_in, saves, options.version)
    size = sum(path.stat().st_size for path in place.folder.rglob("*") if path.is_file())
    print(json.dumps({"folder": str(place.folder), "files": len(files), "bytes": size, "macos" if MAC else "glibc": least}))


if __name__ == "__main__":
    main()

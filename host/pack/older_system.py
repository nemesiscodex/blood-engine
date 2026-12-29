"""What a game is built against, so that it starts on systems older than the one it is built on, with its own SDL.

    python3 older_system.py FOLDER      fetch and build it once, in FOLDER, and print the compiler to name in BLOOD_CC

SDL is built from its own source, pinned by its hash. On Linux everything links against Steam's runtime 3, sniper, with glibc 2.31:
SteamOS, Debian 11, Ubuntu 20.04 and what came after them. On a Mac it is built for macOS 15.0. The compiler stays this machine's,
because Blood needs a newer clang than the runtime has. `cc` in FOLDER is that clang with the older system in place of this one.

It needs a network the first time, 800 MB, and podman or docker on Linux. Nothing of this is in this repository.
"""
import hashlib
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile
import urllib.request

MAC = platform.system() == "Darwin"
LEAST_MACOS = "15.0"
SDL = "3.4.22"
SDL_SOURCE = f"https://github.com/libsdl-org/SDL/releases/download/release-{SDL}/SDL3-{SDL}.tar.gz"
SDL_SHA256 = "60311d7eb782ba4db8dcf29c01c25e04071973a464a31dd96016dcdbe3ec9427"
SDL_FLAGS = ["-DCMAKE_BUILD_TYPE=Release", "-DSDL_TESTS=OFF", "-DSDL_EXAMPLES=OFF", "-DSDL_STATIC=OFF", "-DSDL_TEST_LIBRARY=OFF"]
# The image by its content, so that a later one cannot change the build.
IMAGE = "registry.gitlab.steamos.cloud/steamrt/sniper/sdk@sha256:ee829e4437aa6470b1c094ce52b99f4723ac4b32ccd0c8e13e8750a9949d728c"
LIBRARIES = "usr/lib/x86_64-linux-gnu"
# What a link asks for. Links are followed, so each name is a whole file.
WANTED = ["usr/lib/gcc/x86_64-linux-gnu/10", "lib64/ld-linux-x86-64.so.2",
          *(f"{LIBRARIES}/{name}" for name in ("crt1.o", "Scrt1.o", "crti.o", "crtn.o", "libc.so", "libc_nonshared.a", "libm.so", "libdl.so",
                                               "libpthread.so", "librt.so", "libutil.so", "libmvec.so")),
          *(f"lib/x86_64-linux-gnu/{name}" for name in ("libc.so.6", "libm.so.6", "libmvec.so.1", "libdl.so.2", "libpthread.so.0", "librt.so.1",
                                                        "libutil.so.1", "libgcc_s.so.1"))]
MADE_FROM = f"{SDL_SHA256} {LEAST_MACOS if MAC else IMAGE} 2"


def sdl_library(root):
    """The library that goes along with the game."""
    return Path(root).resolve() / ("usr/lib/libSDL3.0.dylib" if MAC else f"{LIBRARIES}/libSDL3.so.0")


def sdl_license(root):
    return Path(root).resolve() / "LICENSE-SDL.txt"


def run(*command, **options):
    # Only the result goes to standard output.
    subprocess.run([str(word) for word in command], check=True, stdout=options.pop("stdout", sys.stderr), **options)


def container():
    tool = shutil.which("podman") or shutil.which("docker")
    if not tool:
        sys.exit("older_system: podman or docker is needed once, for Steam's runtime")
    # Files made in it belong to whoever builds.
    return [tool, "run", "--rm", "--network=none", *(["--userns=keep-id"] if "podman" in tool else ["--user", f"{os.getuid()}:{os.getgid()}"])]


def sdl_source(folder):
    archive = folder / "sdl.tar.gz"
    print(f"Fetching SDL {SDL}", file=sys.stderr)
    with urllib.request.urlopen(SDL_SOURCE, timeout=120) as page:
        archive.write_bytes(page.read())
    found = hashlib.sha256(archive.read_bytes()).hexdigest()
    if found != SDL_SHA256:
        sys.exit(f"older_system: SDL's source has the hash {found}, not the pinned one")
    run("tar", "-C", folder, "-xzf", archive)
    return folder / f"SDL3-{SDL}"


def build_sdl(folder):
    source, out = sdl_source(folder), folder / "out"
    if MAC:
        # The wheel, so that a Mac without cmake needs nothing installed.
        cmake = ["cmake"] if shutil.which("cmake") else ["uvx", "cmake"]
        run(*cmake, "-S", source, "-B", folder / "build", *SDL_FLAGS, f"-DCMAKE_OSX_DEPLOYMENT_TARGET={LEAST_MACOS}", f"-DCMAKE_INSTALL_PREFIX={out}")
        run(*cmake, "--build", folder / "build", "-j", "4")
        run(*cmake, "--install", folder / "build")
    else:
        steps = f"cmake -S /sdl/{source.name} -B /sdl/build {' '.join(SDL_FLAGS)} -DCMAKE_INSTALL_PREFIX=/sdl/out && cmake --build /sdl/build -j 4 && cmake --install /sdl/build --strip"
        run(*container(), "-v", f"{folder}:/sdl", IMAGE, "sh", "-c", steps)
    return out


def fetch(root):
    """Everything that is slow to get, made once."""
    root = Path(root).resolve()
    stamp, library = root / "made-from", sdl_library(root)
    if stamp.is_file() and stamp.read_text() == MADE_FROM:
        return
    # Everything in the folder goes, so it has to be one that this made.
    begun = root / "older-system"
    if root.exists() and any(root.iterdir()) and not (stamp.is_file() or begun.is_file()):
        sys.exit(f"older_system: {root} holds something else")
    shutil.rmtree(root, ignore_errors=True)
    root.mkdir(parents=True)
    begun.touch()
    if not MAC:
        packed = subprocess.Popen([*container(), IMAGE, "tar", "-C", "/", "-chf", "-", *WANTED], stdout=subprocess.PIPE)
        run("tar", "-C", root, "-xf", "-", stdin=packed.stdout)
        if packed.wait():
            sys.exit("older_system: Steam's runtime no longer has all the files a build needs")
    with tempfile.TemporaryDirectory(prefix="older-system-") as folder:
        out = build_sdl(Path(folder))
        library.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy(out / "lib" / library.name, library)
        # The name a link asks for.
        shutil.copy(library, library.with_name("libSDL3.dylib" if MAC else "libSDL3.so"))
        shutil.copy(Path(folder) / f"SDL3-{SDL}/LICENSE.txt", sdl_license(root))
    stamp.write_text(MADE_FROM)


def compiler(root, lib="../../lib"):
    """What to name in BLOOD_CC. `lib` leads from the folder of the finished program to the one with its SDL, on Linux. On a Mac
    make_folder.py says that later."""
    fetch(root)
    root = Path(root).resolve()
    if MAC:
        lines = f'exec clang -L"{sdl_library(root).parent}" "$@"'
    else:
        # Blood lets C sources read only this system's own headers, so just the link sees the older one. It is the call that
        # starts with a list of files. A function that is not there yet stops it. Packed relocations need glibc 2.36.
        lines = f"""case "$1" in @*) ;; *) exec clang "$@" ;; esac
for word; do
    shift
    [ "$word" = -Wl,-z,pack-relative-relocs ] || set -- "$@" "$word"
done
exec clang --sysroot="{root}" --gcc-toolchain="{root}/usr" -Wl,-rpath,'$ORIGIN/{lib}' "$@\""""
    script = root / "cc"
    script.write_text(f"#!/bin/sh\n{lines}\n")
    script.chmod(0o755)
    return script


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    print(compiler(sys.argv[1]))

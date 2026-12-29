"""Note which files a build step opens, for build_store.py, which keeps a result only when its inputs were all named.

Python imports this by itself when this folder is on PYTHONPATH, in the step and in every Python it starts. It writes one
JSON line per event to $BUILD_WITNESS, in the order they happen across those processes: what was opened to read or to write,
renamed or listed, what other program was started, and which Python and packages did the work.
"""
import os
import sys


def watch(log):
    import json

    out = os.open(log, os.O_WRONLY | os.O_APPEND | os.O_CREAT | getattr(os, "O_CLOEXEC", 0), 0o600)
    writes = os.O_WRONLY | os.O_RDWR | os.O_CREAT | os.O_TRUNC | os.O_APPEND
    seen = set()

    def note(*event):
        if event not in seen:
            seen.add(event)
            os.write(out, (json.dumps(event) + "\n").encode())

    def whole(path):
        return os.path.abspath(os.fsdecode(path))

    def hook(event, args):
        if event == "open":
            path, mode, flags = args
            if isinstance(path, int) or path is None or flags & getattr(os, "O_DIRECTORY", 0):
                return
            # shutil.rmtree opens each folder it clears, by a name that means nothing without the folder above.
            by = sys._getframe().f_back
            if by and by.f_code.co_name.startswith("_rmtree") and by.f_code.co_filename.endswith("shutil.py"):
                return
            # With O_EXCL there was no such file before.
            if not flags & writes or flags & os.O_RDWR and not flags & (os.O_TRUNC | os.O_EXCL):
                note("read", whole(path))
            if flags & writes:
                note("write", whole(path))
        elif event in ("os.rename", "os.link", "os.symlink"):
            note("move", whole(args[0]), whole(args[1]))
        elif event == "os.mkdir":
            note("folder", whole(args[0]))
        elif event in ("os.listdir", "os.scandir"):
            if not isinstance(args[0], int):
                note("list", whole(args[0] or "."))
        elif event == "subprocess.Popen":
            words = args[1]
            note("run", os.fsdecode(args[0] or (words if isinstance(words, (str, bytes)) else words[0])))
        elif event in ("os.system", "os.posix_spawn", "os.exec", "socket.connect"):
            note("run", event)

    from importlib import metadata

    packages = sorted({f"{one.metadata['Name']}=={one.version}" for one in metadata.distributions()})
    note("python", sys.version, *packages)
    note("paths", *(whole(p) for p in {sys.prefix, sys.base_prefix, os.path.realpath(sys.base_prefix), *sys.path} if p))
    sys.addaudithook(hook)


if os.environ.get("BUILD_WITNESS"):
    here = os.path.dirname(os.path.abspath(__file__))
    sys.path[:] = [p for p in sys.path if os.path.abspath(p) != here]
    # A Python may bring a sitecustomize of its own, as Homebrew's does. It still gets its turn.
    this = sys.modules.pop("sitecustomize")
    try:
        import sitecustomize  # noqa: F401
    except ImportError:
        pass
    sys.modules.setdefault("sitecustomize", this)
    watch(os.environ["BUILD_WITNESS"])

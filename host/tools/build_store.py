"""Share the finished steps of a build between every checkout of one user on this machine.

A step is one command. Its key is a hash of its name, the command, the versions of the tools that run it, and the path and
the contents of every file it reads. Under that key the store keeps the files it wrote. A checkout that needs the same step
gets those files, byte for byte, instead of running it. Of two that need it at once, one runs it and the other waits. Run
these in the root of the checkout.

    python3 build_store.py run NAME [options] -- COMMAND     put the step's files in place, or run it and keep them. The
                                                             command is one that runs python3
        --reads FILE...     what it reads. A name with a * stands for every file it matches
        --reads-of STAMP    the same, from a file: every line of it that is a hash of `git hash-object` and a name. Its
                            other lines count as they stand
        --writes FILE...    what it writes, under target/. Files left there by an older run go
        --parts FILE...     lists it writes of further files, each named by what it holds, as `digest` here names it
        --lister COMMAND    what prints the files that such lists name, one a line. It gets the lists as arguments
        --pinned DIR...     folders whose files the step itself checks against a hash in what it reads
        --tools PROGRAM...  other programs it starts
        --besides NAME...   files it opens and folders it lists that have no part in what it writes
        --own-mark          a mark in its file tells the step whether that still fits, so without a store it is left there
        --anywhere          count neither the machine nor its tools: every machine must have the same result. See `from`
    python3 build_store.py shader OUT.spv [--metal FLAG...] -- glslc ARGUMENTS...    the same for one shader. glslc names the
                                                             files. With --metal, spirv-cross writes OUT.metal too
    python3 build_store.py sounds LIST                       decode many sounds with ffmpeg to 48 kHz s16le. A line of LIST is
                                                             the hash of an original, how many channels to keep, the
                                                             original and the file to write
    python3 build_store.py from [HOST:STORE|off]             where this machine takes what must be the same everywhere
    python3 build_store.py report                            what the store holds
    python3 build_store.py trim [GIGABYTES]                  drop what was used longest ago

It is in $BUILD_STORE, or build-store in ~/.cache. BUILD_STORE=off builds without it. It stays under $BUILD_STORE_GB, 30 if unset.
target/steps.log says what each step took and whether it was made or kept.

Some results differ a little from machine to machine, and others are built on them, so all must use those of one machine.
The others say once which that is, with `from`, or each time with BUILD_STORE_FROM. Then such a step never runs there. If the
one machine does not have its result either, the build stops. BUILD_STORE_FROM=off makes it all the same, for this checkout.

A wrong file is worse than a slow build, so a result is kept only when the step's inputs were named in full. Every Python in
it notes what it opens (witness/sitecustomize.py). When it read a file that was not named, wrote one that was not named,
started an unnamed program, or an input changed under it, the build goes on and says so, and the store keeps nothing. With
BUILD_STORE_STRICT=1 it stops there. What a program that is not Python reads cannot be seen, so name that with care. Files
are checked against their hash on the way out. A damaged one counts as missing.
"""
# Python, because this starts the steps of a build, and because Python itself can tell which files a step in Python opens.
import argparse
import contextlib
import ctypes
import fcntl
import glob
import hashlib
import json
import os
import platform
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

# Raise this when a change here would give an old key another meaning.
FORMAT = 1
HERE = Path(__file__).resolve().parent
WITNESS = HERE / "witness"
# What the system and the tools bring along. Their versions are in the key.
SYSTEM = ("/usr/", "/etc/", "/proc/", "/sys/", "/dev/", "/lib/", "/lib64/", "/bin/", "/System/", "/Library/", "/private/etc/", "/private/var/db/",
          "/opt/homebrew/")
FRESH = 600         # seconds a look at the tools' versions holds. A step that runs is checked against them again
ROOM = .9           # how much of a full store stays, so that not every step after that has to clear it again
WORKERS = 8
CHANGED = "Its Python or a package was updated since the store last asked"


def say(text):
    print(f"store: {text}", file=sys.stderr)


def digest(path):
    """The name of a file by what it holds."""
    made = hashlib.blake2b(digest_size=16)
    with open(path, "rb") as file:
        while chunk := file.read(1 << 20):
            made.update(chunk)
    return made.hexdigest()


def digests(paths):
    with ThreadPoolExecutor(WORKERS) as pool:
        return list(pool.map(digest, paths))


def clone(source, target):
    """Copy a file, sharing its disk blocks where the file system can. Never a hard link: a later write would reach the store."""
    if sys.platform == "darwin":
        if ctypes.CDLL(None, use_errno=True).clonefile(os.fsencode(source), os.fsencode(target), 0) == 0:
            os.chmod(target, 0o644)
            return
    elif sys.platform == "linux":
        with open(source, "rb") as old, open(target, "wb") as new:
            try:
                fcntl.ioctl(new.fileno(), 0x40049409, old.fileno())     # FICLONE
                return
            except OSError:
                pass
    shutil.copyfile(source, target)


def replace(target, text):
    """Write a small file in one go."""
    pending = target.with_name(f"{target.name}.{os.getpid()}.tmp")
    pending.write_text(text)
    pending.replace(target)


class Store:
    """
    entries/KEY.json    a step's name, its inputs, and its files by path, name, size and mode. Its clock says when it was last used
    blobs/NAME          each file once, named by what it holds
    locks/KEY           held by the process that runs the step, and by nothing else, so it goes when that dies
    gate, users         everyone who reads or adds holds `users` together. Whoever deletes holds it alone. `gate` keeps
                        newcomers from passing a waiting one
    """

    def __init__(self, root, limit):
        self.source = Path(root) / "from"
        self.root = Path(root) / f"v{FORMAT}"
        self.limit = limit
        self.entries, self.blobs, self.locks, self.tools = (self.root / name for name in ("entries", "blobs", "locks", "tools"))
        for folder in (self.entries, self.blobs, self.locks, self.tools):
            folder.mkdir(parents=True, exist_ok=True)

    @contextlib.contextmanager
    def held(self, alone=False):
        with open(self.root / "gate", "a") as gate, open(self.root / "users", "a") as users:
            fcntl.flock(gate, fcntl.LOCK_EX)
            fcntl.flock(users, fcntl.LOCK_EX if alone else fcntl.LOCK_SH)
            if not alone:
                fcntl.flock(gate, fcntl.LOCK_UN)
            yield

    @contextlib.contextmanager
    def only_one(self, key, what, quiet=False):
        """Wait until nobody else runs this step."""
        path = self.locks / key
        while True:
            file = open(path, "a")
            try:
                fcntl.flock(file, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                if not quiet:
                    say(f"another checkout is making {what}, waiting for it")
                fcntl.flock(file, fcntl.LOCK_EX)
            # The one before us took its lock away with it. Then this is a lock on nothing.
            try:
                if os.path.samestat(os.fstat(file.fileno()), os.stat(path)):
                    break
            except FileNotFoundError:
                pass
            file.close()
        try:
            yield
        finally:
            path.unlink(missing_ok=True)
            file.close()

    def elsewhere(self):
        """The store of the machine whose results count for steps that must be the same everywhere, or None if that is this one."""
        with contextlib.suppress(FileNotFoundError):
            named = os.environ.get("BUILD_STORE_FROM") or self.source.read_text().strip()
            return None if named == "off" else named

    def get(self, key, borrowed=False):
        """Put a step's files in place and return their paths, or None when the store does not have every one of them whole.
        With `borrowed`, only what came from another machine will do."""
        entry = self.entries / f"{key}.json"
        with self.held():
            try:
                known = json.loads(entry.read_text())
                files = known["files"]
                if borrowed and known["how"] != "borrowed":
                    return None
                os.utime(entry)
            except (OSError, ValueError, KeyError):
                return None

            def place(file):
                path, name, size, mode = file
                target = Path(path)
                if target.is_file() and not target.is_symlink() and target.stat().st_size == size and digest(target) == name:
                    os.chmod(target, mode)
                    return True
                target.parent.mkdir(parents=True, exist_ok=True)
                pending = target.with_name(f"{target.name}.{os.getpid()}.store")
                try:
                    clone(self.blobs / name, pending)
                    if digest(pending) == name:
                        os.chmod(pending, mode)
                        pending.replace(target)
                        return True
                    say(f"{name} is damaged, making it again")
                    (self.blobs / name).unlink(missing_ok=True)
                except FileNotFoundError:
                    pass
                finally:
                    pending.unlink(missing_ok=True)
                return False

            with ThreadPoolExecutor(WORKERS) as pool:
                whole = all(list(pool.map(place, files)))
            if not whole:
                entry.unlink(missing_ok=True)
                return None
        return [file[0] for file in files]

    def borrow(self, key, source):
        """Copy one entry and its files from the store of another machine, as rsync names it. Their hashes are checked by get()."""
        source = f"{source.rstrip('/')}/v{FORMAT}"
        with tempfile.TemporaryDirectory(prefix="new-", dir=self.root) as work:
            asked = subprocess.run(["rsync", "-q", f"{source}/entries/{key}.json", work], capture_output=True, text=True)
            if asked.returncode:
                # 23 is a file that is not there.
                if asked.returncode != 23:
                    say(asked.stderr.strip())
                return False
            entry = Path(work) / f"{key}.json"
            known = json.loads(entry.read_text())
            files = known["files"]
            entry.write_text(json.dumps({**known, "how": "borrowed"}))
            if not all(path.startswith("target/") and ".." not in path and re.fullmatch("[0-9a-f]{32}", name) for path, name, _, _ in files):
                raise SystemExit(f"{source} holds an entry with odd names: {key}")
            blobs = Path(work) / "blobs"
            want = sorted({name for _, name, _, _ in files})
            if subprocess.run(["rsync", "-a", *(f"--include={name}" for name in want), "--exclude=*", f"{source}/blobs/", str(blobs)]).returncode:
                return False
            with self.held():
                for name in want:
                    if not (blobs / name).is_file():
                        return False
                    os.chmod(blobs / name, 0o444)
                    (blobs / name).replace(self.blobs / name)
                entry.replace(self.entries / entry.name)
        return True

    def put(self, key, name, lines, paths, how="made"):
        paths = sorted(set(map(str, paths)))
        files = [(path, made, os.path.getsize(path), os.stat(path).st_mode & 0o777) for path, made in zip(paths, digests(paths))]
        size = sum({made: size for _, made, size, _ in files}.values())
        if size > self.limit * ROOM:
            say(f"{name} is too large for the store and was not kept")
            return
        with self.held(), tempfile.TemporaryDirectory(prefix="new-", dir=self.root) as work:
            for path, made, length, _ in files:
                blob = self.blobs / made
                if not (blob.is_file() and blob.stat().st_size == length):
                    pending = Path(work) / made
                    clone(path, pending)
                    # The copy counts, not what the file held when it was hashed.
                    if digest(pending) != made:
                        say(f"{name} was not kept. {path} changed while it was read")
                        return
                    os.chmod(pending, 0o444)
                    pending.replace(blob)
            pending = Path(work) / "entry"
            pending.write_text(json.dumps({"step": name, "how": how, "inputs": lines, "files": files}))
            pending.replace(self.entries / f"{key}.json")
        self.trim(self.limit)

    def size(self):
        return sum(blob.stat().st_size for blob in os.scandir(self.blobs))

    def trim(self, limit):
        """Drop the entries used longest ago until the rest fit, and every file that none of the rest names."""
        if self.size() <= limit:
            return
        with self.held(alone=True):
            kept, total = {}, 0
            room = limit * ROOM
            for entry in sorted(self.entries.glob("*.json"), key=lambda path: path.stat().st_mtime_ns, reverse=True):
                try:
                    files = json.loads(entry.read_text())["files"]
                except (ValueError, KeyError):
                    entry.unlink()
                    continue
                new = {name: size for _, name, size, _ in files if name not in kept}
                if total + sum(new.values()) > room:
                    # Nothing older stays either, however small, or the oldest little things would live for ever.
                    room = 0
                    entry.unlink()
                    continue
                kept.update(new)
                total += sum(new.values())
            for blob in self.blobs.iterdir():
                if blob.name not in kept:
                    blob.unlink()
            # Nobody else holds the store, so these are from processes that died.
            for left in self.root.glob("new-*"):
                shutil.rmtree(left, ignore_errors=True)

    @staticmethod
    def start(command):
        """The part of a command that starts Python."""
        return command[:1 + max(i for i, word in enumerate(command) if os.path.basename(word).startswith("python3"))]

    def asked(self, command):
        """Where the answer of python() is kept for a while."""
        asked = json.dumps([self.start(command), *map(os.environ.get, ("PATH", "VIRTUAL_ENV", "UV_EXCLUDE_NEWER"))])
        return self.tools / hashlib.blake2b(asked.encode(), digest_size=16).hexdigest()

    def python(self, command):
        """Which Python and packages a command such as `uv run --with numpy python3 bake.py` runs on."""
        start, kept = self.start(command), self.asked(command)
        with contextlib.suppress(OSError, ValueError):
            if 0 <= time.time() - kept.stat().st_mtime < FRESH:
                return json.loads(kept.read_text())
        with tempfile.TemporaryDirectory() as work:
            log = Path(work) / "log"
            subprocess.run([*start, "-c", ""], env=witnessed(log), check=True)
            # uv may start a Python of its own first, to ask it for its version. The command's comes last.
            found = [event[1:] for event in events(log) if event[0] == "python"][-1]
        replace(kept, json.dumps(found))
        return found


def opened():
    """The store this machine's checkouts share, or None when it is turned off."""
    where = os.environ.get("BUILD_STORE") or Path.home() / ".cache" / "build-store"
    if where == "off":
        return None
    return Store(Path(where).expanduser(), float(os.environ.get("BUILD_STORE_GB") or 30) * 1e9)


def witnessed(log):
    # No .pyc files either: the next step would read those, not the scripts its inputs name.
    path = os.pathsep.join(filter(None, [str(WITNESS), os.environ.get("PYTHONPATH")]))
    return dict(os.environ, PYTHONPATH=path, BUILD_WITNESS=str(log), PYTHONDONTWRITEBYTECODE="1")


def events(log):
    return [json.loads(line) for line in Path(log).read_text().splitlines()]


def program(name):
    """What a tool says of itself, and what it is."""
    path = shutil.which(name)
    if not path:
        raise SystemExit(f"Install {name}")
    said = subprocess.run([path, "-version" if os.path.basename(name) == "ffmpeg" else "--version"], capture_output=True, text=True)
    return [os.path.basename(name), digest(os.path.realpath(path)), said.stdout]


def expand(names):
    """The files behind names and patterns, in order, each once."""
    found = {}
    for name in names:
        found.update(dict.fromkeys(sorted(filter(os.path.isfile, glob.glob(name))) if "*" in name else [name]))
    return list(found)


def objections(log, python, reads, writes, pinned, tools, besides=()):
    """Why the result of a step must not be kept: everything it did that its inputs do not account for."""
    base = os.getcwd()
    # A Mac's folder for temporary files has two names, /var/... and /private/var/..., and a program may use either.
    passing = tuple(there(tempfile.gettempdir()) + "/" for there in (os.path.abspath, os.path.realpath))
    whole = {os.path.abspath(name) for name in reads}
    known = {os.path.abspath(name) for name in writes}
    pins = tuple(os.path.abspath(name) + "/" for name in pinned)
    idle = {os.path.abspath(name) for name in besides}
    listable = {os.path.dirname(path) for path in whole} | idle
    happened = events(log)
    if not any(event[0] == "python" for event in happened):
        return ["Nothing noted what it read"]
    around = SYSTEM + tuple(p.rstrip("/") + "/" for event in happened if event[0] == "paths" for p in event[1:] if not (base + "/").startswith(p.rstrip("/") + "/") and p != base)
    # Folders that the step itself made among the temporary ones. All in them is its own.
    made = tuple(event[1] + "/" for event in happened if event[0] == "folder" and event[1].startswith(passing) and not (base + "/").startswith(event[1] + "/"))
    why, own = [], set()

    def outside(path):
        return (path.startswith(around) or (path + "/").startswith(made)) and not path.startswith(base + "/")

    for kind, *what in happened:
        path = what[0]
        # Python asks for the compiled file before the script. It is never there. See run().
        path = re.sub(r"/__pycache__/([^/]+)\.[\w-]+\.pyc$", r"/\1.py", path)
        if kind == "python" and what != python:
            why.append(CHANGED)
        # Its own outputs were cleared away, so there it finds nothing or what it wrote itself. A file it asks for that is not
        # there counts too: another checkout may have it.
        elif kind == "read" and path not in own | whole | known | idle and not path.startswith(pins) and not outside(path) and not os.path.isdir(path):
            why.append(f"It read {os.path.relpath(path, base)}, which its inputs do not name")
        elif kind == "write":
            own.add(path)
        elif kind == "move":
            own.add(what[1])
        elif kind == "list" and path != base and path not in listable and not any((path + "/").startswith(p) for p in (*pins, *around, *made)):
            why.append(f"It listed {os.path.relpath(path, base)}, of which its inputs name nothing")
        elif kind == "run" and os.path.basename(path) not in tools and not (os.path.basename(path).startswith("python") and outside(path)):
            # Another Python takes its notes along.
            why.append(f"It started {path}, which its tools do not name")
    for path in sorted(own - known):
        if os.path.isfile(path) and not outside(path) and not path.startswith(pins):
            why.append(f"It wrote {os.path.relpath(path, base)}, which its outputs do not name")
    return list(dict.fromkeys(why))


def must(command, **options):
    """Run a command, or end as it did."""
    code = subprocess.run(command, **options).returncode
    if code:
        sys.exit(code if code > 0 else 128 - code)


def noted(name, how, began):
    """target/steps.log says where a build's time went."""
    with contextlib.suppress(OSError), open("target/steps.log", "a") as log:
        log.write(f"{time.time() - began:8.2f}  {how:6}  {name}\n")


def keep(store, name, lines, make, quiet=False, anywhere=False):
    """Get a step's files from the store. Or call make, which returns their paths, why they must not be kept if so, and how
    it came by them if it did not make them."""
    began = time.time()
    lines = [f"step {name}", "anywhere" if anywhere else f"on {sys.platform} {platform.machine()}", *lines]
    key = hashlib.blake2b(json.dumps(lines).encode(), digest_size=16).hexdigest()
    source = store.elsewhere() if anywhere else None
    found = store.get(key, bool(source))
    if found is None:
        with store.only_one(key, name, quiet):
            found = store.get(key, bool(source))
            if found is None and source:
                if store.borrow(key, source):
                    found = store.get(key, True)
                if found is None:
                    raise SystemExit(f"store: {source} has no {name} for these inputs, and it must be the same on every machine. Build there "
                                     "from the same commit first. With BUILD_STORE_FROM=off this machine makes its own, which may differ")
            if found is None:
                paths, why, *how = make()
                for reason in why:
                    say(f"{name} was not kept. {reason}")
                if why and os.environ.get("BUILD_STORE_STRICT"):
                    raise SystemExit(1)
                if not why:
                    store.put(key, name, lines, paths, *how)
                noted(name, *(how or ["made"]), began)
                return paths
    noted(name, "kept", began)
    if not quiet:
        say(f"{name} from the store")
    return found


def run(args, command):
    """One step of a build."""
    if any(not name.startswith("target/") or ".." in name for name in (*args.writes, *args.parts)):
        raise SystemExit("A step writes under target/ only")
    if args.parts and not args.lister:
        raise SystemExit("--parts needs a --lister")

    def clear():
        # What an older run left behind is no result of this one.
        for old in expand([*args.writes, *args.parts]):
            Path(old).unlink(missing_ok=True)

    store = opened()
    if store is None:
        began = time.time()
        if not args.own_mark:
            clear()
        must(command)
        noted(args.name, "made", began)
        return
    patterns, said = list(args.reads), []
    for stamp in args.reads_of:
        for line in Path(stamp).read_text().splitlines():
            named = re.fullmatch(r"[0-9a-f]{40} (.+)", line)
            (patterns if named else said).append(named[1] if named else line)
    python = store.python(command)
    reads = expand(patterns)
    before = digests(reads)
    lines = [f"run {json.dumps(command)}", *([] if args.anywhere else [f"python {json.dumps(python)}"]), *(f"mark {line}" for line in said), *(f"tool {json.dumps(program(name))}" for name in args.tools if not args.anywhere),
             f"patterns {json.dumps(sorted(set(patterns)))}", f"writes {json.dumps([args.writes, args.parts])}",
             *(f"read {made} {name}" for made, name in sorted(zip(before, reads), key=lambda pair: pair[1]))]

    def named():
        if not args.parts:
            return []
        done = subprocess.run([*shlex.split(args.lister), *args.parts], stdout=subprocess.PIPE, text=True)
        if done.returncode:
            raise SystemExit(f"{args.lister} could not read what {args.name} wrote")
        return done.stdout.splitlines()

    def make():
        clear()
        # Python takes these for the scripts beside them whenever size and second agree.
        shutil.rmtree("__pycache__", ignore_errors=True)
        with tempfile.TemporaryDirectory() as work:
            log = Path(work) / "log"
            log.touch()
            must(command, env=witnessed(log))
            further = named()
            paths = [*expand(args.writes), *args.parts, *further]
            missing = [path for path in paths if not os.path.isfile(path)]
            if missing:
                raise SystemExit(f"{args.name} did not write {missing[0]}")
            why = objections(log, python, reads, paths, args.pinned, args.tools, args.besides)
        # A step may leave such a file that is there already, so one that was damaged before would spread from here.
        why += [f"{path} does not hold what its name says" for path, made in zip(further, digests(further)) if Path(path).stem != made]
        if CHANGED in why:
            # `uv run --with numpy` takes a new release whenever it hears of one. Ask again before the next step.
            store.asked(command).unlink(missing_ok=True)
        if expand(patterns) != reads or digests(reads) != before:
            why.append("Its inputs changed while it ran")
        return paths, why

    found = set(keep(store, args.name, lines, make, anywhere=args.anywhere))
    for old in expand(args.writes):
        if old not in found:
            Path(old).unlink()


def shader(args, command):
    """One shader, by what glslc says it includes. On a Mac with its translation to Metal."""
    out = args.out
    metal = ["spirv-cross", out, "--msl", *args.metal, "--output", str(Path(out).with_suffix(".metal"))] if args.metal else None
    made = [out, *(metal[-1:] if metal else [])]

    def make():
        for words in filter(None, ([*command, "-o", out], metal)):
            must(words)
        return made, []

    store = opened()
    if store is None:
        make()
        return

    def included():
        # In the form of a Makefile's rule: what is made, a colon, and what it is made of.
        rule = subprocess.run([*command, "-M"], check=True, capture_output=True, text=True).stdout
        names = sorted(set(rule.partition(":")[2].replace("\\\n", " ").split()))
        return [f"read {made} {name}" for made, name in zip(digests(names), names)]

    reads = included()

    def checked():
        paths, why = make()
        return paths, why if included() == reads else ["Its inputs changed while it ran"]

    tools = [program(name) for name in ("glslc", *(["spirv-cross"] if metal else []))]
    keep(store, Path(out).name, [f"run {json.dumps([command, metal])}", *(f"tool {json.dumps(tool)}" for tool in tools), *reads], checked, quiet=True)


def sounds(rows):
    """Decode originals to 48 kHz samples. A row is the hash of the original, how many channels to keep, the original and the
    file to write. The hash goes beside that file, so that the next build knows what it was made from."""
    store = opened()
    tool = program("ffmpeg")

    def one(row):
        source, channels, original, target = row.split()
        receipt = f"{target}.sha256"

        def make():
            must(["ffmpeg", "-nostdin", "-v", "error", "-y", "-i", original, "-ac", channels, "-ar", "48000", "-f", "s16le", f"{target}.tmp"])
            if not os.path.getsize(f"{target}.tmp"):
                raise SystemExit(f"Nothing in {original}")
            os.replace(f"{target}.tmp", target)
            return [target], []

        Path(receipt).unlink(missing_ok=True)
        if store is None:
            make()
        else:
            keep(store, "sound", [f"tool {json.dumps(tool)}", f"channels {channels}", f"read {digest(original)} {original}", f"to {target}"], make, quiet=True)
        Path(receipt).write_text(source + "\n")

    with ThreadPoolExecutor(WORKERS) as pool:
        list(pool.map(one, rows))


def report():
    store = opened()
    if store is None:
        print("The store is off")
        return
    with store.held():
        steps = {}
        for entry in store.entries.glob("*.json"):
            value = json.loads(entry.read_text())
            row = steps.setdefault(value["step"], [0, 0, 0])
            row[0] += 1
            row[1] += sum(size for _, _, size, _ in value["files"])
            row[2] = max(row[2], entry.stat().st_mtime)
        for name, (count, size, used) in sorted(steps.items(), key=lambda item: -item[1][1]):
            print(f"{size / 1e6:9.1f} MB  {count:4}  last used {(time.time() - used) / 3600:6.1f} h ago  {name}")
        print(f"{store.size() / 1e9:.2f} of {store.limit / 1e9:.0f} GB in {store.root}")


def main(words):
    if {"-h", "--help"} & set(words[:words.index("--")] if "--" in words else words):
        print(__doc__)
        return
    if words[:1] in (["run"], ["shader"]):
        if "--" not in words:
            sys.exit(__doc__)
        at = words.index("--")
        parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
        if words[0] == "run":
            parser.add_argument("name")
            for option in ("--reads", "--reads-of", "--writes", "--parts", "--pinned", "--tools", "--besides"):
                parser.add_argument(option, nargs="*", action="extend", default=[])
            parser.add_argument("--lister")
            parser.add_argument("--anywhere", action="store_true")
            parser.add_argument("--own-mark", action="store_true")
            run(parser.parse_args(words[1:at]), words[at + 1:])
        else:
            parser.add_argument("out")
            parser.add_argument("--metal", nargs=argparse.REMAINDER, default=[])
            shader(parser.parse_args(words[1:at]), words[at + 1:])
    elif words[:1] == ["sounds"] and len(words) == 2:
        sounds(Path(words[1]).read_text().splitlines())
    elif words[:1] == ["from"] and len(words) < 3:
        store = opened()
        if store and words[1:]:
            replace(store.source, words[1] + "\n")
        print(store and store.elsewhere() or "This machine makes everything itself")
    elif words == ["report"]:
        report()
    elif words[:1] == ["trim"] and len(words) < 3:
        store = opened()
        if store:
            store.trim(float(words[1]) * 1e9 if words[1:] else store.limit)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main(sys.argv[1:])

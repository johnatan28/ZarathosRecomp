"""Setup step: build Ghost Rider for this PC from the player's own disc.

ZarathosLauncher.exe runs it after copying the disc's files (never by hand in a release):

    python prepare.py --data <data>

The translated C++ is the game's code, so a release never carries it: this step makes it here, from the player's copy, with
the recompiler and the compiler in runtime/, checks that it is the code this release was tested with, and compiles it. Output:

    <data>/build/ZarathosRecomp.exe
    <data>/build/prepared.json      written last: RecompLauncher's `done` file
    <data>/logs/prepare.log

It talks to the launcher, which says it in the player's language (launcher/src/montagem.cpp):

    progress <0..1> translate|compile <percent of that part>
    error space <GB> | error blocked <program> | error incomplete <file> | error busy - | error failed <what>

Cost: O(C / j) time for C bytes of generated C++ and j compilers at once, O(C) disk, given back at the end.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import ctypes
import hashlib
import json
import msvcrt
import os
import shutil
import subprocess
import sys
import threading
import time
import traceback
from pathlib import Path

RUNTIME = Path(__file__).resolve().parents[1]
ELF = "SLUS_213.06"
REGISTER = "register_functions.cpp"  # the table of 11,000 functions: long, and nothing in it to optimise
OVERRIDES = "runtime/src/ghostrider_overrides.cpp"  # takes in the jump table fixes, which are game code
BATCH = 64  # generated files per compiler run
JOB_BYTES = 900 * 1024 ** 2  # one compiler at its peak, with some room
WORK_BYTES = 2 * 1024 ** 3  # translated code, objects and the finished program
TRANSLATE, COMPILE = 0.15, 0.80  # shares of the whole step; linking is the rest
FLAGS = 0x08000000 | 0x00004000  # CREATE_NO_WINDOW, BELOW_NORMAL_PRIORITY_CLASS: the PC stays usable meanwhile


class StepError(Exception):
    def __init__(self, code: str, detail: object = "-") -> None:
        super().__init__("%s %s" % (code, detail))


class Out:
    """Lines for the launcher on stdout; the same lines and the compiler's output in prepare.log."""

    def __init__(self, log: Path) -> None:
        sys.stdout.reconfigure(encoding="utf-8", errors="replace", line_buffering=True)
        log.parent.mkdir(parents=True, exist_ok=True)
        self._file = open(log, "w", encoding="utf-8", errors="replace")
        self._lock = threading.Lock()

    def log(self, text: str) -> None:
        with self._lock:
            self._file.write(time.strftime("%H:%M:%S ") + text + "\n")
            self._file.flush()

    def say(self, text: str) -> None:
        self.log(text)
        with self._lock:
            print(text, flush=True)

    def progress(self, whole: float, stage: str, part: float) -> None:
        self.say("progress %.3f %s %d" % (min(max(whole, 0.0), 1.0), stage, min(max(part, 0.0), 1.0) * 100))


def run(out: Out, cmd: list, cwd: Path, what: str) -> None:
    cmd = [str(c) for c in cmd]
    out.log("$ " + subprocess.list2cmdline(cmd))
    try:
        p = subprocess.run(cmd, cwd=cwd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, creationflags=FLAGS)
    except FileNotFoundError:
        raise StepError("incomplete", Path(cmd[0]).name)
    except OSError as e:  # an antivirus or a Windows policy did not let it start
        out.log(repr(e))
        raise StepError("blocked", Path(cmd[0]).name)
    if p.returncode:
        out.log(p.stdout.decode("utf-8", "replace").strip()[-20000:])
        raise StepError("failed", "%s, code %d" % (what, p.returncode))


def digest(gen: Path, fixes: Path) -> dict:
    """What the translation gave: number of files and one SHA-256 over their names, sizes and bytes."""
    files = sorted(p for p in gen.iterdir() if p.is_file()) + [fixes]
    h = hashlib.sha256()
    for p in files:
        b = p.read_bytes()
        h.update(b"%s %d\n" % (p.name.encode(), len(b)))
        h.update(b)
    return {"files": len(files), "sha256": h.hexdigest()}


def translate(out: Out, work: Path, elf: Path, expected: dict) -> None:
    for d in ("re", "game", "generated", "generated_fixes"):
        (work / d).mkdir()
    for f in ("ghostrider.toml", "ghostrider_ghidra_functions.csv"):
        shutil.copy2(RUNTIME / "recompiler" / f, work / "re" / f)
    shutil.copy2(elf, work / "game" / ELF)
    done = threading.Event()

    def watch() -> None:  # the recompiler says nothing on the way: the files it wrote so far are the progress
        while not done.wait(1.0):
            part = min(sum(1 for _ in os.scandir(work / "generated")) / expected["files"], 1.0)
            out.progress(TRANSLATE * part, "translate", part)

    out.progress(0.0, "translate", 0.0)
    t = threading.Thread(target=watch, daemon=True)
    t.start()
    try:
        run(out, [RUNTIME / "recompiler" / "ps2_recomp.exe", "re/ghostrider.toml"], work, "translating")
        run(out, [sys.executable, "-X", "utf8", RUNTIME / "setup" / "fix_jumptables.py", "--generated", "generated", "--elf", "game/" + ELF,
                  "--out", "generated_fixes/jumptable_fixes.inl"], work, "jump tables")
    finally:
        done.set()
        t.join()
    got = digest(work / "generated", work / "generated_fixes" / "jumptable_fixes.inl")
    out.log("translated: %s" % got)
    if got != expected:
        raise StepError("failed", "the translated code is not the one this release was tested with")


def free_memory() -> int:
    class Status(ctypes.Structure):
        _fields_ = [("length", ctypes.c_ulong), ("load", ctypes.c_ulong)] + [(n, ctypes.c_ulonglong) for n in (
            "total", "free", "page_total", "page_free", "virtual_total", "virtual_free", "extended")]

    s = Status(length=ctypes.sizeof(Status))
    return s.free if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(s)) else 4 * 1024 ** 3


def compile_all(out: Out, work: Path, cfg: dict) -> list[str]:
    cc = RUNTIME / "toolchain" / "bin" / "x86_64-w64-mingw32-clang++.exe"
    base = [cc, *cfg["cflags"], "-Igenerated", *("-I" + str(RUNTIME / "sdk" / d) for d in cfg["include_dirs"])]
    shutil.copytree(RUNTIME / "sdk" / "game", work / "runtime" / "src")
    for d in ("batches", "obj"):
        (work / d).mkdir()
    (work / "shared.h").write_text("".join('#include "%s"\n' % h for h in cfg["pch"]), encoding="utf-8")
    run(out, [*base, "-fpch-instantiate-templates", "-x", "c++-header", "shared.h", "-o", "shared.pch"], work, "the shared header")
    pch = ["-include-pch", "shared.pch"]

    # Longest first, so the last compiler does not run alone while the other cores wait.
    tasks = [(OVERRIDES, pch), ("generated/" + REGISTER, ["-O0"])]
    size = {p.name: p.stat().st_size for p in (work / "generated").glob("*.cpp") if p.name != REGISTER}
    names = sorted(size)
    batches = [names[i:i + BATCH] for i in range(0, len(names), BATCH)]
    for i, batch in enumerate(sorted(batches, key=lambda b: -sum(size[n] for n in b))):
        f = "batches/b%03d.cpp" % i
        (work / f).write_text("".join('#include "../generated/%s"\n' % n for n in batch), encoding="utf-8")
        tasks.append((f, pch))

    jobs = max(1, min(os.cpu_count() or 1, free_memory() // JOB_BYTES))
    out.log("%d compiler runs, %d at once" % (len(tasks), jobs))
    lock, count, stop = threading.Lock(), [0], threading.Event()

    def one(task: tuple) -> str:
        src, extra = task
        obj = "obj/%s.o" % Path(src).stem
        if stop.is_set():
            return obj
        try:
            run(out, [*base, *extra, "-c", src, "-o", obj], work, "compiling " + Path(src).name)
        except StepError:
            stop.set()  # the runs still waiting end at once
            raise
        with lock:
            count[0] += 1
            out.progress(TRANSLATE + COMPILE * count[0] / len(tasks), "compile", count[0] / (len(tasks) + 2))
        return obj

    out.progress(TRANSLATE, "compile", 0.0)
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as ex:
        return list(ex.map(one, tasks))


def link(out: Out, work: Path, cfg: dict, objects: list[str]) -> Path:
    cc = RUNTIME / "toolchain" / "bin" / "x86_64-w64-mingw32-clang++.exe"
    lib = RUNTIME / "sdk" / "lib"
    ours = [(lib / f).as_posix() for f in cfg["objects"]]
    libs = [(lib / f).as_posix() if (lib / f).is_file() else f for f in cfg["libs"]]
    (work / "link.rsp").write_text("\n".join('"%s"' % x for x in [*ours, *objects, *libs]), encoding="utf-8")
    run(out, [cc, *cfg["ldflags"], "-o", "game.exe", "@link.rsp"], work, "linking")
    return work / "game.exe"


def patiently(action) -> None:
    """An antivirus may hold a new file for a moment."""
    for wait in (0.2, 0.5, 1, 2, 4, 8, 15):
        try:
            return action()
        except PermissionError:
            time.sleep(wait)
    action()


def prepare(out: Out, data: Path, elf: Path) -> None:
    build, work = data / "build", data / "build" / "work"
    for f in ("build_id.txt", "translated.json", "sdk/build.json"):
        if not (RUNTIME / f).is_file():
            raise StepError("incomplete", f)
    if not elf.is_file():
        raise StepError("incomplete", "game/" + ELF)
    version, build_id = (RUNTIME / "build_id.txt").read_text(encoding="utf-8").split()
    cfg = json.loads((RUNTIME / "sdk" / "build.json").read_text(encoding="utf-8"))
    (build / "prepared.json").unlink(missing_ok=True)  # a build cut short must never look finished
    if work.exists():
        patiently(lambda: shutil.rmtree(work))
    if shutil.disk_usage(data).free < WORK_BYTES:
        raise StepError("space", "%.1f" % (WORK_BYTES / 1e9))
    work.mkdir()
    t0 = time.time()
    translate(out, work, elf, json.loads((RUNTIME / "translated.json").read_text(encoding="utf-8")))
    t1 = time.time()
    objects = compile_all(out, work, cfg)
    t2 = time.time()
    exe = link(out, work, cfg, objects)
    out.log("translated in %.0f s, compiled in %.0f s, linked in %.0f s" % (t1 - t0, t2 - t1, time.time() - t2))

    final = build / "ZarathosRecomp.exe"
    patiently(lambda: os.replace(exe, final))
    marker = {"build_id": build_id, "version": version, "bytes": final.stat().st_size, "built": time.strftime("%Y-%m-%dT%H:%M:%S")}
    (work / "prepared.json").write_text(json.dumps(marker, indent=1), encoding="utf-8")
    os.replace(work / "prepared.json", build / "prepared.json")
    shutil.rmtree(work, ignore_errors=True)
    out.progress(1.0, "compile", 1.0)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", type=Path, required=True)
    ap.add_argument("--elf", type=Path, help="the game's executable; by default <data>/game/" + ELF)
    args = ap.parse_args()
    data = args.data.resolve()
    out = Out(data / "logs" / "prepare.log")
    (data / "build").mkdir(parents=True, exist_ok=True)
    try:
        with open(data / "build" / "lock", "w") as lock:
            try:
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)  # Windows lets go of it when this program ends, however it ends
            except OSError:
                raise StepError("busy")
            prepare(out, data, args.elf or data / "game" / ELF)
        return 0
    except StepError as e:
        out.say("error %s" % e)
    except Exception as e:
        out.log(traceback.format_exc())
        full = isinstance(e, OSError) and e.winerror in (39, 112)  # ERROR_HANDLE_DISK_FULL, ERROR_DISK_FULL
        out.say("error space %.1f" % (WORK_BYTES / 1e9) if full else "error failed %s" % type(e).__name__)
    return 1


if __name__ == "__main__":
    sys.exit(main())

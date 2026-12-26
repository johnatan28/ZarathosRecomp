"""Make the release zip, ZarathosRecomp-v<version>-windows-x64.zip, from what setup/build.py built.

The zip holds no game code and no game files. The player's PC makes the game (setup/prepare.py) with what goes in runtime/:

    recompiler/      ps2_recomp.exe, its configuration and the function map
    toolchain/       the llvm-mingw pieces a C++ build for x86_64 needs
    python/          embedded Python, for prepare.py and fix_jumptables.py
    sdk/             our side of the game, already compiled, and the headers the generated code includes
    translated.json  file count and SHA-256 of the translation this release was tested with; says nothing of the game
    build_id.txt     <version> <mark>; the mark changes when anything the player's build is made of changes

game/ and generated/ are this PC's own (git-ignored): they are read to check the result, never copied. find_leaks stops the
release if a piece of the game, or a path of this PC, is in the package.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import struct
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

import prepare

ROOT = Path(__file__).resolve().parents[1]
TOOLKIT = ROOT / "tools" / "PS2Recomp"
OBJ = "CMakeFiles/ghostcomp.dir/"
TOOLCHAIN_BIN = ("clang.exe", "clang-23.exe", "ld.lld.exe", "lld.exe", "x86_64-w64-mingw32-clang++.exe", "x86_64-w64-windows-gnu.cfg",
                 "mingw32-common.cfg", "libLLVM-23.dll", "libclang-cpp.dll", "libc++.dll", "libunwind.dll", "libwinpthread-1.dll")


def sha256(p: Path) -> str:
    with open(p, "rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def output(*cmd: object) -> str:
    return subprocess.run([str(c) for c in cmd], capture_output=True, check=True).stdout.decode("utf-8", "replace")


def ninja_vars(build: Path, start: str) -> dict:
    """The variables of the build.ninja statement that starts with `start`."""
    lines = iter((build / "build.ninja").read_text(encoding="utf-8").splitlines())
    if not any(line.startswith(start) for line in lines):
        sys.exit("not in build.ninja: " + start)
    out = {}
    for line in lines:
        if not line.startswith("  "):
            break
        k, _, v = line.strip().partition(" = ")
        out[k] = v
    return out


def words(s: str) -> list[str]:
    """The arguments of a command line, without quotes. A path with spaces may be quoted in the middle of one."""
    return [w.replace('"', "") for w in re.findall(r'(?:[^\s"]|"[^"]*")+', s.replace('\\"', ""))]


def sdk(build: Path, ninja: str, dst: Path) -> dict:
    """Copy what the player's compiler and linker need besides the generated code; returns build.json."""
    v = ninja_vars(build, "build " + OBJ + "generated/register_functions.cpp.obj:")
    cflags = [f for f in words(v["DEFINES"]) + words(v["FLAGS"]) if f != "-O0" and "DEFAULT_ELF" not in f and "prefix-map" not in f]
    raylib = next(Path(w[2:]).resolve() for w in words(v["INCLUDES"]) if "raylib-src" in w)
    roots = {TOOLKIT: "include/ps2recomp", raylib: "include/raylib", ROOT / "runtime" / "src": "game"}

    # Headers: exactly the ones the compiler opened for the objects the player builds again.
    wanted, used = False, set()
    for line in output(ninja, "-C", build, "-t", "deps").splitlines():
        if not line.startswith("    "):
            wanted = line.startswith((OBJ + "Unity/", OBJ + "cmake_pch", OBJ + "generated/", OBJ + prepare.OVERRIDES))
        elif wanted:
            used.add((build / line.strip()).resolve())
    used.add(ROOT / prepare.OVERRIDES)
    skip = [ROOT / "generated", ROOT / "generated_fixes", build.resolve()]
    for p in sorted(used):
        root = next((r for r in roots if p.is_relative_to(r)), None)
        if root is not None:
            to = dst / roots[root] / p.relative_to(root)
            to.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(p, to)
        elif "llvm-mingw" not in p.as_posix() and not any(p.is_relative_to(s) for s in skip):
            sys.exit("a header from nowhere: %s" % p)

    lib = dst / "lib"
    lib.mkdir()
    link, libs, objects = ninja_vars(build, "build ZarathosRecomp.exe:"), [], []
    for w in words(link["LINK_LIBRARIES"]):
        if w.endswith((".a", ".lib")):
            shutil.copy2(build / w, lib / Path(w).name)
            w = Path(w).name
        if w not in libs:
            libs.append(w)
    for p in sorted((build / OBJ / "runtime" / "src").iterdir()):
        if p.suffix in (".obj", ".res") and p.name != Path(prepare.OVERRIDES).name + ".obj":
            shutil.copy2(p, lib / p.name)
            objects.append(p.name)
    return {"cflags": cflags, "ldflags": words(link["LINK_FLAGS"]), "objects": objects, "libs": libs,
            "include_dirs": ["include/ps2recomp/ps2xRuntime/include", "include/ps2recomp/ps2xRuntime/src/lib/Kernel",
                             "include/ps2recomp/ps2xIOP/include", "include/raylib"],
            "pch": ["ps2_runtime_macros.h", "ps2_runtime.h", "ps2_recompiled_functions.h", "ps2_recompiled_stubs.h", "ps2_syscalls.h", "ps2_stubs.h"]}


def dlls(build: Path, readobj: Path) -> list[Path]:
    """The DLLs of the build folder that the game needs, and the ones those need."""
    have = {p.name.lower(): p for p in build.glob("*.dll")}
    todo, done = [build / "ZarathosRecomp.exe"], []
    while todo:
        for name in re.findall(r"^\s*Name: (\S+)", output(readobj, "--coff-imports", todo.pop()), re.M):
            p = have.get(name.lower())
            if p and p not in done:
                done.append(p)
                todo.append(p)
    return done


def toolchain(src: Path, dst: Path) -> None:
    (dst / "bin").mkdir(parents=True)
    for f in TOOLCHAIN_BIN:
        if (src / "bin" / f).exists():
            shutil.copy2(src / "bin" / f, dst / "bin" / f)
    shutil.copytree(src / "include", dst / "include")
    shutil.copytree(src / "x86_64-w64-mingw32", dst / "x86_64-w64-mingw32", ignore=shutil.ignore_patterns("*.dll", "bin", "share"))
    res = next((src / "lib" / "clang").iterdir())
    shutil.copytree(res / "include", dst / "lib" / "clang" / res.name / "include")
    shutil.copytree(res / "lib" / "windows", dst / "lib" / "clang" / res.name / "lib" / "windows",
                    ignore=shutil.ignore_patterns("*asan*", "*ubsan*", "*fuzzer*", "*profile*", "*tsan*", "*.dll", "*i386*", "*aarch64*", "*armv7*"))


def bitcode_forms(text: str) -> list[bytes]:
    """`text` as LLVM bitcode may hold it: 7 or 8 bits a character, starting at any bit. Only the bytes it fills whole."""
    raw, out = text.encode(), []
    for width in (7, 8) if raw.isascii() else (8,):
        n = sum(c << i * width for i, c in enumerate(raw))
        for shift in range(8):
            out.append((n << shift).to_bytes(len(raw) * width // 8 + 2, "little")[1:(len(raw) * width + shift) // 8])
    return out


def find_leaks(stage: Path, nm: Path) -> list[str]:
    """Pieces of the game, or paths of this PC, in what we made (third-party tools aside). O(n) for n bytes: one set lookup per byte."""
    elf, size = (ROOT / "game" / prepare.ELF).read_bytes(), 32
    # Tables of the public libraries that the game, raylib and the C library all carry: deflate, powers of ten, digits.
    public = struct.pack("<29H", 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258)
    public += struct.pack("<30H", *(1 + n for n in range(4)), *(1 + (2 + i % 2 << i // 2) for i in range(2, 28)))
    public += struct.pack("<28d", *(10.0 ** i for i in range(23)), 1e-16, 1e-32, 1e-64, 1e-128, 1e-256) + bytes(8) + "0123456789abcdef".encode("utf-16-le")

    def telling(b: bytes) -> bool:  # an alphabet or a counting table is in any program
        return len(set(b)) > 12 and len({(y - x) & 255 for x, y in zip(b, b[2:])}) > 2 and b not in public

    pieces = {elf[i:i + size]: i for i in range(0, len(elf) - size, size) if telling(elf[i:i + size])}
    here = re.compile(re.escape(str(Path.home())).replace(r"\\", r"[\\/]+").encode(), re.I)
    packed = [f for slash in "/\\" for f in bitcode_forms(str(Path.home()).replace("\\", slash))]
    names = set(re.findall(r"^void (\w+)\(", (ROOT / "generated" / "ps2_recompiled_functions.h").read_text(encoding="utf-8"), re.M))
    third = [stage / "runtime" / d for d in ("toolchain", "python")]
    found = []
    for p in sorted(stage.rglob("*")):
        if not p.is_file() or p.suffix.lower() == ".dll" or any(p.is_relative_to(t) for t in third):
            continue
        if re.fullmatch(r"(SL[UE]S_.*|.*\.(iso|irx|arc|bik|rws|bin))", p.name, re.I):
            found.append("%s: a file of the game" % p.name)
        b = p.read_bytes()
        paths = here.findall(b)
        if paths:
            found.append("%s: %d paths of this PC, like %s" % (p.name, len(paths), paths[0].decode("utf-8", "replace")))
        elif any(f in b for f in packed):
            found.append("%s: a path of this PC, inside bitcode" % p.name)
        hits = [i for i in range(len(b) - size) if b[i:i + size] in pieces]
        if hits:
            found.append("%s: %d pieces of the executable, the first at 0x%x" % (p.name, len(hits), pieces[b[hits[0]:hits[0] + size]]))
        if p.suffix in (".a", ".obj"):
            defined = re.findall(r" [TtWwVv] (\S+)", output(nm, "--defined-only", p))
            ours = {m for s in defined for m in re.findall(r"^_Z\d+(\w+?)PhP12R5900Context", s)} & names
            if ours:
                found.append("%s: %d functions of the game, like %s" % (p.name, len(ours), sorted(ours)[0]))
    return found


def make(a: argparse.Namespace) -> Path:
    dst = a.out / ("ZarathosRecomp-v%s-windows-x64" % a.version)
    if dst.exists():
        shutil.rmtree(dst)
    rt = dst / "runtime"
    for d in ("setup", "recompiler", "sdk", "licenses"):
        (rt / d).mkdir(parents=True)

    shutil.copy2(a.build / "ZarathosLauncher.exe", dst)
    shutil.copy2(ROOT / "recomplauncher.json", dst)
    for doc in ("README.txt", "ANTIVIRUS.txt"):  # CRLF: they open in Notepad
        (dst / doc).write_text((ROOT / "setup" / doc).read_text(encoding="utf-8").replace("@VERSION@", a.version), encoding="utf-8", newline="\r\n")
    for p in dlls(a.build, a.toolchain / "bin" / "llvm-readobj.exe"):
        shutil.copy2(p, dst)

    shutil.copy2(ROOT / "setup" / "prepare.py", rt / "setup")
    shutil.copy2(ROOT / "tools" / "fix_jumptables.py", rt / "setup")
    shutil.copy2(a.recompiler, rt / "recompiler" / "ps2_recomp.exe")
    for f in ("ghostrider.toml", "ghostrider_ghidra_functions.csv"):
        shutil.copy2(ROOT / "re" / f, rt / "recompiler")
    toolchain(a.toolchain, rt / "toolchain")
    with zipfile.ZipFile(a.python) as z:
        z.extractall(rt / "python")

    shutil.copy2(ROOT / "LICENSE", dst / "LICENSE.txt")
    shutil.copy2(a.toolchain / "LICENSE.TXT", rt / "licenses" / "llvm-mingw.txt")
    shutil.copy2(rt / "python" / "LICENSE.txt", rt / "licenses" / "python.txt")
    for p in (ROOT / "setup" / "licenses").iterdir():
        shutil.copy2(p, rt / "licenses")

    cfg = sdk(a.build, a.ninja, rt / "sdk")
    (rt / "sdk" / "build.json").write_text(json.dumps(cfg, indent=1), encoding="utf-8")
    done = prepare.digest(ROOT / "generated", ROOT / "generated_fixes" / "jumptable_fixes.inl")
    (rt / "translated.json").write_text(json.dumps(done, indent=1), encoding="utf-8")
    mark = hashlib.sha256()
    for d in ("setup", "recompiler", "sdk"):
        for p in sorted((rt / d).rglob("*")):
            if p.is_file():
                mark.update(("%s %s\n" % (p.relative_to(rt).as_posix(), sha256(p))).encode())
    mark.update(sha256(rt / "toolchain" / "bin" / "clang-23.exe").encode())
    (rt / "build_id.txt").write_text("%s %s\n" % (a.version, mark.hexdigest()[:16]), encoding="utf-8")

    leaks = find_leaks(dst, a.toolchain / "bin" / "llvm-nm.exe")
    if leaks:
        sys.exit("pieces of the game in the package:\n  " + "\n  ".join(leaks))
    return dst


def release(a: argparse.Namespace) -> int:
    stage = make(a)
    files = [p for p in sorted(stage.rglob("*")) if p.is_file()]
    print("%s: %d files, %.0f MB" % (stage, len(files), sum(p.stat().st_size for p in files) / 1e6))
    if not a.no_zip:
        z = stage.parent / (stage.name + ".zip")
        with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as f:
            for p in files:
                f.write(p, p.relative_to(stage).as_posix())  # recomplauncher.json has to be at the top
        print("%s: %.1f MB, sha256 %s" % (z.name, z.stat().st_size / 1e6, sha256(z)))
    return 0

"""Build everything from source, on Windows, and make the release zip.

    python setup/build.py --version 0.1.0

You need Python 3.11+, Git, CMake and Ninja in PATH, about 8 GB free, and SLUS_213.06 from your own disc in game/. What is already
done is not done again: delete build/, generated/, generated_fixes/ or tools/PS2Recomp/ to start that part over. Everything lands
in folders Git ignores:

    tools/downloads/                compiler, embedded Python and FFmpeg, checked against the SHA-256 below
    tools/PS2Recomp/                ran-j/PS2Recomp at BASE, with patches/ps2recomp/*.patch applied in order
    build/recompiler/               ps2_recomp.exe
    generated/, generated_fixes/    the game's code in C++: it never leaves this PC
    build/runtime/                  the PS2Recomp libraries
    build/game/                     ZarathosRecomp.exe and ZarathosLauncher.exe
    dist/                           the release, made by setup/package.py
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
import urllib.request
import zipfile
from pathlib import Path

import package
import prepare

ROOT = Path(__file__).resolve().parents[1]
TOOLKIT, DOWNLOADS, WORK = ROOT / "tools" / "PS2Recomp", ROOT / "tools" / "downloads", ROOT / "build"
UPSTREAM, BASE = "https://github.com/ran-j/PS2Recomp.git", "e5636981a1c9de368f6b71e819c3dc188dfedbf4"
MINGW = "llvm-mingw-20261202-ucrt-x86_64"
PYTHON, FFMPEG = "python-3.14.7-embed-amd64.zip", "ffmpeg-n7.1-241205-lgpl-amd64-shared.zip"
FILES = {
    MINGW + ".zip": ("https://github.com/mstorsjo/llvm-mingw/releases/download/20261202/",
                     "89853ceeae5863c9e69b13576d0da910b586aff5b250a3a4c2951cd71b497158"),
    PYTHON: ("https://www.python.org/ftp/python/3.14.7/", "d297e5ff019966817ad8502465176139f2d3d840fa4ed84b13bed399a6ab1f15"),
    FFMPEG: ("https://github.com/System233/ffmpeg-msvc-prebuilt/releases/download/n7.1-241205/",
             "b985887dbca8c0a9a4c47f9d2bac7ec3ab994335b1b7fe7000bdb1dcd772ac68"),
}


def run(*cmd: object, cwd: Path = ROOT, log: Path | None = None) -> None:
    cmd = [str(c) for c in cmd]
    print("$ " + subprocess.list2cmdline(cmd)[:240], flush=True)
    if log is None:
        subprocess.run(cmd, cwd=cwd, check=True)
    else:
        with open(log, "wb") as f:
            subprocess.run(cmd, cwd=cwd, check=True, stdout=f, stderr=subprocess.STDOUT)


def download(name: str) -> Path:
    url, sha = FILES[name]
    p = DOWNLOADS / name
    if not p.is_file():
        print("downloading " + url + name, flush=True)
        DOWNLOADS.mkdir(parents=True, exist_ok=True)
        part = DOWNLOADS / (name + ".part")
        with urllib.request.urlopen(url + name) as r, open(part, "wb") as f:
            shutil.copyfileobj(r, f)
        part.replace(p)
    if package.sha256(p) != sha:
        sys.exit("%s is not the file this build expects. Delete it and try again." % p)
    return p


def toolchain() -> Path:
    dst = DOWNLOADS / MINGW
    if not dst.is_dir():
        part = DOWNLOADS / "mingw.part"
        shutil.rmtree(part, ignore_errors=True)
        with zipfile.ZipFile(download(MINGW + ".zip")) as z:
            z.extractall(part)
        (part / MINGW).rename(dst)
        part.rmdir()
    return dst


def toolkit() -> None:
    if TOOLKIT.is_dir():
        return
    part = DOWNLOADS / "PS2Recomp.part"
    if part.exists():
        sys.exit("a checkout stopped halfway: delete %s and try again" % part)
    run("git", "clone", "-q", "--no-checkout", "-c", "core.autocrlf=false", "-c", "core.longpaths=true", UPSTREAM, part)
    run("git", "checkout", "-q", BASE, cwd=part)
    for p in sorted((ROOT / "patches" / "ps2recomp").glob("*.patch")):
        run("git", "apply", "--whitespace=nowarn", p, cwd=part)
    part.rename(TOOLKIT)


def cmake(name: str, source: Path, targets: list[str], *defs: str) -> Path:
    out = WORK / name
    done, now = out / "configured.txt", "\n".join(defs)
    if not (out / "build.ninja").is_file() or not done.is_file() or done.read_text(encoding="utf-8") != now:
        run("cmake", "-S", source, "-B", out, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release", *defs)
        done.write_text(now, encoding="utf-8")
    run("ninja", "-C", out, *targets)
    return out


def generate(recompiler: Path) -> None:
    if not (ROOT / "generated" / prepare.REGISTER).is_file():
        (ROOT / "generated").mkdir(exist_ok=True)
        run(recompiler, "re/ghostrider.toml", log=WORK / "generate.log")
    if not (ROOT / "generated_fixes" / "jumptable_fixes.inl").is_file():
        (ROOT / "generated_fixes").mkdir(exist_ok=True)
        run(sys.executable, "tools/fix_jumptables.py", "--generated", "generated", "--elf", "game/" + prepare.ELF,
            "--out", "generated_fixes/jumptable_fixes.inl", log=WORK / "jumptables.log")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", required=True, help="X.Y.Z")
    ap.add_argument("--no-zip", action="store_true")
    a = ap.parse_args()
    if not re.fullmatch(r"\d+\.\d+\.\d+", a.version):
        sys.exit("--version must be X.Y.Z")
    if not (ROOT / "game" / prepare.ELF).is_file():
        sys.exit("put %s from your own disc in game/" % prepare.ELF)
    missing = [t for t in ("git", "cmake", "ninja") if not shutil.which(t)]
    if missing:
        sys.exit("not in PATH: " + ", ".join(missing))

    mingw = toolchain()
    toolkit()
    WORK.mkdir(exist_ok=True)
    os.environ["LLVM_MINGW_ROOT"] = mingw.as_posix()  # read by cmake/mingw-w64-x86_64.cmake
    os.environ["CFLAGS"] = os.environ["CXXFLAGS"] = '-ffile-prefix-map="%s"=.' % ROOT.as_posix()  # no path of this PC in what is published
    cross = "-DCMAKE_TOOLCHAIN_FILE=" + (ROOT / "cmake" / "mingw-w64-x86_64.cmake").as_posix()
    only = lambda part: ["-DPS2X_BUILD_%s=%s" % (p, "ON" if p == part else "OFF") for p in ("RECOMP", "RUNTIME", "ANALYZER", "TEST", "STUDIO")]

    recompiler = cmake("recompiler", TOOLKIT, ["ps2_recomp"], cross, "-DCMAKE_EXE_LINKER_FLAGS=-static", *only("RECOMP")) / "ps2xRecomp" / "ps2_recomp.exe"
    generate(recompiler)
    relative = "-DCMAKE_CXX_COMPILER_LAUNCHER=%s;%s" % (Path(sys.executable).as_posix(), (ROOT / "setup" / "relative.py").as_posix())
    runtime = cmake("runtime", TOOLKIT, ["ps2_runtime", "ps2_iop", "ffmpeg_external"], cross, relative,
                    "-DFFMPEG_PREBUILT_URL=" + download(FFMPEG).as_posix(), *only("RUNTIME"))
    game = cmake("game", ROOT, ["ghostcomp", "launcher", "launcher_testes"], cross, "-DGHOSTCOMP_PS2RECOMP_BUILD_DIR=" + runtime.as_posix(),
                 "-DGHOSTCOMP_FAST_ITERATION=OFF", "-DGHOSTCOMP_DEFAULT_ELF:STRING=game/" + prepare.ELF)
    run(game / "launcher" / "launcher_testes.exe", ROOT)

    return package.release(argparse.Namespace(version=a.version, build=game, recompiler=recompiler, toolchain=mingw, python=download(PYTHON),
                                              ninja="ninja", out=ROOT / "dist", no_zip=a.no_zip))


if __name__ == "__main__":
    sys.exit(main())

"""Compiler launcher for build/runtime (setup/build.py): gives the source to the compiler as a relative path.

ThinLTO objects keep the path of the source just as the compiler got it, and -ffile-prefix-map does not reach it. CMake always
gives the whole path, so without this the libraries in the release would carry the folders, and the user name, of the PC that
built them.
"""

import os
import subprocess
import sys

args = sys.argv[1:]
if "-c" in args:
    i = args.index("-c") + 1
    args[i] = os.path.relpath(args[i]).replace("\\", "/")
sys.exit(subprocess.call(args))

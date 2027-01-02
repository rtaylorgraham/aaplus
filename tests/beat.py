#!/usr/bin/env python3
"""src/beat.c, when the driver display of an IHU 3.0 takes a picture, built for the PC (tests/beat_test.c). Windows only.  python tests/beat.py"""
import os, subprocess, sys
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
out = os.path.join(HERE, "build", "host"); os.makedirs(out, exist_ok=True); exe = os.path.join(out, "beat_test.exe")
open(os.path.join(out, "beat_under_test.c"), "w", newline="\n").write(open(os.path.join(HERE, "src", "beat.c"), encoding="utf-8").read().replace('#include "cluster.h"', ""))
subprocess.check_call([sys.executable, "-m", "ziglang", "cc", "-target", "x86_64-windows-gnu", "-O2", "-Wall", "-Wno-unused-function", "-I", out, os.path.join(HERE, "tests", "beat_test.c"), "-o", exe])
r = subprocess.run([exe]).returncode
print("ALL OK" if not r else "FAILED"); sys.exit(r)

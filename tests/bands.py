#!/usr/bin/env python3
"""src/bands.c, two threads that paint one picture, built for the PC (tests/bands_test.c). Windows only.  python tests/bands.py"""
import os, subprocess, sys
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if os.name != "nt": print("ok    skipped: needs Windows"); sys.exit(0)
out = os.path.join(HERE, "build", "host"); os.makedirs(out, exist_ok=True); exe = os.path.join(out, "bands_test.exe")
open(os.path.join(out, "bands_under_test.c"), "w", newline="\n").write(open(os.path.join(HERE, "src", "bands.c"), encoding="utf-8").read().replace('#include "cluster.h"', ""))
subprocess.check_call([sys.executable, "-m", "ziglang", "cc", "-target", "x86_64-windows-gnu", "-O2", "-w", "-I", out, os.path.join(HERE, "tests", "bands_test.c"), "-o", exe])
sys.exit(subprocess.call([exe]))

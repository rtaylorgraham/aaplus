#!/usr/bin/env python3
"""src/ring.c, the pictures between the decoder and the painter of an IHU 3.0's map, built for the PC (tests/ring_test.c). Windows only.  python tests/ring.py"""
import os, subprocess, sys
HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
out = os.path.join(HERE, "build", "host"); os.makedirs(out, exist_ok=True); exe = os.path.join(out, "ring_test.exe")
open(os.path.join(out, "ring_under_test.c"), "w", newline="\n").write(open(os.path.join(HERE, "src", "ring.c"), encoding="utf-8").read().replace('#include "cluster.h"', ""))
subprocess.check_call([sys.executable, "-m", "ziglang", "cc", "-target", "x86_64-windows-gnu", "-O2", "-Wall", "-Wno-unused-function", "-I", out, os.path.join(HERE, "tests", "ring_test.c"), "-o", exe])
r = subprocess.run([exe]).returncode
print("ALL OK" if not r else "FAILED"); sys.exit(r)

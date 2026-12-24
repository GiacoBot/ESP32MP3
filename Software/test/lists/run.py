#!/usr/bin/env python3
"""Tests lists, play queue and playlist files on a PC, with clang or gcc:

    python test/lists/run.py
"""
import glob
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "..", "..", "src")
CC = os.environ.get("CC", "clang")

with tempfile.TemporaryDirectory() as folder:
    program = os.path.join(folder, "test")
    sources = sorted(glob.glob(os.path.join(SRC, "lists", "*.cpp")))
    subprocess.run([CC, "-std=gnu++11", "-Wall", "-Wextra", "-O1", "-g", "-fsanitize=address,undefined", f"-I{SRC}",
                    os.path.join(HERE, "test.cpp"), *sources, "-lstdc++", "-lm", "-o", program], check=True)
    sys.exit(subprocess.run([program]).returncode)

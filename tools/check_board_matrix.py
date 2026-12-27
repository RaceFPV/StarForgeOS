#!/usr/bin/env python3
"""Fail if the board matrix drifts: platformio.ini envs, docs/boards pages,
docs/wiring diagrams, the README matrix row and the per-board pin test must
all agree. Run from the repo root: python3 tools/check_board_matrix.py"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
errs = []

ini = open(os.path.join(ROOT, "platformio.ini")).read()
envs = [e for e in re.findall(r"(?m)^\[env:([^\]]+)\]", ini) if e != "native"]

readme = open(os.path.join(ROOT, "README.md")).read()
main_cpp = open(os.path.join(ROOT, "test/test_native/main.cpp")).read()
pin_tests = re.findall(r"RUN_TEST\((test_board_pins_\w+)\)", main_cpp)

for e in envs:
    for rel in ("docs/boards/%s.md" % e, "docs/wiring/%s.svg" % e):
        if not os.path.exists(os.path.join(ROOT, rel)):
            errs.append("missing " + rel)
    if ("docs/boards/%s.md" % e) not in readme:
        errs.append("README matrix has no link to docs/boards/%s.md" % e)

boards = {f[:-3] for f in os.listdir(os.path.join(ROOT, "docs/boards")) if f.endswith(".md")} - {"README"}
for extra in sorted(boards - set(envs)):
    errs.append("docs/boards/%s.md has no matching env" % extra)

if len(pin_tests) != len(envs):
    errs.append("%d board pin tests for %d envs" % (len(pin_tests), len(envs)))

# the drop list stays honest: no dropped board may reappear as an env
for dropped in ("esp32-s2", "esp32dev-2mb", "nuclearcounter", "esp32-c3-zero", "esp32-c3-supermini"):
    if dropped in envs:
        errs.append("dropped board back in platformio.ini: " + dropped)

if errs:
    print("board matrix check FAILED")
    for e in errs:
        print("  -", e)
    sys.exit(1)
print("board matrix OK: %d envs, %d pin tests" % (len(envs), len(pin_tests)))

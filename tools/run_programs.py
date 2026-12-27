#!/usr/bin/env python3
"""Translates and runs the complete programs of the corpus of J73-jvm, its programs for the
run-time constraints (testdata/runtime) and the programs of tests/programs with J73-native and
compares standard output, standard error and the exit status with the recorded oracle
(tests/oracle).

Every case ends in one of three ways: it passes; the compiler says "not yet supported"; or it
fails. The cases that pass are listed in tests/pass/programs.txt; a case of that list that no
longer passes is a regression.

usage: run_programs.py --j73n EXE [--jvm DIR] [--jobs N] [--only SUBSTRING] [--update] [--show N] [--cc CC]
                       [--options="-O3 --march native"]
"""
import argparse
import collections
import concurrent.futures
import json
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def cases(testdata):
    for suite in ("golden", "constructs"):
        base = os.path.join(testdata, suite)
        for folder, dirs, files in os.walk(base):
            dirs.sort()
            if "case.json" in files:
                yield suite, os.path.relpath(folder, base).replace(os.sep, "/"), folder
    base = os.path.join(ROOT, "tests", "programs")
    for name in sorted(os.listdir(base)):
        if os.path.isfile(os.path.join(base, name, "case.json")):
            yield "native", name, os.path.join(base, name)
    # one program for each run-time constraint of the standard: a source file, no folder
    base = os.path.join(testdata, "runtime")
    if os.path.isdir(base):
        for name in sorted(os.listdir(base)):
            if name.endswith(".jov"):
                yield "runtime", name[:-4], os.path.join(base, name)


def read(path):
    with open(path, "rb") as f:
        return f.read()


def run_case(case, a, testdata):
    suite, ident, folder = case
    oracle = os.path.join(ROOT, "tests", "oracle", suite, ident)
    if not os.path.isfile(os.path.join(oracle, "exit.txt")):
        return suite + "/" + ident, "no oracle", ""
    source = os.path.join(folder, "src.jov")
    meta = {}
    if os.path.isfile(folder):
        source, folder = folder, os.path.join(folder, "none")
    else:
        with open(os.path.join(folder, "case.json"), encoding="utf-8") as f:
            meta = json.load(f)
    work = os.path.join(ROOT, "build", "programs", os.path.basename(os.path.dirname(a.j73n))
                        + ("-" + os.path.basename(a.cc) if a.cc else "") + "".join(a.options.split()), suite, ident)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    sources = [source]
    sources += [os.path.join(folder, u) for u in meta.get("units", [])]
    sources += [os.path.join(testdata, "golden", "lib", u) for u in meta.get("lib", [])]
    exe = os.path.join(work, "program.exe")
    cmd = [a.j73n, "compile", "-o", exe, "--emit-c", os.path.join(work, "program.c")] + sources
    cmd[2:2] = a.options.split()
    if a.cc:
        cmd += ["--cc", a.cc]
    for name in meta.get("devices", []):
        # devices of the tests, written in C
        cmd += ["--device", name]
    if meta.get("devices"):
        cmd += ["--link", os.path.join(ROOT, "tests", "devices", "test_devices.c")]
    c = subprocess.run(cmd, capture_output=True)
    if c.returncode != 0:
        text = c.stderr.decode("utf-8", "replace")
        if "not yet supported: " in text:
            return suite + "/" + ident, "unsupported", text.split("not yet supported: ", 1)[1].strip().splitlines()[0]
        return suite + "/" + ident, "compile error", text.strip()[:400]
    run_dir = os.path.join(work, "run")
    os.makedirs(run_dir)
    files = os.path.join(folder, "files")
    if os.path.isdir(files):
        for name in os.listdir(files):
            shutil.copy(os.path.join(files, name), os.path.join(run_dir, name))
    for name in meta.get("data", []):
        shutil.copy(os.path.join(testdata, "data", name), os.path.join(run_dir, name))
    args = []
    if os.path.isfile(os.path.join(folder, "args.txt")):
        with open(os.path.join(folder, "args.txt"), encoding="utf-8", newline="") as f:
            args = f.read().splitlines()
    stdin = read(os.path.join(folder, "stdin.txt")) if os.path.isfile(os.path.join(folder, "stdin.txt")) else b""
    try:
        r = subprocess.run([exe] + args, input=stdin, capture_output=True, cwd=run_dir, timeout=300)
        # J73-jvm translates and runs in one step: the warnings of the translation come first
        out, err, status = r.stdout, c.stderr.replace(b"\r\n", b"\n") + r.stderr, r.returncode
    except subprocess.TimeoutExpired:
        return suite + "/" + ident, "fail", "time limit"
    expected = (read(os.path.join(oracle, "stdout.txt")).replace(b"\r\n", b"\n"),
                read(os.path.join(oracle, "stderr.txt")).replace(b"\r\n", b"\n"),
                int(read(os.path.join(oracle, "exit.txt"))))
    actual = (out, err, status)
    if expected == actual:
        shutil.rmtree(run_dir, ignore_errors=True)
        return suite + "/" + ident, "pass", ""
    why = []
    for name, x, y in zip(("stdout", "stderr"), expected, actual):
        if x != y:
            xs, ys = x.split(b"\n"), y.split(b"\n")
            for i in range(max(len(xs), len(ys))):
                p = xs[i] if i < len(xs) else b"<end>"
                q = ys[i] if i < len(ys) else b"<end>"
                if p != q:
                    why.append("%s line %d: expected %r, got %r" % (name, i + 1, p[:120], q[:120]))
                    break
    if expected[2] != actual[2]:
        why.append("exit: expected %d, got %d" % (expected[2], actual[2]))
    return suite + "/" + ident, "fail", "; ".join(why)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--j73n", required=True)
    ap.add_argument("--jvm", default=os.path.join(os.path.dirname(ROOT), "J73-jvm"))
    ap.add_argument("--jobs", type=int, default=6)
    ap.add_argument("--only", default="")
    ap.add_argument("--update", action="store_true")
    ap.add_argument("--show", type=int, default=10)
    ap.add_argument("--cc", default="")
    ap.add_argument("--options", default="", help="optimization options of j73n compile, as in --options=-O")
    ap.add_argument("--times", type=int, default=0, help="show this many of the slowest cases")
    a = ap.parse_args()
    a.j73n = os.path.abspath(a.j73n)
    testdata = os.path.join(a.jvm, "testdata")
    todo = [c for c in cases(testdata) if a.only in c[0] + "/" + c[1]]
    results = []
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        def timed(c):
            begin = time.monotonic()
            row = run_case(c, a, testdata)
            return row, time.monotonic() - begin
        seconds = []
        for row, elapsed in pool.map(timed, todo):
            results.append(row)
            seconds.append((elapsed, row[0]))
    kinds = collections.Counter(r[1] for r in results)
    reasons = collections.Counter(r[2] for r in results if r[1] == "unsupported")
    shown = 0
    for ident, kind, why in results:
        if kind in ("fail", "compile error") and shown < a.show:
            shown += 1
            print(kind.upper(), ident, why)
    for reason, n in reasons.most_common(25):
        print("%4d  not yet supported: %s" % (n, reason))
    passed = sorted(r[0] for r in results if r[1] == "pass")
    listing = os.path.join(ROOT, "tests", "pass", "programs.txt")
    known = set()
    if os.path.isfile(listing):
        with open(listing, encoding="utf-8") as f:
            known = set(f.read().split())
    regressions = sorted(k for k in known if a.only in k and k not in passed)
    for k in regressions:
        print("REGRESSION", k)
    if a.update:
        with open(listing, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(sorted(known | set(passed))) + "\n")
    if a.times:
        for elapsed, ident in sorted(seconds, reverse=True)[:a.times]:
            print("%7.1f s  %s" % (elapsed, ident))
    print("%d cases: %d pass, %d not yet supported, %d fail, %d compile errors; %d regressions" % (
        len(results), kinds["pass"], kinds["unsupported"], kinds["fail"], kinds["compile error"], len(regressions)))
    return 1 if kinds["fail"] or kinds["compile error"] or regressions else 0


if __name__ == "__main__":
    sys.exit(main())

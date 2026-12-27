#!/usr/bin/env python3
"""Compares the front end of J73-native with that of J73-jvm, file by file.

Every .jov file of the corpus of J73-jvm (and of the book examples next to it, if present) is given
to both: `parse --tokens --ast`, or `check --tokens --ast --bound` with --check. Standard output,
standard error and the exit status must be the same. What J73-jvm prints is kept in
build/oracle-fe/, so that only the first run needs Java.

usage: compare_frontend.py --j73n EXE [--check] [--jvm DIR] [--java JAVA] [--jobs N] [--only SUBSTRING]
                           [--show N]
"""
import argparse
import concurrent.futures
import csv
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
STARTS = ("MODULE", "DECLARATIONS", "STATEMENTS", "FORMULA", "DIRECTIVE")


def corpus(jvm):
    """(id, paths, start symbol) of every source file: the file itself and the further units it needs."""
    testdata = os.path.join(jvm, "testdata")
    starts = {}
    extras = {}

    def rows(path):
        with open(path, encoding="utf-8", newline="") as f:
            return list(csv.DictReader(f, delimiter="\t", quoting=csv.QUOTE_NONE))

    for row in rows(os.path.join(testdata, "doc", "cases.tsv")):
        starts[os.path.normpath(os.path.join(testdata, "doc", row["file"]))] = row["start"].rstrip("?")
    for row in rows(os.path.join(testdata, "accept", "expected.tsv")):
        path = os.path.normpath(os.path.join(testdata, "accept", row["case"]))
        starts[path] = row["start"]
        extras[path] = [os.path.join(testdata, "accept", u) for u in (row["units"] or "").split()]
    for suite in ("golden", "constructs"):
        for folder, dirs, files in os.walk(os.path.join(testdata, suite)):
            if "case.json" in files:
                with open(os.path.join(folder, "case.json"), encoding="utf-8") as f:
                    meta = json.load(f)
                extras[os.path.normpath(os.path.join(folder, "src.jov"))] = (
                    [os.path.join(folder, u) for u in meta.get("units", [])]
                    + [os.path.join(testdata, "golden", "lib", u) for u in meta.get("lib", [])])
    roots = [("testdata", testdata)]
    book = os.path.join(os.path.dirname(jvm), "book", "examples")
    if os.path.isdir(book):
        roots.append(("book", book))
        for row in rows(os.path.join(testdata, "book", "examples.tsv")):
            path = os.path.normpath(os.path.join(book, row["example"] + ".jov"))
            starts[path] = row["start"]
            folder = os.path.dirname(path)
            extras[path] = [os.path.join(folder, u + ".jov")
                            for u in ((row["compools"] or "") + " " + (row["modules"] or "")).split()]
    for label, base in roots:
        for folder, dirs, files in os.walk(base):
            dirs.sort()
            for name in sorted(files):
                if name.endswith(".jov"):
                    path = os.path.normpath(os.path.join(folder, name))
                    ident = label + "/" + os.path.relpath(path, base).replace(os.sep, "/")
                    start = starts.get(path, "MODULE")
                    # a block of the documents that is no J73 text of its own is read as a module
                    yield ident, [path] + extras.get(path, []), start if start in STARTS else "MODULE"


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, timeout=300)
    return r.stdout.replace(b"\r\n", b"\n"), r.stderr.replace(b"\r\n", b"\n"), r.returncode


def oracle(case, a, mode):
    ident, paths, start = case
    cache = os.path.join(ROOT, "build", "oracle-fe", mode + "-units", ident)
    if os.path.isfile(cache + ".rc") and os.path.getmtime(cache + ".rc") >= max(os.path.getmtime(p) for p in paths):
        with open(cache + ".out", "rb") as f:
            out = f.read()
        with open(cache + ".err", "rb") as f:
            err = f.read()
        with open(cache + ".rc") as f:
            return out, err, int(f.read())
    jar = os.path.join(a.jvm, "target", "j73-jvm.jar")
    cmd = [a.java, "-Dstdout.encoding=UTF-8", "-Dstderr.encoding=UTF-8", "-jar", jar]
    if mode == "check":
        cmd += ["check", "--profile", "j73-64", "--start", start, "--tokens", "--ast", "--bound"] + paths
    else:
        cmd += ["parse", "--start", start, "--tokens", "--ast"] + paths
    out, err, rc = run(cmd)
    os.makedirs(os.path.dirname(cache), exist_ok=True)
    with open(cache + ".out", "wb") as f:
        f.write(out)
    with open(cache + ".err", "wb") as f:
        f.write(err)
    with open(cache + ".rc", "w") as f:
        f.write(str(rc))
    return out, err, rc


def compare(case, a, mode):
    ident, paths, start = case
    expected = oracle(case, a, mode)
    if mode == "check":
        cmd = [a.j73n, "check", "--start", start, "--tokens", "--ast", "--bound"] + paths
    else:
        cmd = [a.j73n, "parse", "--start", start, "--tokens", "--ast"] + paths
    try:
        actual = run(cmd)
    except subprocess.TimeoutExpired:
        actual = (b"", b"TIMEOUT", -1)
    return ident, expected, actual


def first_difference(x, y):
    xs, ys = x.split(b"\n"), y.split(b"\n")
    for i in range(max(len(xs), len(ys))):
        p = xs[i] if i < len(xs) else b"<end>"
        q = ys[i] if i < len(ys) else b"<end>"
        if p != q:
            return "line %d\n    J73-jvm:    %s\n    J73-native: %s" % (
                i + 1, p.decode("utf-8", "replace")[:300], q.decode("utf-8", "replace")[:300])
    return ""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--j73n", required=True)
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--jvm", default=os.path.join(os.path.dirname(ROOT), "J73-jvm"))
    ap.add_argument("--java", default="java")
    ap.add_argument("--jobs", type=int, default=6)
    ap.add_argument("--only", default="")
    ap.add_argument("--show", type=int, default=5)
    a = ap.parse_args()
    a.j73n = os.path.abspath(a.j73n)
    mode = "check" if a.check else "parse"
    todo = [c for c in corpus(a.jvm) if a.only in c[0]]
    bad = 0
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for ident, expected, actual in pool.map(lambda c: compare(c, a, mode), todo):
            if expected == actual:
                continue
            bad += 1
            if bad <= a.show:
                what = [n for n, x, y in zip(("stdout", "stderr", "exit"), expected, actual) if x != y]
                print("DIFFERENT", ident, what)
                for n, x, y in zip(("stdout", "stderr"), expected, actual):
                    if x != y:
                        print("  " + n + ": " + first_difference(x, y))
                if expected[2] != actual[2]:
                    print("  exit: %d, %d" % (expected[2], actual[2]))
    print("%d files, %d different" % (len(todo), bad))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

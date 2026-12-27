#!/usr/bin/env python3
"""Compares J73-jvm and J73-native with values computed independently of both.

tools/exact_gen.py writes random formulas and computes their values with exact fractions from the
rules of MIL-STD-1589C. The programs are run by the interpreter and the bytecode compiler of
J73-jvm, and under the profile j73-64 by J73-native; each printed line must be the computed one.
Results of mathematical functions and of powers with a floating exponent may differ by 2 units in
the last place. Zero has no minus sign.

J73-jvm must have been built with its tests (target/classes and target/test-classes).

usage: exact.py --seeds A-B [--profile j73-64] [--j73n EXE] [--options="-O0;-O2"] [--jvm DIR] [--java JAVA]
                [--jobs N] [--show N] [--work DIR]
"""
import argparse
import collections
import concurrent.futures
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import exact_gen  # noqa: E402


def read(path):
    with open(path, encoding="latin-1", newline="") as f:
        return f.read().replace("\r\n", "\n")


def near(m, text, value, p):
    """Whether a printed floating value lies within 2 units in the last place of a value."""
    unit = exact_gen.power2(exact_gen.exponent(abs(value)) - m.digits_of(p))
    return abs(m.float_value(int(text, 16), p) - value) <= 2 * unit


def judge(m, expected, stops, out, err, status):
    """None if a run is right, else (kind, text)."""
    if "not supported by the bytecode compiler" in err:
        return "unsupported", err.split("bytecode compiler: ", 1)[-1].splitlines()[0]
    if status == "REJECTED" or not status.isdigit():
        return status.lower(), err.strip()[:300]
    lines = out.split("\n")[:-1]
    for i, e in enumerate(expected):
        if i >= len(lines):
            if "this implementation does not hold it" in err:
                return "limit", ""
            return "stopped", "case %d, expected %s: %s" % (i + 1, e, err.strip()[:300])
        good = near(m, lines[i], e[1], e[2]) if isinstance(e, tuple) else lines[i] == e
        if not good:
            return "wrong", "case %d: expected %s, got %s" % (
                i + 1, float(e[1]) if isinstance(e, tuple) else e, lines[i])
    if stops and "this implementation does not hold it" in err:
        return "limit", ""
    if stops and (status != "70" or len(lines) > len(expected)):
        return "not stopped", "the last statement violates a constraint"
    if not stops and (status != "0" or len(lines) != len(expected)):
        return "stopped", err.strip()[:300]
    return None


def native(a, work, name, options):
    base = os.path.join(work, name)
    exe = base + ".exe"
    c = subprocess.run([a.j73n, "compile"] + options + ["-o", exe, base + ".jov"], capture_output=True)
    if c.returncode != 0:
        text = c.stderr.decode("latin-1")
        return "", text, "unsupported" if "not yet supported: " in text else "REJECTED"
    r = subprocess.run([exe], stdin=subprocess.DEVNULL, capture_output=True, timeout=60)
    try:
        os.remove(exe)
    except PermissionError:
        pass                    # Windows can hold a program for a moment after its end
    return tuple(x.decode("latin-1").replace("\r\n", "\n") for x in (r.stdout, r.stderr)) + (str(r.returncode),)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--seeds", required=True)
    ap.add_argument("--profile", default="j73-64", choices=sorted(exact_gen.PROFILES))
    ap.add_argument("--j73n", default="")
    ap.add_argument("--options", default="-O0;-O2")
    ap.add_argument("--jvm", default=os.path.join(os.path.dirname(ROOT), "J73-jvm"))
    ap.add_argument("--java", default="java")
    ap.add_argument("--jobs", type=int, default=6)
    ap.add_argument("--show", type=int, default=10)
    ap.add_argument("--work", default="", help="a directory that does not exist yet")
    a = ap.parse_args()
    a.jvm = os.path.abspath(a.jvm)
    if a.j73n:
        a.j73n = os.path.abspath(a.j73n)
        if a.profile != "j73-64":
            ap.error("J73-native has the profile j73-64 only")
    lo, _, hi = a.seeds.partition("-")
    names = ["seed%d" % s for s in range(int(lo), int(hi or lo) + 1)]
    work = os.path.join(ROOT, "build", "exact", a.profile)
    if a.work:
        work = os.path.abspath(a.work)
    else:
        shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    begin = time.monotonic()
    programs = {}
    for n in names:
        text, lines, stops = exact_gen.generate(int(n[4:]), a.profile)
        programs[n] = lines, stops
        with open(os.path.join(work, n + ".jov"), "w", encoding="latin-1", newline="\n") as f:
            f.write(text)
    parts = [os.path.join(a.jvm, "target", d) for d in ("classes", "test-classes")]
    classes = os.path.join(work, "classes")
    javac = os.path.join(os.path.dirname(a.java), "javac") if os.path.dirname(a.java) else "javac"
    subprocess.run([javac, "-cp", os.pathsep.join(parts), "-d", classes, os.path.join(HERE, "ExactRun.java")], check=True)
    path = os.pathsep.join([classes] + parts)
    size = max(1, min(200, -(-len(names) // a.jobs)))
    chunks = [names[i:i + size] for i in range(0, len(names), size)]
    m = exact_gen.Machine(a.profile)
    sets = [s.split() for s in a.options.split(";")]
    counts = collections.defaultdict(collections.Counter)
    shown = collections.Counter()
    reasons = collections.Counter()

    def report(engine, n, result):
        kind, text = result or ("right", "")
        counts[engine][kind] += 1
        if kind == "unsupported" and engine == "jvm":
            reasons[text] += 1
        if kind not in ("right", "limit", "unsupported") and not kind.startswith("unsupported"):
            shown[engine] += 1
            if shown[engine] <= a.show:
                print("%s %s: %s: %s" % (n, engine, kind, text), flush=True)

    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        list(pool.map(lambda c: subprocess.run([a.java, "-cp", path, "ExactRun", a.profile, work] + c, check=True,
                                               cwd=a.jvm), chunks))
        for n in names:
            for engine in ("interp", "jvm"):
                got = [read(os.path.join(work, "%s.%s.%s" % (n, engine, x))) for x in ("out", "err", "exit")]
                report(engine, n, judge(m, *programs[n], *got))
        if a.j73n:
            runs = pool.map(lambda i: native(a, work, names[i], sets[i % len(sets)]), range(len(names)))
            for n, got in zip(names, runs):
                report("native", n, judge(m, *programs[n], *got))
    for text, k in reasons.most_common(12):
        print("%5d  not supported by the bytecode compiler: %s" % (k, text))
    for engine, c in counts.items():
        print("%s, %s, seeds %s, %d values: %s" % (a.profile, engine, a.seeds, sum(len(p[0]) for p in programs.values()),
              ", ".join("%d %s" % (n, k) for k, n in c.most_common())))
    print("%.0f s" % (time.monotonic() - begin))
    return 1 if shown else 0


if __name__ == "__main__":
    sys.exit(main())

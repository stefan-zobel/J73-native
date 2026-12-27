#!/usr/bin/env python3
"""Compares J73-native with the interpreter of J73-jvm (profile j73-64) on random programs.

The programs come from the generator of J73-jvm (--generator jvm: control flow, subroutines and
their parameters, small numbers), from its second generator (--generator structure: data, parameters
and function results of all types, blocks, type names, defines, aborts, several modules), or from
tools/fuzz_gen.py (--generator values: numbers of every size, conversions, bits, characters, the
layout of tables). Each program is compiled and run;
standard output, standard error and the exit status must be those of the interpreter, and a
program that the interpreter rejects must be rejected. Some programs are counted, but are no
failure: those that J73-native does not translate, those that reach a documented limit, and those
for which the interpreter and the bytecode compiler of J73-jvm differ and J73-native does what the
compiler does. The option sets of --options are used in turn, by the number of the seed.

J73-jvm must have been built with its tests (target/classes and target/test-classes).

The work directory (--work, or build/fuzz/GENERATOR) keeps the programs that do not pass. A
directory in main memory makes a long run faster.

usage: fuzz.py --j73n EXE --seeds A-B [--generator jvm|structure|values] [--jvm DIR] [--java JAVA] [--jobs N]
               [--options="-O0;-O2"] [--cc CC] [--show N] [--work DIR]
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


def read(path):
    with open(path, "rb") as f:
        return f.read().replace(b"\r\n", b"\n")


def prepare(a, work):
    """Compiles FuzzOracle; the class path for it."""
    target = os.path.join(a.jvm, "target")
    parts = [os.path.join(target, "classes"), os.path.join(target, "test-classes")]
    classes = os.path.join(work, "oracle-classes")
    javac = os.path.join(os.path.dirname(a.java), "javac") if os.path.dirname(a.java) else "javac"
    subprocess.run([javac, "-cp", os.pathsep.join(parts), "-d", classes, os.path.join(HERE, "FuzzOracle.java")],
                   check=True)
    return os.pathsep.join([classes] + parts)


def record(a, class_path, work, seeds):
    """Writes the programs of these seeds and what the interpreter does with them."""
    if a.generator != "values":
        args = ["generate" if a.generator == "jvm" else "structure", work, "%d-%d" % (seeds[0], seeds[-1])]
    else:
        sys.path.insert(0, HERE)
        import fuzz_gen
        for s in seeds:
            with open(os.path.join(work, "seed%d.jov" % s), "w", encoding="latin-1", newline="\n") as f:
                f.write(fuzz_gen.generate(s))
        args = ["record", work] + ["seed%d" % s for s in seeds]
    subprocess.run([a.java, "-cp", class_path, "FuzzOracle"] + args, check=True, cwd=a.jvm)


def first_difference(what, x, y):
    xs, ys = x.split(b"\n"), y.split(b"\n")
    for i in range(max(len(xs), len(ys))):
        p = xs[i] if i < len(xs) else b"<end>"
        q = ys[i] if i < len(ys) else b"<end>"
        if p != q:
            return "%s line %d: expected %r, got %r" % (what, i + 1, p[:160], q[:160])
    return None


def units(work, seed):
    """The source files of a program: the main program module first."""
    names = [os.path.join(work, "%s%d.jov" % (n, seed)) for n in ("seed", "POOL", "MOD")]
    return [n for n in names if os.path.exists(n)]


def check(a, work, seed, options):
    """What J73-native does with the program of a seed: (kind, text)."""
    base = os.path.join(work, "seed%d" % seed)
    status = read(base + ".exit").decode()
    if status == "rejected":
        c = subprocess.run([a.j73n, "check"] + units(work, seed), capture_output=True)
        return ("rejected by both", "") if c.returncode != 0 else ("fail", "only the interpreter rejects the program: "
                + read(base + ".err").decode("latin-1")[:300])
    if not status.lstrip("-").isdigit():
        return "oracle " + status, read(base + ".err").decode("latin-1")[:300]
    exe = base + ".exe"
    cmd = [a.j73n, "compile"] + options + ["-o", exe]
    if a.cc:
        cmd += ["--cc", a.cc]
    c = subprocess.run(cmd + units(work, seed), capture_output=True)
    text = c.stderr.decode("utf-8", "replace")
    if c.returncode != 0:
        if "not yet supported: " in text:
            return "unsupported", text.split("not yet supported: ", 1)[1].splitlines()[0]
        return "compile error", text[:600]
    if "warning" in text and "-W" in text:
        return "C warning", text[:600]
    try:
        r = subprocess.run([exe], stdin=subprocess.DEVNULL, capture_output=True, timeout=60, cwd=work)
    except subprocess.TimeoutExpired:
        return "fail", "time limit"
    finally:
        if os.path.exists(exe):
            os.remove(exe)
    if b"this implementation does not hold it" in r.stderr:
        # a documented limit: fixed intermediate values of more than 63 bits
        return "limit", ""
    if os.path.exists(base + ".exit2") and read(base + ".exit2").decode() == str(r.returncode) \
            and read(base + ".out2") == r.stdout.replace(b"\r\n", b"\n") \
            and read(base + ".err2") == r.stderr.replace(b"\r\n", b"\n"):
        return "as the compiler of J73-jvm, not as its interpreter", ""
    why = [first_difference("stdout", read(base + ".out"), r.stdout.replace(b"\r\n", b"\n")),
           first_difference("stderr", read(base + ".err"), r.stderr.replace(b"\r\n", b"\n"))]
    if int(status) != r.returncode:
        why.append("exit: expected %s, got %d" % (status, r.returncode))
    why = [w for w in why if w]
    return ("fail", "; ".join(why)) if why else ("pass", "")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--j73n", required=True)
    ap.add_argument("--seeds", required=True)
    ap.add_argument("--generator", choices=("jvm", "structure", "values"), default="jvm")
    ap.add_argument("--jvm", default=os.path.join(os.path.dirname(ROOT), "J73-jvm"))
    ap.add_argument("--java", default="java")
    ap.add_argument("--jobs", type=int, default=8)
    ap.add_argument("--options", default="-O0;-O2")
    ap.add_argument("--cc", default="")
    ap.add_argument("--show", type=int, default=10)
    ap.add_argument("--work", default="", help="a directory that does not exist yet")
    a = ap.parse_args()
    a.j73n = os.path.abspath(a.j73n)
    a.jvm = os.path.abspath(a.jvm)
    lo, _, hi = a.seeds.partition("-")
    seeds = list(range(int(lo), int(hi or lo) + 1))
    sets = [s.split() for s in a.options.split(";")]
    work = os.path.join(ROOT, "build", "fuzz", a.generator + ("-" + os.path.basename(a.cc) if a.cc else ""))
    if a.work:
        work = os.path.abspath(a.work)
    else:
        shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    begin = time.monotonic()
    class_path = prepare(a, work)
    size = max(1, min(200, -(-len(seeds) // a.jobs)))
    chunks = [seeds[i:i + size] for i in range(0, len(seeds), size)]
    with concurrent.futures.ThreadPoolExecutor(min(a.jobs, 6)) as pool:
        list(pool.map(lambda c: record(a, class_path, work, c), chunks))
    middle = time.monotonic()
    counts = collections.Counter()
    reasons = collections.Counter()
    statuses = collections.Counter()
    shown = 0
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        rows = pool.map(lambda s: (s, sets[s % len(sets)]) + check(a, work, s, sets[s % len(sets)]), seeds)
        for seed, options, kind, text in rows:
            counts[kind] += 1
            base = os.path.join(work, "seed%d" % seed)
            statuses[read(base + ".exit").decode()] += 1
            if kind == "pass":
                for name in units(work, seed) + [base + ext for ext in (".out", ".err", ".exit")]:
                    os.remove(name)
            elif kind in ("limit", "rejected by both") or kind.startswith("as the compiler"):
                pass
            elif kind == "unsupported":
                reasons[text] += 1
            elif shown < a.show:
                shown += 1
                print("seed %d (%s): %s: %s" % (seed, " ".join(options), kind, text), flush=True)
    for reason, n in reasons.most_common(20):
        print("%5d  not yet supported: %s" % (n, reason))
    print("exit status of the programs: " + ", ".join("%s: %d" % s for s in statuses.most_common()))
    print("seeds %s: %s (oracle %.0f s, native %.0f s)" % (a.seeds,
          ", ".join("%d %s" % (n, k) for k, n in counts.most_common()), middle - begin, time.monotonic() - middle))
    return 1 if shown else 0


if __name__ == "__main__":
    sys.exit(main())

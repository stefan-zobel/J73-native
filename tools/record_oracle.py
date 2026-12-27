#!/usr/bin/env python3
"""Records what J73-jvm does with the complete programs of its corpus under the profile j73-64.

For every case of testdata/golden and testdata/constructs of J73-jvm, for every program of
testdata/runtime (one for each run-time constraint) and for every case of tests/programs (the
suite "native"), the program is run with `j73 run --profile j73-64`; standard
output, standard error and the exit status are written to tests/oracle/SUITE/CASE/. These files
are the expectations of the tests of J73-native. With --only the summary is left as it is.

usage: record_oracle.py [--jvm DIR] [--java JAVA] [--jobs N] [--only SUBSTRING]
"""
import argparse
import concurrent.futures
import json
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
FALLBACK = "; the program runs with the interpreter"


def cases(testdata):
    """The cases: (suite, id below the suite, folder), for every folder with a case.json."""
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


def device_classes(jar, java, work_root):
    """Compiles the devices of tests/devices/java for J73-jvm; the folder of the classes."""
    source = os.path.join(ROOT, "tests", "devices", "java")
    target = os.path.join(work_root, "device-classes")
    shutil.rmtree(target, ignore_errors=True)
    shutil.copytree(os.path.join(source, "META-INF"), os.path.join(target, "META-INF"))
    javac = os.path.join(os.path.dirname(java), "javac") if os.path.dirname(java) else "javac"
    files = [os.path.join(source, "devices", n) for n in sorted(os.listdir(os.path.join(source, "devices")))]
    subprocess.run([javac, "-cp", jar, "-d", target] + files, check=True)
    return target


def record(case, testdata, jar, java, work_root, classes):
    suite, ident, pdir = case
    source = os.path.join(pdir, "src.jov")
    meta = {}
    if os.path.isfile(pdir):
        source, pdir = pdir, os.path.join(pdir, "none")
    else:
        with open(os.path.join(pdir, "case.json"), encoding="utf-8") as f:
            meta = json.load(f)
    work = os.path.join(work_root, suite, ident)
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    files = os.path.join(pdir, "files")
    if os.path.isdir(files):
        for name in os.listdir(files):
            shutil.copy(os.path.join(files, name), os.path.join(work, name))
    for name in meta.get("data", []):
        shutil.copy(os.path.join(testdata, "data", name), os.path.join(work, name))
    sources = [source]
    sources += [os.path.join(pdir, u) for u in meta.get("units", [])]
    sources += [os.path.join(testdata, "golden", "lib", u) for u in meta.get("lib", [])]
    args = []
    if os.path.isfile(os.path.join(pdir, "args.txt")):
        with open(os.path.join(pdir, "args.txt"), encoding="utf-8", newline="") as f:
            args = f.read().splitlines()
    stdin = b""
    if os.path.isfile(os.path.join(pdir, "stdin.txt")):
        with open(os.path.join(pdir, "stdin.txt"), "rb") as f:
            stdin = f.read()
    cmd = [java, "-jar", jar, "run", "--profile", "j73-64"] + sources
    if meta.get("devices"):
        # the case uses devices of the tests: J73-jvm finds their Java classes on the class path
        cmd = [java, "-cp", jar + os.pathsep + classes, "org.j73.cli.J73", "run", "--profile", "j73-64"] + sources
    if meta.get("backend"):
        # the case names the back end of J73-jvm to follow, where its two back ends differ
        cmd[cmd.index("run") + 1:cmd.index("run") + 1] = ["--backend", meta["backend"]]
    if args:
        cmd += ["--"] + args
    try:
        r = subprocess.run(cmd, input=stdin, capture_output=True, cwd=work, timeout=600)
        out, err, status = r.stdout, r.stderr, r.returncode
    except subprocess.TimeoutExpired:
        out, err, status = b"", b"TIMEOUT\n", -1
    err = err.replace(b"\r\n", b"\n")
    lines = err.split(b"\n")
    fallback = bool(lines) and lines[0].endswith(FALLBACK.encode())
    if fallback:
        err = b"\n".join(lines[1:])
    target = os.path.join(ROOT, "tests", "oracle", suite, ident)
    os.makedirs(target, exist_ok=True)
    with open(os.path.join(target, "stdout.txt"), "wb") as f:
        f.write(out)
    with open(os.path.join(target, "stderr.txt"), "wb") as f:
        f.write(err)
    with open(os.path.join(target, "exit.txt"), "wb") as f:
        f.write(b"%d\n" % status)
    shutil.rmtree(work, ignore_errors=True)
    same = None
    expected = os.path.join(pdir, "stdout.txt")
    if os.path.isfile(expected):
        with open(expected, "rb") as f:
            same = f.read() == out
    return suite, ident, status, same, fallback, meta.get("profile", "j73-32")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--jvm", default=os.path.join(os.path.dirname(ROOT), "J73-jvm"))
    ap.add_argument("--java", default="java")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--only", default="")
    a = ap.parse_args()
    testdata = os.path.join(a.jvm, "testdata")
    jar = os.path.join(a.jvm, "target", "j73-jvm.jar")
    work_root = os.path.join(ROOT, "build", "oracle-work")
    todo = [c for c in cases(testdata) if a.only in c[0] + "/" + c[1]]
    rows = []
    classes = device_classes(jar, a.java, work_root)
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for row in pool.map(lambda c: record(c, testdata, jar, a.java, work_root, classes), todo):
            rows.append(row)
    if not a.only:
        with open(os.path.join(ROOT, "tests", "oracle", "summary.tsv"), "w", encoding="utf-8", newline="\n") as f:
            f.write("suite\tcase\texit\tsame_as_recorded_stdout\tinterpreter\tprofile_of_case\n")
            for suite, ident, status, same, fallback, profile in rows:
                f.write("%s\t%s\t%d\t%s\t%s\t%s\n" % (suite, ident, status,
                        "-" if same is None else "yes" if same else "no", "yes" if fallback else "no", profile))
    print(len(rows), "cases,", sum(1 for r in rows if r[3] is False), "differ from the recorded stdout,",
          sum(1 for r in rows if r[4]), "ran with the interpreter")


if __name__ == "__main__":
    sys.exit(main())

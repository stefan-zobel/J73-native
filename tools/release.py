#!/usr/bin/env python3
"""Pack the archive of a release from a finished build.

  python tools/release.py windows --gcc DIR   build/j73-native-VERSION-windows-x64.zip
  python tools/release.py linux               build/j73-native-VERSION-linux-x64.tar.gz

VERSION is the version in CMakeLists.txt. The files come from build/win-gcc or build/linux-gcc,
which must be up to date (cmake --build --preset ...). DIR is the winlibs distribution named in
packaging/gcc-notice.txt; the archive for Windows gets the part of it that j73n needs: the C
compiler, the assembler, the linker, the static libraries, and the headers of the C library and
of windows.h and winsock2.h for devices written in C.
"""
import argparse, io, os, re, subprocess, sys, tarfile, zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TARGET = "x86_64-w64-mingw32"
C_HEADERS = """assert complex ctype errno fenv float inttypes iso646 limits locale math setjmp signal
stdalign stdarg stdatomic stdbool stddef stdint stdio stdlib stdnoreturn string tgmath time uchar
wchar wctype winsock2 ws2tcpip windows process io conio""".split()
LIBRARIES = """crt2.o libm.a libmingw32.a libmingwex.a libmsvcrt.a libmcfgthread.a libadvapi32.a
libkernel32.a libntdll.a libshell32.a libuser32.a libws2_32.a""".split()
CC1_FILES = """cc1.exe collect2.exe lto-wrapper.exe liblto_plugin.dll libgcc_s_seh-1.dll libgmp-10.dll
libiconv-2.dll libisl-23.dll libmcfgthread-2.dll libmpc-3.dll libmpfr-6.dll libwinpthread-1.dll
libz.dll libzstd.dll""".split()
BINUTILS_FILES = """as.exe ld.exe libiconv-2.dll libintl-8.dll libmcfgthread-2.dll libz.dll
libzstd.dll""".split()


def path(*parts):
    return os.path.join(ROOT, *parts)


def gcc_files(gcc):
    """Pairs of a file and its name in the directory gcc of the archive."""
    exe = os.path.join(gcc, "bin", "gcc.exe")
    version = subprocess.run([exe, "-dumpfullversion"], capture_output=True, text=True, check=True).stdout.strip()
    internal = f"lib/gcc/{TARGET}/{version}"
    names = ["bin/" + n for n in ("gcc.exe", "libiconv-2.dll", "libmcfgthread-2.dll")]
    names += [f"libexec/gcc/{TARGET}/{version}/{n}" for n in CC1_FILES]
    names += [f"{TARGET}/bin/{n}" for n in BINUTILS_FILES]
    names += [f"{internal}/{n}" for n in ("crtbegin.o", "crtend.o", "libgcc.a", "libgcc_eh.a")]
    names += [f"{TARGET}/lib/{n}" for n in LIBRARIES] + ["lib/libstdc++.a"]
    for base, _, files in os.walk(os.path.join(gcc, internal, "include")):
        names += [os.path.relpath(os.path.join(base, f), gcc).replace(os.sep, "/") for f in files]
    source = "".join(f"#include <{h}.h>\n" for h in C_HEADERS)
    rule = subprocess.run([exe, "-std=c11", "-M", "-xc", "-"], input=source, capture_output=True,
                          text=True, check=True).stdout
    for f in re.split(r"(?<!\\)\s+", rule.replace("\\\n", " ")):
        f = f.replace("\\ ", " ")
        if f and f not in ("-", "-:"):
            name = os.path.relpath(os.path.realpath(f), os.path.realpath(gcc)).replace(os.sep, "/")
            if name.startswith(".."):
                sys.exit(f"{f} is outside {gcc}")
            names.append(name)
    return [(os.path.join(gcc, n), "gcc/" + n) for n in sorted(set(names))]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("system", choices=("windows", "linux"))
    ap.add_argument("--gcc")
    a = ap.parse_args()
    windows = a.system == "windows"
    if windows and not a.gcc:
        ap.error("--gcc is missing")
    with open(path("CMakeLists.txt"), encoding="utf-8") as f:
        version = re.search(r"project\(\S+ VERSION (\S+)", f.read()).group(1)
    build = path("build", "win-gcc" if windows else "linux-gcc")
    program = "j73n.exe" if windows else "j73n"
    said = subprocess.run([os.path.join(build, program), "--version"], capture_output=True, text=True).stdout.strip()
    if said != "J73-native " + version:
        sys.exit(f"{build} holds {said!r}, not version {version}; build it first")
    files = [(os.path.join(build, n), "bin/" + n) for n in (program, "libj73rt.a", "j73rt.h", "j73bus.h")]
    files += [(path("LICENSE"), "LICENSE"), (path("README.md"), "docs/README.md"),
              (path("docs", "bus.md"), "docs/bus.md"), (path("docs", "status.md"), "docs/status.md")]
    files += [(path("packaging", "examples", n), "examples/" + n) for n in os.listdir(path("packaging", "examples"))]
    if windows:
        files += gcc_files(a.gcc)
        files += [(path("packaging", "gcc-notice.txt"), "gcc/NOTICE.txt")]
        files += [(path("packaging", "licenses", n), "gcc/licenses/" + n)
                  for n in os.listdir(path("packaging", "licenses"))]
    files.sort(key=lambda f: f[1])
    with open(path("packaging", f"readme-{a.system}.txt"), encoding="utf-8") as f:
        readme = f.read().replace("@VERSION@", version)
    top = f"j73-native-{version}"
    if windows:
        archive = path("build", f"{top}-windows-x64.zip")
        with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            z.writestr(f"{top}/README.txt", readme.replace("\n", "\r\n"))
            for source, name in files:
                z.write(source, f"{top}/{name}")
    else:
        archive = path("build", f"{top}-linux-x64.tar.gz")
        with tarfile.open(archive, "w:gz") as t:
            def add(name, data, mode):
                info = tarfile.TarInfo(f"{top}/{name}")
                info.size, info.mode = len(data), mode
                info.mtime = int(os.path.getmtime(os.path.join(build, program)))
                t.addfile(info, io.BytesIO(data))
            add("README.txt", readme.encode(), 0o644)
            for source, name in files:
                with open(source, "rb") as f:
                    add(name, f.read(), 0o755 if name == "bin/j73n" else 0o644)
    print(f"{archive}: {len(files) + 1} files, {os.path.getsize(archive)} bytes")


if __name__ == "__main__":
    main()

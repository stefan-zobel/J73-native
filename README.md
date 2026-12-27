# J73-native

A compiler for JOVIAL (J73), MIL-STD-1589C, that produces native programs for Linux and Windows
on x86-64. It is written in C++20 and uses no libraries beyond the C++ standard library.

J73-native translates a J73 program to C and has a C compiler (GCC or Clang) make the native
program:

```
J73 source -> front end -> intermediate representation -> C -> GCC or Clang -> native program
```

The state of the parts, and how each was checked, is in [`docs/status.md`](docs/status.md).

## The target machine

J73 leaves the properties of the machine to the implementation (MIL-STD-1589C 1.4). J73-native
has one target machine: 64-bit words, 8-bit bytes, addresses that count bytes, integers and
fixed values of up to 63 bits plus sign, IEEE 754 floating values with 24 or 53 mantissa bits.
These are the implementation parameters of the profile `j73-64` of
[J73-jvm](https://github.com/stefan-zobel/J73-jvm), and J73-native is checked against J73-jvm
under that profile: the same program gives the same output, the same run-time error messages and
the same exit status.

## Installing

The [releases](https://github.com/stefan-zobel/J73-native/releases/latest) have an archive for each
system; unpack it anywhere and call `bin/j73n`, or put the directory `bin` on the search path.

- **Linux** (`j73-native-VERSION-linux-x64.tar.gz`): needs glibc 2.38 or later and the GCC of the
  system with its C++ library, for example `sudo apt install g++`.
- **Windows** (`j73-native-VERSION-windows-x64.zip`): nothing else is needed. The archive has a small
  GCC of its own, which `j73n` finds by itself.

## Using

```
j73n run hello.jov                         translate and run
j73n compile -o hello hello.jov            make the native program hello
j73n compile -O -o hello hello.jov         the same, optimized
j73n compile --emit-c hello.c hello.jov    write the C program only
j73n check --bound hello.jov               analyze, and show the names and types
j73n compile --device TANK --link tank.c -o control control.jov
                                           with a device of the bus library written in C
```

Options for the speed of the program, for `compile` and `run`:

| Option | Meaning |
|---|---|
| `-O0` | no optimization, the best for a debugger; the default |
| `-O1`, `-O2`, `-O3` | more and more optimization; `-O` is `-O2`, the usual choice |
| `-Os` | optimize for size; the programs run much slower and are hardly smaller |
| `--march NAME` | use the instructions of this processor; the program may not start on an older one |
| `--mtune NAME` | arrange the instructions for this processor; the program still runs on others |

`NAME` is a name that the C compiler knows, such as `x86-64-v3`, or `native` for the processor of
this computer. The list is fixed: other options of the C compiler, such as `-ffast-math`, could
change the results of floating formulas and are not passed on. The run-time library is built
once and does not depend on these options.

The bus library J73BUS and how a device is written are described in [`docs/bus.md`](docs/bus.md).

`j73n` calls the GCC that comes with the release for Windows, and otherwise the `gcc` of the search
path; the option `--cc` of `compile` or the environment variable `J73_CC` names another C compiler. The programs are built with debugging information that refers to the J73 source, so
a debugger stops at J73 lines:

```
gdb ./hello
(gdb) break hello.jov:8
(gdb) run
```

## Building

A C++20 compiler, CMake 3.22 or later and Ninja are needed.

```
cmake --preset win-gcc          # Windows, MinGW-w64 GCC; or linux-gcc, linux-clang
cmake --build --preset win-gcc
ctest --preset win-gcc
```

The build makes the compiler `j73n` and, next to it, the run-time library `libj73rt.a` with its
header `j73rt.h`.

`tools/release.py` packs the archive of a release from a finished build.

`ctest` runs the unit test of the exact numbers and checks some options of the command line. The
comparisons with J73-jvm need Python 3 and the repository of J73-jvm next to this one
(`../J73-jvm`):

```
python tools/compare_frontend.py --check --j73n build/win-gcc/j73n.exe    # needs Java for the first run
python tools/run_programs.py --j73n build/win-gcc/j73n.exe
python tools/fuzz.py --j73n build/win-gcc/j73n.exe --seeds 1-200          # random programs; needs Java
python tools/exact.py --j73n build/win-gcc/j73n.exe --seeds 1-200         # random formulas, values computed exactly
```

## License

Apache License 2.0, see [`LICENSE`](LICENSE). The compools in `lib/` are those of J73-jvm.
The GCC in the release for Windows is a separate program under its own licenses, see
[`packaging/gcc-notice.txt`](packaging/gcc-notice.txt).

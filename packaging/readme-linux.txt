J73-native @VERSION@

A compiler for JOVIAL (J73), as defined by MIL-STD-1589C, that produces native programs for
Linux on x86-64. Unpack the archive anywhere. It needs glibc 2.38 or later and GCC with the C++
library, for example

  sudo apt install g++

  bin/j73n run examples/hello.jov                  translate and run
  bin/j73n compile -O -o hello examples/hello.jov  make an optimized native program

  bin/        the compiler j73n and the run-time library of the programs
  docs/       README.md with all options, bus.md on the bus library, status.md on what is supported
  examples/   a first program
  LICENSE     the Apache License 2.0, for J73-native

To use another compiler, such as Clang, set the environment variable J73_CC to its name. On a
system with an older glibc, build J73-native from its source.

J73-native @VERSION@

A compiler for JOVIAL (J73), as defined by MIL-STD-1589C, that produces native programs for
64-bit Windows 10 or later. Unpack the archive anywhere; nothing else has to be installed.

  bin\j73n run examples\hello.jov                      translate and run
  bin\j73n compile -O -o hello.exe examples\hello.jov  make an optimized native program

The programs need no other files and run on computers without J73-native.

  bin\        the compiler j73n and the run-time library of the programs
  gcc\        the C compiler that j73n uses, a small part of GCC; see gcc\NOTICE.txt
  docs\       README.md with all options, bus.md on the bus library, status.md on what is supported
  examples\   a first program
  LICENSE     the Apache License 2.0, for J73-native

To use another GCC or Clang, set the environment variable J73_CC to its path. The programs hold
debugging information for the J73 source lines; a debugger such as GDB is not included.

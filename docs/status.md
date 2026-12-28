# Status

This file records what of J73-native exists and how it was checked.

## What the back end does not translate yet

No program of the corpus is rejected. The compiler rejects the following with `not yet supported`:

- bit strings of more than 64 bits, also as the result of `REP`;
- a table bound by value whose size is known only when the program runs (an actual table that is
  itself a formal table with `*` dimensions);
- an entry of a parallel table with more than one word per entry as an actual parameter bound by
  reference: its words lie apart (2.1.2.2). It can be assigned and bound by value;
- an item of a tight table as the actual parameter of an item bound by reference, if the item has
  the size of the formal parameter and its subscript is not known at compile time: whether it
  begins a word depends on the subscript;
- the function result of an enclosing subroutine assigned in a nested subroutine;
- a block bound by value or result;
- the conversion of a bit string to a status type with a specified representation;
- a routine of J73IO or J73BUS or a machine-specific function as an actual parameter.

A fixed sum, difference or product that needs more than 63 bits is computed exactly where it is
the operand of a conversion or is stored, and is rounded once. Elsewhere, for example as a factor
of another product, such a value stops the program with the message `a fixed value needs more than
63 bits; this implementation does not hold it`. A conversion of the inner formula, as in
`(* A 15,7 *)(XX * YY) * ZZ`, avoids that.

## Known differences from J73-jvm

- **Addresses.** The address of a data object without an absolute address can differ from the
  one J73-jvm gives it: static data is allocated in the order in which the translation meets it,
  and only the invocations with data in the storage have a frame. A program that only compares
  addresses, or takes their differences within one object, does not notice.
- **Devices of the bus library.** A device of J73BUS is written in C, not in Java, and is named
  when the program is translated ([`bus.md`](bus.md)). The device `MIL1553` rejects every window,
  as it does in J73-jvm under the profile `j73-64`; the bus simulator is not part of J73-native.
- **Storage beyond its end.** J73-jvm stops a program that reads or writes beyond the last word
  of the storage through a table that a pointer designates; J73-native checks the pointer, not
  the words after it.
- **Mathematical functions and a floating power.** `SIN`, `COS`, `EXP`, `LN` and the others, and
  `**` with a floating exponent, call the C library, where J73-jvm calls `java.lang.Math`.
  Neither fixes the last bit of the result. The programs of the corpus print the same digits.
- **Two errors in one formula.** Where both operands of an operator stop the program, for example
  one with a value too small for F 24 and one with a result below the range of F 53, J73-native can
  report the other one of the two errors than J73-jvm: C does not fix the order in which operands
  are evaluated.
- **Characters above 255 in a source text** count as one character each in positions, but a
  character literal holds `?` for them.

## How the front end was checked

The front end is a port of the front end of J73-jvm, file by file. `tools/compare_frontend.py`
gives every source file of the corpus of J73-jvm (the examples of the language documents, the
conformance cases, the complete programs, the examples of the book) to both implementations and
compares standard output, standard error and the exit status:

- `parse --tokens --ast`: the symbols and the syntax tree;
- `check --tokens --ast --bound` (J73-jvm with `--profile j73-64`): in addition the bound tree
  with the types, compile-time values and storage layout, and the semantic diagnostics.

Both comparisons show no difference, on Windows (MinGW-w64 GCC) and on Linux (GCC and Clang).
The unit test `bignum` checks the exact numbers against results of `java.math`
(`tools/BignumCases.java` writes them).

## The oracle for complete programs

`tools/record_oracle.py` runs every complete program of the corpus (`testdata/golden`,
`testdata/constructs`) with J73-jvm under the profile `j73-64` and records standard output,
standard error and the exit status in `tests/oracle/`. `tests/oracle/summary.tsv` lists the cases.
The programs of `testdata/runtime`, one for each run-time constraint of the standard, are recorded
in the same way (the suite `runtime`): each must stop with the message and the exit status of
J73-jvm.

`tests/programs` holds further programs, for constructs that the corpus uses in few ways or not at
all: tables, entries and blocks as a whole and as parameters, items that share bits, overlays,
`REP`, `LOC` and pointers, the data of enclosing subroutines, `ABORT`, statement names and
subroutines as parameters, values at the limits of their types, and modules. They form the suite
`native`; their expectations are recorded from J73-jvm in the same way. Some of them need a J73-jvm
later than 0.9.0. A case that names `"backend": "interp"` in `case.json` is recorded with the
interpreter.

## How the back end was checked

`tools/run_programs.py` translates and runs every complete program of the corpus and compares
standard output, standard error and the exit status with the oracle. All 487 programs (415 of
the corpus, 28 for the run-time constraints, 44 of `tests/programs`) give the same result as
J73-jvm; the compiler reports `not yet supported` for none of them. `tests/pass/programs.txt` lists
the programs that pass; a listed program that no longer passes is reported as a regression.

Standard error includes what the translation prints, so a warning of the C compiler about the
generated C program makes a case fail: the C programs compile without warnings.

All programs give this result without optimization and with `-O`, on Windows with MinGW-w64 GCC and
on Linux with GCC, and with `-O` on Linux with the C programs compiled by Clang (`--cc clang`). The
other optimization options (`--options`) were compared in the same way, but not after every change.

`ctest` checks that `j73n` refuses options outside its list and passes the name of a processor on.

That the comparison notices errors was tried with errors put into the run-time library and the
compiler on purpose, such as a range check that always passes: each made programs fail.

A debugger stops at J73 lines: with `break hello.jov:6`, GDB stops at each execution of line 6 and
shows the values of the variables, on Windows and on Linux.

## Random programs

`tools/exact.py` checks values without a J73 implementation as the reference: `tools/exact_gen.py`
writes random formulas (integers, floating and fixed values, bits, characters, relations,
conversions, storage in packed items, edited output, mathematical functions) and computes their
values itself, with exact fractions, from the rules of MIL-STD-1589C. So it finds errors that
J73-jvm and J73-native have in common. It runs both engines of J73-jvm, under the profile j73-64
also J73-native. A quotient `fixed / integer` as the operand of a fixed conversion is left out
where 5.1.3 allows two readings.

`tools/fuzz.py` compares J73-native with the interpreter of J73-jvm on random programs, with
several optimization options in turn. The programs come from three generators:

- the generator of J73-jvm (`--generator jvm`): control flow, subroutines and all kinds of
  parameters, tables, pointers, overlays, with small numbers;
- the second generator of J73-jvm (`--generator structure`): items, tables, parameters and function
  results of all types, type names, constant tables and presets, blocks, `REP`, `LOC` and untyped
  pointers, functions within formulas, defines, aborts, and programs of three modules;
- `tools/fuzz_gen.py` (`--generator values`): integers of 1 to 63 bits, fixed and floating values,
  bit and character strings, their conversions, and tables of every structure and packing, also
  with items that share bits.

Several thousand of these programs, on Windows and on Linux, give the same result as J73-jvm, except
a few percent that J73-native does not translate or that stop at the limit of 63 bits (see below).

## Rules that are easy to miss

- **Results too small for a double.** A result of `EXP`, `ARCTAN2` or a floating power that the
  library rounds to zero because it is too small is an error (5.1.2) and stops the program.
- **Bits that are no floating value.** The bits of an infinity or a NaN are rejected in a constant.
  During execution they stop the program where it uses them as a value, whether a conversion,
  `REP`, an overlay or an item that shares the bits put them there. An output parameter may be
  undefined on entry (2.1), so such bits do not stop the invocation; a subroutine that reads the
  parameter before it assigns a value goes on with them. The check costs only programs that read
  floating values from words, not those with items and tables held as C variables and arrays.
- **Presets of overlapping data.** Two presets must not give the same bit a value (2.1.6), neither
  through an overlay-declaration nor through items of a table entry that share bits
  (`src/sema/preset_overlaps.cpp`).

## How some constructs are translated

- **Tables as arrays.** A table of which the program only uses the items, one entry at a time,
  becomes one C array for each item, with elements of 8, 16, 32 or 64 bits, `float`, `double` or
  characters: the item `XX` of the table `TAB` is `w_TAB_XX[entry]`, also in the debugger. The
  table keeps the words of its layout where the program can see them: a formal table, a component
  of a block, a table to which `LOC`, `REP` or an overlay-declaration applies, that is used as a
  whole, whose items share bits (within an entry, or between the variable-length entries of a
  specified table), or of which an item or entry is bound to a formal parameter by
  reference, and an automatic table that a nested subroutine uses. So does a dense automatic
  table whose arrays would take more than 64 KB of the stack.
- **Tables as a whole.** The assignment of a table or of an entry copies its bits
  (`j73_table_assign`); the source is read completely before the target is stored.
- **Tables bound by value, value-result or result (3.3).** The caller makes the formal table: a
  copy of the actual table in words of its own, which the subroutine receives like a table bound
  by reference. For an output parameter the caller copies it back after a normal return. A table
  bound by result starts with zeros; the standard leaves its value undefined.
- **Data of enclosing subroutines (3.1).** A nested subroutine receives the address of every item
  and table of an enclosing subroutine that it uses, or that a subroutine it calls uses, as
  parameters the program does not show. The program is translated twice: the first translation
  finds these data, the second one produces the result. In a recursive subroutine the nested
  subroutine thus works on the data of the invocation that called it.
- **The storage of the program (6.1, 6.3.1).** Data whose address a program can observe lives in
  words that the run-time library provides (`runtime/storage.cpp`), with the layout of J73-jvm:
  2**26 words of 64 bits; word 0 is never used, so that the address 0 is NULL; static data
  follows from word 1 on; the automatic data of an invocation lies in a frame on a stack that
  grows down from the end. A pointer is the number of a word times 8 (LOCSINWORD). The data that
  live there are the objects `LOC` is applied to, the names of overlay-declarations, blocks, and
  items that are the actual parameter of an item bound by reference; all other data are
  variables and arrays of the C program. The compiler decides this before it translates
  (`Lowering::prepare`): if `LOC` is applied to a formal parameter bound by reference, every
  actual parameter that can be bound to it lives in the storage too. The initial contents of the
  static data are computed by the compiler and loaded when the program starts. A frame is taken
  on entry (`j73_push`) and given back as zeros on exit (`j73_pop`); a subroutine without data in
  the storage has no frame.
- **Pointers (2.1.1.7).** A pointer is held as an integer. A dereference checks it
  (`j73_at`): NULL and a value that is not the address of a word are run-time errors with the
  messages of J73-jvm, reported at the place of the dereference. `NEXT` adds words; conversions to
  and from integers and bit strings keep the address.
- **Overlay-declarations (2.6).** The names of an overlay-declaration share a region as long as
  its longest overlay-string. A region with an absolute address begins at the word `address / 8`;
  such regions are placed and preset before all other static data, which skips them. A region in
  the upper half of the storage lowers the top of the stack to its first word.
- **Blocks (2.1.4).** A block lies in the storage, its components one after the other, followed by
  its overlay-declarations. The assignment of a block copies its words; a block parameter is the
  address of its first word. The components of a block type are reached through a pointer.
- **REP (7.0).** `REP` reads and writes the bits a variable occupies, wherever it lives: for a
  variable of the C program the bits are formed from its value.
- **ABORT statements and statement names as parameters (3.3, 4.7, 4.10).** An `ABORT` statement
  and a `GOTO` to a formal statement name end invocations. The function sets the variable
  `j73_leaving` of the run-time library and goes to its end, where it gives its frame back but
  does not set its output parameters. Each function looks at `j73_leaving` after a call that can
  end this way and goes to its own end in turn, until the invocation is reached that the transfer
  leads to: the one whose call has the abort phrase, or the one that passed the statement name.
  A statement name is passed as a number made of the number of the invocation that passes it
  (`j73_activation`) and of the statement, so a recursive subroutine tells its invocations apart.
  An `ABORT` that reaches the end of the program-body stops the program with the message and the
  exit status 1 of J73-jvm. The first of the two translations finds the subroutines that can end
  this way; calls of the others are not followed by the test.
- **Subroutines as parameters (3.3).** A subroutine is passed as the address of words: the first
  holds the address of a function, the others what the subroutine needs of the invocations that
  enclose it (the addresses of their data, their formal statement names and subroutines). The
  function takes these words as its first parameter and calls the subroutine with them. The words
  belong to the invocation that passes the subroutine, so a nested subroutine that is called
  through a parameter works on the data of the invocation that passed it. A formal subroutine is
  called through the address in its first word; the parameters are passed as its declaration says.
- **Modules (1.1, 2.5).** All modules of a program are translated together into one C program. A
  name of a REF specification denotes what the DEF specification of that name defines in any
  module; a block instance is the block of its REF specification. External data that no module
  defines is one object for the program, as in J73-jvm. Data that a compool defines is the same
  object in every module that names the compool.
- **Reference binding of items (3.3).** A formal item bound by reference is the address of the
  words of its actual parameter, if that is a variable of the type of the formal parameter that
  fills whole words; a change through the one is then seen at once through the other. Any other
  actual parameter is passed through a temporary, and an output parameter is assigned from it
  after a normal return.

## Speed

All times of this section come from one measurement of J73-native 0.5.0 and J73-jvm 0.9.5 (profile
`j73-64`, bytecode compiler): the median of five runs, GCC 16.1 and JDK 25.0.5.
All variants of a program print the same result.

Four programs of the corpus, wall-clock seconds of the whole process (for J73-jvm with the start of
the Java virtual machine, the front end and the compiler):

| Program | `j73n compile` | `j73n compile -O` | J73-jvm |
|---|---|---|---|
| Multi-base_primes | 0.40 | 0.11 | 0.80 |
| Kaprekar_numbers | 0.32 | 0.05 | 0.47 |
| Sailors_coconuts_and_a_monkey_problem | 1.94 | 0.25 | 0.54 |
| Hailstone_sequence | 0.19 | 0.03 | 0.33 |

The micro-benchmarks of J73-jvm (`../J73-jvm/bench/micro`, each a J73 program and an equivalent Java
program), milliseconds. The native times are those of the whole process. For J73-jvm and Java the
first time is the one the program measures itself, without the start of the Java virtual machine,
the front end and the compiler, and the second that of the whole process.

| Kernel | Size | `j73n compile` | `j73n compile -O` | J73-jvm run | J73-jvm process | Java run | Java process |
|---|---|---|---|---|---|---|---|
| bits | 30000000 | 6565 | 2667 | 584 | 867 | 590 | 662 |
| bubble | 20000 | 5435 | 145 | 197 | 453 | 239 | 300 |
| bufsum | 200000 | 763 | 61 | 121 | 391 | 27 | 90 |
| calls | 100000000 | 2272 | 328 | 367 | 626 | 408 | 467 |
| case | 200000000 | 1924 | 200 | 243 | 482 | 267 | 335 |
| chars | 20000000 | 4224 | 148 | 383 | 624 | 253 | 313 |
| collatz | 3000000 | 4632 | 599 | 683 | 936 | 628 | 689 |
| fib | 40 | 2732 | 583 | 425 | 665 | 332 | 393 |
| floats | 10000000 | 853 | 340 | 256 | 518 | 171 | 234 |
| formal | 50000000 | 1484 | 228 | 264 | 564 | 172 | 236 |
| frames | 50000000 | 688 | 134 | 173 | 431 | 237 | 304 |
| loops | 20000 | 5224 | 605 | 701 | 938 | 472 | 534 |
| mandel | 1500 | 4416 | 580 | 300 | 557 | 144 | 213 |
| matmul | 400 | 6139 | 718 | 416 | 795 | 281 | 346 |
| output | 1000000 | 476 | 529 | 313 | 603 | 165 | 266 |
| pointers | 2000 | 47 | 12 | 28 | 339 | 7 | 79 |
| queens | 10 | 19 | 10 | 17 | 293 | 4 | 71 |
| quick | 1000000 | 438 | 90 | 155 | 424 | 111 | 176 |
| sieve | 4000000 | 419 | 40 | 81 | 370 | 55 | 123 |
| all 19 kernels |  | 48749 | 8016 | 5707 | 10875 | 4563 | 5828 |

The other levels (milliseconds, whole process; "native" is `--march native --mtune native`):

| Kernel | `-O1` | `-Os` | `-O2` | `-O3` | `-O2` native | `-O3` native |
|---|---|---|---|---|---|---|
| bubble | 192 | 3130 | 145 | 148 | 225 | 224 |
| chars | 222 | 1067 | 148 | 118 | 148 | 122 |
| fib | 569 | 1043 | 583 | 32 | 587 | 32 |
| formal | 265 | 321 | 228 | 166 | 239 | 168 |
| mandel | 645 | 2240 | 580 | 550 | 573 | 541 |
| all 19 kernels | 8540 | 20340 | 8016 | 7343 | 8018 | 7208 |

`-O3` gains much only where it inlines a recursive function (`fib`); without `fib` the sums of
`-O2` and `-O3` are about equal. `--march native` helps some kernels and slows others. `-O2` is
therefore the level behind `-O`.

With `-O` the native program is faster than the whole J73-jvm process in 17 of the 19 kernels, by a
factor of 2.7 in the geometric mean over all 19. `bits` is slower, and `mandel` is about equal.
Against the run time alone the two are close (a factor of 1.1 in the geometric mean, although the
native times include the start of the process); there the native program is slower in `bits`,
`mandel`, `matmul`, `output`, `fib` and `floats`:

- `bits` branches on data, and the checks on the range of the results keep GCC from conditional
  moves; the Java virtual machine has the profile of the run.
- `mandel`, `floats` and `matmul` check every floating result against the range of its type.
- `output` formats numbers with exact decimal arithmetic, which `-O` does not make faster.

Without `-O` the native program is slower than the whole J73-jvm process in most kernels, by a
factor of 2.3 in the geometric mean.

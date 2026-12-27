# Bus Library

The compool `J73BUS` connects a J73 program to a device: a simulated data bus, a plant model, or a
bridge to another program. The device reads and writes a window of the program's storage once in
every frame. The compool and the meaning of its routines are those of J73-jvm (its
`docs/runtime-bus.md`); this note describes what differs in J73-native, where a device is written
in C.

| Part | What it is | How a program gets it |
|---|---|---|
| Compool `J73BUS` | `BUSOPEN`, `BUSFRAME`, `BUSSHUT`, the status type `BUSSTAT`, the limits `MAXDEV` and `MAXOPT` | `!COMPOOL ('J73BUS');` |
| Device `LOOP` | A device for tests that returns the outputs of the program, each increased by one | `BUSOPEN('LOOP', ...)` |
| Device `MIL1553` | Present by name only: it rejects every window (see "MIL1553") | `BUSOPEN('MIL1553', ...)` |
| Header `j73bus.h` | The interface a device implements | `j73n compile --device NAME --link FILE` |

## Routines

| Routine | Effect |
|---|---|
| `BUSOPEN(DEVICE, OPTIONS, BASE, WORDS)` | Opens the device named `DEVICE` with a window of `WORDS` words from the word that the pointer `BASE` designates; the result is a status. Leading and trailing blanks of `DEVICE` and `OPTIONS` are ignored, and the name is compared without regard to case. |
| `BUSFRAME(: RUNNING)` | One frame of the open device. `RUNNING` is `FALSE` when the device ends the run. |
| `BUSSHUT` | Closes the open device. With no device open it does nothing. |

| Status | Meaning |
|---|---|
| `V(NORM)` | The device is open. |
| `V(NODEV)` | No device has this name. |
| `V(OPTION)` | The device rejects the options. |
| `V(WINDOW)` | The window is not words of storage (`BASE` is NULL or not the address of a word, the window extends beyond the storage, `WORDS` is less than 1), or the device rejects it. |
| `V(BUSY)` | A device is already open; it stays open. |

A word of the window has 64 bits. Its bit 0 is the most significant bit, as in the positions of
specified tables (MIL-STD-1589C 2.1.2.4): an item `S 15 POS(48, 0)` is the low 16 bits of the
first word.

These end the program with exit status 70 and a message on standard error:

```
run-time error at ctl.jov:14:5: BUSFRAME: no device is open
run-time error at ctl.jov:9:3: BUSOPEN: the device TANK failed: no hardware
run-time error at ctl.jov:14:5: BUSFRAME: the device TANK failed: word 4 is outside the window of 4 words
```

When the program ends, however it ends, an open device is closed after the output units have been
written. A failure of the device while it closes is then ignored.

## The device LOOP

With a window of w words and h = (w - 1) / 2: word 0 is the number of the frame, written by the
device (0 after `BUSOPEN`, k after frame k); words 1 to h are the outputs of the program; words
h + 1 to 2h are its inputs, in each frame output i plus one. The option `FRAMES=n` (n from 0 to
2147483647) sets the number of frames; the default is 10. `RUNNING` is `FALSE` after frame n, and
further frames change nothing. Any other option gives `V(OPTION)`.

## Writing a device

A device is an object of the type `j73bus_device` in a C source file that includes `j73bus.h`,
which `j73n` has next to itself.

| Member | Meaning |
|---|---|
| `const char* name` | The name `BUSOPEN` finds the device by: letters and digits, at most 16 characters. |
| `int (*open)(const char* options, j73bus_window* window, void** connection)` | Opens a connection; the result is `J73BUS_NORM`, `J73BUS_OPTION` or `J73BUS_WINDOW`. The device may store the state of the connection in `*connection`. |
| `int (*frame)(void* connection)` | One frame; the result is nonzero while the run continues. |
| `void (*close)(void* connection)` | Called once, by `BUSSHUT` or at the end of the program; may be a null pointer. |

| Function | Meaning |
|---|---|
| `j73bus_words(window)` | The number of words of the window. |
| `j73bus_get(window, i)`, `j73bus_get_signed(window, i)` | The word at index i, unsigned or as a two's complement number. |
| `j73bus_set(window, i, value)` | Writes the word at index i. |
| `j73bus_fail(message)` | A failure of the device: the program ends with a run-time error that shows the message. It does not return. |

An index outside the window is a failure of the device. A device uses the window only while one
of its three functions runs. `j73bus_fail` leaves the function of the device with `longjmp`, so a
device written in C++ must not hold objects with destructors when it calls it.

```c
#include <math.h>
#include "j73bus.h"

/* TANK: the low 16 bits of word 0 are the valve command (A 0,15, 0 to 1), word 1 is the level
   (A 7,8). */
static j73bus_window* window;
static double level;

static int tank_open(const char* options, j73bus_window* w, void** connection) {
    (void)options;
    (void)connection;
    if (j73bus_words(w) < 2) {
        return J73BUS_WINDOW;
    }
    window = w;
    level = 0.0;
    return J73BUS_NORM;
}

static int tank_frame(void* connection) {
    double valve = (double)j73bus_get_signed(window, 0) / 32768.0;
    (void)connection;
    level = fmax(0.0, level + 0.02 * (2.0 * valve - 0.5 * sqrt(level)));
    j73bus_set(window, 1, (uint64_t)floor(level * 256 + 0.5));
    return 1;
}

const j73bus_device j73bus_device_TANK = {"TANK", tank_open, tank_frame, 0};
```

The program is translated with the device by

```
j73n compile --device TANK --link tank.c -o control control.jov
```

`--device NAME` registers the object `j73bus_device_NAME` before the program begins; `--link FILE`
gives the C compiler a further source file, object file or library. Both may appear several
times, and `j73n run` takes them too. The supplied devices are found before the registered ones.

## MIL1553

J73-jvm supplies the device `MIL1553`, a simulated MIL-STD-1553B bus. A word of that bus has 16
bits, and so must a word of the window; on a machine with other words J73-jvm gives `V(WINDOW)`.
J73-native has one machine, with words of 64 bits. Its device `MIL1553` therefore gives
`V(WINDOW)` for every window, as J73-jvm does under the profile `j73-64`, and the bus simulator
itself is not part of J73-native.

## How it was checked

`tests/devices/test_devices.c` has three devices for the tests, and
`tests/devices/java/devices/TestDevices.java` has the same devices for J73-jvm.
`tools/record_oracle.py` compiles the Java devices and records what J73-jvm prints for the nine
programs `tests/programs/Bus_*`; `tools/run_programs.py` translates the programs with the C
devices and compares.

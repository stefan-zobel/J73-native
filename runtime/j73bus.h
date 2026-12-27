/* The interface of a device of the bus library J73BUS (docs/bus.md).

   A device is an object of the type j73bus_device in a C source file. A program is translated
   with the device by
       j73n compile --device TANK --link tank.c -o program program.jov
   where the object is named j73bus_device_TANK. BUSOPEN finds the device by its member `name`. */
#ifndef J73BUS_H
#define J73BUS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* BITSINWORD: the number of bits of a word of the window. Bit 0 of a word is its most significant
   bit, as in the positions of specified tables (MIL-STD-1589C 2.1.2.4). */
#define J73BUS_BITSINWORD 64

/* What the function `open` of a device returns: the status that BUSOPEN gives. */
#define J73BUS_NORM 0   /* the connection is open */
#define J73BUS_OPTION 2 /* the device rejects the options */
#define J73BUS_WINDOW 3 /* the device rejects the window */

/* The words of the program's storage that a device may read and write while one of its functions
   runs: index 0 is the word that the program gave to BUSOPEN. */
typedef struct j73bus_window j73bus_window;

/* The number of words of the window. */
int64_t j73bus_words(const j73bus_window* window);
/* The word at index i as an unsigned number. */
uint64_t j73bus_get(const j73bus_window* window, int64_t i);
/* The word at index i as a two's complement number. */
int64_t j73bus_get_signed(const j73bus_window* window, int64_t i);
/* Writes the word at index i. */
void j73bus_set(j73bus_window* window, int64_t i, uint64_t value);
/* An index outside the window is a failure of the device, as j73bus_fail reports it. */

/* A failure of the device: ends the program with a run-time error that names the device and shows
   the message. It does not return. While the device closes at the end of the program, the failure
   is ignored and the function `close` is left. A device calls it only from its functions. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noreturn))
#endif
void j73bus_fail(const char* message);

typedef struct {
    /* The name by which BUSOPEN finds the device: letters and digits, at most 16 characters. It is
       compared without regard to case. */
    const char* name;
    /* Opens a connection. `options` are the options the program gave, without leading and trailing
       blanks. The device may check the window and write the first inputs into it. It returns
       J73BUS_NORM, J73BUS_OPTION or J73BUS_WINDOW; with J73BUS_NORM it may store the state of the
       connection in *connection, which the other functions receive. */
    int (*open)(const char* options, j73bus_window* window, void** connection);
    /* One frame: reads the outputs of the program from the window, advances the device by one frame
       and writes the next inputs. The result is nonzero while the run continues; BUSFRAME gives
       it to the program. */
    int (*frame)(void* connection);
    /* Ends the connection; called once, by BUSSHUT or when the program ends. It may be a null
       pointer. */
    void (*close)(void* connection);
} j73bus_device;

/* Makes a device known to BUSOPEN. The program that j73n writes calls it for each device named
   with --device before the program begins. */
void j73bus_register(const j73bus_device* device);

#ifdef __cplusplus
}
#endif

#endif

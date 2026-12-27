/* Devices of J73BUS for the tests. tests/devices/java/devices/TestDevices.java has the same
   devices for J73-jvm, which gives the expected output of the test programs. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "j73bus.h"

/* SENSOR: a window of at least 4 words. Opening writes word 0 = -3, word 1 = 384 and
   word 2 = 0xA5C3; each frame writes twice the signed word 3 into word 0. Closing writes a line
   to standard error. */
static int sensor_open(const char* options, j73bus_window* window, void** connection) {
    (void)options;
    if (j73bus_words(window) < 4) {
        return J73BUS_WINDOW;
    }
    j73bus_set(window, 0, (uint64_t)-3);
    j73bus_set(window, 1, 384);
    j73bus_set(window, 2, 0xA5C3);
    *connection = window;
    return J73BUS_NORM;
}

static int sensor_frame(void* connection) {
    j73bus_window* window = connection;
    j73bus_set(window, 0, 2 * (uint64_t)j73bus_get_signed(window, 3));
    return 1;
}

static void sensor_close(void* connection) {
    (void)connection;
    fputs("SENSOR closed\n", stderr);
    fflush(stderr);
}

const j73bus_device j73bus_device_SENSOR = {"SENSOR", sensor_open, sensor_frame, sensor_close};

/* BROKEN: with the option OPEN it fails while opening and with the option CLOSE while closing;
   otherwise each frame fails, with the option OUTSIDE by writing beyond the window. */
static j73bus_window* broken_window;
static int broken_outside;
static int broken_close;

static int broken_open(const char* options, j73bus_window* window, void** connection) {
    (void)connection;
    if (strcmp(options, "OPEN") == 0) {
        j73bus_fail("no hardware");
    }
    broken_window = window;
    broken_outside = strcmp(options, "OUTSIDE") == 0;
    broken_close = strcmp(options, "CLOSE") == 0;
    return J73BUS_NORM;
}

static int broken_frame(void* connection) {
    (void)connection;
    if (broken_outside) {
        j73bus_set(broken_window, j73bus_words(broken_window), 0);
    }
    j73bus_fail("sensor lost");
}

static void broken_shut(void* connection) {
    (void)connection;
    if (broken_close) {
        j73bus_fail("stuck");
    }
}

const j73bus_device j73bus_device_BROKEN = {"BROKEN", broken_open, broken_frame, broken_shut};

/* PLANT: a tank. The low 16 bits of word 0 are the valve opening (A 0,15, 0 to 1), the device
   writes the level into word 1 (A 7,8). The run has 40 frames. */
static j73bus_window* plant_window;
static double plant_level;
static int plant_frames;

static int plant_open(const char* options, j73bus_window* window, void** connection) {
    (void)connection;
    if (options[0] != '\0') {
        return J73BUS_OPTION;
    }
    if (j73bus_words(window) < 2) {
        return J73BUS_WINDOW;
    }
    plant_window = window;
    plant_level = 0.0;
    plant_frames = 0;
    return J73BUS_NORM;
}

static int plant_frame(void* connection) {
    double valve = (double)j73bus_get_signed(plant_window, 0) / 32768.0;
    double next = plant_level + 0.02 * (2.0 * valve - 0.5 * sqrt(plant_level));
    (void)connection;
    plant_level = next > 0.0 ? next : 0.0;
    j73bus_set(plant_window, 1, (uint64_t)(int64_t)floor(plant_level * 256 + 0.5));
    plant_frames++;
    return plant_frames < 40;
}

const j73bus_device j73bus_device_PLANT = {"PLANT", plant_open, plant_frame, 0};

// The run-time library: the procedures of the compool J73BUS and the supplied devices.
#include <csetjmp>
#include <cstring>
#include <string>
#include <vector>

#include "j73bus.h"
#include "j73rt.h"
#include "rt_internal.h"

struct j73bus_window {
    int64_t first;  // the first word of the window in the storage of the program
    int64_t words;
};

namespace {

enum Status { NORM = 0, NODEV = 1, OPTION = 2, WINDOW = 3, BUSY = 4 };

std::vector<const j73bus_device*>& devices() {
    static std::vector<const j73bus_device*> list;
    return list;
}

const j73bus_device* g_device = nullptr;  // the open device
void* g_connection = nullptr;
j73bus_window g_window = {0, 0};

// A function of a device is running: j73bus_fail returns to g_back with its message in g_failure.
bool g_inside = false;
std::jmp_buf g_back;
std::string g_failure;

std::string strip(const uint8_t* text, int64_t len) {
    auto blank = [](uint8_t c) { return c == ' ' || (c >= 9 && c <= 13) || (c >= 28 && c <= 31); };
    int64_t a = 0;
    int64_t b = len;
    while (a < b && blank(text[a])) {
        a++;
    }
    while (b > a && blank(text[b - 1])) {
        b--;
    }
    return std::string(reinterpret_cast<const char*>(text) + a, static_cast<size_t>(b - a));
}

std::string upper(std::string s) {
    for (char& c : s) {
        if (c >= 'a' && c <= 'z') {
            c = static_cast<char>(c - 'a' + 'A');
        }
    }
    return s;
}

const j73bus_device* find(const std::string& name) {
    std::string wanted = upper(name);
    for (const j73bus_device* d : devices()) {
        if (upper(d->name) == wanted) {
            return d;
        }
    }
    return nullptr;
}

[[noreturn]] void failed(const char* procedure, const j73bus_device* d, int at) {
    j73rt::fail(at, nullptr, std::string(procedure) + ": the device " + d->name + " failed: " + g_failure);
}

// The calls of the functions of a device. Each returns false after a failure of the device. They
// hold no object with a destructor, since j73bus_fail leaves them with longjmp.
bool callOpen(const j73bus_device* d, const char* options, void** connection, int* status) {
    g_inside = true;
    if (setjmp(g_back) != 0) {
        g_inside = false;
        return false;
    }
    *status = d->open(options, &g_window, connection);
    g_inside = false;
    return true;
}

bool callFrame(const j73bus_device* d, void* connection, int* running) {
    g_inside = true;
    if (setjmp(g_back) != 0) {
        g_inside = false;
        return false;
    }
    *running = d->frame(connection);
    g_inside = false;
    return true;
}

bool callClose(const j73bus_device* d, void* connection) {
    if (d->close == nullptr) {
        return true;
    }
    g_inside = true;
    if (setjmp(g_back) != 0) {
        g_inside = false;
        return false;
    }
    d->close(connection);
    g_inside = false;
    return true;
}

bool shut() {
    if (g_device == nullptr) {
        return true;
    }
    void* c = g_connection;
    const j73bus_device* d = g_device;
    g_connection = nullptr;
    g_device = nullptr;
    return callClose(d, c);
}

// ---- the device LOOP

struct Loop {
    j73bus_window* window;
    int64_t last;
    int64_t frame;
    int64_t half;
    bool used;
};

Loop g_loop = {nullptr, 0, 0, 0, false};

// FRAMES\s*=\s*(\d{1,10}), the whole text, without regard to case
bool framesOption(const std::string& options, int64_t& frames) {
    std::string s = upper(options);
    auto space = [](char c) { return c == ' ' || (c >= 9 && c <= 13); };
    if (s.compare(0, 6, "FRAMES") != 0) {
        return false;
    }
    size_t i = 6;
    while (i < s.size() && space(s[i])) {
        i++;
    }
    if (i >= s.size() || s[i] != '=') {
        return false;
    }
    i++;
    while (i < s.size() && space(s[i])) {
        i++;
    }
    size_t digits = 0;
    int64_t n = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9' && digits < 10) {
        n = n * 10 + (s[i] - '0');
        i++;
        digits++;
    }
    if (digits == 0 || i != s.size() || n > 2147483647) {
        return false;
    }
    frames = n;
    return true;
}

int loopOpen(const char* options, j73bus_window* window, void** connection) {
    int64_t frames = 10;
    if (options[0] != '\0' && !framesOption(options, frames)) {
        return J73BUS_OPTION;
    }
    g_loop.window = window;
    g_loop.last = frames;
    g_loop.frame = 0;
    g_loop.half = (j73bus_words(window) - 1) / 2;
    j73bus_set(window, 0, 0);
    *connection = &g_loop;
    return J73BUS_NORM;
}

int loopFrame(void* connection) {
    Loop* l = static_cast<Loop*>(connection);
    if (l->frame >= l->last) {
        return 0;
    }
    l->frame++;
    j73bus_set(l->window, 0, static_cast<uint64_t>(l->frame));
    for (int64_t i = 1; i <= l->half; i++) {
        j73bus_set(l->window, l->half + i, j73bus_get(l->window, i) + 1);
    }
    return l->frame < l->last;
}

const j73bus_device kLoop = {"LOOP", loopOpen, loopFrame, nullptr};

// ---- the device MIL1553

// A word of a MIL-STD-1553B bus has 16 bits, and so must a word of the window. A word of this
// machine has 64 bits, so the device rejects every window.
int mil1553Open(const char*, j73bus_window*, void**) { return J73BUS_WINDOW; }

int mil1553Frame(void*) { return 0; }

const j73bus_device kMil1553 = {"MIL1553", mil1553Open, mil1553Frame, nullptr};

const j73bus_device* supplied(const std::string& name) {
    std::string wanted = upper(name);
    return wanted == "LOOP" ? &kLoop : wanted == "MIL1553" ? &kMil1553 : nullptr;
}

}  // namespace

namespace j73rt {

void finishBus() {
    // the program has ended; its outcome stands whatever the device does
    shut();
}

}  // namespace j73rt

extern "C" {

void j73bus_register(const j73bus_device* device) { devices().push_back(device); }

int64_t j73bus_words(const j73bus_window* window) { return window->words; }

static uint64_t* word(const j73bus_window* window, int64_t i) {
    if (i < 0 || i >= window->words) {
        std::string text = "word " + std::to_string(i) + " is outside the window of " + std::to_string(window->words)
                + " words";
        g_failure = text;
        if (g_inside) {
            std::longjmp(g_back, 1);
        }
        j73rt::fail(-1, nullptr, "J73BUS: " + text);
    }
    return j73_mem + window->first + i;
}

uint64_t j73bus_get(const j73bus_window* window, int64_t i) { return *word(window, i); }

int64_t j73bus_get_signed(const j73bus_window* window, int64_t i) { return static_cast<int64_t>(*word(window, i)); }

void j73bus_set(j73bus_window* window, int64_t i, uint64_t value) { *word(window, i) = value; }

void j73bus_fail(const char* message) {
    g_failure = message != nullptr ? message : "failure";
    if (g_inside) {
        std::longjmp(g_back, 1);
    }
    j73rt::fail(-1, nullptr, "J73BUS: a device failed: " + g_failure);
}

int64_t j73bus_open(const uint8_t* device, int64_t deviceLen, const uint8_t* options, int64_t optionsLen,
        int64_t base, int64_t words, int at) {
    if (g_device != nullptr) {
        return BUSY;
    }
    std::string name = strip(device, deviceLen);
    const j73bus_device* d = supplied(name);
    if (d == nullptr) {
        d = find(name);
    }
    if (d == nullptr) {
        return NODEV;
    }
    if (base <= 0 || base % 8 != 0 || words < 1 || j73_mem == nullptr) {
        return WINDOW;
    }
    int64_t first = base / 8;
    if (first < 1 || first >= J73_STORAGE_WORDS || first + words - 1 >= J73_STORAGE_WORDS) {
        return WINDOW;
    }
    static std::string text;  // not an object of this call: a failure of the device leaves it
    text = strip(options, optionsLen);
    g_window.first = first;
    g_window.words = words;
    void* connection = nullptr;
    int status = J73BUS_NORM;
    if (!callOpen(d, text.c_str(), &connection, &status)) {
        failed("BUSOPEN", d, at);
    }
    if (status != J73BUS_NORM) {
        return status == J73BUS_OPTION ? OPTION : WINDOW;
    }
    g_device = d;
    g_connection = connection;
    return NORM;
}

uint64_t j73bus_frame(int at) {
    if (g_device == nullptr) {
        j73rt::fail(at, nullptr, "BUSFRAME: no device is open");
    }
    int running = 0;
    if (!callFrame(g_device, g_connection, &running)) {
        failed("BUSFRAME", g_device, at);
    }
    return running != 0 ? 1 : 0;
}

void j73bus_shut(int at) {
    const j73bus_device* d = g_device;
    if (!shut()) {
        failed("BUSSHUT", d, at);
    }
}

}  // extern "C"

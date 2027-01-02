// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - protocol between the app and the core host process.
//
// The emulator core runs in a child process ("emuji --core-host"), so a core
// that crashes cannot take the app down. The two processes share:
//  - a link carrying fixed-size packets (Linux: a SOCK_SEQPACKET socket, fd 3
//    in the child; macOS, which has none: a SOCK_STREAM one; Windows: two anonymous pipes);
//  - shared memory with a lock-free triple buffer of frames (Linux: a memfd,
//    fd 4 in the child; macOS: a nameless shm; Windows: a file mapping).
// Channel, HostProcess and openHostSide() below hide the difference.
#pragma once

#include <QString>
#include <QStringList>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>

namespace emuji::ipc {

enum class Msg : uint32_t {
    // app -> core host
    Tick = 1,        // the app presented a frame (vsync)
    Keys,            // a = keyboard joypad bits (port 0)
    Pointer,         // a, b = x, y (libretro coordinates), c = pressed
    Pause,           // a = paused
    FastForward,     // a = on
    SaveState,       // text = state name (file base), or empty and a = slot
    LoadState,       // text = state name (file base), or empty and a = slot
    Reset,
    Stop,            // save everything and exit
    DisplayRate,     // d = refresh rate of the screen showing the game (Hz)
    SetOption,       // text = "key=value": a core option chosen by the user
    SetDisc,         // a = disc index to insert
    PadMap,          // text = the controller's buttons for this system (PadMap)
    PadCapture,      // a = on: while paused, the next button pressed comes back as Hotkey 3

    // core host -> app
    Started = 100,   // d = core fps, e = aspect ratio
    Geometry,        // e = aspect ratio
    Text,            // text = message for the user
    Error,           // text = why the game could not start
    Hotkey,          // a = 1: toggle pause (guide button); a = 2: menu key b (Qt key, controller while paused); a = 3: button b captured; a = 4: b = fast forward held on the controller
    Pacing,          // a = 1 when frames follow the display's vsync
    StateSaved,      // text = state name, a = ok
    Discs,           // a = number of discs, b = current one, text = labels separated by '\n'
    Saved,           // stopping: done with the saves (a = 1: some could not be written), the emulator is shutting down
    Saving,          // stopping: about to write them
};

struct Packet {
    Msg type;
    int32_t a = 0;
    int32_t b = 0;
    int32_t c = 0;
    double d = 0;
    double e = 0;
    char text[480] = {};

    void setText(const char *utf8, size_t len)
    {
        const size_t n = len < sizeof(text) - 1 ? len : sizeof(text) - 1;
        std::memcpy(text, utf8, n);
        text[n] = 0;
    }
};

// --- shared frames ---------------------------------------------------------

constexpr uint32_t kMaxWidth = 4096;
constexpr uint32_t kMaxHeight = 4096;
constexpr size_t kBufferBytes = size_t(kMaxWidth) * kMaxHeight * 4;
constexpr size_t kHeaderBytes = 4096;
constexpr size_t kFramesBytes = kHeaderBytes + 3 * kBufferBytes; // sparse: pages are used on write
constexpr uint32_t kDirty = 0x80;

struct FrameMeta {
    uint32_t width;
    uint32_t height;
    uint32_t stride; // bytes per line
    uint32_t sequence;
};

// Triple buffer: the producer owns one buffer, the consumer another, and the
// third ("middle") is swapped atomically. kDirty in `middle` means a new
// frame is waiting.
struct FramesHeader {
    std::atomic<uint32_t> middle;
    uint32_t reserved;
    FrameMeta meta[3];
};
static_assert(std::atomic<uint32_t>::is_always_lock_free, "needs lock-free atomics in shared memory");
static_assert(sizeof(FramesHeader) <= kHeaderBytes);

inline uint8_t *bufferAt(void *base, uint32_t index)
{
    return static_cast<uint8_t *>(base) + kHeaderBytes + size_t(index) * kBufferBytes;
}

// --- the packet link ---------------------------------------------------------

class Channel {
public:
    Channel();
    ~Channel();
    Channel(const Channel &) = delete;
    Channel &operator=(const Channel &) = delete;

    bool valid() const;
    // Sends one packet. A disposable one (vsync tick) never waits; others
    // wait for room for a short while (the other side may be busy), then
    // are dropped. False if not delivered.
    bool send(const Packet &p, bool disposable = false);
    // One packet: 1 = got one, 0 = none within timeoutMs (0: don't wait),
    // -1 = the other side is gone.
    int receive(Packet *p, int timeoutMs);
    // Packets may be waiting. Linux: a descriptor to watch (QSocketNotifier).
    // Windows: -1, and onArrival (set before the first packet comes) is
    // called from a reader thread instead.
    intptr_t watchHandle() const;
    void setOnArrival(std::function<void()> callback);
    void close();

    struct Impl;
    std::unique_ptr<Impl> d;
};

// --- the core host process, seen from the app ------------------------------

class HostProcess {
public:
    HostProcess();
    ~HostProcess();
    HostProcess(const HostProcess &) = delete;
    HostProcess &operator=(const HostProcess &) = delete;

    // Creates the link and the shared frames, starts `program` with `args`
    // (plus what the child needs to find them). *frames maps the frames.
    bool start(const QString &program, const QStringList &args, Channel *channel, void **frames, QString *error);
    bool running() const;
    // Collects the process if it has exited (never waits): true then, with
    // *crashed and a short *why (signal or exception).
    bool reap(bool *crashed, QString *why);
    // Ends it now and collects it.
    void kill();
    // Unmaps the frames and closes what start() opened (after reap/kill).
    void release();

    struct Impl;
    std::unique_ptr<Impl> d;
};

// --- the app, seen from the core host ---------------------------------------

// In the core host: opens what the app passed (args: its command line).
bool openHostSide(const QStringList &args, Channel *channel, void **frames);
void closeHostSide(Channel *channel, void *frames);

} // namespace emuji::ipc

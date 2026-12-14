// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - protocol between the app and the core host process.
//
// The emulator core runs in a child process ("emuji --core-host"), so a core
// that crashes cannot take the app down. The two processes share:
//  - a SOCK_SEQPACKET socket (fd 3 in the child) carrying fixed-size packets;
//  - a memfd (fd 4 in the child) with a lock-free triple buffer of frames.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace emuji::ipc {

constexpr int kSocketFd = 3;
constexpr int kFramesFd = 4;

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

    // core host -> app
    Started = 100,   // d = core fps, e = aspect ratio
    Geometry,        // e = aspect ratio
    Text,            // text = message for the user
    Error,           // text = why the game could not start
    Hotkey,          // a = 1: toggle pause (guide button)
    Pacing,          // a = 1 when frames follow the display's vsync
    StateSaved,      // text = state name, a = ok
    Discs,           // a = number of discs, b = current one, text = labels separated by '\n'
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

} // namespace emuji::ipc

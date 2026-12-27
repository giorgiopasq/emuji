// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - a libretro core loaded in-process.
//
// One LibretroCore wraps one dynamically loaded libretro core (.so).
// libretro callbacks carry no user pointer, so only one core can be
// active at a time; the active instance is reachable through s_active.
// Every method except the constructor must be called from the
// emulation thread.
#pragma once

#include <QByteArray>
#include <QHash>
#include <QImage>
#include <QString>
#include <QStringList>

#include <functional>
#include <mutex>

#include "libretro.h"
#include "HwRenderer.h"
#include "VkRenderer.h"

namespace emuji {

struct CoreInfo {
    QString libraryName;
    QString libraryVersion;
    QStringList extensions;
    bool needFullpath = false;
    bool blockExtract = false;
};

struct AvInfo {
    int baseWidth = 0;
    int baseHeight = 0;
    int maxWidth = 0;
    int maxHeight = 0;
    double aspectRatio = 0.0; // <= 0 means width/height
    double fps = 60.0;
    double sampleRate = 44100.0;
};

class LibretroCore {
public:
    // Callbacks towards the rest of the app (all invoked on the emulation thread).
    struct Host {
        // A finished software frame, always converted to XRGB8888.
        std::function<void(const QImage &frame)> onFrame;
        // Interleaved stereo int16 samples.
        std::function<void(const int16_t *samples, size_t frames)> onAudio;
        // Called once per retro_run before the core reads input.
        std::function<void()> onPollInput;
        // port, device, index, id -> state
        std::function<int16_t(unsigned, unsigned, unsigned, unsigned)> onInputState;
        // Rumble: port, strong(0..65535), weak(0..65535)
        std::function<void(unsigned, uint16_t, uint16_t)> onRumble;
        // On-screen message requested by the core.
        std::function<void(const QString &, int frames)> onMessage;
        // Geometry or timing changed.
        std::function<void(const AvInfo &)> onAvInfoChanged;
    };

    LibretroCore();
    ~LibretroCore();

    LibretroCore(const LibretroCore &) = delete;
    LibretroCore &operator=(const LibretroCore &) = delete;

    // The last picture, to save it: not to be kept, or drawing the next one
    // starts with a copy of all of it.
    const QImage &lastFrame() const { return m_frame; }
    void setHost(Host host) { m_host = std::move(host); }
    void setSystemDirectory(const QString &dir) { m_systemDir = dir.toUtf8(); }
    void setTargetRefreshRate(double hz) { m_targetRefresh = hz; } // the display's, 0 if unknown
    void setSharedContextAllowed(bool allowed) { m_sharedContextAllowed = allowed; }
    // The API answered to GET_PREFERRED_HW_RENDER (systems.json "renderer").
    void setPreferVulkan(bool vulkan) { m_preferVulkan = vulkan; }
    void setPortDevice(unsigned device) { m_portDevice = device; } // 0: joypad
    void setSaveDirectory(const QString &dir) { m_saveDir = dir.toUtf8(); }
    // Curated option values that override the core's defaults.
    void setOptionOverrides(const QHash<QByteArray, QByteArray> &o) { m_optionOverrides = o; }
    // Changes one option now (the core picks it up on its next frame).
    void setOption(const QByteArray &key, const QByteArray &value);
    // The core asked for hardware rendering and no context could be made:
    // it fell back to software (PPSSPP: 480x272) or will refuse the game.
    // Multi-disc games (disc control interface). Empty/0 when not offered.
    int discCount() const;
    int discIndex() const;
    QStringList discLabels() const;
    // Ejects, inserts disc `index`, closes the tray. False if not possible.
    bool setDisc(int index);
    // Before loadGame(): which disc of `contentPath` to start with.
    bool setInitialDisc(int index, const QString &contentPath);

    bool hardwareRenderFailed() const { return m_hwRequested && !m_hw.active() && !m_vk.active(); }
    QString hardwareRenderError() const
    {
        const QString e = m_vk.requested() ? m_vk.lastError() : m_hw.lastError();
        return e.isEmpty() ? QStringLiteral("EMUJI_NO_HW_RENDER") : e;
    }

    bool load(const QString &corePath, QString *error);
    bool loadGame(const QString &romPath, QString *error);
    // Errors the core logged (RETRO_LOG_ERROR) since load(). The core host
    // reads it right after loadGame(): a game that loaded with errors does
    // not get a resume point.
    int loggedErrors() const { return m_loggedErrors; }
    void unloadGame();

    void run();
    void setFastForwarding(bool on) { m_fastForwarding = on; }
    // Emuji's language ("it", "fr"...), told to cores that ask for it
    // (RETRO_ENVIRONMENT_GET_LANGUAGE): games in several languages start in it.
    void setLanguage(const QString &code);
    void reset();

    CoreInfo coreInfo() const { return m_coreInfo; }
    AvInfo avInfo() const { return m_avInfo; }
    bool gameLoaded() const { return m_gameLoaded; }
    // True when the core draws with OpenGL (PSP, PS2...).
    bool hardwareRendered() const { return m_hw.active() || m_vk.active(); }
    QString rendererName() const { return m_vk.active() ? m_vk.rendererName() : m_hw.rendererName(); }

    // Save states.
    QByteArray serialize();
    bool unserialize(const QByteArray &data);

    // Battery-backed save RAM (SRAM / memory cards handled by the core itself).
    QByteArray saveRam() const;
    bool setSaveRam(const QByteArray &data);

    // Option currently in effect (override > core default).
    QByteArray optionValue(const QByteArray &key) const;

private:
    // libretro entry points
    struct Api {
        void (*init)(void) = nullptr;
        void (*deinit)(void) = nullptr;
        unsigned (*api_version)(void) = nullptr;
        void (*get_system_info)(retro_system_info *) = nullptr;
        void (*get_system_av_info)(retro_system_av_info *) = nullptr;
        void (*set_environment)(retro_environment_t) = nullptr;
        void (*set_video_refresh)(retro_video_refresh_t) = nullptr;
        void (*set_audio_sample)(retro_audio_sample_t) = nullptr;
        void (*set_audio_sample_batch)(retro_audio_sample_batch_t) = nullptr;
        void (*set_input_poll)(retro_input_poll_t) = nullptr;
        void (*set_input_state)(retro_input_state_t) = nullptr;
        void (*set_controller_port_device)(unsigned, unsigned) = nullptr;
        void (*reset)(void) = nullptr;
        void (*run)(void) = nullptr;
        size_t (*serialize_size)(void) = nullptr;
        bool (*serialize)(void *, size_t) = nullptr;
        bool (*unserialize)(const void *, size_t) = nullptr;
        bool (*load_game)(const retro_game_info *) = nullptr;
        void (*unload_game)(void) = nullptr;
        void *(*get_memory_data)(unsigned) = nullptr;
        size_t (*get_memory_size)(unsigned) = nullptr;
    };

    // Static trampolines
    static bool envCallback(unsigned cmd, void *data);
    static void videoCallback(const void *data, unsigned width, unsigned height, size_t pitch);
    static void audioSampleCallback(int16_t left, int16_t right);
    static size_t audioBatchCallback(const int16_t *data, size_t frames);
    static void inputPollCallback();
    static int16_t inputStateCallback(unsigned port, unsigned device, unsigned index, unsigned id);
    static bool rumbleCallback(unsigned port, retro_rumble_effect effect, uint16_t strength);
    static void logCallback(retro_log_level level, const char *fmt, ...);

    bool environment(unsigned cmd, void *data);
    void video(const void *data, unsigned width, unsigned height, size_t pitch);
    void updateAvInfo(const retro_system_av_info &info);
    void registerOption(const char *key, const char *defaultValue);

    static LibretroCore *s_active;

    void *m_handle = nullptr;
    Api m_api;
    bool m_initialized = false;
    bool m_gameLoaded = false;

    Host m_host;
    CoreInfo m_coreInfo;
    unsigned m_language = RETRO_LANGUAGE_ENGLISH;
    AvInfo m_avInfo;
    retro_pixel_format m_pixelFormat = RETRO_PIXEL_FORMAT_0RGB1555;

    QByteArray m_systemDir;
    QByteArray m_saveDir;
    QByteArray m_romPath;
    QByteArray m_romData; // kept alive while the game is loaded (need_fullpath == false)

    // Core options: key -> current value. Keys must stay alive while the core runs.
    QHash<QByteArray, QByteArray> m_options;
    QHash<QByteArray, QByteArray> m_optionOverrides;
    bool m_optionsDirty = false;
    bool m_fastForwarding = false;

    QImage m_frame; // last frame, XRGB8888
    bool m_timingAnnounced = false; // the core uses SET_SYSTEM_AV_INFO
    bool m_askTiming = false;
    HwRenderer m_hw;
    VkRenderer m_vk;
    bool m_preferVulkan = false;
    retro_disk_control_ext_callback m_disk{}; // legacy interface stored in the same struct
    bool m_diskExt = false;
    int m_loggedErrors = 0;
    double m_targetRefresh = 0;
    bool m_sharedContextAllowed = false;
    unsigned m_portDevice = 0;
    QString m_lastLoggedError; // last RETRO_LOG_ERROR line, for the user
    bool m_missingSbi = false; // the core asked for a LibCrypt .sbi file
    bool m_hwRequested = false;
    uint16_t m_rumble[8][2] = {};
};

} // namespace emuji

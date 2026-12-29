// SPDX-License-Identifier: GPL-3.0-or-later
#include "LibretroCore.h"
#include "Platform.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QLoggingCategory>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>

Q_LOGGING_CATEGORY(lcCore, "emuji.core", QtInfoMsg)

namespace emuji {

LibretroCore *LibretroCore::s_active = nullptr;

namespace {

template <typename T>
bool resolve(void *handle, const char *name, T &out, QString *error)
{
    out = reinterpret_cast<T>(platform::librarySymbol(handle, name));
    if (!out && error)
        *error = QCoreApplication::translate("LibretroCore", "The core does not export the symbol %1").arg(QString::fromLatin1(name));
    return out != nullptr;
}

// --- minimal perf interface, some cores refuse to start without it ---
retro_time_t perfGetTimeUsec()
{
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
uint64_t perfCpuFeatures() { return 0; }
retro_perf_tick_t perfCounter()
{
    using namespace std::chrono;
    return static_cast<retro_perf_tick_t>(steady_clock::now().time_since_epoch().count());
}
void perfNoop(retro_perf_counter *) {}
void perfLog() {}

retro_perf_callback g_perfCallback = {
    perfGetTimeUsec, perfCpuFeatures, perfCounter, perfNoop, perfNoop, perfNoop, perfLog,
};

} // namespace

LibretroCore::LibretroCore() = default;

LibretroCore::~LibretroCore()
{
    unloadGame();
    if (m_initialized && m_api.deinit)
        m_api.deinit();
    m_hw.shutdown();
    m_vk.shutdown();
    if (s_active == this)
        s_active = nullptr;
    if (m_handle)
        platform::closeLibrary(m_handle);
}

bool LibretroCore::load(const QString &corePath, QString *error)
{
    if (s_active && s_active != this) {
        if (error)
            *error = QCoreApplication::translate("LibretroCore", "Another core is already running");
        return false;
    }

    QString why;
    m_handle = platform::openLibrary(corePath, &why);
    if (!m_handle) {
        if (error)
            *error = QCoreApplication::translate("LibretroCore", "Could not load the core: %1").arg(why);
        return false;
    }

    bool ok = true;
    ok &= resolve(m_handle, "retro_init", m_api.init, error);
    ok &= resolve(m_handle, "retro_deinit", m_api.deinit, error);
    ok &= resolve(m_handle, "retro_api_version", m_api.api_version, error);
    ok &= resolve(m_handle, "retro_get_system_info", m_api.get_system_info, error);
    ok &= resolve(m_handle, "retro_get_system_av_info", m_api.get_system_av_info, error);
    ok &= resolve(m_handle, "retro_set_environment", m_api.set_environment, error);
    ok &= resolve(m_handle, "retro_set_video_refresh", m_api.set_video_refresh, error);
    ok &= resolve(m_handle, "retro_set_audio_sample", m_api.set_audio_sample, error);
    ok &= resolve(m_handle, "retro_set_audio_sample_batch", m_api.set_audio_sample_batch, error);
    ok &= resolve(m_handle, "retro_set_input_poll", m_api.set_input_poll, error);
    ok &= resolve(m_handle, "retro_set_input_state", m_api.set_input_state, error);
    ok &= resolve(m_handle, "retro_set_controller_port_device", m_api.set_controller_port_device, error);
    ok &= resolve(m_handle, "retro_reset", m_api.reset, error);
    ok &= resolve(m_handle, "retro_run", m_api.run, error);
    ok &= resolve(m_handle, "retro_serialize_size", m_api.serialize_size, error);
    ok &= resolve(m_handle, "retro_serialize", m_api.serialize, error);
    ok &= resolve(m_handle, "retro_unserialize", m_api.unserialize, error);
    ok &= resolve(m_handle, "retro_load_game", m_api.load_game, error);
    ok &= resolve(m_handle, "retro_unload_game", m_api.unload_game, error);
    ok &= resolve(m_handle, "retro_get_memory_data", m_api.get_memory_data, error);
    ok &= resolve(m_handle, "retro_get_memory_size", m_api.get_memory_size, error);
    if (!ok)
        return false;

    if (m_api.api_version() != RETRO_API_VERSION) {
        if (error)
            *error = QCoreApplication::translate("LibretroCore", "Unsupported libretro API version");
        return false;
    }

    s_active = this;

    retro_system_info info{};
    m_api.get_system_info(&info);
    m_coreInfo.libraryName = QString::fromUtf8(info.library_name);
    m_coreInfo.libraryVersion = QString::fromUtf8(info.library_version);
    m_coreInfo.extensions = QString::fromUtf8(info.valid_extensions).split(u'|', Qt::SkipEmptyParts);
    m_coreInfo.needFullpath = info.need_fullpath;
    m_coreInfo.blockExtract = info.block_extract;

    // Same order as RetroArch: environment, init, then the other callbacks.
    // The API allows them before init too, but some cores (Mesen) build the
    // objects those setters use in retro_init and crash otherwise.
    m_api.set_environment(&LibretroCore::envCallback);
    m_api.init();
    m_api.set_video_refresh(&LibretroCore::videoCallback);
    m_api.set_audio_sample(&LibretroCore::audioSampleCallback);
    m_api.set_audio_sample_batch(&LibretroCore::audioBatchCallback);
    m_api.set_input_poll(&LibretroCore::inputPollCallback);
    m_api.set_input_state(&LibretroCore::inputStateCallback);

    m_initialized = true;
    qCInfo(lcCore) << "Core loaded:" << m_coreInfo.libraryName << m_coreInfo.libraryVersion;
    return true;
}

bool LibretroCore::loadGame(const QString &romPath, QString *error)
{
    // libretro paths are UTF-8 (on Windows too, where the local encoding
    // isn't and cores convert from UTF-8 themselves).
#ifdef _WIN32
    m_romPath = QFileInfo(romPath).absoluteFilePath().toUtf8();
#else
    m_romPath = QFile::encodeName(QFileInfo(romPath).absoluteFilePath());
#endif

    retro_game_info game{};
    game.path = m_romPath.constData();

    if (!m_coreInfo.needFullpath) {
        QFile f(romPath);
        if (!f.open(QIODevice::ReadOnly)) {
            if (error)
                *error = QCoreApplication::translate("LibretroCore", "Could not read %1").arg(romPath);
            return false;
        }
        // Cores that take the game in memory are cartridge systems (the
        // largest, DS, tops out at 512 MB): anything far bigger is not a game
        // for them, and would only exhaust memory.
        constexpr qint64 kMaxInMemory = qint64(1) << 30;
        if (f.size() > kMaxInMemory) {
            if (error)
                *error = QCoreApplication::translate("LibretroCore", "%1 is too large for this system (%2 MB)")
                             .arg(QFileInfo(romPath).fileName()).arg(f.size() >> 20);
            return false;
        }
        m_romData = f.readAll();
        game.data = m_romData.constData();
        game.size = static_cast<size_t>(m_romData.size());
    }

    if (!m_api.load_game(&game)) {
        if (error)
            *error = m_lastLoggedError.contains(u"firmware_missing")
                // RPCS3 found no installed system software where it looked.
                ? QCoreApplication::translate("LibretroCore", "The PlayStation 3 system software could not be found. "
                                                              "Start the game again; if this keeps happening, add "
                                                              "PS3UPDAT.PUP with Add BIOS.")
                : m_missingSbi
                ? QCoreApplication::translate("LibretroCore", "This game needs its .sbi file (LibCrypt copy protection). Emuji downloads it by itself: check the connection, wait a minute and start the game again. If that isn't enough, add the file, named like the disc, with Add games.")
                : m_lastLoggedError.isEmpty()
                ? QCoreApplication::translate("LibretroCore", "The core refused the game (unsupported format or missing BIOS?)")
                // The core's own reason, as it wrote it (in English).
                : QCoreApplication::translate("LibretroCore", "The core refused the game: %1").arg(m_lastLoggedError);
        m_romData.clear();
        return false;
    }
    m_gameLoaded = true;

    retro_system_av_info av{};
    m_api.get_system_av_info(&av);
    updateAvInfo(av);

    // Hardware-rendered cores create their GL objects now, with the context current.
    if (m_hw.active())
        m_hw.contextReset();
    // Vulkan: the instance and device are made now, after the core had its
    // chance to set a negotiation interface during retro_load_game.
    if (m_vk.requested() && !m_vk.contextReset()) {
        if (error)
            *error = QCoreApplication::translate("LibretroCore", "Vulkan could not be started: %1").arg(m_vk.lastError());
        unloadGame();
        return false;
    }

    // Plain joypad on every port (analog-capable cores read analog through the
    // same device), unless the system names another (Wii Remote + Nunchuk;
    // PlayStation: DualShock, which some games can't be played without).
    for (unsigned port = 0; port < 4; ++port)
        m_api.set_controller_port_device(port, m_portDevice ? m_portDevice : RETRO_DEVICE_JOYPAD);
    return true;
}

void LibretroCore::unloadGame()
{
    if (m_gameLoaded) {
        m_hw.contextDestroy();
        m_vk.contextDestroy();
    }
    if (m_gameLoaded && m_api.unload_game)
        m_api.unload_game();
    m_gameLoaded = false;
    m_romData.clear();
}

void LibretroCore::setOption(const QByteArray &key, const QByteArray &value)
{
    m_optionOverrides.insert(key, value);
    auto it = m_options.find(key);
    if (it != m_options.end() && *it != value) {
        *it = value;
        m_optionsDirty = true;
    }
}

int LibretroCore::discCount() const
{
    return m_disk.get_num_images ? int(m_disk.get_num_images()) : 0;
}

int LibretroCore::discIndex() const
{
    return m_disk.get_image_index ? int(m_disk.get_image_index()) : 0;
}

QStringList LibretroCore::discLabels() const
{
    QStringList labels;
    const int n = discCount();
    for (int i = 0; i < n; ++i) {
        char buf[256] = {};
        QString label;
        if (m_diskExt && m_disk.get_image_label && m_disk.get_image_label(unsigned(i), buf, sizeof(buf)))
            label = QString::fromUtf8(buf);
        labels << label; // empty: the host names it "Disc N"
    }
    return labels;
}

bool LibretroCore::setDisc(int index)
{
    if (!m_disk.set_eject_state || !m_disk.set_image_index || index < 0 || index >= discCount())
        return false;
    if (index == discIndex())
        return true;
    // As on the console: open the tray, swap, close it.
    if (!m_disk.set_eject_state(true))
        return false;
    const bool ok = m_disk.set_image_index(unsigned(index));
    m_disk.set_eject_state(false);
    return ok;
}

bool LibretroCore::setInitialDisc(int index, const QString &contentPath)
{
    if (!m_diskExt || !m_disk.set_initial_image || index <= 0)
        return false;
    const QByteArray path = contentPath.toUtf8();
    return m_disk.set_initial_image(unsigned(index), path.constData());
}

void LibretroCore::run()
{
    if (!m_gameLoaded)
        return;
    m_api.run();
    // By the letter SET_GEOMETRY changes the picture only, but Dolphin uses it
    // alone the first time a game settles on 50 or 60 Hz: the core is asked.
    // Not one that announces its timing: what it said last holds.
    if (m_askTiming) {
        m_askTiming = false;
        retro_system_av_info info{};
        m_api.get_system_av_info(&info);
        if (info.timing.fps > 0)
            m_avInfo.fps = info.timing.fps;
        if (info.timing.sample_rate > 0)
            m_avInfo.sampleRate = info.timing.sample_rate;
    }
}

void LibretroCore::reset()
{
    if (m_gameLoaded)
        m_api.reset();
}

QByteArray LibretroCore::serialize()
{
    if (!m_gameLoaded)
        return {};
    const size_t size = m_api.serialize_size();
    if (size == 0)
        return {};
    QByteArray data(static_cast<qsizetype>(size), Qt::Uninitialized);
    if (!m_api.serialize(data.data(), size))
        return {};
    return data;
}

bool LibretroCore::unserialize(const QByteArray &data)
{
    if (!m_gameLoaded || data.isEmpty())
        return false;
    return m_api.unserialize(data.constData(), static_cast<size_t>(data.size()));
}

QByteArray LibretroCore::saveRam() const
{
    if (!m_gameLoaded)
        return {};
    void *ptr = m_api.get_memory_data(RETRO_MEMORY_SAVE_RAM);
    const size_t size = m_api.get_memory_size(RETRO_MEMORY_SAVE_RAM);
    if (!ptr || size == 0)
        return {};
    return QByteArray(static_cast<const char *>(ptr), static_cast<qsizetype>(size));
}

void LibretroCore::setLanguage(const QString &code)
{
    static const QHash<QString, unsigned> languages{
        {QStringLiteral("en"), RETRO_LANGUAGE_ENGLISH}, {QStringLiteral("it"), RETRO_LANGUAGE_ITALIAN},
        {QStringLiteral("fr"), RETRO_LANGUAGE_FRENCH},  {QStringLiteral("de"), RETRO_LANGUAGE_GERMAN},
        {QStringLiteral("es"), RETRO_LANGUAGE_SPANISH},
    };
    m_language = languages.value(code, RETRO_LANGUAGE_ENGLISH);
}

bool LibretroCore::setSaveRam(const QByteArray &data)
{
    if (!m_gameLoaded)
        return false;
    void *ptr = m_api.get_memory_data(RETRO_MEMORY_SAVE_RAM);
    const size_t size = m_api.get_memory_size(RETRO_MEMORY_SAVE_RAM);
    if (!ptr || size == 0)
        return false;
    // A save of another size (an emulator update that changed it): loaded as
    // far as it goes, as RetroArch does, rather than lost; said in the log.
    if (static_cast<size_t>(data.size()) != size)
        qCWarning(lcCore) << "Save of" << data.size() << "bytes, the core uses" << size
                          << ": loaded as far as possible";
    std::memcpy(ptr, data.constData(), std::min(size, static_cast<size_t>(data.size())));
    return true;
}

QByteArray LibretroCore::optionValue(const QByteArray &key) const
{
    return m_options.value(key);
}

void LibretroCore::registerOption(const char *key, const char *defaultValue)
{
    if (!key)
        return;
    const QByteArray k(key);
    QByteArray value = m_optionOverrides.contains(k) ? m_optionOverrides.value(k)
                                                     : QByteArray(defaultValue ? defaultValue : "");
    m_options.insert(k, value);
}

void LibretroCore::updateAvInfo(const retro_system_av_info &info)
{
    m_avInfo.baseWidth = static_cast<int>(info.geometry.base_width);
    m_avInfo.baseHeight = static_cast<int>(info.geometry.base_height);
    m_avInfo.maxWidth = static_cast<int>(info.geometry.max_width);
    m_avInfo.maxHeight = static_cast<int>(info.geometry.max_height);
    m_avInfo.aspectRatio = info.geometry.aspect_ratio;
    m_hw.ensureSize(info.geometry.max_width, info.geometry.max_height);
    if (info.timing.fps > 0)
        m_avInfo.fps = info.timing.fps;
    if (info.timing.sample_rate > 0)
        m_avInfo.sampleRate = info.timing.sample_rate;
    if (m_host.onAvInfoChanged)
        m_host.onAvInfoChanged(m_avInfo);
}

// ---------------------------------------------------------------------------
// Environment
// ---------------------------------------------------------------------------

bool LibretroCore::envCallback(unsigned cmd, void *data)
{
    return s_active ? s_active->environment(cmd, data) : false;
}

bool LibretroCore::environment(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *static_cast<bool *>(data) = true;
        return true;

    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        const auto fmt = *static_cast<const retro_pixel_format *>(data);
        if (fmt != RETRO_PIXEL_FORMAT_0RGB1555 && fmt != RETRO_PIXEL_FORMAT_XRGB8888
            && fmt != RETRO_PIXEL_FORMAT_RGB565)
            return false;
        m_pixelFormat = fmt;
        return true;
    }

    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY:
        *static_cast<const char **>(data) = m_systemDir.isEmpty() ? nullptr : m_systemDir.constData();
        return !m_systemDir.isEmpty();

    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *static_cast<const char **>(data) = m_saveDir.isEmpty() ? nullptr : m_saveDir.constData();
        return !m_saveDir.isEmpty();

    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        static_cast<retro_log_callback *>(data)->log = &LibretroCore::logCallback;
        return true;

    case RETRO_ENVIRONMENT_GET_PERF_INTERFACE:
        *static_cast<retro_perf_callback *>(data) = g_perfCallback;
        return true;

    case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
        static_cast<retro_rumble_interface *>(data)->set_rumble_state = &LibretroCore::rumbleCallback;
        return true;

    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
        return true;

    case RETRO_ENVIRONMENT_GET_INPUT_MAX_USERS:
        *static_cast<unsigned *>(data) = 4;
        return true;

    case RETRO_ENVIRONMENT_GET_LANGUAGE:
        *static_cast<unsigned *>(data) = m_language;
        return true;

    case RETRO_ENVIRONMENT_GET_USERNAME:
        *static_cast<const char **>(data) = "Player";
        return true;

    case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
        if (data)
            *static_cast<int *>(data) = 1 | 2; // video | audio
        return true;

    case RETRO_ENVIRONMENT_GET_FASTFORWARDING:
        if (data)
            *static_cast<bool *>(data) = m_fastForwarding;
        return true;

    case RETRO_ENVIRONMENT_GET_TARGET_REFRESH_RATE:
        // The display's real rate when known (a PAL game on a 50 Hz screen).
        *static_cast<float *>(data) = m_targetRefresh > 0 ? float(m_targetRefresh) : 60.0f;
        return true;

    case RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION:
        *static_cast<unsigned *>(data) = 1;
        return true;

    case RETRO_ENVIRONMENT_SET_MESSAGE: {
        const auto *msg = static_cast<const retro_message *>(data);
        if (m_host.onMessage && msg && msg->msg)
            m_host.onMessage(QString::fromUtf8(msg->msg), static_cast<int>(msg->frames));
        return true;
    }

    case RETRO_ENVIRONMENT_SET_MESSAGE_EXT: {
        const auto *msg = static_cast<const retro_message_ext *>(data);
        if (m_host.onMessage && msg && msg->msg && msg->target != RETRO_MESSAGE_TARGET_LOG)
            m_host.onMessage(QString::fromUtf8(msg->msg), static_cast<int>(msg->duration / 16));
        return true;
    }

    case RETRO_ENVIRONMENT_SET_GEOMETRY: {
        const auto *geom = static_cast<const retro_game_geometry *>(data);
        retro_system_av_info av{};
        av.geometry = *geom;
        // SET_GEOMETRY may not change the maximum size (the spec says it's ignored).
        av.geometry.max_width = unsigned(m_avInfo.maxWidth);
        av.geometry.max_height = unsigned(m_avInfo.maxHeight);
        av.timing.fps = m_avInfo.fps;
        av.timing.sample_rate = m_avInfo.sampleRate;
        updateAvInfo(av);
        m_askTiming = !m_timingAnnounced;
        return true;
    }

    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
        m_timingAnnounced = true;
        updateAvInfo(*static_cast<const retro_system_av_info *>(data));
        return true;

    // --- core options -------------------------------------------------------
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
        *static_cast<unsigned *>(data) = 2;
        return true;

    case RETRO_ENVIRONMENT_SET_VARIABLES: {
        // Legacy: "Description; default|other|values"
        for (auto *v = static_cast<const retro_variable *>(data); v && v->key; ++v) {
            const QByteArray desc(v->value ? v->value : "");
            const int semi = desc.indexOf("; ");
            QByteArray values = semi >= 0 ? desc.mid(semi + 2) : desc;
            const int bar = values.indexOf('|');
            registerOption(v->key, (bar >= 0 ? values.left(bar) : values).constData());
        }
        m_optionsDirty = true;
        return true;
    }

    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS: {
        for (auto *d = static_cast<const retro_core_option_definition *>(data); d && d->key; ++d)
            registerOption(d->key, d->default_value ? d->default_value : d->values[0].value);
        m_optionsDirty = true;
        return true;
    }

    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL: {
        const auto *intl = static_cast<const retro_core_options_intl *>(data);
        return environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS, intl ? intl->us : nullptr);
    }

    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2: {
        const auto *opts = static_cast<const retro_core_options_v2 *>(data);
        if (opts) {
            for (auto *d = opts->definitions; d && d->key; ++d)
                registerOption(d->key, d->default_value ? d->default_value : d->values[0].value);
        }
        m_optionsDirty = true;
        return true;
    }

    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL: {
        const auto *intl = static_cast<const retro_core_options_v2_intl *>(data);
        return environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, intl ? intl->us : nullptr);
    }

    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        auto *var = static_cast<retro_variable *>(data);
        if (!var || !var->key)
            return false;
        auto it = m_options.constFind(QByteArray(var->key));
        if (it == m_options.constEnd()) {
            // Option the core never declared but asks for: honour our overrides.
            auto ov = m_optionOverrides.constFind(QByteArray(var->key));
            if (ov == m_optionOverrides.constEnd()) {
                var->value = nullptr;
                return false;
            }
            var->value = ov->constData();
            return true;
        }
        var->value = it->constData();
        return true;
    }

    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *static_cast<bool *>(data) = m_optionsDirty;
        m_optionsDirty = false;
        return true;

    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
    case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK:
        return true;

    // --- accepted but not (yet) used ---------------------------------------
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_SUBSYSTEM_INFO:
    case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
    case RETRO_ENVIRONMENT_SET_SUPPORT_ACHIEVEMENTS:
    case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
    case RETRO_ENVIRONMENT_SET_CONTENT_INFO_OVERRIDE:
    case RETRO_ENVIRONMENT_SET_MINIMUM_AUDIO_LATENCY:
    case RETRO_ENVIRONMENT_SET_ROTATION:
        return true;

    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
        return true;

    // --- hardware rendering (OpenGL in a headless EGL context) --------------
    case RETRO_ENVIRONMENT_SET_HW_RENDER: {
        m_hwRequested = true;
        if (qEnvironmentVariableIsSet("EMUJI_NO_HW_RENDER"))
            return false;
        // Called from inside retro_load_game: the real size isn't known yet,
        // the framebuffer grows once the core reports its geometry.
        auto *cb = static_cast<retro_hw_render_callback *>(data);
        if (cb && cb->context_type == RETRO_HW_CONTEXT_VULKAN)
            return m_vk.request(cb);
        const unsigned w = m_avInfo.maxWidth > 0 ? unsigned(m_avInfo.maxWidth) : 1024;
        const unsigned h = m_avInfo.maxHeight > 0 ? unsigned(m_avInfo.maxHeight) : 1024;
        return m_hw.request(cb, w, h);
    }

    case RETRO_ENVIRONMENT_GET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_SUPPORT: {
        auto *n = static_cast<retro_hw_render_context_negotiation_interface *>(data);
        if (!n || n->interface_type != RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN)
            return false;
        n->interface_version = RETRO_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE_VULKAN_VERSION;
        return true;
    }
    case RETRO_ENVIRONMENT_SET_HW_RENDER_CONTEXT_NEGOTIATION_INTERFACE:
        return m_vk.setNegotiation(data);

    case RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT:
        // Granted only where the system asks for it (Dolphin keeps its GL
        // state between frames; our readback puts back what it changes).
        // PPSSPP takes a different, threaded path when granted and stalls.
        return m_sharedContextAllowed && !qEnvironmentVariableIsSet("EMUJI_NO_HW_RENDER");

    case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
        if (!data || qEnvironmentVariableIsSet("EMUJI_NO_HW_RENDER"))
            return false;
        *static_cast<retro_hw_context_type *>(data) =
            m_preferVulkan && VkRenderer::available() ? RETRO_HW_CONTEXT_VULKAN : RETRO_HW_CONTEXT_OPENGL_CORE;
        return true;

    // --- multi-disc games -------------------------------------------------
    case RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION:
        if (data)
            *static_cast<unsigned *>(data) = 1;
        return true;
    case RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE:
        m_disk = {};
        m_diskExt = false;
        if (data)
            std::memcpy(&m_disk, data, sizeof(retro_disk_control_callback));
        return true;
    case RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE:
        m_disk = {};
        m_diskExt = data != nullptr;
        if (data)
            m_disk = *static_cast<const retro_disk_control_ext_callback *>(data);
        return true;

    case RETRO_ENVIRONMENT_GET_HW_RENDER_INTERFACE:
        // Vulkan only (OpenGL needs no interface struct).
        if (!data || !m_vk.interface())
            return false;
        *static_cast<const retro_hw_render_interface **>(data) =
            reinterpret_cast<const retro_hw_render_interface *>(m_vk.interface());
        return true;

    // --- not supported yet: cores fall back or refuse cleanly ---------------

    default:
        return false;
    }
}

// ---------------------------------------------------------------------------
// Video / audio / input trampolines
// ---------------------------------------------------------------------------

void LibretroCore::videoCallback(const void *data, unsigned width, unsigned height, size_t pitch)
{
    if (s_active)
        s_active->video(data, width, height, pitch);
}

void LibretroCore::video(const void *data, unsigned width, unsigned height, size_t pitch)
{
    if (data == RETRO_HW_FRAME_BUFFER_VALID && m_vk.active()) {
        if (width == 0 || height == 0) {
            m_vk.dupedFrame();
            return;
        }
        if (m_vk.readFrame(width, height, &m_frame)) {
            if (m_host.onFrame)
                m_host.onFrame(m_frame);
        } else {
            qCWarning(lcCore).noquote() << m_vk.lastError();
        }
        return;
    }
    if (!data && m_vk.active())
        m_vk.dupedFrame(); // command buffers and semaphore still go
    if (data == RETRO_HW_FRAME_BUFFER_VALID && m_hw.active()) {
        if (width == 0 || height == 0)
            return;
        if (m_hw.readFrame(width, height, &m_frame)) {
            if (m_host.onFrame)
                m_host.onFrame(m_frame);
        } else {
            qCWarning(lcCore).noquote() << m_hw.lastError();
        }
        return;
    }
    if (!data || data == RETRO_HW_FRAME_BUFFER_VALID) {
        // Duplicate frame: re-present the previous one.
        if (!m_frame.isNull() && m_host.onFrame)
            m_host.onFrame(m_frame);
        return;
    }
    if (width == 0 || height == 0)
        return;
    // A frame no console makes, lines shorter than the picture is wide, a
    // line stride no frame needs (which would also overflow y * pitch), or
    // one that leaves lines off pixel alignment (read as 16/32-bit words):
    // dropped (and said once) rather than read past the core's buffer.
    // libretro gives no buffer size: within these bounds the core's
    // height * pitch is what is read, as every frontend does.
    const size_t bytesPerPixel = m_pixelFormat == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
    if (width > 4096 || height > 4096 || pitch < width * bytesPerPixel || pitch > 4096 * 4 * 4
        || pitch % bytesPerPixel != 0) {
        static bool said = false;
        if (!said) {
            said = true;
            qCWarning(lcCore) << "Invalid frame from the core:" << width << "x" << height << "pitch" << pitch;
        }
        return;
    }

    if (m_frame.width() != int(width) || m_frame.height() != int(height))
        m_frame = QImage(int(width), int(height), QImage::Format_RGB32);
    if (m_frame.isNull())
        return;

    const auto *src = static_cast<const uint8_t *>(data);
    for (unsigned y = 0; y < height; ++y) {
        auto *dst = reinterpret_cast<uint32_t *>(m_frame.scanLine(int(y)));
        const uint8_t *line = src + y * pitch;
        switch (m_pixelFormat) {
        case RETRO_PIXEL_FORMAT_XRGB8888: {
            const auto *in = reinterpret_cast<const uint32_t *>(line);
            for (unsigned x = 0; x < width; ++x)
                dst[x] = 0xFF000000u | in[x];
            break;
        }
        case RETRO_PIXEL_FORMAT_RGB565: {
            const auto *in = reinterpret_cast<const uint16_t *>(line);
            for (unsigned x = 0; x < width; ++x) {
                const uint16_t p = in[x];
                uint32_t r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
                r = (r << 3) | (r >> 2);
                g = (g << 2) | (g >> 4);
                b = (b << 3) | (b >> 2);
                dst[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
            break;
        }
        default: { // 0RGB1555
            const auto *in = reinterpret_cast<const uint16_t *>(line);
            for (unsigned x = 0; x < width; ++x) {
                const uint16_t p = in[x];
                uint32_t r = (p >> 10) & 0x1F, g = (p >> 5) & 0x1F, b = p & 0x1F;
                r = (r << 3) | (r >> 2);
                g = (g << 3) | (g >> 2);
                b = (b << 3) | (b >> 2);
                dst[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
            break;
        }
        }
    }
    if (m_host.onFrame)
        m_host.onFrame(m_frame);
}

void LibretroCore::audioSampleCallback(int16_t left, int16_t right)
{
    if (s_active && s_active->m_host.onAudio) {
        const int16_t frame[2] = {left, right};
        s_active->m_host.onAudio(frame, 1);
    }
}

size_t LibretroCore::audioBatchCallback(const int16_t *data, size_t frames)
{
    if (s_active && s_active->m_host.onAudio)
        s_active->m_host.onAudio(data, frames);
    return frames;
}

void LibretroCore::inputPollCallback()
{
    if (s_active && s_active->m_host.onPollInput)
        s_active->m_host.onPollInput();
}

int16_t LibretroCore::inputStateCallback(unsigned port, unsigned device, unsigned index, unsigned id)
{
    if (s_active && s_active->m_host.onInputState)
        return s_active->m_host.onInputState(port, device, index, id);
    return 0;
}

bool LibretroCore::rumbleCallback(unsigned port, retro_rumble_effect effect, uint16_t strength)
{
    if (!s_active || port >= 8)
        return false;
    auto &r = s_active->m_rumble[port];
    r[effect == RETRO_RUMBLE_STRONG ? 0 : 1] = strength;
    if (s_active->m_host.onRumble)
        s_active->m_host.onRumble(port, r[0], r[1]);
    return true;
}

void LibretroCore::logCallback(retro_log_level level, const char *fmt, ...)
{
    if (level == RETRO_LOG_ERROR && s_active)
        ++s_active->m_loggedErrors;
    if (level < RETRO_LOG_INFO && !qEnvironmentVariableIsSet("EMUJI_CORE_DEBUG"))
        return;
    char buf[2048];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, args);
    va_end(args);
    QByteArray line(buf);
    while (line.endsWith('\n'))
        line.chop(1);
    if (level == RETRO_LOG_ERROR && s_active) {
        s_active->m_lastLoggedError = QString::fromUtf8(line).trimmed();
        // SwanStation, Beetle: a PAL disc with LibCrypt and no .sbi beside it.
        if (line.contains("SBI file") || line.contains("libcrypt"))
            s_active->m_missingSbi = true;
    }
    switch (level) {
    case RETRO_LOG_ERROR:
        qCWarning(lcCore).noquote() << "[core:error]" << line;
        break;
    case RETRO_LOG_WARN:
        qCWarning(lcCore).noquote() << "[core]" << line;
        break;
    default:
        qCInfo(lcCore).noquote() << "[core]" << line;
        break;
    }
}

} // namespace emuji

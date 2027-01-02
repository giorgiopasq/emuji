// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QImage>
#include <QString>

#include "libretro.h"

namespace emuji {

// OpenGL rendering for libretro cores that ask for RETRO_ENVIRONMENT_SET_HW_RENDER.
//
// Runs inside the core host process, which has no window: the context is a
// headless EGL context (no surface), the core draws into an FBO we own and
// every finished frame is read back into a QImage that goes through the same
// shared-memory path as software frames.
//
// Two ways to get a context:
// - GLX (X11 and XWayland): the default whenever an X display is reachable.
//   The official PPSSPP build initialises OpenGL through GLX (GLEW) and
//   refuses a context it can't see from GLX, and GLX also lands on the GPU
//   that drives the screen. A 1x1 pbuffer is the drawable; nothing is shown.
// - EGL without any window system: for Wayland sessions without XWayland.
//   A real GPU is preferred over Mesa's software rasteriser.
// EMUJI_GL=egl|glx forces one; EMUJI_EGL_DEVICE=<n> picks the EGL device.
// - Windows: WGL on a hidden 1x1 window.
// - macOS: CGL, no window; OpenGL up to 4.1, the last Apple made.
class HwRenderer {
public:
    HwRenderer() = default;
    ~HwRenderer();

    HwRenderer(const HwRenderer &) = delete;
    HwRenderer &operator=(const HwRenderer &) = delete;

    // Handles SET_HW_RENDER: creates the context and fills the callbacks.
    // Returns false when the requested API can't be provided, so the core
    // can try another one (PPSSPP falls back down to its software renderer).
    bool request(retro_hw_render_callback *cb, unsigned maxWidth, unsigned maxHeight);

    // The graphics card that would draw, asked before an emulator needs it.
    // Empty if there is no OpenGL.
    static QString probe();

    bool active() const { return m_context != nullptr; }

    // After retro_load_game succeeded: lets the core create its GL objects.
    void contextReset();
    // Before retro_unload_game: lets the core free them.
    void contextDestroy();
    void shutdown();

    // Core geometry grew (internal resolution changed): resize the FBO.
    void ensureSize(unsigned maxWidth, unsigned maxHeight);

    // Reads the frame the core just presented. Returns false on GL errors.
    bool readFrame(unsigned width, unsigned height, QImage *out);

    QString lastError() const { return m_error; }
    QString rendererName() const { return m_renderer; }

private:
    using ProcLoader = void *(*)(const char *);

    // Per platform: HwRendererWindows.cpp (WGL), HwRendererLinux.cpp (GLX, EGL), HwRendererMac.cpp (CGL).
    bool openContext(retro_hw_context_type type, unsigned major, unsigned minor, bool debug);
    bool makeCurrent();
    void releaseContext();
    void releaseDisplay();
    static ProcLoader procLoader(const HwRenderer *renderer); // null: before or after a context
    const char *apiName() const;
    bool initDisplay();
    bool createContext(retro_hw_context_type type, unsigned major, unsigned minor, bool debug);
    bool createGlxContext(retro_hw_context_type type, unsigned major, unsigned minor, bool debug);
    bool createWglContext(retro_hw_context_type type, unsigned major, unsigned minor, bool debug);

    bool finishContext(retro_hw_context_type type);
    bool createFramebuffer(unsigned w, unsigned h);
    void destroyFramebuffer();

    static uintptr_t currentFramebuffer();
    static retro_proc_address_t procAddress(const char *sym);
    static HwRenderer *s_active;

    retro_hw_render_callback m_cb{};
    bool m_glx = false;
    void *m_display = nullptr;  // EGLDisplay or X11 Display*
    void *m_context = nullptr;  // EGLContext, GLXContext or HGLRC
    void *m_window = nullptr;   // Windows: the hidden window (m_display is its HDC)
    unsigned long m_pbuffer = 0; // GLXPbuffer
    bool m_gles = false;
    bool m_contextAlive = false;

    unsigned m_fbo = 0, m_color = 0, m_depth = 0;
    unsigned m_fboW = 0, m_fboH = 0;
    QByteArray m_pixels;

    QString m_error;
    QString m_renderer;
};

} // namespace emuji

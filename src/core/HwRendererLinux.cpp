// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - OpenGL for the core host on Linux: GLX when there is an X display,
// else EGL without any window system.
#include "HwRenderer.h"
#include "HwGl.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <dlfcn.h>

#include <algorithm>
#include <type_traits>
#include <vector>

namespace emuji {

namespace {

void *eglProc(const char *name)
{
    return reinterpret_cast<void *>(eglGetProcAddress(name));
}

// --- GLX, loaded at runtime: no X11 dependency when it isn't there --------
struct XDisplay;
using GLXFBConfig = void *;
using GLXContext = void *;
using XID = unsigned long;

constexpr int kGlxDrawableType = 0x8010, kGlxPbufferBit = 0x4, kGlxRenderType = 0x8011, kGlxRgbaBit = 0x1;
constexpr int kGlxRedSize = 8, kGlxGreenSize = 9, kGlxBlueSize = 10;
constexpr int kGlxPbufferWidth = 0x8041, kGlxPbufferHeight = 0x8040;
constexpr int kGlxMajor = 0x2091, kGlxMinor = 0x2092, kGlxFlags = 0x2094, kGlxProfile = 0x9126;
constexpr int kGlxCoreBit = 0x1, kGlxCompatBit = 0x2, kGlxEs2Bit = 0x4, kGlxDebugBit = 0x1;

struct Glx {
    XDisplay *(*OpenDisplay)(const char *) = nullptr;
    int (*CloseDisplay)(XDisplay *) = nullptr;
    int (*DefaultScreen)(XDisplay *) = nullptr;
    int (*Sync)(XDisplay *, int) = nullptr;
    int (*Free)(void *) = nullptr;
    using ErrorHandler = int (*)(XDisplay *, void *);
    ErrorHandler (*SetErrorHandler)(ErrorHandler) = nullptr;

    const char *(*QueryExtensionsString)(XDisplay *, int) = nullptr;
    GLXFBConfig *(*ChooseFBConfig)(XDisplay *, int, const int *, int *) = nullptr;
    XID (*CreatePbuffer)(XDisplay *, GLXFBConfig, const int *) = nullptr;
    void (*DestroyPbuffer)(XDisplay *, XID) = nullptr;
    int (*MakeContextCurrent)(XDisplay *, XID, XID, GLXContext) = nullptr;
    void (*DestroyContext)(XDisplay *, GLXContext) = nullptr;
    void *(*GetProcAddress)(const unsigned char *) = nullptr;
    GLXContext (*CreateContextAttribs)(XDisplay *, GLXFBConfig, GLXContext, int, const int *) = nullptr;
    bool loaded = false;
    bool tried = false;
} glx;

bool loadGlx()
{
    if (glx.tried)
        return glx.loaded;
    glx.tried = true;
    void *x11 = dlopen("libX11.so.6", RTLD_NOW | RTLD_GLOBAL);
    void *libgl = dlopen("libGLX.so.0", RTLD_NOW | RTLD_GLOBAL);
    if (!libgl)
        libgl = dlopen("libGL.so.1", RTLD_NOW | RTLD_GLOBAL);
    if (!x11 || !libgl)
        return false;
    auto sym = [](void *lib, auto &fn, const char *name) {
        fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(dlsym(lib, name));
        return fn != nullptr;
    };
    bool ok = true;
    ok &= sym(x11, glx.OpenDisplay, "XOpenDisplay");
    ok &= sym(x11, glx.CloseDisplay, "XCloseDisplay");
    ok &= sym(x11, glx.DefaultScreen, "XDefaultScreen");
    ok &= sym(x11, glx.Sync, "XSync");
    ok &= sym(x11, glx.Free, "XFree");
    ok &= sym(x11, glx.SetErrorHandler, "XSetErrorHandler");
    ok &= sym(libgl, glx.QueryExtensionsString, "glXQueryExtensionsString");
    ok &= sym(libgl, glx.ChooseFBConfig, "glXChooseFBConfig");
    ok &= sym(libgl, glx.CreatePbuffer, "glXCreatePbuffer");
    ok &= sym(libgl, glx.DestroyPbuffer, "glXDestroyPbuffer");
    ok &= sym(libgl, glx.MakeContextCurrent, "glXMakeContextCurrent");
    ok &= sym(libgl, glx.DestroyContext, "glXDestroyContext");
    ok &= sym(libgl, glx.GetProcAddress, "glXGetProcAddressARB");
    if (ok)
        glx.CreateContextAttribs = reinterpret_cast<decltype(glx.CreateContextAttribs)>(
            glx.GetProcAddress(reinterpret_cast<const unsigned char *>("glXCreateContextAttribsARB")));
    glx.loaded = ok && glx.CreateContextAttribs;
    return glx.loaded;
}

void *glxProc(const char *name)
{
    return glx.GetProcAddress(reinterpret_cast<const unsigned char *>(name));
}

// A failed glXCreateContextAttribsARB raises an X error, which by default
// terminates the process: swallow errors while we probe.
int g_lastXError = 0;
int ignoreXError(XDisplay *, void *event)
{
    // XErrorEvent: type, display, resourceid, serial, error_code (uchar)...
    struct Ev { int type; void *display; unsigned long resource; unsigned long serial; unsigned char code; };
    g_lastXError = static_cast<Ev *>(event)->code;
    return 0;
}

} // namespace

bool HwRenderer::initDisplay()
{
    if (m_display)
        return true;

    const char *clientExts = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
    auto getPlatformDisplay = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        eglGetProcAddress("eglGetPlatformDisplayEXT"));

    auto tryInit = [this](EGLDisplay d, const char *how) {
        if (d == EGL_NO_DISPLAY)
            return false;
        EGLint maj = 0, min = 0;
        if (!eglInitialize(d, &maj, &min)) {
            qCDebug(lcHw) << "eglInitialize fallito per" << how;
            return false;
        }
        qCInfo(lcHw).noquote() << "EGL" << maj << "." << min << "via" << how
                               << "-" << eglQueryString(d, EGL_VENDOR);
        m_display = d;
        return true;
    };

    // 1) Enumerate devices and prefer a hardware one. This is the path that
    //    reaches the NVIDIA proprietary driver without any window system.
    if (getPlatformDisplay && hasExtension(clientExts, "EGL_EXT_platform_device")) {
        auto queryDevices = reinterpret_cast<PFNEGLQUERYDEVICESEXTPROC>(
            eglGetProcAddress("eglQueryDevicesEXT"));
        auto queryDeviceString = reinterpret_cast<PFNEGLQUERYDEVICESTRINGEXTPROC>(
            eglGetProcAddress("eglQueryDeviceStringEXT"));
        EGLDeviceEXT devices[16];
        EGLint count = 0;
        if (queryDevices && queryDevices(16, devices, &count) && count > 0) {
            count = std::min<EGLint>(count, 16); // the spec caps it at 16; a driver might not
            std::vector<EGLint> order;
            bool forcedOk = false;
            const int forced = qEnvironmentVariableIntValue("EMUJI_EGL_DEVICE", &forcedOk);
            if (forcedOk && forced >= 0 && forced < count) {
                order.push_back(forced);
            } else {
                // Hardware devices first, software rasterisers last.
                std::vector<EGLint> software;
                for (EGLint i = 0; i < count; ++i) {
                    const char *exts = queryDeviceString ? queryDeviceString(devices[i], EGL_EXTENSIONS) : nullptr;
                    (hasExtension(exts, "EGL_MESA_device_software") ? software : order).push_back(i);
                }
                order.insert(order.end(), software.begin(), software.end());
            }
            for (EGLint i : order) {
                EGLDisplay d = getPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, devices[i], nullptr);
                if (tryInit(d, qPrintable(QStringLiteral("device %1").arg(i))))
                    return true;
            }
        }
    }

    // 2) Mesa without a window system.
    if (getPlatformDisplay && hasExtension(clientExts, "EGL_MESA_platform_surfaceless")) {
        if (tryInit(getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr),
                    "surfaceless"))
            return true;
    }

    // 3) Whatever the default is.
    if (tryInit(eglGetDisplay(EGL_DEFAULT_DISPLAY), "default"))
        return true;

    m_error = QStringLiteral("No EGL display available");
    return false;
}

bool HwRenderer::createContext(retro_hw_context_type type, unsigned major, unsigned minor, bool debug)
{
    m_glx = false;
    m_gles = type == RETRO_HW_CONTEXT_OPENGLES2 || type == RETRO_HW_CONTEXT_OPENGLES3
          || type == RETRO_HW_CONTEXT_OPENGLES_VERSION;

    if (!eglBindAPI(m_gles ? EGL_OPENGL_ES_API : EGL_OPENGL_API)) {
        m_error = QStringLiteral("eglBindAPI failed");
        return false;
    }

    const char *exts = eglQueryString(static_cast<EGLDisplay>(m_display), EGL_EXTENSIONS);
    if (!hasExtension(exts, "EGL_KHR_surfaceless_context")) {
        m_error = QStringLiteral("EGL_KHR_surfaceless_context missing");
        return false;
    }

    // Any config able to render the requested API; we never use its surfaces.
    EGLConfig config = EGL_NO_CONFIG_KHR;
    const EGLint renderable = !m_gles ? EGL_OPENGL_BIT
                            : (type == RETRO_HW_CONTEXT_OPENGLES2 ? EGL_OPENGL_ES2_BIT : EGL_OPENGL_ES3_BIT_KHR);
    const EGLint configAttrs[] = {EGL_RENDERABLE_TYPE, renderable, EGL_SURFACE_TYPE, EGL_DONT_CARE,
                                  EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
    EGLint n = 0;
    if (!eglChooseConfig(static_cast<EGLDisplay>(m_display), configAttrs, &config, 1, &n) || n == 0) {
        if (!hasExtension(exts, "EGL_KHR_no_config_context")) {
            m_error = QStringLiteral("No EGL config for %1").arg(QLatin1String(typeName(type)));
            return false;
        }
        config = EGL_NO_CONFIG_KHR;
    }

    std::vector<EGLint> attrs;
    if (m_gles) {
        unsigned esMajor = type == RETRO_HW_CONTEXT_OPENGLES2 ? 2 : 3;
        unsigned esMinor = 0;
        if (type == RETRO_HW_CONTEXT_OPENGLES_VERSION) {
            esMajor = major ? major : 3;
            esMinor = minor;
        }
        attrs = {EGL_CONTEXT_MAJOR_VERSION, EGLint(esMajor), EGL_CONTEXT_MINOR_VERSION, EGLint(esMinor)};
    } else if (type == RETRO_HW_CONTEXT_OPENGL_CORE) {
        attrs = {EGL_CONTEXT_MAJOR_VERSION, EGLint(major ? major : 3),
                 EGL_CONTEXT_MINOR_VERSION, EGLint(major ? minor : 2),
                 EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT};
    } else {
        attrs = {EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_COMPATIBILITY_PROFILE_BIT};
    }
    if (debug)
        attrs.insert(attrs.end(), {EGL_CONTEXT_OPENGL_DEBUG, EGL_TRUE});
    attrs.push_back(EGL_NONE);

    EGLContext ctx = eglCreateContext(static_cast<EGLDisplay>(m_display), config, EGL_NO_CONTEXT, attrs.data());
    if (ctx == EGL_NO_CONTEXT && type == RETRO_HW_CONTEXT_OPENGL_CORE && major == 0) {
        // "Any core profile": ask for the highest common one.
        const EGLint fallback[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 5,
                                   EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
        ctx = eglCreateContext(static_cast<EGLDisplay>(m_display), config, EGL_NO_CONTEXT, fallback);
    }
    if (ctx == EGL_NO_CONTEXT) {
        m_error = QStringLiteral("Could not create a %1 %2.%3 context (EGL error 0x%4)")
                      .arg(QLatin1String(typeName(type))).arg(major).arg(minor)
                      .arg(eglGetError(), 0, 16);
        return false;
    }
    m_context = ctx;
    if (!makeCurrent()) {
        eglDestroyContext(static_cast<EGLDisplay>(m_display), ctx);
        m_context = nullptr;
        return false;
    }
    return finishContext(type);
}

bool HwRenderer::createGlxContext(retro_hw_context_type type, unsigned major, unsigned minor, bool debug)
{
    if (!loadGlx()) {
        m_error = QStringLiteral("GLX not available");
        return false;
    }
    XDisplay *dpy = glx.OpenDisplay(nullptr);
    if (!dpy) {
        m_error = QStringLiteral("No X display");
        return false;
    }
    const bool gles = type == RETRO_HW_CONTEXT_OPENGLES2 || type == RETRO_HW_CONTEXT_OPENGLES3
                   || type == RETRO_HW_CONTEXT_OPENGLES_VERSION;
    const char *exts = glx.QueryExtensionsString(dpy, glx.DefaultScreen(dpy));
    if (gles && !hasExtension(exts, "GLX_EXT_create_context_es2_profile")) {
        glx.CloseDisplay(dpy);
        m_error = QStringLiteral("GLX can't create OpenGL ES contexts");
        return false;
    }

    // A config with pbuffer support; failing that, any RGBA config and no
    // drawable at all (allowed for OpenGL 3.0+ contexts).
    bool usePbuffer = true;
    const int fbAttrs[] = {kGlxDrawableType, kGlxPbufferBit, kGlxRenderType, kGlxRgbaBit,
                           kGlxRedSize, 8, kGlxGreenSize, 8, kGlxBlueSize, 8, 0};
    int count = 0;
    GLXFBConfig *configs = glx.ChooseFBConfig(dpy, glx.DefaultScreen(dpy), fbAttrs, &count);
    if (!configs || count == 0) {
        const int anyAttrs[] = {kGlxRenderType, kGlxRgbaBit, 0};
        configs = glx.ChooseFBConfig(dpy, glx.DefaultScreen(dpy), anyAttrs, &count);
        usePbuffer = false;
    }
    if (!configs || count == 0) {
        glx.CloseDisplay(dpy);
        m_error = QStringLiteral("no GLX config");
        return false;
    }
    GLXFBConfig config = configs[0];
    glx.Free(configs);

    std::vector<int> attrs;
    if (gles) {
        unsigned esMajor = type == RETRO_HW_CONTEXT_OPENGLES2 ? 2 : 3, esMinor = 0;
        if (type == RETRO_HW_CONTEXT_OPENGLES_VERSION) {
            esMajor = major ? major : 3;
            esMinor = minor;
        }
        attrs = {kGlxMajor, int(esMajor), kGlxMinor, int(esMinor), kGlxProfile, kGlxEs2Bit};
    } else if (type == RETRO_HW_CONTEXT_OPENGL_CORE) {
        attrs = {kGlxMajor, int(major ? major : 3), kGlxMinor, int(major ? minor : 2), kGlxProfile, kGlxCoreBit};
    } else {
        attrs = {kGlxProfile, kGlxCompatBit};
    }
    if (debug)
        attrs.insert(attrs.end(), {kGlxFlags, kGlxDebugBit});
    attrs.push_back(0);

    g_lastXError = 0;
    auto previous = glx.SetErrorHandler(&ignoreXError);
    GLXContext ctx = glx.CreateContextAttribs(dpy, config, nullptr, 1, attrs.data());
    glx.Sync(dpy, 0);
    if (!ctx && !gles) {
        // The exact version/profile was refused: the driver's default
        // context (usually the newest compatibility profile) runs the same code.
        qCInfo(lcHw) << "GLX ha rifiutato la versione richiesta (errore X" << g_lastXError << "), provo il contesto predefinito";
        const int fallback[] = {0};
        ctx = glx.CreateContextAttribs(dpy, config, nullptr, 1, fallback);
        glx.Sync(dpy, 0);
    }
    if (!ctx) {
        glx.SetErrorHandler(previous);
        glx.CloseDisplay(dpy);
        m_error = QStringLiteral("GLX could not create a %1 %2.%3 context (X error %4)")
                      .arg(QLatin1String(typeName(type))).arg(major).arg(minor).arg(g_lastXError);
        return false;
    }
    XID pbuffer = 0;
    if (usePbuffer) {
        const int pbAttrs[] = {kGlxPbufferWidth, 1, kGlxPbufferHeight, 1, 0};
        pbuffer = glx.CreatePbuffer(dpy, config, pbAttrs);
        glx.Sync(dpy, 0);
    }
    bool current = glx.MakeContextCurrent(dpy, pbuffer, pbuffer, ctx);
    if (!current && pbuffer) { // try without a drawable
        glx.DestroyPbuffer(dpy, pbuffer);
        pbuffer = 0;
        current = glx.MakeContextCurrent(dpy, 0, 0, ctx);
    }
    glx.Sync(dpy, 0);
    glx.SetErrorHandler(previous);
    if (!current) {
        glx.DestroyContext(dpy, ctx);
        glx.CloseDisplay(dpy);
        m_error = QStringLiteral("glXMakeContextCurrent failed (X error %1)").arg(g_lastXError);
        return false;
    }
    m_glx = true;
    m_gles = gles;
    m_display = dpy;
    m_context = ctx;
    m_pbuffer = pbuffer;
    return finishContext(type);
}

bool HwRenderer::openContext(retro_hw_context_type type, unsigned major, unsigned minor, bool debug)
{
    const QByteArray forced = qgetenv("EMUJI_GL");
    const bool tryGlx = forced != "egl" && (forced == "glx" || !qEnvironmentVariableIsEmpty("DISPLAY"));
    bool ok = false;
    QString glxError;
    if (tryGlx) {
        ok = createGlxContext(type, major, minor, debug);
        if (!ok) {
            glxError = m_error;
            qCWarning(lcHw).noquote() << "GLX non disponibile (" << m_error << "), provo EGL";
        }
    }
    if (!ok && forced != "glx") {
        ok = initDisplay() && createContext(type, major, minor, debug);
        if (!ok && !glxError.isEmpty())
            m_error = QStringLiteral("GLX: %1; EGL: %2").arg(glxError, m_error);
    }
    return ok;
}

bool HwRenderer::makeCurrent()
{
    if (m_glx) {
        if (!glx.MakeContextCurrent(static_cast<XDisplay *>(m_display), m_pbuffer, m_pbuffer, m_context)) {
            m_error = QStringLiteral("glXMakeContextCurrent failed");
            return false;
        }
        return true;
    }
    if (!eglMakeCurrent(static_cast<EGLDisplay>(m_display), EGL_NO_SURFACE, EGL_NO_SURFACE,
                        static_cast<EGLContext>(m_context))) {
        m_error = QStringLiteral("eglMakeCurrent failed (0x%1)").arg(eglGetError(), 0, 16);
        return false;
    }
    return true;
}

void HwRenderer::releaseContext()
{
    if (m_glx) {
        auto *dpy = static_cast<XDisplay *>(m_display);
        glx.MakeContextCurrent(dpy, 0, 0, nullptr);
        glx.DestroyContext(dpy, m_context);
        if (m_pbuffer)
            glx.DestroyPbuffer(dpy, m_pbuffer);
    } else {
        eglMakeCurrent(static_cast<EGLDisplay>(m_display), EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(static_cast<EGLDisplay>(m_display), static_cast<EGLContext>(m_context));
    }
}

void HwRenderer::releaseDisplay()
{
    if (m_glx) {
        glx.CloseDisplay(static_cast<XDisplay *>(m_display));
        m_display = nullptr;
        m_pbuffer = 0;
        m_glx = false;
    }
}

HwRenderer::ProcLoader HwRenderer::procLoader(const HwRenderer *renderer)
{
    return renderer && renderer->m_glx ? &glxProc : &eglProc;
}

const char *HwRenderer::apiName() const
{
    return m_glx ? "(GLX)" : "(EGL)";
}

} // namespace emuji

// SPDX-License-Identifier: GPL-3.0-or-later
#include "HwRenderer.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h> // types and constants only; functions are resolved at runtime

#include <QLoggingCategory>
#include <cstring>
#include <dlfcn.h>
#include <type_traits>
#include <vector>

Q_LOGGING_CATEGORY(lcHw, "emuji.hwrender", QtInfoMsg)

namespace emuji {

HwRenderer *HwRenderer::s_active = nullptr;

namespace {

// GL entry points, resolved at runtime so we don't link against a specific
// libGL (the NVIDIA and Mesa stacks both expose them through EGL).
struct Gl {
    PFNGLGETERRORPROC GetError = nullptr;
    PFNGLGETSTRINGPROC GetString = nullptr;
    PFNGLGENFRAMEBUFFERSPROC GenFramebuffers = nullptr;
    PFNGLDELETEFRAMEBUFFERSPROC DeleteFramebuffers = nullptr;
    PFNGLBINDFRAMEBUFFERPROC BindFramebuffer = nullptr;
    PFNGLFRAMEBUFFERTEXTURE2DPROC FramebufferTexture2D = nullptr;
    PFNGLFRAMEBUFFERRENDERBUFFERPROC FramebufferRenderbuffer = nullptr;
    PFNGLCHECKFRAMEBUFFERSTATUSPROC CheckFramebufferStatus = nullptr;
    PFNGLGENRENDERBUFFERSPROC GenRenderbuffers = nullptr;
    PFNGLDELETERENDERBUFFERSPROC DeleteRenderbuffers = nullptr;
    PFNGLBINDRENDERBUFFERPROC BindRenderbuffer = nullptr;
    PFNGLRENDERBUFFERSTORAGEPROC RenderbufferStorage = nullptr;
    PFNGLGENTEXTURESPROC GenTextures = nullptr;
    PFNGLDELETETEXTURESPROC DeleteTextures = nullptr;
    PFNGLBINDTEXTUREPROC BindTexture = nullptr;
    PFNGLTEXIMAGE2DPROC TexImage2D = nullptr;
    PFNGLTEXPARAMETERIPROC TexParameteri = nullptr;
    PFNGLREADPIXELSPROC ReadPixels = nullptr;
    PFNGLPIXELSTOREIPROC PixelStorei = nullptr;
    PFNGLCLEARCOLORPROC ClearColor = nullptr;
    PFNGLCLEARPROC Clear = nullptr;
    PFNGLFINISHPROC Finish = nullptr;
    PFNGLGETINTEGERVPROC GetIntegerv = nullptr;
    PFNGLBINDBUFFERPROC BindBuffer = nullptr;
    bool loaded = false;
} gl;

using ProcLoader = void *(*)(const char *);
ProcLoader g_getProc = nullptr;

template <typename T>
bool load(T &fn, const char *name)
{
    fn = reinterpret_cast<T>(g_getProc(name));
    return fn != nullptr;
}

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

bool loadGl(ProcLoader loader)
{
    if (gl.loaded && g_getProc == loader)
        return true;
    g_getProc = loader;
    bool ok = true;
    ok &= load(gl.GetError, "glGetError");
    ok &= load(gl.GetString, "glGetString");
    ok &= load(gl.GenFramebuffers, "glGenFramebuffers");
    ok &= load(gl.DeleteFramebuffers, "glDeleteFramebuffers");
    ok &= load(gl.BindFramebuffer, "glBindFramebuffer");
    ok &= load(gl.FramebufferTexture2D, "glFramebufferTexture2D");
    ok &= load(gl.FramebufferRenderbuffer, "glFramebufferRenderbuffer");
    ok &= load(gl.CheckFramebufferStatus, "glCheckFramebufferStatus");
    ok &= load(gl.GenRenderbuffers, "glGenRenderbuffers");
    ok &= load(gl.DeleteRenderbuffers, "glDeleteRenderbuffers");
    ok &= load(gl.BindRenderbuffer, "glBindRenderbuffer");
    ok &= load(gl.RenderbufferStorage, "glRenderbufferStorage");
    ok &= load(gl.GenTextures, "glGenTextures");
    ok &= load(gl.DeleteTextures, "glDeleteTextures");
    ok &= load(gl.BindTexture, "glBindTexture");
    ok &= load(gl.TexImage2D, "glTexImage2D");
    ok &= load(gl.TexParameteri, "glTexParameteri");
    ok &= load(gl.ReadPixels, "glReadPixels");
    ok &= load(gl.PixelStorei, "glPixelStorei");
    ok &= load(gl.ClearColor, "glClearColor");
    ok &= load(gl.Clear, "glClear");
    ok &= load(gl.Finish, "glFinish");
    ok &= load(gl.GetIntegerv, "glGetIntegerv");
    ok &= load(gl.BindBuffer, "glBindBuffer");
    gl.loaded = ok;
    return ok;
}

bool hasExtension(const char *list, const char *ext)
{
    if (!list)
        return false;
    const size_t n = std::strlen(ext);
    for (const char *p = list; (p = std::strstr(p, ext)); p += n) {
        if ((p == list || p[-1] == ' ') && (p[n] == ' ' || p[n] == '\0'))
            return true;
    }
    return false;
}

const char *typeName(retro_hw_context_type t)
{
    switch (t) {
    case RETRO_HW_CONTEXT_OPENGL: return "OpenGL";
    case RETRO_HW_CONTEXT_OPENGL_CORE: return "OpenGL Core";
    case RETRO_HW_CONTEXT_OPENGLES2: return "OpenGL ES 2";
    case RETRO_HW_CONTEXT_OPENGLES3: return "OpenGL ES 3";
    case RETRO_HW_CONTEXT_OPENGLES_VERSION: return "OpenGL ES";
    case RETRO_HW_CONTEXT_VULKAN: return "Vulkan";
    case RETRO_HW_CONTEXT_D3D11: return "Direct3D 11";
    default: return "?";
    }
}

} // namespace

HwRenderer::~HwRenderer()
{
    shutdown();
}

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

bool HwRenderer::finishContext(retro_hw_context_type type)
{
    if (!loadGl(m_glx ? &glxProc : &eglProc)) {
        m_error = QStringLiteral("Missing OpenGL entry points");
        shutdown();
        return false;
    }
    m_renderer = QString::fromLatin1(reinterpret_cast<const char *>(gl.GetString(GL_RENDERER)));
    qCInfo(lcHw).noquote() << typeName(type) << (m_glx ? "(GLX)" : "(EGL)") << "su" << m_renderer
                           << "-" << reinterpret_cast<const char *>(gl.GetString(GL_VERSION));
    return true;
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

bool HwRenderer::request(retro_hw_render_callback *cb, unsigned maxWidth, unsigned maxHeight)
{
    if (!cb)
        return false;
    const auto type = cb->context_type;
    qCInfo(lcHw).noquote() << "Il core chiede" << typeName(type) << cb->version_major << "." << cb->version_minor;

    if (type == RETRO_HW_CONTEXT_VULKAN || type == RETRO_HW_CONTEXT_D3D11
        || type == RETRO_HW_CONTEXT_D3D10 || type == RETRO_HW_CONTEXT_D3D12
        || type == RETRO_HW_CONTEXT_D3D9 || type == RETRO_HW_CONTEXT_NONE) {
        return false; // only OpenGL for now; the core will try another API
    }

    // A core may retry with another API after a failure; start clean.
    if (m_context)
        shutdown();

    const QByteArray forced = qgetenv("EMUJI_GL");
    const bool tryGlx = forced != "egl" && (forced == "glx" || !qEnvironmentVariableIsEmpty("DISPLAY"));
    bool ok = false;
    QString glxError;
    if (tryGlx) {
        ok = createGlxContext(type, cb->version_major, cb->version_minor, cb->debug_context);
        if (!ok) {
            glxError = m_error;
            qCWarning(lcHw).noquote() << "GLX non disponibile (" << m_error << "), provo EGL";
        }
    }
    if (!ok && forced != "glx") {
        ok = initDisplay() && createContext(type, cb->version_major, cb->version_minor, cb->debug_context);
        if (!ok && !glxError.isEmpty())
            m_error = QStringLiteral("GLX: %1; EGL: %2").arg(glxError, m_error);
    }
    if (!ok) {
        qCWarning(lcHw).noquote() << "Rendering hardware non disponibile:" << m_error;
        return false;
    }
    if (!createFramebuffer(qMax(1u, maxWidth), qMax(1u, maxHeight))) {
        qCWarning(lcHw).noquote() << m_error;
        shutdown();
        return false;
    }

    m_cb = *cb;
    s_active = this;
    cb->get_current_framebuffer = &HwRenderer::currentFramebuffer;
    cb->get_proc_address = &HwRenderer::procAddress;
    m_cb.get_current_framebuffer = cb->get_current_framebuffer;
    m_cb.get_proc_address = cb->get_proc_address;
    return true;
}

bool HwRenderer::createFramebuffer(unsigned w, unsigned h)
{
    destroyFramebuffer();
    gl.GenTextures(1, &m_color);
    gl.BindTexture(GL_TEXTURE_2D, m_color);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, GLsizei(w), GLsizei(h), 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    gl.BindTexture(GL_TEXTURE_2D, 0);

    gl.GenFramebuffers(1, &m_fbo);
    gl.BindFramebuffer(GL_FRAMEBUFFER, m_fbo);
    gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_color, 0);

    // Depth and stencil are always attached: several cores (PPSSPP among them)
    // rely on them without asking, and the memory cost is negligible.
    gl.GenRenderbuffers(1, &m_depth);
    gl.BindRenderbuffer(GL_RENDERBUFFER, m_depth);
    gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, GLsizei(w), GLsizei(h));
    gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_depth);
    gl.BindRenderbuffer(GL_RENDERBUFFER, 0);

    const GLenum status = gl.CheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        m_error = QStringLiteral("Incomplete framebuffer (0x%1)").arg(status, 0, 16);
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        destroyFramebuffer();
        return false;
    }
    gl.ClearColor(0, 0, 0, 1);
    gl.Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
    m_fboW = w;
    m_fboH = h;
    return true;
}

void HwRenderer::destroyFramebuffer()
{
    if (!gl.loaded)
        return;
    if (m_fbo)
        gl.DeleteFramebuffers(1, &m_fbo);
    if (m_depth)
        gl.DeleteRenderbuffers(1, &m_depth);
    if (m_color)
        gl.DeleteTextures(1, &m_color);
    m_fbo = m_depth = m_color = 0;
    m_fboW = m_fboH = 0;
}

void HwRenderer::ensureSize(unsigned maxWidth, unsigned maxHeight)
{
    if (!m_context || (maxWidth <= m_fboW && maxHeight <= m_fboH))
        return;
    // The core keeps rendering into whatever get_current_framebuffer returns,
    // so a fresh FBO is picked up on the next frame without a context reset.
    if (!createFramebuffer(qMax(maxWidth, m_fboW), qMax(maxHeight, m_fboH)))
        qCWarning(lcHw).noquote() << m_error;
}

void HwRenderer::contextReset()
{
    if (!m_context || m_contextAlive)
        return;
    makeCurrent();
    if (m_cb.context_reset)
        m_cb.context_reset();
    m_contextAlive = true;
}

void HwRenderer::contextDestroy()
{
    if (!m_context || !m_contextAlive)
        return;
    makeCurrent();
    if (m_cb.context_destroy)
        m_cb.context_destroy();
    m_contextAlive = false;
}

void HwRenderer::shutdown()
{
    if (!m_display)
        return;
    if (m_context) {
        contextDestroy();
        destroyFramebuffer();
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
        m_context = nullptr;
    }
    if (m_glx) {
        glx.CloseDisplay(static_cast<XDisplay *>(m_display));
        m_display = nullptr;
        m_pbuffer = 0;
        m_glx = false;
    }
    if (s_active == this)
        s_active = nullptr;
    m_cb = {};
}

bool HwRenderer::readFrame(unsigned width, unsigned height, QImage *out)
{
    if (!m_context || !m_fbo || width == 0 || height == 0)
        return false;
    width = qMin(width, m_fboW);
    height = qMin(height, m_fboH);

    m_pixels.resize(qsizetype(width) * height * 4);
    // The context is the core's (a shared context, for cores like Dolphin
    // that keep their GL state between frames): put back what we change.
    // glGetError also reports errors the core left pending: clear them, so
    // the check below is about our read only.
    for (int i = 0; i < 16 && gl.GetError() != GL_NO_ERROR; ++i) {
    }
    GLint readFbo = 0, drawFbo = 0, packAlign = 4, packBuffer = 0;
    gl.GetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFbo);
    gl.GetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFbo);
    gl.GetIntegerv(GL_PACK_ALIGNMENT, &packAlign);
    gl.GetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &packBuffer);
    if (packBuffer)
        gl.BindBuffer(GL_PIXEL_PACK_BUFFER, 0); // else glReadPixels writes into the core's buffer
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, m_fbo);
    gl.PixelStorei(GL_PACK_ALIGNMENT, 4);
    gl.ReadPixels(0, 0, GLsizei(width), GLsizei(height), GL_RGBA, GL_UNSIGNED_BYTE, m_pixels.data());
    const GLenum err = gl.GetError();
    gl.PixelStorei(GL_PACK_ALIGNMENT, packAlign);
    if (packBuffer)
        gl.BindBuffer(GL_PIXEL_PACK_BUFFER, GLuint(packBuffer));
    gl.BindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(readFbo));
    gl.BindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(drawFbo));
    if (err != GL_NO_ERROR) {
        m_error = QStringLiteral("glReadPixels failed (0x%1)").arg(err, 0, 16);
        return false;
    }

    if (out->width() != int(width) || out->height() != int(height) || out->format() != QImage::Format_RGB32)
        *out = QImage(int(width), int(height), QImage::Format_RGB32);

    // GL rows start at the bottom unless the core says otherwise; RGBA bytes
    // become 0xFFRRGGBB words.
    const bool flip = m_cb.bottom_left_origin;
    const auto *src = reinterpret_cast<const uint8_t *>(m_pixels.constData());
    for (unsigned y = 0; y < height; ++y) {
        const uint8_t *line = src + size_t(flip ? height - 1 - y : y) * width * 4;
        auto *dst = reinterpret_cast<uint32_t *>(out->scanLine(int(y)));
        for (unsigned x = 0; x < width; ++x) {
            const uint8_t *p = line + x * 4;
            dst[x] = 0xFF000000u | (uint32_t(p[0]) << 16) | (uint32_t(p[1]) << 8) | p[2];
        }
    }
    return true;
}

uintptr_t HwRenderer::currentFramebuffer()
{
    return s_active ? s_active->m_fbo : 0;
}

retro_proc_address_t HwRenderer::procAddress(const char *sym)
{
    if (s_active && s_active->m_glx)
        return reinterpret_cast<retro_proc_address_t>(glxProc(sym));
    return reinterpret_cast<retro_proc_address_t>(eglGetProcAddress(sym));
}

} // namespace emuji

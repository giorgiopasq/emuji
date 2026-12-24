// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - OpenGL for the core host on Windows: WGL on a hidden window.
#include "HwRenderer.h"

#include <windows.h>

#include "HwGl.h"

#include <vector>

namespace emuji {

namespace {

// --- WGL: a hidden 1x1 window gives the device context; nothing is shown ---
HMODULE g_opengl32 = nullptr;

void *wglProc(const char *name)
{
    // wglGetProcAddress knows extensions and GL > 1.1 only; the 1.1 entry
    // points come from opengl32.dll itself. Some drivers return 1, 2, 3 or
    // -1 for "no".
    void *p = reinterpret_cast<void *>(wglGetProcAddress(name));
    const auto v = reinterpret_cast<intptr_t>(p);
    if (v == 0 || v == 1 || v == 2 || v == 3 || v == -1) {
        if (!g_opengl32)
            g_opengl32 = LoadLibraryW(L"opengl32.dll");
        p = g_opengl32 ? reinterpret_cast<void *>(GetProcAddress(g_opengl32, name)) : nullptr;
    }
    return p;
}

constexpr int kWglMajor = 0x2091, kWglMinor = 0x2092, kWglFlags = 0x2094, kWglProfile = 0x9126;
constexpr int kWglCoreBit = 0x1, kWglCompatBit = 0x2, kWglEs2Bit = 0x4, kWglDebugBit = 0x1;
using CreateContextAttribs = HGLRC(WINAPI *)(HDC, HGLRC, const int *);

} // namespace

bool HwRenderer::createWglContext(retro_hw_context_type type, unsigned major, unsigned minor, bool debug)
{
    static const wchar_t *cls = L"EmujiGL";
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.style = CS_OWNDC;
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = cls;
        registered = RegisterClassW(&wc) != 0;
    }
    HWND wnd = CreateWindowExW(0, cls, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    HDC dc = wnd ? GetDC(wnd) : nullptr;
    if (!dc) {
        m_error = QStringLiteral("No window for OpenGL (error %1)").arg(GetLastError());
        if (wnd)
            DestroyWindow(wnd);
        return false;
    }
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    const int format = ChoosePixelFormat(dc, &pfd);
    if (!format || !SetPixelFormat(dc, format, &pfd)) {
        m_error = QStringLiteral("No OpenGL pixel format (error %1)").arg(GetLastError());
        ReleaseDC(wnd, dc);
        DestroyWindow(wnd);
        return false;
    }
    // A legacy context first, to reach wglCreateContextAttribsARB.
    HGLRC temp = wglCreateContext(dc);
    if (!temp || !wglMakeCurrent(dc, temp)) {
        m_error = QStringLiteral("wglCreateContext failed (error %1)").arg(GetLastError());
        if (temp)
            wglDeleteContext(temp);
        ReleaseDC(wnd, dc);
        DestroyWindow(wnd);
        return false;
    }
    auto createAttribs = reinterpret_cast<CreateContextAttribs>(wglGetProcAddress("wglCreateContextAttribsARB"));
    HGLRC ctx = nullptr;
    if (createAttribs) {
        std::vector<int> attrs;
        const bool es = type == RETRO_HW_CONTEXT_OPENGLES2 || type == RETRO_HW_CONTEXT_OPENGLES3
            || type == RETRO_HW_CONTEXT_OPENGLES_VERSION;
        if (major > 0 || es) {
            attrs.insert(attrs.end(), {kWglMajor, int(major > 0 ? major : (type == RETRO_HW_CONTEXT_OPENGLES3 ? 3 : 2)),
                                       kWglMinor, int(minor)});
        }
        attrs.insert(attrs.end(), {kWglProfile, es ? kWglEs2Bit
                                                  : type == RETRO_HW_CONTEXT_OPENGL_CORE ? kWglCoreBit : kWglCompatBit});
        if (debug)
            attrs.insert(attrs.end(), {kWglFlags, kWglDebugBit});
        attrs.push_back(0);
        // A core profile: the highest the driver has, down to the one asked.
        // A newer core profile does all an older one does, and cores look at
        // what the card offers rather than at the version they asked for:
        // PCSX2 asks for 3.3, sees storage buffers and writes its shaders
        // with them, which only 4.3 accepts. NVIDIA's driver hands out its
        // highest anyway, AMD's on Windows exactly what is asked (black
        // screen, every shader refused).
        if (type == RETRO_HW_CONTEXT_OPENGL_CORE && major >= 3) {
            static const int versions[][2] = {{4, 6}, {4, 5}, {4, 4}, {4, 3}, {4, 2}, {4, 1}, {4, 0}, {3, 3}, {3, 2}};
            for (const auto &v : versions) {
                if (v[0] < int(major) || (v[0] == int(major) && v[1] < int(minor)))
                    break;
                std::vector<int> high = {kWglMajor, v[0], kWglMinor, v[1], kWglProfile, kWglCoreBit};
                if (debug)
                    high.insert(high.end(), {kWglFlags, kWglDebugBit});
                high.push_back(0);
                if ((ctx = createAttribs(dc, nullptr, high.data())))
                    break;
            }
        }
        if (!ctx)
            ctx = createAttribs(dc, nullptr, attrs.data());
        if (!ctx && type == RETRO_HW_CONTEXT_OPENGL_CORE && major == 0) {
            // No version asked: the highest core profile the driver gives.
            const int core[] = {kWglMajor, 4, kWglMinor, 6, kWglProfile, kWglCoreBit, 0};
            ctx = createAttribs(dc, nullptr, core);
        }
    } else if (type == RETRO_HW_CONTEXT_OPENGL) {
        ctx = temp; // an old driver: the legacy context will do
        temp = nullptr;
    }
    wglMakeCurrent(nullptr, nullptr);
    if (temp)
        wglDeleteContext(temp);
    if (!ctx || !wglMakeCurrent(dc, ctx)) {
        m_error = QStringLiteral("No %1 %2.%3 context (error %4)")
                      .arg(QLatin1String(typeName(type)))
                      .arg(major)
                      .arg(minor)
                      .arg(GetLastError());
        if (ctx)
            wglDeleteContext(ctx);
        ReleaseDC(wnd, dc);
        DestroyWindow(wnd);
        return false;
    }
    m_window = wnd;
    m_display = dc;
    m_context = ctx;
    m_gles = type == RETRO_HW_CONTEXT_OPENGLES2 || type == RETRO_HW_CONTEXT_OPENGLES3
        || type == RETRO_HW_CONTEXT_OPENGLES_VERSION;
    return finishContext(type);
}

bool HwRenderer::openContext(retro_hw_context_type type, unsigned major, unsigned minor, bool debug)
{
    return createWglContext(type, major, minor, debug);
}

bool HwRenderer::makeCurrent()
{
    if (!wglMakeCurrent(static_cast<HDC>(m_display), static_cast<HGLRC>(m_context))) {
        m_error = QStringLiteral("wglMakeCurrent failed (error %1)").arg(GetLastError());
        return false;
    }
    return true;
}

void HwRenderer::releaseContext()
{
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(static_cast<HGLRC>(m_context));
}

void HwRenderer::releaseDisplay()
{
    if (m_window) {
        ReleaseDC(static_cast<HWND>(m_window), static_cast<HDC>(m_display));
        DestroyWindow(static_cast<HWND>(m_window));
        m_window = nullptr;
        m_display = nullptr;
    }
}

HwRenderer::ProcLoader HwRenderer::procLoader(const HwRenderer *)
{
    return &wglProc;
}

const char *HwRenderer::apiName() const
{
    return "(WGL)";
}

} // namespace emuji

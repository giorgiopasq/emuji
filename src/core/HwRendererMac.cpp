// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - OpenGL for the core host on macOS: CGL, which needs no window.
// Apple stopped at OpenGL 4.1, on top of Metal on Apple Silicon.
#define GL_SILENCE_DEPRECATION
#include "HwRenderer.h"

#include "HwGl.h"

#include <OpenGL/CGLCurrent.h>
#include <OpenGL/CGLTypes.h>
#include <OpenGL/OpenGL.h>

#include <dlfcn.h>

namespace emuji {

namespace {

void *cglProc(const char *name)
{
    static void *gl = dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL", RTLD_LAZY | RTLD_LOCAL);
    return gl ? dlsym(gl, name) : nullptr;
}

CGLPixelFormatObj chooseFormat(CGLOpenGLProfile profile, bool accelerated)
{
    CGLPixelFormatAttribute attrs[16];
    int n = 0;
    auto add = [&](int a) { attrs[n++] = CGLPixelFormatAttribute(a); };
    add(kCGLPFAOpenGLProfile);
    add(profile);
    add(kCGLPFAColorSize);
    add(24);
    add(kCGLPFAAlphaSize);
    add(8);
    add(kCGLPFAAllowOfflineRenderers);
    if (accelerated)
        add(kCGLPFAAccelerated);
    add(0);
    CGLPixelFormatObj format = nullptr;
    GLint count = 0;
    return CGLChoosePixelFormat(attrs, &format, &count) == kCGLNoError ? format : nullptr;
}

} // namespace

bool HwRenderer::openContext(retro_hw_context_type type, unsigned major, unsigned minor, bool)
{
    const bool core = type == RETRO_HW_CONTEXT_OPENGL_CORE;
    if (!core && type != RETRO_HW_CONTEXT_OPENGL) {
        m_error = QStringLiteral("no OpenGL ES on macOS");
        return false;
    }
    if (major > 4 || (major == 4 && minor > 1)) {
        m_error = QStringLiteral("macOS has OpenGL up to 4.1");
        return false;
    }
    // (The core profile of 3.2 and the old 2.1: nothing in between.)
    const bool modern = core || major >= 3;
    CGLPixelFormatObj format = nullptr;
    for (const bool accelerated : {true, false}) {
        if (modern)
            format = chooseFormat(kCGLOGLPVersion_GL4_Core, accelerated);
        if (!format && modern && major < 4)
            format = chooseFormat(kCGLOGLPVersion_GL3_Core, accelerated);
        if (!modern)
            format = chooseFormat(kCGLOGLPVersion_Legacy, accelerated);
        if (format)
            break;
    }
    if (!format) {
        m_error = QStringLiteral("No OpenGL pixel format");
        return false;
    }
    CGLContextObj context = nullptr;
    CGLError e = CGLCreateContext(format, nullptr, &context);
    if (e == kCGLNoError)
        e = CGLSetCurrentContext(context);
    if (e != kCGLNoError) {
        m_error = QStringLiteral("No %1 context: %2").arg(QLatin1String(typeName(type)), QLatin1String(CGLErrorString(e)));
        if (context)
            CGLDestroyContext(context);
        CGLDestroyPixelFormat(format);
        return false;
    }
    m_display = format;
    m_context = context;
    m_gles = false;
    return finishContext(type);
}

bool HwRenderer::makeCurrent()
{
    const CGLError e = CGLSetCurrentContext(static_cast<CGLContextObj>(m_context));
    if (e != kCGLNoError)
        m_error = QStringLiteral("CGLSetCurrentContext: %1").arg(QLatin1String(CGLErrorString(e)));
    return e == kCGLNoError;
}

void HwRenderer::releaseContext()
{
    CGLSetCurrentContext(nullptr);
    CGLDestroyContext(static_cast<CGLContextObj>(m_context));
}

void HwRenderer::releaseDisplay()
{
    if (m_display)
        CGLDestroyPixelFormat(static_cast<CGLPixelFormatObj>(m_display));
    m_display = nullptr;
}

HwRenderer::ProcLoader HwRenderer::procLoader(const HwRenderer *)
{
    return &cglProc;
}

const char *HwRenderer::apiName() const
{
    return "(CGL)";
}

} // namespace emuji

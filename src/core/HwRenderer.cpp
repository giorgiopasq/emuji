// SPDX-License-Identifier: GPL-3.0-or-later
#include "HwRenderer.h"
#include "HwGl.h"

#include <cstring>

Q_LOGGING_CATEGORY(lcHw, "emuji.hwrender", QtInfoMsg)

namespace emuji {

HwRenderer *HwRenderer::s_active = nullptr;

Gl gl;

namespace {

using ProcLoader = void *(*)(const char *);
ProcLoader g_getProc = nullptr;

template <typename T>
bool load(T &fn, const char *name)
{
    fn = reinterpret_cast<T>(g_getProc(name));
    return fn != nullptr;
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

} // namespace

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

HwRenderer::~HwRenderer()
{
    shutdown();
}

bool HwRenderer::finishContext(retro_hw_context_type type)
{
    if (!loadGl(procLoader(this))) {
        m_error = QStringLiteral("Missing OpenGL entry points");
        shutdown();
        return false;
    }
    m_renderer = QString::fromLatin1(reinterpret_cast<const char *>(gl.GetString(GL_RENDERER)));
    qCInfo(lcHw).noquote() << typeName(type) << apiName() << "on" << m_renderer
                           << "-" << reinterpret_cast<const char *>(gl.GetString(GL_VERSION));
    return true;
}

bool HwRenderer::request(retro_hw_render_callback *cb, unsigned maxWidth, unsigned maxHeight)
{
    if (!cb)
        return false;
    const auto type = cb->context_type;
    qCInfo(lcHw).noquote() << "The core asks for" << typeName(type) << cb->version_major << "." << cb->version_minor;

    if (type == RETRO_HW_CONTEXT_VULKAN || type == RETRO_HW_CONTEXT_D3D11
        || type == RETRO_HW_CONTEXT_D3D10 || type == RETRO_HW_CONTEXT_D3D12
        || type == RETRO_HW_CONTEXT_D3D9 || type == RETRO_HW_CONTEXT_NONE) {
        return false; // only OpenGL for now; the core will try another API
    }

    // A core may retry with another API after a failure; start clean.
    if (m_context)
        shutdown();

    const bool ok = openContext(type, cb->version_major, cb->version_minor, cb->debug_context);
    if (!ok) {
        qCWarning(lcHw).noquote() << "Hardware rendering not available:" << m_error;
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

QString HwRenderer::probe()
{
    HwRenderer r;
    if (!r.openContext(RETRO_HW_CONTEXT_OPENGL_CORE, 3, 3, false))
        return {};
    return r.m_renderer;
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
        releaseContext();
        m_context = nullptr;
    }
    releaseDisplay();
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
    if (out->width() != int(width) || out->height() != int(height) || out->format() != QImage::Format_RGB32)
        *out = QImage(int(width), int(height), QImage::Format_RGB32);
    // GL rows start at the bottom unless the core says otherwise. OpenGL gives
    // 0xAARRGGBB words as they are (large frames: no time to turn them one by
    // one); OpenGL ES has only RGBA bytes.
    const bool flip = m_cb.bottom_left_origin, direct = !m_gles && !flip;
    if (!direct)
        m_pixels.resize(qsizetype(width) * height * 4);
    gl.ReadPixels(0, 0, GLsizei(width), GLsizei(height), m_gles ? GL_RGBA : GL_BGRA, m_gles ? GL_UNSIGNED_BYTE : GL_UNSIGNED_INT_8_8_8_8_REV,
                  direct ? static_cast<void *>(out->bits()) : m_pixels.data());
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

    if (direct)
        return true;
    const auto *src = reinterpret_cast<const uint8_t *>(m_pixels.constData());
    for (unsigned y = 0; y < height; ++y) {
        const uint8_t *line = src + size_t(flip ? height - 1 - y : y) * width * 4;
        auto *dst = reinterpret_cast<uint32_t *>(out->scanLine(int(y)));
        if (!m_gles) {
            std::memcpy(dst, line, size_t(width) * 4);
            continue;
        }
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
    return reinterpret_cast<retro_proc_address_t>(procLoader(s_active)(sym));
}

} // namespace emuji

// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - OpenGL for the core host: what HwRenderer's files share. The
// context comes from HwRendererWindows.cpp (WGL), HwRendererLinux.cpp
// (GLX, EGL) or HwRendererMac.cpp (CGL); the frame buffer and the reading back are in HwRenderer.cpp.
#pragma once

#include <GL/glcorearb.h> // types and constants only; functions are resolved at runtime

#include <QLoggingCategory>

#include "libretro.h"

Q_DECLARE_LOGGING_CATEGORY(lcHw)

namespace emuji {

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
};
extern Gl gl;

// "OpenGL Core"... for the log.
const char *typeName(retro_hw_context_type t);
// `ext` is a whole word of the extension list.
bool hasExtension(const char *list, const char *ext);

} // namespace emuji

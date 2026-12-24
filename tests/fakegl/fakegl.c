// SPDX-License-Identifier: GPL-3.0-or-later
// fakegl: a libretro core that draws with OpenGL, to test Emuji's OpenGL
// frontend without a real emulator (Mesa's llvmpipe is enough): the context,
// the frame buffer handed to the core, the reading back and which way is up.
//
// Each frame it clears the four quarters of a 320x240 picture, origin at the
// bottom left as OpenGL has it: red top left, green top right, blue bottom
// left, and the frame number (as grey) bottom right.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <GL/glcorearb.h>

#include "libretro.h"

#define W 320
#define H 240

static retro_environment_t env;
static retro_video_refresh_t video;
static retro_audio_sample_batch_t audio_batch;
static retro_input_poll_t input_poll;
static struct retro_hw_render_callback hw;
static unsigned frame;
static bool ready;

static PFNGLBINDFRAMEBUFFERPROC pBindFramebuffer;
static PFNGLVIEWPORTPROC pViewport;
static PFNGLSCISSORPROC pScissor;
static PFNGLENABLEPROC pEnable;
static PFNGLDISABLEPROC pDisable;
static PFNGLCLEARCOLORPROC pClearColor;
static PFNGLCLEARPROC pClear;
static PFNGLGETSTRINGPROC pGetString;

static void context_reset(void)
{
#define LOAD(var, name) var = (void *)hw.get_proc_address(name)
    LOAD(pBindFramebuffer, "glBindFramebuffer");
    LOAD(pViewport, "glViewport");
    LOAD(pScissor, "glScissor");
    LOAD(pEnable, "glEnable");
    LOAD(pDisable, "glDisable");
    LOAD(pClearColor, "glClearColor");
    LOAD(pClear, "glClear");
    LOAD(pGetString, "glGetString");
#undef LOAD
    ready = pBindFramebuffer && pViewport && pScissor && pEnable && pDisable && pClearColor && pClear && pGetString;
    fprintf(stderr, "fakegl: %s\n", ready ? (const char *)pGetString(GL_VERSION) : "functions missing");
}

static void context_destroy(void) { ready = false; }

void retro_set_environment(retro_environment_t cb) { env = cb; }
void retro_set_video_refresh(retro_video_refresh_t cb) { video = cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { (void)cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch = cb; }
void retro_set_input_poll(retro_input_poll_t cb) { input_poll = cb; }
void retro_set_input_state(retro_input_state_t cb) { (void)cb; }
void retro_init(void) {}
void retro_deinit(void) {}
unsigned retro_api_version(void) { return RETRO_API_VERSION; }

void retro_get_system_info(struct retro_system_info *info)
{
    memset(info, 0, sizeof(*info));
    info->library_name = "fakegl";
    info->library_version = "1";
    info->valid_extensions = "gba";
    info->need_fullpath = true;
}

void retro_get_system_av_info(struct retro_system_av_info *info)
{
    memset(info, 0, sizeof(*info));
    info->geometry = (struct retro_game_geometry){W, H, W, H, 4.0f / 3.0f};
    info->timing = (struct retro_system_timing){60.0, 48000.0};
}

void retro_set_controller_port_device(unsigned port, unsigned device) { (void)port, (void)device; }
void retro_reset(void) { frame = 0; }

bool retro_load_game(const struct retro_game_info *game)
{
    (void)game;
    enum retro_pixel_format fmt = RETRO_PIXEL_FORMAT_XRGB8888;
    env(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &fmt);
    memset(&hw, 0, sizeof(hw));
    hw.context_type = RETRO_HW_CONTEXT_OPENGL_CORE;
    hw.version_major = 3;
    hw.version_minor = 3;
    hw.depth = hw.stencil = true;
    hw.bottom_left_origin = true;
    hw.context_reset = context_reset;
    hw.context_destroy = context_destroy;
    if (!env(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw)) {
        fprintf(stderr, "fakegl: OpenGL refused\n");
        return false;
    }
    return true;
}

bool retro_load_game_special(unsigned t, const struct retro_game_info *i, size_t n)
{
    (void)t, (void)i, (void)n;
    return false;
}

void retro_unload_game(void) {}

static void quarter(int x, int y, float r, float g, float b)
{
    pScissor(x, y, W / 2, H / 2);
    pClearColor(r, g, b, 1);
    pClear(GL_COLOR_BUFFER_BIT);
}

void retro_run(void)
{
    input_poll();
    static int16_t silence[800 * 2];
    audio_batch(silence, 800);
    if (!ready) {
        video(NULL, W, H, 0);
        return;
    }
    pBindFramebuffer(GL_FRAMEBUFFER, (GLuint)hw.get_current_framebuffer());
    pViewport(0, 0, W, H);
    pEnable(GL_SCISSOR_TEST);
    const float grey = (float)frame / 255.0f;
    quarter(0, H / 2, 1, 0, 0);
    quarter(W / 2, H / 2, 0, 1, 0);
    quarter(0, 0, 0, 0, 1);
    quarter(W / 2, 0, grey, grey, grey);
    pDisable(GL_SCISSOR_TEST);
    video(RETRO_HW_FRAME_BUFFER_VALID, W, H, 0);
    ++frame;
}

size_t retro_serialize_size(void) { return 4; }
bool retro_serialize(void *data, size_t size)
{
    if (size < 4)
        return false;
    memcpy(data, &frame, 4);
    return true;
}
bool retro_unserialize(const void *data, size_t size)
{
    if (size < 4)
        return false;
    memcpy(&frame, data, 4);
    return true;
}
void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned i, bool e, const char *c) { (void)i, (void)e, (void)c; }
unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
void *retro_get_memory_data(unsigned id) { (void)id; return NULL; }
size_t retro_get_memory_size(unsigned id) { (void)id; return 0; }

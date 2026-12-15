/* SPDX-License-Identifier: GPL-3.0-or-later
 * Test core for multi-disc games: loads an .m3u, offers the disc control
 * interface (with labels and set_initial_image) and fills the screen with a
 * colour per disc (red, green, blue, yellow), so a test can see which disc is
 * in. Saves the disc index in its state. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "libretro.h"

static retro_environment_t env;
static retro_video_refresh_t video;
static retro_audio_sample_batch_t audio;
static retro_input_poll_t poll_cb;
static unsigned count, index_, initial, ejected;
static uint32_t pixels[64 * 64];
static int16_t silence[2 * 1000];

static bool set_eject(bool e) { ejected = e; return true; }
static bool get_eject(void) { return ejected; }
static unsigned get_index(void) { return index_; }
static bool set_index(unsigned i) { if (!ejected || i >= count) return false; index_ = i; return true; }
static unsigned get_num(void) { return count; }
static bool replace_index(unsigned i, const struct retro_game_info *g) { (void)i; (void)g; return false; }
static bool add_index(void) { return false; }
static bool set_initial(unsigned i, const char *p) { (void)p; initial = i; return true; }
static bool get_path(unsigned i, char *s, size_t n) { (void)i; (void)s; (void)n; return false; }
static bool get_label(unsigned i, char *s, size_t n) { snprintf(s, n, "Fake Disc %u", i + 1); return true; }

static struct retro_disk_control_ext_callback disk = {
    set_eject, get_eject, get_index, set_index, get_num, replace_index, add_index,
    set_initial, get_path, get_label };

void retro_set_environment(retro_environment_t cb) { env = cb; }
void retro_set_video_refresh(retro_video_refresh_t cb) { video = cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { (void)cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio = cb; }
void retro_set_input_poll(retro_input_poll_t cb) { poll_cb = cb; }
void retro_set_input_state(retro_input_state_t cb) { (void)cb; }
void retro_init(void) { env(RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE, &disk); }
void retro_deinit(void) {}
unsigned retro_api_version(void) { return RETRO_API_VERSION; }
void retro_get_system_info(struct retro_system_info *i)
{ memset(i, 0, sizeof(*i)); i->library_name = "FakeDisc"; i->library_version = "1"; i->valid_extensions = "m3u|cue"; i->need_fullpath = true; }
void retro_get_system_av_info(struct retro_system_av_info *i)
{ memset(i, 0, sizeof(*i)); i->geometry.base_width = i->geometry.base_height = 64; i->geometry.max_width = i->geometry.max_height = 64;
  i->geometry.aspect_ratio = 1; i->timing.fps = 60; i->timing.sample_rate = 48000; }
void retro_set_controller_port_device(unsigned p, unsigned d) { (void)p; (void)d; }
void retro_reset(void) {}
void retro_run(void)
{
    static const uint32_t colours[] = {0xffff0000, 0xff00ff00, 0xff0000ff, 0xffffff00};
    uint32_t c = ejected ? 0xff000000 : colours[index_ % 4];
    poll_cb();
    for (int i = 0; i < 64 * 64; ++i) pixels[i] = c;
    video(pixels, 64, 64, 64 * 4);
    audio(silence, 800);
    /* FAKEDISC_FRAME_MS=25: each frame takes that long, like a heavy game
     * (25 ms: at most 40 fps, so fast forward can't reach 4x). */
    {
        static int frame_ms = -1;
        if (frame_ms < 0)
            frame_ms = getenv("FAKEDISC_FRAME_MS") ? atoi(getenv("FAKEDISC_FRAME_MS")) : 0;
        if (frame_ms > 0) {
            struct timespec ts = { frame_ms / 1000, (frame_ms % 1000) * 1000000L };
            nanosleep(&ts, NULL);
        }
    }
}
size_t retro_serialize_size(void) { return 4; }
bool retro_serialize(void *d, size_t s) { (void)s; memcpy(d, &index_, 4); return true; }
bool retro_unserialize(const void *d, size_t s) { (void)s; memcpy(&index_, d, 4); return true; }
void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned i, bool e, const char *c) { (void)i; (void)e; (void)c; }
bool retro_load_game(const struct retro_game_info *g)
{
    /* FAKEDISC_LOAD_ERROR=1: report an error while loading, as a core does
       for a missing track or a bad BIOS. */
    if (getenv("FAKEDISC_LOAD_ERROR")) {
        struct retro_log_callback log;
        if (env(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log))
            log.log(RETRO_LOG_ERROR, "fakedisc: track missing\n");
    }
    enum retro_pixel_format f = RETRO_PIXEL_FORMAT_XRGB8888;
    env(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &f);
    FILE *fp = fopen(g->path, "r");
    char line[1024];
    count = 0;
    if (fp) { while (fgets(line, sizeof line, fp)) if (line[0] && line[0] != '#' && line[0] != '\n') ++count; fclose(fp); }
    if (!count) count = 1;
    index_ = initial < count ? initial : 0;
    return true;
}
bool retro_load_game_special(unsigned t, const struct retro_game_info *i, size_t n) { (void)t; (void)i; (void)n; return false; }
void retro_unload_game(void) {}
unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
void *retro_get_memory_data(unsigned id) { (void)id; return NULL; }
size_t retro_get_memory_size(unsigned id) { (void)id; return 0; }

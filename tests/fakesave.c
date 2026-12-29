// SPDX-License-Identifier: GPL-3.0-or-later
// A libretro core that only has saves, for saves_test. From the environment:
//   FAKE_VERSION  the version it reports     FAKE_SRAM  bytes of battery memory
//   FAKE_CARD     a file written while closing, after FAKE_CARD_SECONDS
//   FAKE_LATE     the battery memory appears only after some frames
//   FAKE_FPS, FAKE_NEW_FPS, FAKE_NEW_SOUND, FAKE_GEOMETRY_ONLY
//                 the rate it starts with, and changes to after 30 frames
//   FAKE_COUNT    a file with the frames run and whether Start is pressed
//   FAKE_REFUSE   states are refused          FAKE_LOAD_ERROR  an error logged while loading
//   FAKE_SLOW     a second to start    FAKE_BAD_END  it ends with an error while closing
//   FAKE_LOG      a file that gets a line each time a state is really loaded
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
static void pause_seconds(int s) { Sleep((DWORD)s * 1000); }
static void replace(const char *from, const char *to) { MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING); }
#else
#include <unistd.h>
static void pause_seconds(int s) { sleep((unsigned)s); }
static void replace(const char *from, const char *to) { rename(from, to); }
#endif

#include "libretro.h"

enum { W = 64, H = 48, STATE = 65536 };

static retro_video_refresh_t video;
static retro_audio_sample_batch_t audio_batch;
static retro_input_poll_t input_poll;
static unsigned frame;
static unsigned char sram[65536];
static unsigned pixels[W * H];

static retro_environment_t environment;
static retro_input_state_t input_state;
static double rate, sound = 48000;

static const char *env(const char *name, const char *otherwise)
{
    const char *v = getenv(name);
    return v ? v : otherwise;
}

void retro_set_environment(retro_environment_t cb)
{
    int format = RETRO_PIXEL_FORMAT_XRGB8888;
    environment = cb;
    cb(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format);
}
void retro_set_video_refresh(retro_video_refresh_t cb) { video = cb; }
void retro_set_audio_sample(retro_audio_sample_t cb) { (void)cb; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb) { audio_batch = cb; }
void retro_set_input_poll(retro_input_poll_t cb) { input_poll = cb; }
void retro_set_input_state(retro_input_state_t cb) { input_state = cb; }
void retro_init(void) { if (getenv("FAKE_SLOW")) pause_seconds(1); }
void retro_deinit(void) { if (getenv("FAKE_BAD_END")) _Exit(17); }
unsigned retro_api_version(void) { return RETRO_API_VERSION; }
void retro_get_system_info(struct retro_system_info *info)
{
    memset(info, 0, sizeof(*info));
    info->library_name = "fakesave";
    info->library_version = env("FAKE_VERSION", "1");
    info->valid_extensions = "gba";
    info->need_fullpath = true;
}
void retro_get_system_av_info(struct retro_system_av_info *info)
{
    memset(info, 0, sizeof(*info));
    info->geometry = (struct retro_game_geometry){W, H, W, H, 4.0f / 3.0f};
    if (rate == 0)
        rate = atof(env("FAKE_FPS", "60"));
    info->timing = (struct retro_system_timing){rate, sound};
}
void retro_set_controller_port_device(unsigned port, unsigned device) { (void)port; (void)device; }
void retro_reset(void) {}
void retro_run(void)
{
    static short silence[4800 * 2];
    input_poll();
    ++frame;
    if (frame == 30 && getenv("FAKE_NEW_FPS")) {
        struct retro_system_av_info info;
        rate = atof(getenv("FAKE_NEW_FPS"));
        sound = atof(env("FAKE_NEW_SOUND", "48000"));
        retro_get_system_av_info(&info);
        environment(getenv("FAKE_GEOMETRY_ONLY") ? RETRO_ENVIRONMENT_SET_GEOMETRY : RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &info);
    }
    if (getenv("FAKE_COUNT") && *getenv("FAKE_COUNT")) { // frames run, and the Start button
        char whole[4096]; // never seen half written
        snprintf(whole, sizeof whole, "%s.new", getenv("FAKE_COUNT"));
        FILE *f = fopen(whole, "w");
        if (f) {
            fprintf(f, "%u %d\n", frame, input_state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START));
            fclose(f);
            replace(whole, getenv("FAKE_COUNT"));
        }
    }
    sram[0] = (unsigned char)frame; // the game "saves" all the time
    for (int i = 0; i < W * H; ++i)
        pixels[i] = frame * 2654435761u + (unsigned)i * 40503u;
    video(pixels, W, H, W * 4);
    audio_batch(silence, (size_t)(sound / (rate > 0 ? rate : 60)));
}
size_t retro_serialize_size(void) { return STATE; }
bool retro_serialize(void *data, size_t size)
{
    unsigned x = frame | 1; // doesn't compress: as big on disk
    if (size < STATE)
        return false;
    for (size_t i = 0; i < STATE / 4; ++i) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        ((unsigned *)data)[i] = x;
    }
    return true;
}
bool retro_unserialize(const void *data, size_t size)
{
    FILE *f = fopen(env("FAKE_LOG", "/dev/null"), "a");
    (void)data;
    if (f) {
        fprintf(f, "loaded %u\n", (unsigned)size);
        fclose(f);
    }
    return getenv("FAKE_REFUSE") == NULL;
}
void retro_cheat_reset(void) {}
void retro_cheat_set(unsigned index, bool enabled, const char *code) { (void)index; (void)enabled; (void)code; }
bool retro_load_game(const struct retro_game_info *game)
{
    struct retro_log_callback log;
    if (getenv("FAKE_LOAD_ERROR") && environment(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &log))
        log.log(RETRO_LOG_ERROR, "optional file not found\n");
    return game != NULL;
}
bool retro_load_game_special(unsigned type, const struct retro_game_info *info, size_t num) { (void)type; (void)info; (void)num; return false; }
void retro_unload_game(void)
{
    while (getenv("FAKE_HANG_END"))
        pause_seconds(1);
    // An emulator that writes a memory card of its own while closing, slowly.
    const char *card = getenv("FAKE_CARD");
    if (card) {
        pause_seconds(atoi(env("FAKE_CARD_SECONDS", "3")));
        FILE *f = fopen(card, "w");
        if (f) {
            fputs("whole", f);
            fclose(f);
        }
    }
}
unsigned retro_get_region(void) { return RETRO_REGION_NTSC; }
void *retro_get_memory_data(unsigned id) { return id == RETRO_MEMORY_SAVE_RAM ? sram : NULL; }
// FAKE_LATE: no battery memory until the game has run a little.
size_t retro_get_memory_size(unsigned id) { return id == RETRO_MEMORY_SAVE_RAM && (!getenv("FAKE_LATE") || frame > 10) ? (size_t)atoi(env("FAKE_SRAM", "1024")) : 0; }

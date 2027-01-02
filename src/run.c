/* xbox-pogue: xbased as the rest of the program sees it (run.h). What xbased's own front end does around a run
 * (native/app/win_main.c) is done here, in the same order.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "run.h"

#include "hw/xbox/hle/pb/pbmode.h"
#include "hw/xbox/hle/vk/back.h"
#include "hw/xbox/hle/vk/display.h"
#include "hw/xbox/hle/vk/swapchain.h"
#include "hw/xbox/hle/vk/vkdev.h"
#include "hw/xbox/hle/vk/window.h"
#include "native/net/net.h"
#include "native/app/app.h"
#include "native/dev/apu/apu_int.h"
#include "native/app/win_mods.h"
#include "native/core/core.h"
#include "native/core/irq.h"
#include "native/core/options.h"
#include "native/dev/dev.h"
#include "native/dev/usb.h"
#include "native/kernel/kernel.h"
#include "hw/xbox/hle/vk/pipeasync.h"
#include "native/hle/hle_native.h"
#include "native/state/save.h"

#include <SDL3/SDL.h>

#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <strings.h>
#include <unistd.h>

/* (dev/apu/out.c, which has no header for them) */
void nc_audio_set_paused(bool on);
void nc_audio_set_volume(float volume);

_Static_assert(sizeof(Pad) == sizeof(NcPadState) && offsetof(Pad, left_x) == offsetof(NcPadState, lx), "Pad is NcPadState");
_Static_assert(sizeof(RunVertex) == sizeof(HleOvVert), "RunVertex is HleOvVert");

static NcCore s_core;
static pthread_t s_thread;
static int s_disc = -1;
static bool s_running;              /* there is a run to stop */
static SDL_AtomicInt s_state = {RUN_OVER};
static HleWindow s_window;
static bool s_show_fps;
static uint64_t s_frames;           /* shown in the runs before this one */

/* ---- once */

void run_reserve_memory(void)
{
    nc_vm_reserve_early();
}

const char *run_unfit(void)
{
#ifndef __aarch64__
    if (!__builtin_cpu_supports("sse4.1") || !__builtin_cpu_supports("popcnt")) {
        return "the processor is too old: it lacks SSE4.1";
    }
#endif
    return NULL;
}

void run_set_log(FILE *file)
{
    static FILE *nowhere;
    if (!file && !nowhere) {
        nowhere = fopen("/dev/null", "w");
    }
    nc_log_set_file(file ? file : nowhere);
    if (file) {
        nc_log_start();
    }
}

void run_finish_log(int milliseconds)
{
    nc_log_flush((unsigned)milliseconds);
}

bool run_open_graphics(const char *cache_folder, char *why, size_t size)
{
    setenv("XBASED_NATIVE_BASE", cache_folder, 1);
    if (!nc_hle_gpu_init(why, size)) {
        return false;
    }
    nc_present_init();
    nc_vsync_start(NULL);
    return true;
}

const char *run_graphics_name(void)
{
    return g_hvk.props.deviceName;
}

int run_graphics_memory(void)
{
    if (g_hvk.props.deviceType != VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
        return 0;
    }
    VkDeviceSize most = 0;
    for (uint32_t i = 0; i < g_hvk.mem.memoryHeapCount; i++) {
        const VkMemoryHeap *heap = &g_hvk.mem.memoryHeaps[i];
        if ((heap->flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && heap->size > most) {
            most = heap->size;
        }
    }
    return (int)(most >> 20);
}

void run_set_hard_disk(const char *path)
{
    nc_io_cache_drives_begin(path, false);
}

bool run_add_content(const char *folder, const char *path)
{
    return nc_io_content_add(folder, path);
}

bool run_disc_can_be_fast(uint32_t title_id)
{
    return nc_io_title_disc_fast(title_id);
}

/* ---- a run */

static const char *s_shipped = "";

/* (where native/app/win_mods.c finds the second of its two folders) */
const char *cfg_data_dir(void)
{
    return s_shipped;
}

static void *run_thread(void *arg)
{
    pthread_setname_np(pthread_self(), "console");
    nc_disc_run_thread();
    if (nc_core_boot(&s_core, s_disc)) {
        SDL_SetAtomicInt(&s_state, RUN_GOING);
        nc_core_run(&s_core);
    } else if (!nc_hle_fatal()) {
        nc_hle_set_fatal(NC_FATAL_BOOT, "the game stopped while starting");
    }
    SDL_SetAtomicInt(&s_state, RUN_OVER);
    return NULL;
}

static bool s_halted;           /* the run's processor stopped for good */

bool run_start(const RunStart *start, const char **bad_option)
{
    *bad_option = NULL;
    hle_pipe_stop(false);
    nc_io_closes_wait(-1);          /* (the last run's files, on the disk) */
    nc_core_left_wait();            /* (and its memory, let go) */
    nc_present_run_reset();
    hle_present_set_vsync(1);
    s_disc = open(start->disc, O_RDONLY | O_CLOEXEC);
    if (s_disc < 0) {
        return false;
    }
    nc_io_set_hdd_root(start->hard_disk);
    NcOptions options;
    nc_options_init(&options);
    for (int i = 0; i < start->option_count; i++) {
        if (!nc_option(&options, start->options[i])) {
            *bad_option = start->options[i];
            close(s_disc);
            s_disc = -1;
            return false;
        }
    }
    if (start->relaunch) {
        nc_option(&options, "relaunch");
    }
    if (start->state) {
        char text[4200];
        snprintf(text, sizeof(text), "loadstate=%s", start->state);
        nc_option(&options, text);
    }
    nc_options_apply(&options);
    s_shipped = start->shipped_patches;
    nc_present_set_widescreen_patch(false);
    if (nc_win_mods_prepare(start->patch_folder, s_disc, (char **)start->patches, start->patch_count)) {
        nc_present_set_widescreen_patch(nc_win_mods_widescreen());
    }
    nc_present_set_widescreen(start->widescreen);
    nc_present_set_fxaa(start->fxaa);
    nc_present_set_upscale(start->upscale == 1 ? NC_UPSCALE_FSR : start->upscale == 2 ? NC_UPSCALE_NEAREST : NC_UPSCALE_BILINEAR);
    nc_core_fault_install(&s_core);
    SDL_SetAtomicInt(&s_state, RUN_STARTING);
    s_halted = false;
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, 16u << 20);
    s_running = pthread_create(&s_thread, &attributes, run_thread, NULL) == 0;
    pthread_attr_destroy(&attributes);
    if (!s_running) {
        SDL_SetAtomicInt(&s_state, RUN_OVER);
        close(s_disc);
        s_disc = -1;
    }
    return s_running;
}

int run_state(void)
{
    return SDL_GetAtomicInt(&s_state);
}

int run_ending(void)
{
    switch (nc_hle_fatal() ? nc_hle_fatal_kind() : NC_FATAL_NONE) {
    case NC_FATAL_NONE:
        return s_core.kernel.relaunch ? RUN_RELAUNCH : s_core.kernel.quit ? RUN_QUIT : RUN_CRASHED;
    case NC_FATAL_DRIVER:
        return RUN_NO_GRAPHICS;
    case NC_FATAL_GPU_LOST:
        return RUN_GRAPHICS_LOST;
    case NC_FATAL_STATE:
        return RUN_BAD_STATE;
    case NC_FATAL_BOOT:
        return RUN_CANT_START;
    default:
        return RUN_CRASHED;
    }
}

const char *run_trouble(void)
{
    return nc_hle_fatal();
}

static bool s_stuck;

static void halt(const char *why)
{
    nc_audio_set_paused(true);
    hle_pipe_stop(true);
    nc_core_stop(&s_core, why);
    while (s_stuck) {
        sleep(1);
    }
    pthread_join(s_thread, NULL);
    __atomic_store_n(&s_halted, true, __ATOMIC_RELEASE);
}

void run_stop_wait(bool relaunch)
{
    if (!s_running) {
        return;
    }
    halt(relaunch ? "the game's next program" : "the run ends");
    nc_core_end_step = "the GPU's stop";
    nc_hle_stop();                  /* (nc_core_end finds it done) */
}

bool run_halted(void)
{
    return __atomic_load_n(&s_halted, __ATOMIC_ACQUIRE);
}

void run_quit(void)
{
    if (!s_running) {
        return;
    }
    if (!run_halted()) {
        halt("the program ends");
    }
    nc_core_end_step = "the game's files";
    nc_kernel_stop(&s_core.kernel);
    nc_io_cache_drives_end();
    nc_io_closes_wait(-1);
    nc_core_end_step = "the shader cache";
    nc_hle_save_caches();
}

static const char *const KEEPING = "the cache drives";

bool run_keep_cache_drives(int milliseconds)
{
    nc_core_end_step = KEEPING;
    return nc_io_cache_drives_wait(milliseconds);
}

void run_stop_end(bool relaunch)
{
    if (!s_running) {
        return;
    }
    s_frames += hle_disp_stats().presented; /* (each run counts from 0) */
    nc_core_end(&s_core, relaunch);
    nc_present_run_end();
    nc_audio_set_paused(false);
    s_disc = -1;                    /* (the core closed it) */
    s_running = false;
}

bool run_stop_builds(unsigned *made)
{
    return hle_pipe_builds(made) > 0;
}

void run_slow_shaders(int milliseconds)
{
    hle_pipe_slow(milliseconds);
}

void run_get_stuck(void)
{
    s_stuck = true;
}

const char *run_stop_step(void)
{
    return nc_core_end_step;
}

bool run_writes(void)
{
    const char *const step = nc_core_end_step;
    return nc_state_save_writes() || nc_io_stops() || (step && (step == KEEPING || strcmp(step, "the kernel's stop") == 0));
}

bool run_finish_files(int milliseconds)
{
    return nc_io_finish(milliseconds);
}

void run_set_paused(bool paused)
{
    if (run_state() == RUN_GOING) {
        nc_kernel_set_paused(&s_core.kernel, paused);
    }
    nc_audio_set_paused(paused);
}

bool run_linked(void)
{
    return nc_net_in_play();
}

void run_set_volume(int percent)
{
    nc_audio_set_volume((float)percent / 100.0f);
}

void run_set_pad(int player, const Pad *pad)
{
    NcPadState state;
    memcpy(&state, pad, sizeof(state));
    nc_pad_set((unsigned)player, &state);
}

void run_rumble(int player, uint16_t *strong, uint16_t *weak)
{
    nc_pad_rumble((unsigned)player, strong, weak);
}

void run_set_players(unsigned mask)
{
    nc_dev_ohci_set_pads(mask);
}

/* ---- saved states */

bool run_can_save(void)
{
    return run_state() == RUN_GOING && hle_pb_active();
}

const char *run_save_state(const char *path)
{
    const char *wrong = nc_state_save_begin(path);
    return wrong ? wrong : nc_state_save_finish();
}

const char *run_state_unfit(const char *path)
{
    /* a state goes on with the program it was made with, which can be an update's */
    static NcStateInfo info;
    char host[512];
    if (nc_state_read_info(path, &info) && !strncasecmp(info.xbe_path, "\\Device\\Harddisk0\\", 18) &&
        !nc_io_host_file(info.xbe_path, host, sizeof(host))) {
        return "the update it was made with isn't there";
    }
    return nc_state_compat(path);
}

/* ---- the picture */

void run_set_window(SDL_Window *window, int width, int height, int top)
{
    s_window.sdl_window = window;
    s_window.width = width;
    s_window.top = top > 0 && top < height ? top : 0;
    s_window.height = height - s_window.top;
}

void run_set_refresh(uint64_t nanoseconds)
{
    nc_dev_nv2a_display_nominal(nanoseconds);
}

bool run_present(void)
{
    return s_window.width > 0 && s_window.height > 0 && nc_present_frame(&s_window);
}

uint32_t run_picture_new(int width, int height)
{
    return hle_ov_tex_new((uint32_t)width, (uint32_t)height);
}

void run_picture_put(uint32_t picture, int x, int y, int width, int height, const void *rgba, int stride)
{
    hle_ov_tex_put(picture, (uint32_t)x, (uint32_t)y, (uint32_t)width, (uint32_t)height, rgba, (uint32_t)stride);
}

void run_picture_free(uint32_t picture)
{
    hle_ov_tex_free(picture);
}

void run_draw_over(const RunVertex *vertices, const uint32_t *pictures, int count)
{
    HleOvCmd commands[8];
    memset(commands, 0, sizeof(commands));
    count = count < 8 ? count : 8;
    for (int i = 0; i < count; i++) {
        commands[i].tex = pictures[i];
        commands[i].blend = HLE_OV_PREMUL;
        commands[i].first = (uint32_t)i * 6;
        commands[i].count = 6;
    }
    hle_present_set_overlay((const HleOvVert *)vertices, (uint32_t)count * 6, commands, (uint32_t)count, 0);
}

void run_take_picture(const char *path, bool whole_window)
{
    if (whole_window) {
        hle_present_shot(path);
    } else {
        hle_present_shot_game(path);
    }
}

int run_picture_taken(const char *path)
{
    char why[256];
    return hle_present_shot_end(path, why, sizeof(why));
}

void run_show_fps(bool show)
{
    s_show_fps = show;
}

float run_fps(void)
{
    float fps, average, last;
    nc_present_stats(&fps, &average, &last);
    return fps;
}

uint64_t run_frames(void)
{
    return s_frames + (s_running ? hle_disp_stats().presented : 0);
}

void run_sound(uint32_t *asked, uint32_t *gaps)
{
    apu_out_stats(asked, gaps);
}

/* native/app/present.c asks its own counter */
void nc_osd_tick(uint64_t presented) {}
float nc_osd_fps(void) { return run_fps(); }
int nc_osd_level(void) { return s_show_fps; }

void run_lose_graphics(void)
{
    hle_vk_lose(VK_ERROR_DEVICE_LOST, "the driver");
}

void run_crash_driver(void)
{
    hle_tl_test_crash();
}

void run_lose_surface(void)
{
    hle_present_lose_window();
}

bool run_graphics_crashed(void)
{
    return hle_tl_asking() || hle_vk_lost();
}

void run_crashed(void)
{
    if (nc_crash_hook) {
        nc_crash_hook();
    }
}

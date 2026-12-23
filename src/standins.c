/* xbox-pogue: what is left of the parts of xbased that aren't built.
 *
 * Playing over the internet, optical drives, disc images from another computer, shader presets and the Sega Chihiro arcade
 * board are left out (src/CMakeLists.txt). The core still asks for them: here
 * each answers that there is none.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdbool.h>
#include <stdint.h>

#include "hw/xbox/hle/vk/slang.h"
#include "native/arcade/baseboard.h"
#include "native/arcade/chihiro.h"
#include "native/arcade/fatx.h"
#include "native/arcade/gdrom.h"
#include "native/arcade/jvs.h"
#include "native/arcade/profiles.h"
#include "native/core/gdox_image.h"
#include "native/core/mods.h"
#include "native/core/nbd_image.h"
#include "native/core/props.h"
#include "native/net/net.h"
#include "native/state/sections.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

/* ---- the ways to play over the internet (net/net.c names them; the settings only ask for the local network) */

static bool no_network(void) { return false; }
const NcNetBackend nc_net_nat = {.name = "nat", .init = no_network}, nc_net_kai = {.name = "kai", .init = no_network};

/* ---- disc images from another computer, and discs in a drive */

bool nc_nbd_attach(int fd) { return false; }
void nc_nbd_detach(int fd) {}
bool nc_nbd_is(int fd) { return false; }
bool nc_nbd_read(int fd, void *buf, size_t len, uint64_t off) { return false; }
uint64_t nc_nbd_size(int fd) { return 0; }
void nc_nbd_abort(void) {}

bool nc_gdox_attach(int fd) { return false; }
void nc_gdox_detach(int fd) {}
bool nc_gdox_is(int fd) { return false; }
bool nc_gdox_read(int fd, void *buf, size_t len, uint64_t off) { return false; }
uint64_t nc_gdox_size(int fd) { return 0; }
void nc_gdox_abort_wait(void) {}

/* ---- searching the memory for cheats */

void nc_memscan_poll(const NcVm *vm) {}
void nc_memscan_end(void) {}

/* ---- the arcade board */

bool nc_chihiro_bootid(const uint8_t *b, size_t n, NcChihiroBootId *out) { return false; }
bool nc_chihiro_bootid_file(const char *dir, NcChihiroBootId *out) { return false; }
bool nc_chihiro_bootid_of(const char *path, NcChihiroBootId *out) { return false; }
void nc_chihiro_start(const NcChihiroBootId *id) {}
bool nc_chihiro_on(void) { return false; }
void nc_chihiro_set_test_run(bool on) {}
bool nc_chihiro_test_run(void) { return false; }
const NcChihiroBootId *nc_chihiro_game(void) { return NULL; }
bool nc_chihiro_port_in(uint16_t port, unsigned bytes, uint32_t *value) { return false; }
bool nc_chihiro_port_out(uint16_t port, unsigned bytes, uint32_t value) { return false; }
void nc_chihiro_com_read(uint32_t off, uint8_t *buf, uint32_t len) { memset(buf, 0, len); }
void nc_chihiro_com_write(uint32_t off, const uint8_t *buf, uint32_t len, uint8_t *(*host)(void *ctx, uint32_t va),
                          void *ctx) {}
void nc_chihiro_sys_read(uint64_t off, uint8_t *buf, uint32_t len) { memset(buf, 0, len); }
void nc_chihiro_sys_write(uint64_t off, const uint8_t *buf, uint32_t len) {}
bool nc_arc_path(const char *dir, const char *rel, char *out, size_t cap) { return false; }
void nc_arc_end(void) {}
const NcArcGame *nc_arc_game_boot(const char *game_id) { return NULL; }
void nc_jvs_start(const struct NcArcGame *game) {}
bool nc_jvs_test_pressed(void) { return false; }
NcUsbDev *nc_baseboard_jvs_new(struct NcVm *vm) { return NULL; }
NcUsbDev *nc_baseboard_serial_new(void) { return NULL; }
bool nc_gdrom_name(const char *path) { return false; }
bool nc_fatx_image_name(const char *path) { return false; }
NcFatx *nc_fatx_open_gdrom(const char *path) { return NULL; }
void nc_fatx_close(NcFatx *v) {}
uint32_t nc_fatx_root(const NcFatx *v) { return 0; }
int nc_fatx_list(NcFatx *v, uint32_t cluster, NcFatxEntry **out) { *out = NULL; return -1; }
bool nc_fatx_read(NcFatx *v, uint32_t cluster, uint64_t off, void *buf, size_t len) { return false; }
/* (a state says whether the run was one: it wasn't) */
bool nc_arc_state_save(NcBuf *b) { nc_buf_u8(b, 0); return true; }
bool nc_arc_state_load(NcRd *r, unsigned v) { return nc_rd_u8(r) == 0 && !r->fail; }

/* ---- shader presets */

HleSlang *hle_slang_new(const char *path, char *why, size_t n) { snprintf(why, n, "left out"); return NULL; }
bool hle_slang_frame(HleSlang *s, VkCommandBuffer cb, uint64_t frame, const HleSlangImg *in, const HleSlangImg *out,
                     const float vp[4], uint32_t sub, uint32_t nsub, float fps) { return false; }
void hle_slang_free(HleSlang *s) {}
void hle_slang_set_params(HleSlang *s, const char *params) {}

/* ---- debugging properties: xbased reads them from a file beside the program; here only what the program itself sets */

static pthread_mutex_t g_props_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    char name[NC_PROP_NAME_MAX], value[NC_PROP_VALUE_MAX];
} g_props[16];

int nc_prop_get(const char *name, char *value)
{
    value[0] = 0;
    pthread_mutex_lock(&g_props_lock);
    for (size_t i = 0; i < sizeof(g_props) / sizeof(g_props[0]); i++) {
        if (g_props[i].name[0] && !strcmp(g_props[i].name, name)) {
            snprintf(value, NC_PROP_VALUE_MAX, "%s", g_props[i].value);
        }
    }
    pthread_mutex_unlock(&g_props_lock);
    return (int)strlen(value);
}

void nc_prop_set(const char *name, const char *value)
{
    int at = -1;
    pthread_mutex_lock(&g_props_lock);
    for (int i = 0; i < (int)(sizeof(g_props) / sizeof(g_props[0])); i++) {
        if (!strcmp(g_props[i].name, name)) {
            at = i;
            break;
        }
        if (at < 0 && !g_props[i].name[0]) {
            at = i;
        }
    }
    if (at >= 0) {
        snprintf(g_props[at].name, sizeof(g_props[at].name), "%s", value && value[0] ? name : "");
        snprintf(g_props[at].value, sizeof(g_props[at].value), "%s", value ? value : "");
    }
    pthread_mutex_unlock(&g_props_lock);
}

void nc_props_reset(void)
{
    pthread_mutex_lock(&g_props_lock);
    memset(g_props, 0, sizeof(g_props));
    pthread_mutex_unlock(&g_props_lock);
}

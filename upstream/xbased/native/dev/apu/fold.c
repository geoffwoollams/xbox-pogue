/*
 * xbased native core — the GP's six speaker outputs on the console's two
 * analog wires, as its audio setting has them (audio=): stereo, mono or
 * Dolby Surround. What the console's EP does with them, measured with tones
 * on DirectSound's EP program.
 *
 * Stereo: L + 0.707 C + 0.707 Ls on the left and R + 0.707 C + 0.707 Rs on
 * the right, the LFE dropped, nothing scaled down: the same for every frame
 * (#635). A title sends to the centre in stereo too (Dynasty Warriors 5's
 * officers' lines, #402). One that plays its music on all six speakers (Colin
 * McRae Rally 3's menus, Max Payne's start) comes out louder by the fold, as
 * on the console; taken as the front pair alone while the six matched, that
 * music jumped 7.6 dB whenever a sound played in the front pair only.
 *
 * Mono: half of the two together on both.
 *
 * Dolby Surround (Pro Logic): the front pair and the centre at 0.753, and
 * both surrounds in one at half that, their lows taken off, a quarter turn
 * behind the front on the left and ahead of it on the right. A decoder takes
 * the turned part to the speakers behind; without one it's a stereo sound.
 */
#include "native/dev/apu/apu_int.h"
#include "native/kernel/kernel.h"

static int g_setting = NC_AUDIO_STEREO;

/* Two chains of all-pass sections whose phases stay a quarter turn apart,
 * within 1.5 degrees from 20 Hz to 20 kHz at 48 kHz (a half-band elliptic
 * filter's sections, turned): the second's last, a sample later. */
#define SECTIONS 4
static const double k_front[SECTIONS] = {0.202837139, 0.804212749, 0.969256511, 0.995764051};
static const double k_rear[SECTIONS] = {0.560782455, 0.920820962, 0.988315057, 0.998943836};
/* the surrounds' high-pass, one pole at 115 Hz */
#define REAR_POLE 0.985058

typedef struct {
    double in[SECTIONS + 1][2];     /* each section's last two inputs, the last one's outputs */
} Chain;

static struct {
    Chain l, r, s;
    double late;                    /* the surrounds' sample held back */
    double hp_in, hp_out;
} g_fold;

/* (a chain's memory is each section's input and its output, the next one's input) */
static double chain(Chain *c, const double *k, double x)
{
    for (int i = 0; i < SECTIONS; i++) {
        const double y = k[i] * (x + c->in[i + 1][1]) - c->in[i][1];
        c->in[i][1] = c->in[i][0];
        c->in[i][0] = x;
        x = y;
    }
    c->in[SECTIONS][1] = c->in[SECTIONS][0];
    c->in[SECTIONS][0] = x;
    return x;
}

static int16_t clip16(int64_t v)
{
    return (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

void apu_fold_set(int setting)
{
    g_setting = setting;
}

void apu_fold_reset(void)
{
    memset(&g_fold, 0, sizeof(g_fold));
}

static void surround(int32_t s[6][NUM_SAMPLES_PER_FRAME], int16_t (*out)[2])
{
    for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
        const double c = 0.70710678 * s[2][i], rear = (double)s[4][i] + s[5][i];
        g_fold.hp_out = REAR_POLE * (g_fold.hp_out + rear - g_fold.hp_in);
        g_fold.hp_in = rear;
        const double turned = g_fold.late;
        g_fold.late = chain(&g_fold.s, k_rear, g_fold.hp_out);
        const double l = 0.753 * (chain(&g_fold.l, k_front, s[0][i] + c) + 0.5 * turned);
        const double r = 0.753 * (chain(&g_fold.r, k_front, s[1][i] + c) - 0.5 * turned);
        out[i][0] = clip16((int64_t)(l / 256.0));
        out[i][1] = clip16((int64_t)(r / 256.0));
    }
    /* silence: nothing left to fade for minutes in numbers too small to add fast */
    double *m = (double *)&g_fold;
    for (size_t i = 0; i < sizeof(g_fold) / sizeof(double); i++) {
        if (fabs(m[i]) < 1e-9) {
            m[i] = 0;
        }
    }
}

/* s: FL FR C LFE BL BR, 24 bits signed */
void apu_fold(int32_t s[6][NUM_SAMPLES_PER_FRAME], int16_t (*out)[2])
{
    if (g_setting == NC_AUDIO_SURROUND) {
        surround(s, out);
        return;
    }
    /* -3 dB (0.70710678) in 16.16 */
    const int64_t side = 46341;
    for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
        int64_t l = ((int64_t)s[0][i] << 16) + side * ((int64_t)s[2][i] + s[4][i]);
        int64_t r = ((int64_t)s[1][i] << 16) + side * ((int64_t)s[2][i] + s[5][i]);
        if (g_setting == NC_AUDIO_MONO) {
            l = r = (l + r) / 2;
        }
        out[i][0] = clip16(l >> 24);
        out[i][1] = clip16(r >> 24);
    }
}

/* The voices' own mix (vp.c, without the GP's program): stereo already, the
 * rest of what the setting asks */
void apu_fold_voices(int16_t (*io)[2])
{
    if (g_setting != NC_AUDIO_MONO) {
        return;
    }
    for (int i = 0; i < NUM_SAMPLES_PER_FRAME; i++) {
        io[i][0] = io[i][1] = (int16_t)((io[i][0] + io[i][1]) / 2);
    }
}

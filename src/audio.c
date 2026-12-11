#include <pspkernel.h>
#include <pspaudio.h>
#include <stdlib.h>
#include <math.h>
#include "audio.h"

#define SAMPLE_RATE 44100
#define BLOCK       512
#define MAX_VOICES  8

enum { W_SQ = 0, W_TRI = 1, W_NOISE = 2 };

typedef struct { float f0, f1; int ms; int wave; } Note;   /* ms == 0 -> fin */

/* Efectos retro definidos por codigo (ondas cuadradas / triangulares / ruido) */
static const Note S_CLICK[]    = {{880,880,30,W_SQ},{0,0,0,0}};
static const Note S_SELECT[]   = {{660,660,40,W_SQ},{990,990,70,W_SQ},{0,0,0,0}};
static const Note S_PLACE[]    = {{330,520,70,W_TRI},{520,660,50,W_TRI},{0,0,0,0}};
static const Note S_DING[]     = {{1320,1320,140,W_TRI},{1760,1760,380,W_TRI},{0,0,0,0}};
static const Note S_FRYER[]    = {{4000,3000,120,W_NOISE},{3500,2500,120,W_NOISE},{3000,2000,160,W_NOISE},{0,0,0,0}};
static const Note S_CLEAN[]    = {{2500,1500,70,W_NOISE},{1500,2500,70,W_NOISE},{2500,1500,70,W_NOISE},{0,0,0,0}};
static const Note S_REGISTER[] = {{3000,3000,35,W_NOISE},{1046,1046,70,W_SQ},{1568,1568,70,W_SQ},{2093,2093,260,W_TRI},{0,0,0,0}};
static const Note S_ERROR[]    = {{160,140,120,W_SQ},{110,90,200,W_SQ},{0,0,0,0}};
static const Note S_BUILD[]    = {{220,220,60,W_SQ},{3000,3000,40,W_NOISE},{440,440,60,W_SQ},{660,880,150,W_TRI},{0,0,0,0}};
static const Note S_LEVELUP[]  = {{523,523,90,W_SQ},{659,659,90,W_SQ},{784,784,90,W_SQ},{1046,1046,300,W_TRI},{0,0,0,0}};

static const Note *SFX_TABLE[SFX_COUNT] = {
    S_CLICK, S_SELECT, S_PLACE, S_DING, S_FRYER, S_CLEAN, S_REGISTER, S_ERROR, S_BUILD, S_LEVELUP
};

typedef struct {
    const Note *seq;
    int idx, total, left, active;
    float phase;
    float noise;
} Voice;

static Voice voices[MAX_VOICES];
static volatile int q[32];
static volatile int qh = 0, qt = 0;
static volatile int running = 0;
static volatile int volume = 70;
static int thread_id = -1;
static short buf[BLOCK * 2] __attribute__((aligned(64)));

static void voice_load(Voice *v)
{
    const Note *n = &v->seq[v->idx];
    if (n->ms == 0) { v->active = 0; return; }
    v->total = (n->ms * SAMPLE_RATE) / 1000;
    if (v->total < 1) v->total = 1;
    v->left = v->total;
}

static void voice_start(Sfx s)
{
    int i, slot = -1;
    for (i = 0; i < MAX_VOICES; i++) if (!voices[i].active) { slot = i; break; }
    if (slot < 0) slot = 0;
    voices[slot].seq = SFX_TABLE[s];
    voices[slot].idx = 0;
    voices[slot].phase = 0.0f;
    voices[slot].noise = 0.0f;
    voices[slot].active = 1;
    voice_load(&voices[slot]);
}

static float voice_sample(Voice *v)
{
    const Note *n;
    float p, f, env, s;
    if (!v->active) return 0.0f;
    if (v->left <= 0) {
        v->idx++;
        voice_load(v);
        if (!v->active) return 0.0f;
    }
    n = &v->seq[v->idx];
    p = 1.0f - (float)v->left / (float)v->total;
    f = n->f0 + (n->f1 - n->f0) * p;
    v->phase += f / (float)SAMPLE_RATE;
    if (v->phase >= 1.0f) v->phase -= 1.0f;
    switch (n->wave) {
    case W_SQ:  s = (v->phase < 0.5f) ? 1.0f : -1.0f; break;
    case W_TRI: s = 4.0f * fabsf(v->phase - 0.5f) - 1.0f; break;
    default:
        v->noise = v->noise * 0.4f + 0.6f * (((rand() & 0xFFFF) / 32768.0f) - 1.0f);
        s = v->noise; break;
    }
    env = 1.0f - p;                         /* decaimiento lineal */
    if (v->total - v->left < 60) env *= (float)(v->total - v->left) / 60.0f; /* ataque corto */
    v->left--;
    return s * env * 0.20f;
}

static int audio_thread(SceSize args, void *argp)
{
    int ch, i, k;
    (void)args; (void)argp;
    ch = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, BLOCK, PSP_AUDIO_FORMAT_STEREO);
    if (ch < 0) { running = 0; return 0; }
    while (running) {
        while (qt != qh) {
            voice_start((Sfx)q[qt]);
            qt = (qt + 1) & 31;
        }
        for (i = 0; i < BLOCK; i++) {
            float mix = 0.0f;
            for (k = 0; k < MAX_VOICES; k++) mix += voice_sample(&voices[k]);
            if (mix > 1.0f) mix = 1.0f;
            if (mix < -1.0f) mix = -1.0f;
            buf[i * 2] = buf[i * 2 + 1] = (short)(mix * 30000.0f);
        }
        {
           int vol = (volume * PSP_AUDIO_VOLUME_MAX) / 100;
            sceAudioOutputPannedBlocking(ch, vol, vol, buf);
        }
    }
    sceAudioChRelease(ch);
    return 0;
}

void audio_init(void)
{
    running = 1;
    thread_id = sceKernelCreateThread("audio", audio_thread, 0x12, 0x10000, 0, NULL);
    if (thread_id >= 0) sceKernelStartThread(thread_id, 0, NULL);
}

void audio_shutdown(void)
{
    running = 0;
    if (thread_id >= 0) {
        sceKernelWaitThreadEnd(thread_id, NULL);
        sceKernelDeleteThread(thread_id);
        thread_id = -1;
    }
}

void audio_set_volume(int v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    volume = v;
}

int audio_get_volume(void) { return volume; }

void audio_play(Sfx s)
{
    int next = (qh + 1) & 31;
    if (s < 0 || s >= SFX_COUNT) return;
    if (next != qt) { q[qh] = (int)s; qh = next; }
}

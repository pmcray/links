/* All sound is synthesised at start-up; nothing is loaded from disk. */
#include "golf.h"
#include <SDL.h>
#include <stdlib.h>
#define RATE 22050
static float *smp[SND_COUNT]; static int len[SND_COUNT];
static struct { int id, pos; float vol; } voice[12];
static SDL_AudioDeviceID dev;
static int muted;

static float nz(unsigned *r) { return rnd(r)*2-1; }
static void mix(void *u, Uint8 *out, int bytes) {
    (void)u; Sint16 *o = (Sint16*)out; int n = bytes/2;
    static unsigned r = 7; static float lp, t;
    for (int i = 0; i < n; i++) {
        t += 1.0f/RATE; if (t > 1000) t = 0;
        /* sea breeze and slow surf */
        lp += (nz(&r)-lp)*0.035f;
        float s = lp*(0.10f+0.07f*sinf(t*0.7f)+0.04f*sinf(t*0.23f));
        for (int v = 0; v < 12; v++) if (voice[v].vol > 0) {
            s += smp[voice[v].id][voice[v].pos]*voice[v].vol;
            if (++voice[v].pos >= len[voice[v].id]) voice[v].vol = 0;
        }
        o[i] = muted ? 0 : (Sint16)(clampf(s, -1, 1)*30000);
    }
}
void audio_init(void) {
    static const float dur[SND_COUNT] = {0.35f, 0.3f, 0.12f, 0.16f, 0.9f, 0.7f, 0.4f, 2.0f};
    unsigned r = 99;
    for (int k = 0; k < SND_COUNT; k++) {
        len[k] = (int)(dur[k]*RATE); smp[k] = calloc(len[k], sizeof(float));
        if (!smp[k]) return;
        float lp = 0, l2 = 0;
        for (int i = 0; i < len[k]; i++) {
            float t = (float)i/RATE, n = nz(&r), s = 0;
            switch (k) {
            case SND_DRIVE:  s = 0.7f*sinf(6.28f*1450*t)*expf(-t*45)+0.5f*sinf(6.28f*620*t)*expf(-t*30)+n*0.5f*expf(-t*70); break;
            case SND_IRON:   s = 0.5f*sinf(6.28f*2300*t)*expf(-t*60)+n*0.7f*expf(-t*42); break;
            case SND_PUTT:   s = 0.6f*sinf(6.28f*1100*t)*expf(-t*70)+n*0.15f*expf(-t*150); break;
            case SND_LAND:   s = 0.9f*sinf(6.28f*(95-150*t)*t)*expf(-t*32)+n*0.12f*expf(-t*60); break;
            case SND_SPLASH: lp += (n-lp)*(0.5f-0.4f*t); s = lp*1.1f*fminf(1, t*60)*expf(-t*5); break;
            case SND_CUP: for (int q = 0; q < 5; q++) { float a = t-q*(0.10f-0.009f*q); if (a > 0) s += 0.4f*sinf(6.28f*(720+q*35)*a)*expf(-a*45)*(1-q*0.15f); } break;
            case SND_TREE:   lp += (n-lp)*0.6f; s = lp*0.8f*expf(-t*11)*(0.6f+0.4f*sinf(t*190)); break;
            case SND_CHEER:  l2 += (n-l2)*0.4f; s = (rnd(&r) < 0.018f ? n*2 : l2*0.5f)*0.5f*sinf(3.14159f*t/2.0f); break;
            }
            smp[k][i] = s*0.8f;
        }
    }
    SDL_AudioSpec w = {0}; w.freq = RATE; w.format = AUDIO_S16SYS; w.channels = 1; w.samples = 512; w.callback = mix;
    dev = SDL_OpenAudioDevice(NULL, 0, &w, NULL, 0);    /* silence is fine if there is no device */
    if (dev) SDL_PauseAudioDevice(dev, 0);
}
void audio_play(int id, float vol) {
    if (!dev || !smp[id]) return;
    SDL_LockAudioDevice(dev);
    int b = 0; for (int v = 0; v < 12; v++) if (voice[v].vol <= 0) { b = v; break; }
    voice[b].id = id; voice[b].pos = 0; voice[b].vol = vol;
    SDL_UnlockAudioDevice(dev);
}
void audio_mute(int m) { muted = m; }
void audio_quit(void) { if (dev) SDL_CloseAudioDevice(dev); dev = 0; }

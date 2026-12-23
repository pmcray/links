/* The computer player tries out candidate shots in the real physics and keeps the best expected result. */
#include "golf.h"
#include <stdlib.h>

static float path_togo(const Hole *h, float x, float z) {
    /* remaining length along the route from the nearest route point */
    int best = 0; float bd = 1e9f;
    for (int i = 0; i < PATH_N; i++) { float d = hypotf(h->px[i]-x, h->pz[i]-z); if (d < bd) { bd = d; best = i; } }
    float s = 0;
    for (int i = best+1; i < PATH_N; i++) s += hypotf(h->px[i]-h->px[i-1], h->pz[i]-h->pz[i-1]);
    float direct = hypotf(h->pin.x-x, h->pin.z-z);
    return direct < 120 ? direct : fmaxf(direct, s*0.97f);
}
static float expected(const Hole *h, const Ball *b) {
    if (b->state == B_HOLED) return 0;
    if (b->state == B_WATER) { V3 d = drop_spot(h, b); return 2.2f + path_togo(h, d.x, d.z)/170 + 1; }
    int s = hole_surface(h, b->p.x, b->p.z);
    float d = path_togo(h, b->p.x, b->p.z);
    if (s == S_GREEN) return 1 + fminf(1.1f, d*0.055f);
    static const float pen[S_COUNT] = {0, 0, 0.02f, 0.03f, 0.22f, 0.6f, 0.55f, 1};
    return 1.9f + d/190 + pen[s];
}
static Ball run(const Hole *h, V3 from, const Shot *s, float wx, float wz) {
    Ball b; ball_launch(&b, h, from, s, wx, wz);
    while (ball_moving(&b)) ball_step(&b, h);
    return b;
}

int caddie_club(const Hole *h, V3 p) {
    int s = hole_surface(h, p.x, p.z);
    float d = hypotf(h->pin.x-p.x, h->pin.z-p.z);
    if (s == S_GREEN || (s == S_FRINGE && d < 20)) return PUTTER;
    int first = s == S_TEE ? 0 : s == S_FAIRWAY || s == S_FRINGE ? 1 : s == S_ROUGH ? 2 : s == S_SAND ? 5 : 6;
    for (int c = PUTTER-1; c >= first; c--) if (clubs[c].carry*lie_factor(s, c) >= d-4) return c;
    return first;
}

Shot ai_shot(const Hole *h, V3 p, float wx, float wz, unsigned *rng, float err) {
    int surf = hole_surface(h, p.x, p.z), cad = caddie_club(h, p);
    float dx = h->pin.x-p.x, dz = h->pin.z-p.z, dist = hypotf(dx, dz), direct = atan2f(dx, dz);
    Shot best = {.club = cad, .power = 1, .aim = direct, .putt_scale = putt_range(dist), .seed = 1};
    float bv = 1e9f;
    if (cad == PUTTER) {
        #pragma omp parallel for collapse(2) schedule(dynamic, 4)
        for (int i = -16; i <= 16; i++) for (int k = 0; k < 13; k++) {
            Shot s = best;
            float spread = clampf(0.5f/fmaxf(dist, 1)*2, 0.012f, 0.03f);
            s.aim = direct + i*spread*0.6f; s.power = clampf(dist*(0.65f+0.09f*k)/s.putt_scale, 0.02f, 1.1f);
            Ball b = run(h, p, &s, 0, 0);
            float left = hypotf(b.p.x-h->pin.x, b.p.z-h->pin.z);
            float v = b.state == B_HOLED ? -1 + 0.002f*k + 0.002f*abs(i) : b.state == B_WATER ? 99 : left;
            #pragma omp critical
            if (v < bv || (v == bv && s.aim < best.aim)) { bv = v; best = s; }
        }
        best.aim += (rnd(rng)+rnd(rng)-1)*0.05f*err;
        best.power *= 1 + (rnd(rng)+rnd(rng)-1)*0.26f*err;
        best.seed = (unsigned)(rnd(rng)*1e9f);
        return best;
    }
    int first = surf == S_TEE ? 0 : surf == S_FAIRWAY || surf == S_FRINGE ? 1 : surf == S_ROUGH ? 2 : surf == S_SAND ? 5 : 6;
    int n = 0; Shot cand[NCLUBS*24];
    for (int c = first; c < PUTTER; c++) {
        float carry = clubs[c].carry*lie_factor(surf, c);
        if (carry > dist*1.9f && c < PUTTER-1) continue;
        /* direct line, plus the line to the route point this club reaches */
        float route = direct, bd = 1e9f;
        for (int i = 0; i < PATH_N; i++) {
            float ax = h->px[i]-p.x, az = h->pz[i]-p.z, e = fabsf(hypotf(ax, az)-carry-8);
            float togo = hypotf(h->pin.x-h->px[i], h->pin.z-h->pz[i]);
            if (e+togo*0.02f < bd) { bd = e+togo*0.02f; route = atan2f(ax, az); }
        }
        float fit = clampf((dist-6)/carry, 0.12f, 1);
        for (int k = 0; k < 10; k++) {
            Shot s = best; s.club = c;
            if (k < 5) { s.aim = route + (k-2)*0.05f; s.power = fminf(1, fit*1.1f); }
            else { s.aim = direct + (k%2 ? 0.02f : -0.02f); s.power = clampf(fit*(0.82f+0.06f*(k-5)), 0.06f, 1); }
            cand[n++] = s;
        }
    }
    #pragma omp parallel for schedule(dynamic, 2)
    for (int i = 0; i < n; i++) {
        /* average over small errors so a shot that only just clears the water is not favoured */
        float v = 0;
        for (int k = -1; k <= 1; k++) {
            Shot s = cand[i]; s.snap = k*0.35f; s.power *= 1 - 0.03f*(k*k); s.seed = 77+k;
            Ball b = run(h, p, &s, wx, wz);
            v += expected(h, &b);
        }
        #pragma omp critical
        if (v < bv || (v == bv && cand[i].club > best.club)) { bv = v; best = cand[i]; }
    }
    best.snap = (rnd(rng)+rnd(rng)-1)*1.1f*err;
    best.power *= 1 + (rnd(rng)+rnd(rng)-1)*0.11f*err;
    best.seed = (unsigned)(rnd(rng)*1e9f);
    return best;
}

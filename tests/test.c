/* Headless checks: course parsing, physics calibration, putting, penalties, and full computer rounds. */
#include "../src/golf.h"
#include <stdlib.h>
#include <string.h>
static int fails;
#define OK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static Ball run(const Hole *h, V3 p, Shot s, float wx, float wz) {
    Ball b; ball_launch(&b, h, p, &s, wx, wz);
    int n = 0; while (ball_moving(&b) && ++n < 240*120) ball_step(&b, h);
    OK(!ball_moving(&b), "ball never stopped"); OK(isfinite(b.p.x+b.p.y+b.p.z), "ball position not finite");
    return b;
}
/* a dead flat, featureless hole for calibration */
static Hole flat(float green) {
    Hole h; memset(&h, 0, sizeof h);
    h.gw = h.gh = 700; h.ox = -350; h.oz = -100;
    h.cell = malloc(sizeof(Cell)*h.gw*h.gh);
    for (int i = 0; i < h.gw*h.gh; i++) h.cell[i] = (Cell){5, 1, 50, green, -99, -99, 0, 0};
    h.pin = v3(300, 5, 0);
    return h;
}
int main(void) {
    static Course c; char err[200];
    if (!course_load(&c, "courses/skerry.course", err, sizeof err)) { puts(err); return 1; }
    physics_init();
    OK(c.nholes == 18, "holes %d", c.nholes);
    int par = 0; for (int i = 0; i < c.nholes; i++) par += c.hole[i].par;
    OK(par == 72, "par %d", par);

    /* malformed files are reported, not crashed on */
    const char *bad[] = {"", "route 0,0 1,1\n", "hole \"x\" par 4\n", "hole \"x\" par 9\n", "hole \"x\" par 4\nbunker 1 2\n", "hole \"x\" par 4\nwat 1\n",
                         "hole \"x\" par 4\nroute 0,0 0,100\ngreen 10 10 0\nbunker 1 2 0 0 0\n"};
    for (unsigned i = 0; i < sizeof bad/sizeof *bad; i++) {
        FILE *f = fopen("build/bad.course", "w"); fputs(bad[i], f); fclose(f);
        static Course t; OK(!course_load(&t, "build/bad.course", err, sizeof err), "accepted bad file %u", i);
    }

    Hole f = flat(-50);
    for (int k = 0; k < PUTTER; k++) for (int half = 0; half < 2; half++) {
        Shot s = {.club = k, .power = half ? 0.5f : 1};
        Ball b; ball_launch(&b, &f, v3(0,5,0), &s, 0, 0);
        while (b.state == B_FLY && !(b.events & EV_LAND)) ball_step(&b, &f);
        OK(fabsf(b.p.z - clubs[k].carry*s.power) < 3, "%s carried %.1f, wanted %.1f", clubs[k].name, b.p.z, clubs[k].carry*s.power);
        OK(fabsf(b.p.x) < 0.1f, "straight shot drifted");
        if (!half) printf("%-15s carry %5.1f  time %.1fs", clubs[k].name, b.p.z, b.t);
        b = run(&f, v3(0,5,0), s, 0, 0);
        if (!half) printf("  total %5.1f\n", b.p.z);
    }
    Shot d = {.club = 0, .power = 1};
    float base = run(&f, v3(0,5,0), d, 0, 0).p.z;
    OK(run(&f, v3(0,5,0), d, 0, -8).p.z < base-8, "headwind should shorten");
    OK(run(&f, v3(0,5,0), d, 0, 8).p.z > base+4, "tailwind should lengthen");
    OK(run(&f, v3(0,5,0), d, 8, 0).p.x > 8, "crosswind should push");
    d.snap = 1; float sl = run(&f, v3(0,5,0), d, 0, 0).p.x; d.snap = -1; float hk = run(&f, v3(0,5,0), d, 0, 0).p.x;
    OK(sl > 20 && hk < -20 && fabsf(sl+hk) < 1, "slice %.1f hook %.1f", sl, hk);
    d.snap = 0; d.shape = 1; printf("slice %.0f, chosen fade %.0f yd\n", sl, run(&f, v3(0,5,0), d, 0, 0).p.x);
    free(f.cell);

    f = flat(50);
    Shot p = {.club = PUTTER, .power = 0.5f, .putt_scale = 20};
    OK(fabsf(run(&f, v3(0,5,0), p, 0, 0).p.z-10) < 0.3f, "putt length");
    f.pin = v3(0, 5, 9.5f); OK(run(&f, v3(0,5,0), p, 0, 0).state == B_HOLED, "straight putt should drop");
    p.power = 1.1f; f.pin.z = 1; OK(run(&f, v3(0,5,0), p, 0, 0).state != B_HOLED, "putt hit too hard should skip the cup");
    free(f.cell);

    int tot = 0, rounds = 3, hist[8] = {0};
    for (int i = 0; i < c.nholes; i++) {
        Hole h; hole_build(&h, &c.hole[i]);
        OK(hole_surface(&h, h.tee.x, h.tee.z) == S_TEE, "hole %d tee is %s", i+1, surf_name[hole_surface(&h, h.tee.x, h.tee.z)]);
        OK(hole_surface(&h, h.pin.x, h.pin.z) == S_GREEN, "hole %d pin not on green", i+1);
        float gx, gz; hole_grad(&h, h.pin.x, h.pin.z, &gx, &gz);
        OK(hypotf(gx, gz) < 0.05f, "hole %d pin slope %.3f", i+1, hypotf(gx, gz));
        int sand = 0, wet = 0, fw = 0;
        for (int k = 0; k < h.gw*h.gh; k++) { int s = cell_surface(&h.cell[k]); sand += s == S_SAND; if (h.cell[k].fw > 0) { fw++; wet += s == S_WATER; } }
        OK(sand > 40, "hole %d has no visible sand", i+1);
        printf("%2d %-16s par %d %3.0fyd trees %3d wet fairway %2.0f%% scores", i+1, h.d.name, h.d.par, h.d.length, h.ntree, fw ? 100.0*wet/fw : 0);
        for (int r = 0; r < rounds; r++) {
            unsigned rng = 1000*r+i+1; float wa = rnd(&rng)*6.283f, ws = rnd(&rng)*7;
            V3 b = h.tee; int n = 0, done = 0;
            while (!done && n < 15) {
                float wx = sinf(wa)*ws, wz = cosf(wa)*ws;
                Shot s = ai_shot(&h, b, wx, wz, &rng, 1.0f);
                Ball e = run(&h, b, s, wx, wz); n++;
                if (e.state == B_WATER) { n++; b = drop_spot(&h, &e); OK(hole_height(&h, b.x, b.z) > 0, "wet drop on hole %d", i+1); }
                else b = e.p;
                done = e.state == B_HOLED;
            }
            OK(done, "hole %d not finished in %d (ball %.0f,%.0f on %s)", i+1, n, b.x, b.z, surf_name[hole_surface(&h, b.x, b.z)]);
            printf(" %d", n); tot += n; int q = n-h.d.par+3; hist[q < 0 ? 0 : q > 7 ? 7 : q]++;
        }
        puts(""); hole_free(&h);
    }
    printf("computer average round %.1f (par %d); relative to par -3..+4:", (float)tot/rounds, par);
    for (int i = 0; i < 8; i++) printf(" %d", hist[i]);
    puts(""); 
    OK((float)tot/rounds > 62 && (float)tot/rounds < 92, "computer scoring is implausible");
    puts(fails ? "TESTS FAILED" : "all tests passed");
    return fails != 0;
}

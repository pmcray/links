/* Skerry: window, input, game flow and on-screen display. */
#include "golf.h"
#include <SDL.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define INK   RGB(26,30,46)
#define SAND  RGB(244,226,196)
#define DIM   RGB(170,158,154)
#define CORAL RGB(236,104,72)
#define TEAL  RGB(96,196,184)
#define GOLD  RGB(246,200,96)

enum { M_TITLE, M_INTRO, M_AIM, M_SWING, M_FLIGHT, M_REST, M_CARD, M_REPLAY, M_FINAL };
enum { P_NONE, P_HUMAN, P_CPU };

typedef struct {
    char name[12]; int kind; uint32_t shirt;
    V3 ball; int strokes, done, score[MAX_HOLES];
} Player;

static Course course;
static Hole hole;
static Frame scene, out;
static Player pl[4] = {{.name="Skipper", .kind=P_HUMAN, .shirt=RGB(226,190,92)}, {.name="Marlin", .kind=P_CPU, .shirt=RGB(90,170,170)},
                       {.name="Tern", .shirt=RGB(214,110,96)}, {.name="Puffin", .shirt=RGB(176,150,206)}};
static int mode = M_TITLE, running = 1, cur, nh, first_hole, last_hole, practice;
static int opt_len, opt_start, opt_easy = 1, opt_wind = 1, menu_row, retro, mute, show_map = 1, show_grid, show_help, show_card, quit_ask;
static float now_t, mode_t0;
static Camera cam;
static float aim, shape, wind_a, wind_s, putt_scale, pin_dist;
static int club, honour;
static unsigned rng;
/* swing gauge: phase 1 rising, 2 falling to impact, 3 following through */
static int sw_phase; static float sw_pos, sw_power, sw_snap, sw_t, sw_pose; static Shot shot;
static Ball ball; static float ball_acc, last_snd;
static V3 before; static int before_strokes, can_undo;
static char msg[80], sub[80];
/* the chart is drawn once per hole */
#define MW 112
#define MH 204
static uint32_t chart[MW*MH]; static float chart_scale;
/* replay track */
#define TRK 6000
static V3 track[TRK]; static int ntrack; static float rep_t; static int rep_back;

static float yards(V3 a, V3 b) { return hypotf(a.x-b.x, a.z-b.z); }
static void set_mode(int m) { mode = m; mode_t0 = now_t; }
static float since(void) { return now_t-mode_t0; }

static void aim_camera(void) {
    V3 p = pl[cur].ball; float back = club == PUTTER ? 5.0f : 5.4f;
    cam.yaw = aim; cam.focal = 540; cam.horizon = club == PUTTER ? 95 : 110;
    cam.p = v3(p.x-sinf(aim)*back, 0, p.z-cosf(aim)*back);
    cam.p.y = fmaxf(p.y+1.85f, hole_height(&hole, cam.p.x, cam.p.z)+0.9f);
    /* on a slope, tip the view so the ball stays in frame */
    float row = cam.horizon+(cam.p.y-p.y)*cam.focal/back;
    if (row > 296) cam.horizon -= row-296;
}
static void setup_turn(void) {
    Player *p = &pl[cur];
    pin_dist = yards(p->ball, hole.pin);
    club = caddie_club(&hole, p->ball);
    aim = atan2f(hole.pin.x-p->ball.x, hole.pin.z-p->ball.z);
    /* on longer shots suggest the line along the fairway */
    if (club != PUTTER && pin_dist > clubs[club].carry+15) {
        float bd = 1e9f;
        for (int i = 0; i < PATH_N; i++) {
            V3 q = v3(hole.px[i], 0, hole.pz[i]);
            float e = fabsf(yards(p->ball, q)-clubs[club].carry-12)+yards(q, hole.pin)*0.02f;
            if (e < bd) { bd = e; aim = atan2f(q.x-p->ball.x, q.z-p->ball.z); }
        }
    }
    putt_scale = putt_range(pin_dist); shape = 0; sw_phase = 0; sw_pose = 0; sw_pos = 0; sw_power = 0;
    aim_camera(); set_mode(M_AIM);
}
static void start_hole(void) {
    hole_free(&hole); hole_build(&hole, &course.hole[nh]);
    render_map(chart, MW, MH, &hole, &chart_scale);
    for (int i = 0; i < 4; i++) { pl[i].ball = hole.tee; pl[i].strokes = 0; pl[i].done = pl[i].kind == P_NONE; }
    wind_a = rnd(&rng)*6.2832f; wind_s = opt_wind == 0 ? 0 : (opt_wind == 1 ? 1+rnd(&rng)*4 : 4+rnd(&rng)*6);
    cur = honour; can_undo = 0;
    set_mode(M_INTRO);
}
static void start_round(void) {
    int n = course.nholes;
    static const int from[] = {0, 0, 9};
    practice = opt_len == 3;
    first_hole = practice ? opt_start : from[opt_len] < n ? from[opt_len] : 0;
    last_hole = practice ? opt_start : opt_len == 1 && n > 9 ? 8 : n-1;
    for (int i = 0; i < 4; i++) memset(pl[i].score, 0, sizeof pl[i].score);
    honour = 0; while (honour < 3 && pl[honour].kind == P_NONE) honour++;
    if (pl[honour].kind == P_NONE) { pl[0].kind = P_HUMAN; honour = 0; }
    nh = first_hole; start_hole();
}
static void next_turn(void) {
    int best = -1; float bd = -1;
    /* everyone tees off first, starting with the honour; after that the farthest ball plays */
    for (int k = 0; k < 4 && best < 0; k++) { int i = (honour+k)%4; if (!pl[i].done && !pl[i].strokes) best = i; }
    if (best < 0) for (int i = 0; i < 4; i++) if (!pl[i].done) { float d = yards(pl[i].ball, hole.pin); if (d > bd) { bd = d; best = i; } }
    if (best < 0) {
        int lo = 99; for (int k = 0; k < 4; k++) { int i = (honour+k)%4; if (pl[i].kind && pl[i].score[nh] < lo) lo = pl[i].score[nh]; }
        for (int k = 0; k < 4; k++) { int i = (honour+k)%4; if (pl[i].kind && pl[i].score[nh] == lo) { honour = i; break; } }
        set_mode(M_CARD); return;
    }
    cur = best; setup_turn();
}
static void begin_swing(void) { sw_phase = 1; sw_pos = 0; sw_power = 0; sw_t = now_t; set_mode(M_SWING); }
static void commit(float snap) { sw_snap = snap; sw_phase = 3; sw_t = now_t; }
static void launch(void) {
    Player *p = &pl[cur];
    if (p->kind != P_CPU) shot = (Shot){club, sw_power, aim, sw_snap*(opt_easy ? 0.45f : 1), shape, putt_scale, (unsigned)(rnd(&rng)*1e9f)};
    before = p->ball; before_strokes = p->strokes; can_undo = p->kind == P_HUMAN;
    p->strokes++;
    ball_launch(&ball, &hole, p->ball, &shot, sinf(wind_a)*wind_s*1.47f/3, cosf(wind_a)*wind_s*1.47f/3);
    ball_acc = 0; ntrack = 0; last_snd = -1; track[ntrack++] = ball.p;
    audio_play(club == PUTTER ? SND_PUTT : club <= 2 ? SND_DRIVE : SND_IRON, 0.5f+0.4f*fminf(1, shot.power));
    set_mode(M_FLIGHT);
}
static const char *score_name(int s, int par) {
    static const char *n[] = {"Albatross", "Eagle", "Birdie", "Par", "Bogey", "Double bogey", "Triple bogey"};
    if (s == 1) return "Hole in one!";
    int d = s-par+3; return d < 0 ? "Astonishing!" : d > 6 ? "Holed at last" : n[d];
}
static void finish_shot(void) {
    Player *p = &pl[cur]; int par = hole.d.par;
    if (ball.state == B_HOLED) {
        p->done = 1; p->ball = ball.p; p->score[nh] = p->strokes;
        snprintf(msg, sizeof msg, "%s", score_name(p->strokes, par));
        snprintf(sub, sizeof sub, "%s holes out in %d", p->name, p->strokes);
        if (p->strokes < par) audio_play(SND_CHEER, 0.7f);
    } else {
        if (ball.state == B_WATER) {
            p->strokes++; p->ball = drop_spot(&hole, &ball);
            snprintf(msg, sizeof msg, "In the water"); snprintf(sub, sizeof sub, "One penalty stroke. Dropping near where it crossed land.");
        } else {
            int putt = shot.club == PUTTER; p->ball = ball.p;
            float d = yards(ball.p, hole.pin);
            snprintf(msg, sizeof msg, "%s", surf_name[hole_surface(&hole, ball.p.x, ball.p.z)]);
            if (d < 20) snprintf(sub, sizeof sub, "%s %.0f yd, %.1f ft to the pin", putt ? "Rolled" : "Went", yards(before, ball.p), d*3);
            else snprintf(sub, sizeof sub, "Went %.0f yd, %.0f yd to the pin", yards(before, ball.p), d);
        }
        if (p->strokes >= par*3) {
            p->done = 1; p->score[nh] = par*3; snprintf(sub, sizeof sub, "%s picks up at %d strokes", p->name, par*3);
        }
    }
    set_mode(M_REST);
}

/* follow the ball from behind; hold the tee view for a moment first */
static void chase(V3 b, V3 v, float t, float dt, int putt) {
    if (putt || t < 0.9f) return;
    float sp = hypotf(v.x, v.z), yaw = cam.yaw;
    if (sp > 2) { float want = atan2f(v.x, v.z), d = remainderf(want-yaw, 6.2832f); yaw += d*fminf(1, dt*1.5f); }
    else if (yards(b, hole.pin) > 3) { float want = atan2f(hole.pin.x-b.x, hole.pin.z-b.z); yaw += remainderf(want-yaw, 6.2832f)*fminf(1, dt*0.8f); }
    cam.yaw = yaw;
    float back = 13, k = 1-expf(-dt*2.6f);
    V3 w = v3(b.x-sinf(yaw)*back, b.y+3.2f, b.z-cosf(yaw)*back);
    w.y = fmaxf(w.y, fmaxf(0, hole_height(&hole, w.x, w.z))+2.4f);
    cam.p = vadd(cam.p, vmul(vsub(w, cam.p), k));
    cam.p.y = fmaxf(cam.p.y, fmaxf(0, hole_height(&hole, cam.p.x, cam.p.z))+1.2f);
    float d = fmaxf(1, (b.x-cam.p.x)*sinf(yaw)+(b.z-cam.p.z)*cosf(yaw));
    float want = clampf(185-(cam.p.y-b.y)*cam.focal/d, -60, 330);
    cam.horizon += (want-cam.horizon)*k;
}

static void update(float dt) {
    now_t += dt;
    if (quit_ask || show_help || show_card) { mode_t0 += dt; sw_t += dt; return; }
    Player *p = &pl[cur];
    switch (mode) {
    case M_INTRO: {
        /* fly from the green back to the tee */
        float t = clampf(since()/5.5f, 0, 1), s = 1-t*t*(3-2*t);
        float i = s*(PATH_N-1); int a = (int)i; if (a > PATH_N-2) a = PATH_N-2; i -= a;
        V3 g = v3(mixf(hole.px[a], hole.px[a+1], i), 0, mixf(hole.pz[a], hole.pz[a+1], i));
        cam.yaw = atan2f(hole.px[a+1]-hole.px[a], hole.pz[a+1]-hole.pz[a]); cam.focal = 480; cam.horizon = 80+50*t;
        float back = mixf(28, 6, t);
        cam.p = v3(g.x-sinf(cam.yaw)*back, 0, g.z-cosf(cam.yaw)*back);
        cam.p.y = mixf(17, fmaxf(0, hole.tee.y)+2.5f, t*t) + fmaxf(0, hole.pin.y)*(1-t);
        cam.p.y = fmaxf(cam.p.y, hole_height(&hole, cam.p.x, cam.p.z)+2);
        if (since() > 6.2f) next_turn();
        break; }
    case M_AIM:
        if (p->kind == P_CPU && since() > 0.5f) {
            float wx = sinf(wind_a)*wind_s*1.47f/3, wz = cosf(wind_a)*wind_s*1.47f/3;
            shot = ai_shot(&hole, p->ball, wx, wz, &rng, 1.0f);
            club = shot.club; aim = shot.aim; putt_scale = shot.putt_scale; aim_camera(); begin_swing();
        }
        break;
    case M_SWING: {
        float rate = club == PUTTER ? 0.75f : opt_easy ? 0.80f : 1.05f;
        if (sw_phase == 1) {
            sw_pos += dt*rate;
            if (p->kind == P_CPU) { if (sw_pos >= shot.power) { sw_power = shot.power; sw_phase = 2; } }
            if (sw_pos >= 1.1f) { sw_pos = 1.1f; sw_power = 1.1f; sw_phase = 2; }
        } else if (sw_phase == 2) {
            sw_pos -= dt*rate*1.1f;
            if (p->kind == P_CPU) { if (sw_pos <= 0) commit(shot.snap); }
            else if (sw_pos < -0.13f) commit(1);
        }
        float top = club == PUTTER ? 1 : clampf(0.35f+sw_power*0.65f, 0, 1);
        if (sw_phase == 1) sw_pose = -clampf(club == PUTTER ? sw_pos : sstep(0, 1, sw_pos)*1.0f, 0, 1);
        if (sw_phase == 2) sw_pose = -clampf(club == PUTTER ? sw_power : sstep(0, 1, sw_power), 0, 1);
        if (sw_phase == 3) {
            /* the downswing plays once the third press fixes the timing */
            float t = (now_t-sw_t)/(club == PUTTER ? 0.30f : 0.20f), a = -clampf(club == PUTTER ? sw_power : sstep(0, 1, sw_power), 0, 1);
            sw_pose = a*(1-t*t);
            if (t >= 1) { sw_pose = 0; launch(); }
        }
        (void)top; break; }
    case M_FLIGHT: {
        float amp = club == PUTTER ? sw_power : clampf(0.25f+sw_power*0.8f, 0, 1);
        sw_pose = amp*sstep(0, club == PUTTER ? 0.4f : 0.65f, since());
        ball_acc += dt;
        while (ball_acc >= STEP && ball_moving(&ball)) {
            ball_acc -= STEP; ball_step(&ball, &hole);
            if (ball.events && ball.t-last_snd > 0.05f) {
                int e = ball.events; last_snd = ball.t;
                float v = clampf(vlen(ball.v)/12+0.25f, 0.2f, 1);
                if (e & EV_SPLASH) audio_play(SND_SPLASH, 0.9f); else if (e & EV_CUP) audio_play(SND_CUP, 0.9f);
                else if (e & EV_TREE) audio_play(SND_TREE, 0.8f); else audio_play(SND_LAND, v);
            }
            if (ntrack < TRK && (int)(ball.t*60) >= ntrack) track[ntrack++] = ball.p;
        }
        chase(ball.p, ball.v, since(), dt, club == PUTTER);
        if (!ball_moving(&ball)) { finish_shot(); }
        break; }
    case M_REST:
        if (since() > (p->kind == P_CPU ? 1.8f : 60)) next_turn();
        break;
    case M_REPLAY: {
        rep_t += dt; int i = (int)(rep_t*60);
        /* watch from beyond where the ball finished, looking back */
        V3 e = track[ntrack-1], s = track[0]; float a = atan2f(e.x-s.x, e.z-s.z), off = yards(e, s) > 30 ? 14 : 5;
        V3 at = track[i < ntrack ? i : ntrack-1];
        cam.p = v3(e.x+sinf(a+0.5f)*off, 0, e.z+cosf(a+0.5f)*off);
        cam.p.y = fmaxf(e.y, fmaxf(0, hole_height(&hole, cam.p.x, cam.p.z)))+(off > 10 ? 2.6f : 1.6f);
        cam.focal = 460; cam.yaw = atan2f(at.x-cam.p.x, at.z-cam.p.z);
        float d = fmaxf(2, yards(at, cam.p)); cam.horizon = clampf(200+(at.y-cam.p.y)*cam.focal/d, 40, 420);
        if (i > ntrack+70) { mode = rep_back; mode_t0 = now_t; }
        break; }
    }
}

/* ---- drawing ---- */
static uint32_t *O;
static void text(int x, int y, int k, uint32_t c, const char *s) { px_text(O, x+k, y+k, k, RGB(14,16,28), s); px_text(O, x, y, k, c, s); }
static void center(int x, int y, int k, uint32_t c, const char *s) { text(x-text_w(k, s)/2, y, k, c, s); }
static void panel(int x, int y, int w, int h) {
    px_shade(O, x, y, w, h, INK, 205); px_rect(O, x, y, w, 1, TEAL); px_rect(O, x, y+h-1, w, 1, RGB(52,62,84));
}
static int total(const Player *p, int *over) {
    int s = 0; *over = 0;
    for (int i = first_hole; i <= last_hole; i++) if (p->score[i]) { s += p->score[i]; *over += p->score[i]-course.hole[i].par; }
    return s;
}
static void over_str(char *b, int o) { if (o) sprintf(b, "%+d", o); else strcpy(b, "E"); }

#define GX 604
#define GY 306
#define GH 210        /* pixels for 100% */
static void draw_gauge(void) {
    /* a harbour tide gauge: water rises for power, then drops to the waterline for impact */
    int x = GX, y0 = GY, top = y0-(int)(GH*1.1f);
    panel(x-12, top-18, 46, y0-top+50);
    px_rect(O, x, top, 14, y0-top+24, RGB(40,48,70));
    px_rect(O, x, top, 14, (int)(GH*0.1f), RGB(112,52,52));
    float lvl = sw_phase >= 1 ? sw_pos : 0;
    if (sw_phase >= 2) { int h = (int)(sw_power*GH); px_rect(O, x, y0-h, 14, h, RGB(58,120,124)); px_rect(O, x-4, y0-h-1, 22, 2, GOLD); }
    else if (lvl > 0) px_rect(O, x, y0-(int)(lvl*GH), 14, (int)(lvl*GH), TEAL);
    for (int i = 0; i <= 10; i++) { int y = y0-GH*i/10, w = i%5 ? 3 : 6; px_rect(O, x+14, y, w, 1, SAND); }
    text(x+16, y0-GH-10, 1, DIM, "F"); text(x+16, y0-GH/2-9, 1, DIM, "H");
    int band = (int)((opt_easy ? 0.035f : 0.018f)*GH); px_rect(O, x, y0-band, 14, 2*band+1, RGB(90,60,72));
    px_rect(O, x-5, y0-1, 24, 2, CORAL);
    if (sw_phase >= 1) px_rect(O, x-3, y0-(int)(lvl*GH), 20, 2, RGB(255,255,255));
    if (mode == M_AIM && club != PUTTER && pin_dist < clubs[club].carry*1.1f) {     /* where the pin distance falls */
        int y = y0-(int)(pin_dist/clubs[club].carry*GH); for (int i = 0; i < 5; i++) px_rect(O, x-6-i, y-i, 1, 2*i+1, GOLD);
    } else if (mode == M_AIM && club == PUTTER) {
        int y = y0-(int)(pin_dist/putt_scale*GH); for (int i = 0; i < 5; i++) px_rect(O, x-6-i, y-i, 1, 2*i+1, GOLD);
    }
    center(x+10, top-12, 1, SAND, "SWING");
}
static void draw_wind(int x, int y) {
    char b[24]; float a = wind_a-cam.yaw, s = sinf(a), c = -cosf(a);
    px_disc(O, x, y, 12, RGB(40,48,70));
    if (wind_s >= 0.5f) {
        int x1 = (int)(x+s*10), y1 = (int)(y+c*10);
        for (int o = 0; o < 2; o++) { px_line(O, (int)(x-s*9)+o, (int)(y-c*9), x1+o, y1, GOLD);
            px_line(O, x1+o, y1, (int)(x1-s*6+c*4)+o, (int)(y1-c*6-s*4), GOLD); px_line(O, x1+o, y1, (int)(x1-s*6-c*4)+o, (int)(y1-c*6+s*4), GOLD); }
        snprintf(b, sizeof b, "%.0f mph", wind_s);
    } else snprintf(b, sizeof b, "Calm");
    text(x+17, y-3, 1, SAND, b);
}
static void draw_chart(int x, int y) {
    panel(x-3, y-3, MW+6, MH+6);
    for (int j = 0; j < MH; j++) for (int i = 0; i < MW; i++) px_put(O, x+i, y+j, chart[j*MW+i]);
    int mx, my, ax, ay; Player *p = &pl[cur];
#define MP(a,b,c,d) map_point(&hole, MW, MH, chart_scale, a, b, c, d)
    if (mode == M_AIM && club != PUTTER) {
        MP(p->ball.x, p->ball.z, &mx, &my);
        float r = clubs[club].carry; MP(p->ball.x+sinf(aim)*r, p->ball.z+cosf(aim)*r, &ax, &ay);
        ax = (int)clampf(ax, 1, MW-2); ay = (int)clampf(ay, 1, MH-2);
        px_line(O, x+mx, y+my, x+ax, y+ay, RGB(255,255,255)); px_disc(O, x+ax, y+ay, 2, GOLD);
    }
    for (int i = 0; i < 4; i++) if (pl[i].kind && !pl[i].done) {
        V3 b = i == cur && mode == M_FLIGHT ? ball.p : pl[i].ball; MP(b.x, b.z, &mx, &my);
        if (mx > 2 && my > 2 && mx < MW-3 && my < MH-3) { px_disc(O, x+mx, y+my, 2.5f, INK); px_disc(O, x+mx, y+my, 1.5f, pl[i].shirt); }
    }
    MP(hole.pin.x, hole.pin.z, &mx, &my);
    px_line(O, x+mx, y+my, x+mx, y+my-9, RGB(255,255,255)); px_rect(O, x+mx+1, y+my-9, 5, 4, CORAL);
}
static void draw_scorecard(const char *head, const char *foot) {
    int n = last_hole-first_hole+1, x = 40, y = 70; char b[32];
    px_shade(O, 0, 0, RW, RH, INK, 110);
    panel(x-14, y-40, 588, 248);
    text(x, y-28, 2, GOLD, head);
    for (int half = 0; half*9 < n; half++) {
        int a = first_hole+half*9, e = a+8 < last_hole ? a+8 : last_hole, yy = y+half*92, sp = 0;
        px_rect(O, x-6, yy-3, 572, 13, RGB(52,66,90));
        text(x, yy, 1, SAND, "Hole");
        for (int i = a; i <= e; i++) { sprintf(b, "%d", i+1); center(x+118+(i-a)*40, yy, 1, i == nh ? GOLD : SAND, b); }
        center(x+500, yy, 1, SAND, half ? "In" : first_hole >= 9 ? "In" : "Out"); center(x+542, yy, 1, SAND, "Total");
        text(x, yy+15, 1, DIM, "Par");
        for (int i = a; i <= e; i++) { sprintf(b, "%d", course.hole[i].par); center(x+118+(i-a)*40, yy+15, 1, DIM, b); sp += course.hole[i].par; }
        sprintf(b, "%d", sp); center(x+500, yy+15, 1, DIM, b);
        int row = 0;
        for (int k = 0; k < 4; k++) if (pl[k].kind) {
            int ry = yy+29+row++*14, s = 0, o, t;
            px_rect(O, x-6, ry, 3, 8, pl[k].shirt); text(x, ry, 1, SAND, pl[k].name);
            for (int i = a; i <= e; i++) if (pl[k].score[i]) {
                int d = pl[k].score[i]-course.hole[i].par, cx = x+118+(i-a)*40; s += pl[k].score[i];
                sprintf(b, "%d", pl[k].score[i]);
                if (d < 0) px_disc(O, cx-1, ry+3, 6.5f, RGB(178,66,50)); else if (d > 0) px_rect(O, cx-7, ry-3, 13, 13, RGB(56,82,116));
                center(cx, ry, 1, RGB(255,255,255), b);
            }
            if (s) { sprintf(b, "%d", s); center(x+500, ry, 1, SAND, b); }
            t = total(&pl[k], &o); if (t && (e == last_hole)) { char q[12]; over_str(q, o); sprintf(b, "%d %s", t, q); center(x+542, ry, 1, GOLD, b); }
        }
    }
    text(x, y+192, 1, TEAL, foot);
}
static void draw_hud(void) {
    Player *p = &pl[cur]; char b[96];
    panel(6, 6, 178, 40);
    snprintf(b, sizeof b, "%d  %s", nh+1, hole.d.name); text(13, 12, 1, GOLD, b);
    snprintf(b, sizeof b, "Par %d   %.0f yd", hole.d.par, hole.d.length); text(13, 24, 1, SAND, b);
    int o; total(p, &o); char q[12]; over_str(q, o);
    snprintf(b, sizeof b, "%s  shot %d  (%s)", p->name, p->strokes+(mode == M_AIM || mode == M_SWING), q); px_rect(O, 13, 36, 5, 5, p->shirt); text(22, 35, 1, SAND, b);
    if (mode == M_AIM || mode == M_SWING) {
        panel(6, 312, 578, 42);
        int s = hole_surface(&hole, p->ball.x, p->ball.z);
        text(14, 320, 2, SAND, clubs[club].name);
        if (club == PUTTER) snprintf(b, sizeof b, "Full putt %.0f ft", putt_scale*3); else snprintf(b, sizeof b, "Carry %.0f yd", clubs[club].carry);
        text(14, 340, 1, DIM, b);
        if (pin_dist < 20) snprintf(b, sizeof b, "Pin %.1f ft", pin_dist*3); else snprintf(b, sizeof b, "Pin %.0f yd", pin_dist);
        text(196, 320, 1, GOLD, b);
        float dh = hole.pin.y-p->ball.y; int in = club == PUTTER ? (int)roundf(dh*36) : (int)roundf(dh*3);
        snprintf(b, sizeof b, "%s %d %s", in >= 0 ? "Up" : "Down", abs(in), club == PUTTER ? "in" : "ft"); text(196, 332, 1, DIM, b);
        text(290, 320, 1, SAND, surf_name[s]);
        float lf = lie_factor(s, club); if (lf < 1) snprintf(b, sizeof b, "Lie %.0f%%", lf*100); else strcpy(b, "Clean lie"); text(290, 332, 1, DIM, b);
        if (club != PUTTER) { snprintf(b, sizeof b, "%s", fabsf(shape) < 0.1f ? "Straight" : shape < 0 ? "Draw" : "Fade");
            text(376, 320, 1, SAND, b); px_rect(O, 376, 334, 50, 2, RGB(70,80,104)); px_rect(O, 399+(int)(shape*23), 331, 4, 8, CORAL); }
        draw_wind(456, 332);
        if (p->kind == P_HUMAN) text(518, 328, 1, TEAL, mode == M_AIM ? "H: help" : sw_phase == 1 ? "Power?" : "Strike!");
        draw_gauge();
    }
    if (mode == M_AIM && p->kind == P_CPU) center(RW/2, 60, 1, SAND, "Considering the shot...");
}
static const char *kindn[] = {"-", "Human", "Computer"};
static void draw_title(void) {
    for (int y = 0; y < RH; y++) px_shade(O, 0, y, RW, 1, INK, 40+(int)(fabsf(y-150.0f)*0.25f));
    center(RW/2, 26, 7, SAND, "SKERRY"); px_rect(O, RW/2-124, 84, 248, 2, CORAL);
    center(RW/2, 93, 1, GOLD, "ISLAND GOLF AT THE EDGE OF THE MAP");
    panel(170, 116, 300, 196);
    static const char *ln[] = {"Full round", "Front nine", "Back nine", "Single hole"}; static const char *wn[] = {"Calm", "Breezy", "Gale"};
    for (int i = 0; i < 10; i++) {
        char v[48] = ""; const char *l = ""; int y = 126+i*17;
        if (i < 4) { l = pl[i].name; strcpy(v, kindn[pl[i].kind]); px_rect(O, 184, y, 5, 7, pl[i].shirt); }
        else if (i == 4) { l = "Round"; strcpy(v, ln[opt_len]); }
        else if (i == 5) { l = "Hole"; if (opt_len == 3) snprintf(v, sizeof v, "%d %s", opt_start+1, course.hole[opt_start].name); else strcpy(v, "-"); }
        else if (i == 6) { l = "Wind"; strcpy(v, wn[opt_wind]); }
        else if (i == 7) { l = "Swing"; strcpy(v, opt_easy ? "Forgiving" : "Exacting"); }
        else if (i == 8) l = "Tee off"; else l = "Quit";
        int on = i == menu_row; if (on) px_shade(O, 174, y-4, 292, 15, CORAL, 150);
        text(196, y, 1, i >= 8 ? GOLD : SAND, l); if (v[0]) { text(300, y, 1, on ? RGB(255,255,255) : DIM, v); }
    }
    center(RW/2, 322, 1, SAND, "Up/Down choose   Left/Right change   Enter select");
    center(RW/2, 336, 1, DIM, course.name);
}
static void draw_help(void) {
    static const char *t[] = {
        "Space / click   start swing, set power, then strike", "Left / Right    aim (hold Shift for fine steps)", "Up / Down       change club",
        "Z / X           shape the shot: draw / fade", "Mouse click     on the view: aim at that point", "G               slope ticks on the green, pointing downhill",
        "P / M           turn to face the pin / show or hide the chart", "C               scorecard", "R               replay the last shot", "U               take the last shot again",
        "V               1990s colour dither", "S               sound on / off", "F11 / F12       full screen / save picture", "Esc             leave the round", "",
        "First press starts the water rising. Second press sets the", "power. Third press, as the marker drops to the red waterline,",
        "strikes the ball: early hooks it left, late slices it right."};
    px_shade(O, 0, 0, RW, RH, INK, 110); panel(120, 34, 400, 292); text(136, 46, 2, GOLD, "How to play");
    for (int i = 0; i < 18; i++) text(136, 72+i*13, 1, i > 14 ? TEAL : SAND, t[i]);
}
static void draw(void) {
    O = out.px;
    if (mode == M_TITLE) {
        float a = now_t*0.035f;
        cam.focal = 480; cam.horizon = 170; cam.p = v3(hole.pin.x-sinf(a)*62, hole.pin.y+13, hole.pin.z-cosf(a)*62); cam.yaw = a;
    }
    /* a still view only needs redrawing often enough to keep the sea moving */
    static Camera drawn; static float drawn_t = -1; static const Cell *drawn_hole;
    if (memcmp(&drawn, &cam, sizeof cam) || drawn_hole != hole.cell || now_t-drawn_t > 0.08f) {
        render_scene(&scene, &hole, &cam, now_t); drawn = cam; drawn_t = now_t; drawn_hole = hole.cell;
    }
    memcpy(&out, &scene, sizeof out);
    int golf = mode == M_AIM || mode == M_SWING || (mode == M_FLIGHT && (club == PUTTER || since() < 1.1f));
    draw_flag(&out, &hole, &cam, now_t, wind_s);
    if (show_grid && mode >= M_AIM && mode <= M_REST) draw_slopes(&out, &hole, &cam, pl[cur].ball);
    if (mode >= M_AIM && mode <= M_REPLAY && mode != M_CARD) {
        for (int i = 0; i < 4; i++) if (i != cur && pl[i].kind && !pl[i].done && pl[i].strokes && club != PUTTER) draw_ball(&out, &hole, &cam, pl[i].ball);
        V3 b = mode == M_FLIGHT ? ball.p : mode == M_REST ? ball.p : pl[cur].ball;
        if (mode == M_REPLAY) {
            int i = (int)(rep_t*60); if (i >= ntrack) i = ntrack-1; b = track[i];
            for (int k = i > 50 ? i-50 : 1; k < i; k++) draw_line3(&out, &cam, track[k-1], track[k], RGB(250,240,214));
        }
        if (mode == M_FLIGHT && club != PUTTER) for (int k = ntrack > 40 ? ntrack-40 : 1; k < ntrack; k++) draw_line3(&out, &cam, track[k-1], track[k], RGB(250,240,214));
        /* the golfer stands on the near side of the ball, so draw the ball last */
        if (golf) draw_golfer(&out, &hole, &cam, mode == M_FLIGHT ? before : pl[cur].ball, mode == M_FLIGHT ? shot.aim : aim, sw_pose, club, pl[cur].shirt);
        if (!(mode == M_REST && ball.state == B_WATER) && !(mode == M_REST && ball.state == B_HOLED)) draw_ball(&out, &hole, &cam, b);
        if (mode == M_AIM && pl[cur].kind == P_HUMAN) {
            /* aim marker at the club's carry distance (or a few feet ahead when putting) */
            float r = club == PUTTER ? fminf(pin_dist, putt_scale) : clubs[club].carry, x, y, d;
            V3 q = v3(b.x+sinf(aim)*r, 0, b.z+cosf(aim)*r); q.y = fmaxf(0, hole_height(&hole, q.x, q.z));
            if (project(&cam, q, &x, &y, &d)) { int X = (int)x, Y = (int)clampf(y, 60, RH-60); for (int i = 0; i < 6; i++) px_rect(O, X-i, Y-8-i, 2*i+1, 1, GOLD); }
        }
    }
    if (retro) retro_dither(&out);
    if (mode == M_TITLE) draw_title();
    else if (mode == M_INTRO) {
        char b[96]; panel(150, 268, 340, 62); snprintf(b, sizeof b, "%d  %s", nh+1, hole.d.name); center(RW/2, 277, 3, SAND, b);
        snprintf(b, sizeof b, "Par %d    %.0f yards", hole.d.par, hole.d.length); center(RW/2, 303, 1, GOLD, b); center(RW/2, 316, 1, DIM, "Space to continue");
        draw_chart(RW-MW-10, 10);
    } else if (mode == M_REPLAY) center(RW/2, 14, 2, (int)(now_t*2)&1 ? CORAL : SAND, "REPLAY");
    else if (mode != M_FINAL && mode != M_CARD) {
        draw_hud(); if (show_map && club != PUTTER && mode != M_SWING) draw_chart(mode == M_AIM ? 472 : RW-MW-10, 10);
        if (mode == M_REST) { panel(110, 292, 360, 56); center(290, 299, 2, ball.state == B_WATER ? CORAL : GOLD, msg); center(290, 319, 1, SAND, sub);
            center(290, 334, 1, DIM, pl[cur].kind == P_HUMAN ? "Space: continue   R: replay   U: take it again" : "Space: continue"); }
    }
    if (mode == M_CARD) draw_scorecard(nh == last_hole ? "Final card" : "Scorecard", nh == last_hole ? "Space: back to the clubhouse" : "Space: next hole");
    else if (show_card && mode != M_TITLE) draw_scorecard("Scorecard", "C: back to the hole");
    if (show_help) draw_help();
    if (quit_ask) { panel(200, 150, 240, 56); center(RW/2, 162, 1, GOLD, "Leave this round?"); center(RW/2, 182, 1, SAND, "Y: leave    N: keep playing"); }
}

/* ---- input ---- */
static void to_title(void) { mode = M_TITLE; hole_free(&hole); hole_build(&hole, &course.hole[2 < course.nholes ? 2 : 0]); quit_ask = show_card = 0; }
static void action(void) {
    int human = pl[cur].kind == P_HUMAN;
    if (mode == M_INTRO) next_turn();
    else if (mode == M_AIM && human) begin_swing();
    else if (mode == M_SWING && human) {
        if (sw_phase == 1 && sw_pos > 0.03f) { sw_power = sw_pos; sw_phase = 2; }
        else if (sw_phase == 2 && sw_pos < sw_power-0.05f) {
            float dead = opt_easy ? 0.035f : 0.018f, e = -sw_pos;      /* positive = late */
            if (sw_pos < 0.3f || sw_power < 0.3f) commit(fabsf(e) <= dead ? 0 : clampf((e > 0 ? e-dead : e+dead)/0.11f, -1, 1));
        }
    } else if (mode == M_REST) next_turn();
    else if (mode == M_REPLAY) { mode = rep_back; mode_t0 = now_t; }
    else if (mode == M_CARD) { if (nh == last_hole) to_title(); else { nh++; start_hole(); } }
}
static void menu_change(int d) {
    int r = menu_row;
    if (r < 4) pl[r].kind = (pl[r].kind+d+3)%3;
    else if (r == 4) opt_len = (opt_len+d+4)%4;
    else if (r == 5) { if (opt_len == 3) opt_start = (opt_start+d+course.nholes)%course.nholes; }
    else if (r == 6) opt_wind = (opt_wind+d+3)%3;
    else if (r == 7) opt_easy ^= 1;
}
static void menu_enter(void) { if (menu_row == 8) start_round(); else if (menu_row == 9) running = 0; else menu_change(1); }
static void save_picture(void) {
    char n[64]; snprintf(n, sizeof n, "skerry-%u.bmp", SDL_GetTicks());
    SDL_Surface *s = SDL_CreateRGBSurfaceFrom(out.px, RW, RH, 32, RW*4, 0xff0000, 0xff00, 0xff, 0);
    if (s) { SDL_SaveBMP(s, n); SDL_FreeSurface(s); printf("saved %s\n", n); }
}
static void key(SDL_Keycode k, int repeat, SDL_Window *win) {
    if (k == SDLK_F11 && !repeat) { SDL_SetWindowFullscreen(win, SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP); return; }
    if (k == SDLK_F12 && !repeat) { save_picture(); return; }
    if (quit_ask) { if (k == SDLK_y) to_title(); else if (k == SDLK_n || k == SDLK_ESCAPE) quit_ask = 0; return; }
    if (show_help) { if (!repeat) show_help = 0; return; }
    if (k == SDLK_h || k == SDLK_F1) { show_help = 1; return; }
    if (k == SDLK_v && !repeat) { retro ^= 1; return; }
    if (k == SDLK_s && !repeat) { mute ^= 1; audio_mute(mute); return; }
    if (mode == M_TITLE) {
        if (k == SDLK_UP) menu_row = (menu_row+9)%10; else if (k == SDLK_DOWN) menu_row = (menu_row+1)%10;
        else if (k == SDLK_LEFT) menu_change(-1); else if (k == SDLK_RIGHT) menu_change(1);
        else if ((k == SDLK_RETURN || k == SDLK_SPACE || k == SDLK_KP_ENTER) && !repeat) menu_enter();
        else if (k == SDLK_ESCAPE && !repeat) running = 0;
        return;
    }
    if (k == SDLK_c && !repeat) { show_card ^= 1; return; }
    if (show_card) { if (!repeat) show_card = 0; return; }
    if (k == SDLK_ESCAPE && !repeat) { quit_ask = 1; return; }
    if ((k == SDLK_SPACE || k == SDLK_RETURN) && !repeat) { action(); return; }
    if (k == SDLK_g && !repeat) show_grid ^= 1;
    if (k == SDLK_m && !repeat) show_map ^= 1;
    int human = pl[cur].kind == P_HUMAN;
    if (k == SDLK_r && !repeat && ntrack > 1 && mode == M_REST) { rep_back = mode; rep_t = 0; set_mode(M_REPLAY); }
    if (k == SDLK_u && !repeat && mode == M_REST && human && can_undo) {
        pl[cur].ball = before; pl[cur].strokes = before_strokes; pl[cur].done = 0; pl[cur].score[nh] = 0; can_undo = 0; setup_turn();
    }
    if (mode != M_AIM || !human) return;
    float st = SDL_GetModState() & KMOD_SHIFT ? 0.0015f : club == PUTTER ? 0.005f : 0.012f;
    int dc = k == SDLK_UP ? -1 : k == SDLK_DOWN ? 1 : 0;
    if (k == SDLK_LEFT) aim -= st;
    if (k == SDLK_RIGHT) aim += st;
    if (dc) { club = (club+dc+NCLUBS)%NCLUBS; putt_scale = putt_range(pin_dist); }
    if (k == SDLK_z) shape = clampf(shape-0.25f, -1, 1);
    if (k == SDLK_x) shape = clampf(shape+0.25f, -1, 1);
    if (k == SDLK_p) aim = atan2f(hole.pin.x-pl[cur].ball.x, hole.pin.z-pl[cur].ball.z);
    aim_camera();
}
static void click(int x, int y) {
    if (quit_ask) return;
    if (show_help || show_card) { show_help = show_card = 0; return; }
    if (mode == M_TITLE) { int r = (y-122)/17; if (x > 170 && x < 470 && y >= 122 && r < 10) { menu_row = r; menu_enter(); } return; }
    if (mode == M_AIM && pl[cur].kind == P_HUMAN && x < GX-12 && y < 312) {
        if (show_map && club != PUTTER && x > 466 && y < 220) return;            /* the chart covers this corner */
        aim += atanf((x-RW/2)/cam.focal); aim_camera(); return;
    }
    action();
}

int main(int argc, char **argv) {
    /* libgomp reads this only at load time; without it idle workers spin between frames */
    if (!getenv("OMP_WAIT_POLICY")) { setenv("OMP_WAIT_POLICY", "passive", 1); execv("/proc/self/exe", argv); }
    const char *file = NULL; char err[256]; int fs = 0, scale = 2; const char *shot_dir = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--fullscreen")) fs = 1;
        else if (!strcmp(argv[i], "--retro")) retro = 1;
        else if (!strcmp(argv[i], "--mute")) mute = 1;
        else if (!strcmp(argv[i], "--scale") && i+1 < argc) scale = (int)clampf(atoi(argv[++i]), 1, 6);
        else if (!strcmp(argv[i], "--course") && i+1 < argc) file = argv[++i];
        else if (!strcmp(argv[i], "--gallery") && i+1 < argc) shot_dir = argv[++i];
        else { printf("usage: %s [--fullscreen] [--scale 1..6] [--retro] [--mute] [--course FILE] [--gallery DIR]\n", argv[0]); return strcmp(argv[i], "--help") != 0; }
    }
    if (file ? !course_load(&course, file, err, sizeof err)
             : !course_load(&course, "courses/skerry.course", err, sizeof err) && !course_load(&course, DATADIR "/skerry.course", err, sizeof err)) {
        fprintf(stderr, "skerry: %s\n", err); return 1;
    }
    physics_init(); render_init(); to_title();
    if (shot_dir) {              /* render the tee and approach view of every hole, without opening a window */
        for (nh = 0; nh < course.nholes; nh++) {
            opt_len = 3; opt_start = first_hole = last_hole = nh; start_hole(); next_turn();
            for (int v = 0; v < 2; v++) {
                if (v) { int i = PATH_N*3/4; pl[0].ball = v3(hole.px[i], hole_height(&hole, hole.px[i], hole.pz[i]), hole.pz[i]); pl[0].strokes = 1; setup_turn(); }
                draw(); char n[300]; snprintf(n, sizeof n, "%s/hole%02d%c.ppm", shot_dir, nh+1, 'a'+v);
                FILE *f = fopen(n, "wb"); if (!f) { perror(n); return 1; }
                fprintf(f, "P6 %d %d 255\n", RW, RH); for (int i = 0; i < RW*RH; i++) { fputc(out.px[i]>>16, f); fputc(out.px[i]>>8, f); fputc(out.px[i], f); } fclose(f);
            }
        }
        return 0;
    }
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER)) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) { audio_init(); audio_mute(mute); }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
    SDL_Window *win = SDL_CreateWindow("Skerry", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, RW*scale, RH*scale, SDL_WINDOW_RESIZABLE | (fs ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0));
    SDL_Renderer *r = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_PRESENTVSYNC) : NULL;
    if (win && !r) r = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    SDL_Texture *t = r ? SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, RW, RH) : NULL;
    if (!t) { fprintf(stderr, "SDL: %s\n", SDL_GetError()); return 1; }
    SDL_RenderSetLogicalSize(r, RW, RH);
    rng = (unsigned)SDL_GetPerformanceCounter();
    Uint64 last = SDL_GetPerformanceCounter(), freq = SDL_GetPerformanceFrequency();
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) running = 0;
            else if (e.type == SDL_KEYDOWN) key(e.key.keysym.sym, e.key.repeat, win);
            else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) click(e.button.x, e.button.y);
        }
        Uint64 now = SDL_GetPerformanceCounter(); float dt = (float)(now-last)/freq; last = now;
        int m0 = mode; update(fminf(dt, 0.1f)); draw();
        if (m0 == M_AIM && mode == M_SWING) last = SDL_GetPerformanceCounter();   /* don't count the computer's thinking time */
        SDL_UpdateTexture(t, NULL, out.px, RW*4);
        SDL_SetRenderDrawColor(r, 0, 0, 0, 255); SDL_RenderClear(r); SDL_RenderCopy(r, t, NULL, NULL); SDL_RenderPresent(r);
        float spent = (float)(SDL_GetPerformanceCounter()-now)/freq; if (spent < 0.015f) SDL_Delay((Uint32)((0.0162f-spent)*1000));
    }
    audio_quit(); SDL_Quit(); return 0;
}

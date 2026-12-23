/* Skerry - an original golf game. Units are yards and seconds; x = right, y = up, z = up the hole. */
#ifndef GOLF_H
#define GOLF_H
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef struct { float x, y, z; } V3;
static inline V3 v3(float x, float y, float z) { V3 r = {x, y, z}; return r; }
static inline V3 vadd(V3 a, V3 b) { return v3(a.x+b.x, a.y+b.y, a.z+b.z); }
static inline V3 vsub(V3 a, V3 b) { return v3(a.x-b.x, a.y-b.y, a.z-b.z); }
static inline V3 vmul(V3 a, float s) { return v3(a.x*s, a.y*s, a.z*s); }
static inline float vdot(V3 a, V3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
static inline float vlen(V3 a) { return sqrtf(vdot(a, a)); }
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static inline float mixf(float a, float b, float t) { return a + (b-a)*t; }
static inline float sstep(float a, float b, float v) { v = clampf((v-a)/(b-a), 0, 1); return v*v*(3-2*v); }

/* ---- course ---- */
enum { S_TEE, S_GREEN, S_FRINGE, S_FAIRWAY, S_ROUGH, S_HEATH, S_SAND, S_WATER, S_COUNT };
extern const char *surf_name[S_COUNT];
enum { T_PINE, T_BIRCH, T_JUNIPER, T_STONE, T_KINDS };

typedef struct { float x, z, rx, rz, a; } Ell;
typedef struct { float x, y, z, h, r; int kind; } Tree;

#define MAX_HOLES 18
#define MAX_ROUTE 8
#define MAX_ELL 12
#define MAX_TREES 600
typedef struct {
    char name[32];
    int par, nroute, nbunk, npond, trees, seed;
    float rx[MAX_ROUTE], rz[MAX_ROUTE];
    float fw_from, fw_to, fw_width;
    Ell green, bunk[MAX_ELL], pond[MAX_ELL];
    float pinx, pinz;             /* offset from green centre */
    float island, relief;
    float length;                 /* measured along the route */
} HoleDef;

typedef struct { char name[48]; int nholes; HoleDef hole[MAX_HOLES]; } Course;

/* One terrain sample. The four shape fields are signed distances, positive inside. */
typedef struct { float h, light, fw, green, bunk, tee, tone, pad; } Cell;

#define PATH_N 96
typedef struct {
    HoleDef d;
    int gw, gh;
    float ox, oz;
    Cell *cell;
    Tree tree[MAX_TREES];
    int ntree;
    float px[PATH_N], pz[PATH_N];
    V3 tee, pin;
} Hole;

int   course_load(Course *c, const char *path, char *err, int errlen);
void  hole_build(Hole *h, const HoleDef *d);
void  hole_free(Hole *h);
Cell  hole_cell(const Hole *h, float x, float z);
float hole_height(const Hole *h, float x, float z);     /* raw: negative below water */
void  hole_grad(const Hole *h, float x, float z, float *gx, float *gz);
int   hole_surface(const Hole *h, float x, float z);
int   cell_surface(const Cell *c);
float noise2(float x, float y, int seed);
float fbm(float x, float y, int seed, int oct);
extern const V3 sun_dir;

/* ---- physics ---- */
enum { NCLUBS = 14, PUTTER = 13 };
typedef struct { const char *name; float carry, loft, lift, spin; } Club;
extern const Club clubs[NCLUBS];

typedef struct {
    int club;
    float power;       /* 0..1.1 */
    float aim;         /* radians clockwise from +z */
    float snap;        /* -1 early (hook) .. +1 late (slice) */
    float shape;       /* -1 draw .. +1 fade, chosen by the player */
    float putt_scale;  /* full-power putt length, yards */
    unsigned seed;
} Shot;

enum { B_STILL, B_FLY, B_ROLL, B_HOLED, B_WATER };
enum { EV_LAND = 1, EV_TREE = 2, EV_SPLASH = 4, EV_CUP = 8, EV_SAND = 16 };
typedef struct {
    V3 p, v, dry;      /* dry: last spot over dry land, used for penalty drops */
    int state, events;
    float t, spin, side, lift;
    float windx, windz;
    unsigned rng;
    int treehit;
} Ball;

void  physics_init(void);
float launch_speed(int club, float power);
float putt_range(float dist);
void  ball_launch(Ball *b, const Hole *h, V3 from, const Shot *s, float windx, float windz);
void  ball_step(Ball *b, const Hole *h);               /* advances STEP seconds */
int   ball_moving(const Ball *b);
V3    drop_spot(const Hole *h, const Ball *b);
float lie_factor(int surf, int club);
#define STEP (1.0f/240.0f)

/* ---- computer player / caddie ---- */
Shot  ai_shot(const Hole *h, V3 ball, float windx, float windz, unsigned *rng, float error);
int   caddie_club(const Hole *h, V3 ball);
float rnd(unsigned *s);                                /* 0..1 */

/* ---- renderer ---- */
#define RW 640
#define RH 360
typedef struct { V3 p; float yaw, focal, horizon; } Camera;
typedef struct { uint32_t px[RW*RH]; float z[RW*RH]; } Frame;
#define RGB(r,g,b) (0xff000000u | ((uint32_t)(r)<<16) | ((uint32_t)(g)<<8) | (uint32_t)(b))

void render_init(void);
void render_scene(Frame *f, const Hole *h, const Camera *c, float time);
int  project(const Camera *c, V3 p, float *sx, float *sy, float *depth);
void draw_ball(Frame *f, const Hole *h, const Camera *c, V3 p);
void draw_flag(Frame *f, const Hole *h, const Camera *c, float time, float wind);
void draw_slopes(Frame *f, const Hole *h, const Camera *c, V3 near);
void draw_golfer(Frame *f, const Hole *h, const Camera *c, V3 ball, float aim, float swing, int club, uint32_t shirt);
void draw_line3(Frame *f, const Camera *c, V3 a, V3 b, uint32_t col);
void render_map(uint32_t *out, int w, int h, const Hole *hole, float *scale);
void map_point(const Hole *hole, int w, int h, float scale, float x, float z, int *mx, int *my);
void retro_dither(Frame *f);

void px_put(uint32_t *b, int x, int y, uint32_t c);
void px_rect(uint32_t *b, int x, int y, int w, int h, uint32_t c);
void px_shade(uint32_t *b, int x, int y, int w, int h, uint32_t c, int alpha);
void px_line(uint32_t *b, int x0, int y0, int x1, int y1, uint32_t c);
void px_disc(uint32_t *b, float x, float y, float r, uint32_t c);
int  px_text(uint32_t *b, int x, int y, int scale, uint32_t c, const char *s);
int  text_w(int scale, const char *s);

/* ---- sound ---- */
enum { SND_DRIVE, SND_IRON, SND_PUTT, SND_LAND, SND_SPLASH, SND_CUP, SND_TREE, SND_CHEER, SND_COUNT };
void audio_init(void);
void audio_play(int id, float vol);
void audio_mute(int m);
void audio_quit(void);
#endif

/* Software renderer: a front-to-back height-field caster with exact per-pixel ray/terrain
 * intersection, plus z-tested billboards. No GPU and no image files: everything is generated. */
#include "golf.h"
#include <stdlib.h>
#include <string.h>

typedef struct { float r, g, b; } Col;
static inline Col col(float r, float g, float b) { return (Col){r, g, b}; }
static inline Col cmix(Col a, Col b, float t) { return col(mixf(a.r,b.r,t), mixf(a.g,b.g,t), mixf(a.b,b.b,t)); }
static inline Col cmul(Col a, float s) { return col(a.r*s, a.g*s, a.b*s); }
static inline uint32_t pack(Col c) { return RGB((int)clampf(c.r,0,255), (int)clampf(c.g,0,255), (int)clampf(c.b,0,255)); }

/* ---- sky panorama ---- */
#define SKW 2048
#define SKH 256
static uint32_t *sky;
static const Col haze = {236, 190, 158};
#define FAR 1100.0f

/* ---- tree sprites with mip levels ---- */
#define SPW 128
#define SPH 192
#define VARS 3
#define MIPS 6
static uint32_t *spr[T_KINDS][VARS][MIPS];
/* sprite covers width = aspect * height in the world */
static const float sp_aspect[T_KINDS] = {0.62f, 0.72f, 1.5f, 0.5f};

static void blob(uint32_t *s, unsigned *r, float cx, float cy, float rx, float ry, Col base, int n, float leaf) {
    /* scatter leaf dabs, shaded so the upper left catches the low sun */
    for (int i = 0; i < n; i++) {
        float a = rnd(r)*6.2832f, q = sqrtf(rnd(r)), x = cx+cosf(a)*q*rx, y = cy+sinf(a)*q*ry;
        float l = 0.72f - 0.38f*(x-cx)/rx - 0.42f*(y-cy)/ry + (rnd(r)-0.5f)*0.35f;
        l = clampf(l, 0.28f, 1.5f);
        uint32_t c = pack(cmix(cmul(base, l), col(255,206,120), fmaxf(0, l-0.95f)*0.55f));
        for (int v = (int)(y-leaf); v <= y+leaf; v++) for (int u = (int)(x-leaf); u <= x+leaf; u++)
            if (u >= 0 && v >= 0 && u < SPW && v < SPH && (u-x)*(u-x)+(v-y)*(v-y) <= leaf*leaf) s[v*SPW+u] = c;
    }
}
static void make_sprite(uint32_t *s, int kind, int var) {
    unsigned r = 991*kind + 37*var + 5;
    if (kind == T_PINE) {
        for (int y = 24; y < SPH; y++) { float w = 1.2f+3.2f*y/SPH; for (int x = -(int)w; x <= w; x++) s[y*SPW+64+x] = x < 0 ? RGB(150,98,66) : RGB(82,54,46); }
        int tiers = 9+var;
        for (int t = 0; t < tiers; t++) {
            float q = (t+0.6f)/tiers, y = 8+q*150, w = 7+q*(46+4*var)*(0.85f+0.3f*rnd(&r));
            blob(s, &r, 64+(rnd(&r)-0.5f)*7, y+6, w, 11+q*5, col(38,94,84), (int)(50+w*8), 1.7f);
        }
    } else if (kind == T_BIRCH) {
        for (int y = 40; y < SPH; y++) {
            float cx = 64+4*sinf(y*0.02f+var), w = 1.5f+2.2f*y/SPH;
            for (int x = -(int)w; x <= w; x++) s[y*SPW+(int)cx+x] = rnd(&r) < 0.13f ? RGB(60,52,58) : x < 1 ? RGB(236,220,204) : RGB(158,144,150);
        }
        for (int i = 0; i < 11; i++) {
            float a = rnd(&r)*6.28f, q = rnd(&r);
            blob(s, &r, 64+cosf(a)*q*36, 72+sinf(a)*q*50, 19+rnd(&r)*10, 17+rnd(&r)*9, var == 1 ? col(206,140,50) : col(168,152,58), 330, 1.8f);
        }
    } else if (kind == T_JUNIPER) {
        for (int i = 0; i < 9; i++)
            blob(s, &r, 22+rnd(&r)*84, 128+rnd(&r)*34, 17+rnd(&r)*9, 26+rnd(&r)*12, var == 1 ? col(150,84,116) : col(70,104,82), 420, 1.9f);
        for (int i = 0; i < 90; i++) { int x = 14+rnd(&r)*100, y = 96+rnd(&r)*84; if (s[y*SPW+x]) s[y*SPW+x] = s[y*SPW+x+1] = var == 1 ? RGB(236,160,190) : RGB(240,206,110); }
    } else {
        for (int y = 14; y < SPH; y++) {
            float q = (y-14)/178.0f, w = 26+14*q+4*sinf(y*0.09f+var*2), cx = 64+(1-q)*(var-1)*9;
            if (y < 26) w *= (y-13)/13.0f;
            for (int x = (int)(cx-w); x < cx+w; x++) {
                float n = fbm(x/11.0f, y/16.0f, 7+var, 4), l = 1.02f-0.5f*(x-cx)/w + n*0.8f;
                s[y*SPW+x] = n > 0.22f ? pack(cmul(col(192,160,76), l)) : pack(cmul(col(134,124,134), l));
            }
        }
    }
}

void render_init(void) {
    sky = malloc(4*SKW*SKH);
    for (int y = 0; y < SKH; y++) for (int x = 0; x < SKW; x++) {
        float e = 1-(y+0.5f)/SKH;                    /* 0 at the horizon, 1 at the top */
        float az = (float)x/SKW*6.2832f, sa = cosf(az-atan2f(sun_dir.x, sun_dir.z))*0.5f+0.5f;
        Col c = cmix(haze, col(246,160,118), sa*sstep(0.0f, 0.12f, e)*0.6f);
        c = cmix(c, col(166,132,164), sstep(0.06f, 0.42f, e));
        c = cmix(c, col(62,84,140), sstep(0.32f, 1.0f, e));
        float u = cosf(az), v = sinf(az), k = 1.6f/(e+0.16f);
        float n = fbm(u*k+40, v*k+40, 3, 5) + 0.35f*fbm(u*k*4+9, v*k*4, 8, 3);
        float m = sstep(0.02f, 0.34f, n)*sstep(0.03f, 0.2f, e);
        c = cmix(c, cmix(col(146,112,146), col(255,206,160), clampf(sa*0.75f+n*0.5f, 0, 1)), m*0.75f);
        /* far-off skerries */
        for (int l = 0; l < 2; l++) {
            float p = az*(l ? 7.0f : 4.0f)/6.2832f*3, h = 0;
            int per = l ? 21 : 12;
            for (int o = 0; o < 3; o++) { int mm = per<<o; float pp = p*(1<<o); int i0 = (int)pp; float f = pp-i0; f = f*f*(3-2*f);
                h += mixf(noise2(i0%mm+0.5f, 60+l*9+o, 4), noise2((i0+1)%mm+0.5f, 60+l*9+o, 4), f)/(1<<o); }
            float top = (l ? 0.045f : 0.085f)*fmaxf(0, h-(l ? 0.1f : 0.25f));
            if (e < top) c = l ? col(134,108,132) : col(182,142,152);
        }
        sky[y*SKW+x] = pack(c);
    }
    for (int k = 0; k < T_KINDS; k++) for (int v = 0; v < VARS; v++) {
        spr[k][v][0] = calloc(SPW*SPH, 4);
        make_sprite(spr[k][v][0], k, v);
        for (int m = 1; m < MIPS; m++) {
            int w = SPW>>m, h = SPH>>m;
            uint32_t *d = spr[k][v][m] = calloc(w*h, 4), *s = spr[k][v][m-1];
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
                int n = 0, r = 0, g = 0, b = 0;
                for (int q = 0; q < 4; q++) { uint32_t p = s[(y*2+(q>>1))*w*2+x*2+(q&1)]; if (p) { n++; r += p>>16&255; g += p>>8&255; b += p&255; } }
                if (n >= 2) d[y*w+x] = RGB(r/n, g/n, b/n);
            }
        }
    }
}

/* ---- ground shading. aa = size of a pixel on the ground, yards ---- */
static Col shade(const Cell *c, float x, float z, float t, float aa, float time, float graze) {
    float e = fmaxf(aa, 0.03f);
#define IN(d) clampf((d)/e+0.5f, 0, 1)
    Col g;
    float wet = 1-IN(c->h*3);
    if (wet < 1) {
        float fine = aa < 0.5f ? noise2(x*5, z*5, 1)*(1-aa*2) : 0, mid = aa < 3 ? noise2(x*0.9f, z*0.9f, 2)*(1-aa/3) : 0;
        g = cmix(col(134,92,96), col(152,122,74), clampf(0.5f+c->tone*1.6f, 0, 1));             /* heather and dry grass */
        g = cmul(g, 1+0.17f*fine+0.14f*mid);
        Col ro = cmul(col(116,126,66), 1+0.15f*fine+0.10f*mid+0.12f*c->tone);
        g = cmix(g, ro, fmaxf(sstep(-13, -9, c->fw), sstep(-13, -9, c->green)));
        if (c->fw > -1) {
            float st = sinf((x*0.8f+z*0.6f)*0.42f);
            Col fw = cmul(col(92,148,86), 1+0.045f*clampf(st*4, -1, 1)+0.05f*fine+0.05f*c->tone);
            g = cmix(g, fw, IN(c->fw));
        }
        if (c->tee > -1) g = cmix(g, cmul(col(98,160,96), 1+0.05f*(((int)floorf(x+1000))&1)), IN(c->tee));
        if (c->green > -3) {
            g = cmix(g, cmul(col(98,154,88), 1+0.04f*fine), IN(c->green+2));
            float ck = sinf(x*1.57f)*sinf(z*1.57f);
            g = cmix(g, cmul(col(122,184,112), 1+0.025f*clampf(ck*6, -1, 1)*(aa < 0.8f)+0.025f*fine), IN(c->green));
        }
        if (c->bunk > -1) g = cmix(g, cmul(col(62,56,68), 1+0.16f*fine+0.10f*sinf((z+0.4f*x+mid)*6)*(aa < 0.25f)), IN(c->bunk));
        float shore = 1-sstep(0.35f, 1.0f, c->h);
        g = cmix(g, cmul(col(104,92,98), 1+0.25f*mid), shore*0.9f);                               /* wet rock */
        g = col(g.r*c->light*1.06f, g.g*c->light*0.99f, g.b*(c->light*0.86f+0.10f));
    } else g = col(0,0,0);
    if (wet > 0) {
        float w = 0;
        if (aa < 4) w = (noise2(x*0.35f+time*0.35f, z*0.8f-time*0.3f, 4) + noise2(x*0.9f-time*0.5f, z*1.7f+time*0.45f, 6)*0.6f)*(1-aa/4);
        Col deep = cmix(col(44,116,124), col(30,68,96), sstep(0, 3, -c->h));
        Col s = cmix(deep, col(222,170,158), clampf(graze+w*0.13f, 0.05f, 0.9f));
        float foam = sstep(-0.55f, -0.1f, c->h+0.12f*w+0.06f*sinf(time*1.3f+x*0.15f));
        s = cmix(s, col(248,232,220), foam*0.75f);
        g = cmix(g, s, wet);
    }
#undef IN
    return cmix(g, haze, 0.62f*sstep(120, FAR, t)+0.20f*sstep(700, FAR, t));
}

int project(const Camera *c, V3 p, float *sx, float *sy, float *depth) {
    float dx = p.x-c->p.x, dz = p.z-c->p.z, s = sinf(c->yaw), k = cosf(c->yaw);
    float t = dx*s+dz*k, r = dx*k-dz*s;
    if (t < 0.2f) return 0;
    *sx = RW/2+r*c->focal/t; *sy = c->horizon-(p.y-c->p.y)*c->focal/t; *depth = t;
    return 1;
}

static void trees(Frame *f, const Hole *h, const Camera *c) {
    /* z-buffered, so order does not matter */
    for (int i = 0; i < h->ntree; i++) {
        const Tree *t = &h->tree[i];
        float sx, sy, d;
        if (!project(c, v3(t->x, t->y, t->z), &sx, &sy, &d) || d < 1.2f) continue;
        float H = t->h*c->focal/d, W = H*sp_aspect[t->kind];
        if (sx+W/2 < 0 || sx-W/2 > RW || H < 1) continue;
        int m = 0; while (m < MIPS-1 && (SPH>>(m+1)) > H) m++;
        const uint32_t *s = spr[t->kind][i%VARS][m];
        int w = SPW>>m, hh = SPH>>m;
        float fog = 0.62f*sstep(120, FAR, d);
        int x0 = (int)fmaxf(0, sx-W/2), x1 = (int)fminf(RW-1, sx+W/2), y0 = (int)fmaxf(0, sy-H), y1 = (int)fminf(RH-1, sy);
        for (int y = y0; y <= y1; y++) {
            int v = (int)((y+0.5f-(sy-H))/H*hh); if (v < 0 || v >= hh) continue;
            for (int x = x0; x <= x1; x++) {
                int u = (int)((x+0.5f-(sx-W/2))/W*w); if (u < 0 || u >= w) continue;
                uint32_t p = s[v*w+u];
                if (!p || f->z[y*RW+x] < d-0.3f) continue;
                f->z[y*RW+x] = d;
                f->px[y*RW+x] = fog < 0.01f ? p : pack(cmix(col(p>>16&255, p>>8&255, p&255), haze, fog));
            }
        }
    }
}

void render_scene(Frame *f, const Hole *h, const Camera *c, float time) {
    float s = sinf(c->yaw), k = cosf(c->yaw), hor = c->horizon, F = c->focal;
    #pragma omp parallel for schedule(dynamic, 16)
    for (int sx = 0; sx < RW; sx++) {
        float r = (sx+0.5f-RW/2)/F, dx = s+k*r, dz = k-s*r, sec = sqrtf(1+r*r);
        int ymin = RH;                               /* rows below this are already filled */
        float t0 = 0.3f, h0 = fmaxf(hole_height(h, c->p.x+dx*t0, c->p.z+dz*t0), 0);
        while (t0 < FAR && ymin > 0) {
            float t1 = t0 + fmaxf(0.12f, t0*0.011f);
            float h1 = fmaxf(hole_height(h, c->p.x+dx*t1, c->p.z+dz*t1), 0);
            float top = hor-(h1-c->p.y)*F/t1;
            int y1 = (int)ceilf(top-0.5f); if (y1 < 0) y1 = 0;
            for (int y = ymin-1; y >= y1; y--) {
                float sl = (hor-(y+0.5f))/F;         /* ray: height = cam + sl*t */
                float m = (h1-h0)/(t1-t0), den = sl-m;
                float t = fabsf(den) > 1e-6f ? (h0-m*t0-c->p.y)/den : t1;
                t = clampf(t, t0, t1);
                float x = c->p.x+dx*t, z = c->p.z+dz*t;
                Cell q = hole_cell(h, x, z);
                /* the pixel footprint stretches along the ground at grazing angles */
                float aa = t/F*(1+0.25f*fminf(8, 1/fmaxf(0.05f, fabsf(sl))));
                f->px[y*RW+sx] = pack(shade(&q, x, z, t, aa, time, 1-fminf(1, fabsf(sl)*3.2f)));
                f->z[y*RW+sx] = t;
            }
            if (y1 < ymin) ymin = y1;
            t0 = t1; h0 = h1;
        }
        float az = c->yaw+atanf(r); az -= floorf(az/6.2832f)*6.2832f;
        int u = (int)(az/6.2832f*SKW)&(SKW-1);
        for (int y = 0; y < ymin; y++) {
            float e = (hor-y)/(F*sec)/0.62f;
            int v = (int)((1-clampf(e, 0, 0.999f))*SKH);
            f->px[y*RW+sx] = y > hor ? pack(cmix(col(120,130,146), haze, 0.8f)) : sky[(v > SKH-1 ? SKH-1 : v)*SKW+u];
            f->z[y*RW+sx] = 1e9f;
        }
    }
    trees(f, h, c);
}

/* z-tested dot used by the ball, flag and overlays */
static void zput(Frame *f, int x, int y, float d, uint32_t c) {
    if (x >= 0 && y >= 0 && x < RW && y < RH && f->z[y*RW+x] >= d) f->px[y*RW+x] = c;
}
static uint32_t darken(uint32_t p, float k) { return RGB((p>>16&255)*k, (p>>8&255)*k, (p&255)*k); }

void draw_ball(Frame *f, const Hole *h, const Camera *c, V3 p) {
    float x, y, d, g = fmaxf(hole_height(h, p.x, p.z), 0);
    /* a drop shadow directly beneath makes height readable */
    if (project(c, v3(p.x, g, p.z), &x, &y, &d)) {
        float r = clampf(0.03f*c->focal/d, 1.0f, 5), ox = p.y-g < 0.05f ? r*0.7f : 0;
        for (int v = -3; v <= 3; v++) for (int u = -7; u <= 7; u++)
            if ((u-ox)*(u-ox)/(r*r*1.9f)+v*v/(r*r*0.45f+0.3f) <= 1) {
                int X = (int)x+u, Y = (int)y+v;
                if (X >= 0 && Y >= 0 && X < RW && Y < RH && f->z[Y*RW+X] >= d-0.6f) f->px[Y*RW+X] = darken(f->px[Y*RW+X], 0.5f);
            }
    }
    if (!project(c, vadd(p, v3(0, 0.024f, 0)), &x, &y, &d)) return;
    float r = clampf(0.026f*c->focal/d, 1.1f, 9);
    for (int v = -10; v <= 10; v++) for (int u = -10; u <= 10; u++) if (u*u+v*v <= r*r) {
        float l = clampf(1.0f-0.22f*(u+v)/r, 0.6f, 1);
        zput(f, (int)x+u, (int)(y-0.5f)+v, d-1.0f, RGB(255*l, 252*l, 240*l));
    }
}
void draw_line3(Frame *f, const Camera *c, V3 a, V3 b, uint32_t cl) {
    float x0, y0, d0, x1, y1, d1;
    if (!project(c, a, &x0, &y0, &d0) || !project(c, b, &x1, &y1, &d1)) return;
    int n = (int)fmaxf(fabsf(x1-x0), fabsf(y1-y0))+1; if (n > 2000) return;
    for (int i = 0; i <= n; i++) { float t = (float)i/n; zput(f, (int)mixf(x0,x1,t), (int)mixf(y0,y1,t), mixf(d0,d1,t)*0.985f-0.05f, cl); }
}
void draw_flag(Frame *f, const Hole *h, const Camera *c, float time, float wind) {
    V3 p = h->pin; float x, y, d, x1, y1, d1;
    if (!project(c, p, &x, &y, &d) || !project(c, vadd(p, v3(0, 2.4f, 0)), &x1, &y1, &d1)) return;
    float s = c->focal/d;
    for (int v = -4; v <= 4; v++) for (int u = -12; u <= 12; u++) {        /* cup */
        float rx = fmaxf(0.075f*s, 0.6f), ry = fmaxf(rx*clampf((c->p.y-p.y)/d, 0.1f, 1), 0.5f);
        if (u*u/(rx*rx)+v*v/(ry*ry) <= 1) zput(f, (int)x+u, (int)y+v, d-0.4f, RGB(28,24,32));
    }
    int w = s > 60 ? 2 : 1;
    for (int yy = (int)y1; yy < (int)y; yy++) for (int u = 0; u < w; u++) zput(f, (int)x+u, yy, d-0.05f, ((yy-(int)y1)*5/((int)(y-y1)+1))&1 ? RGB(226,92,58) : RGB(250,240,224));
    /* swallow-tailed pennant */
    float L = fmaxf(1.0f*s, 4), H = fmaxf(0.55f*s, 3), dir = sinf(c->yaw) > 0.7f ? -1 : 1;
    for (int u = 0; u < (int)L; u++) {
        float q = u/L, wv = sinf(q*6-time*(3+wind*0.5f))*H*0.14f*q;
        float cut = q > 0.65f ? (q-0.65f)/0.35f*0.5f : 0;
        for (int v = 0; v < (int)H; v++) { float m = fabsf(v/H-0.5f); if (m < cut*0.9f) continue;
            zput(f, (int)(x+w+dir*u), (int)(y1+v+wv), d-0.05f, m < 0.14f ? RGB(250,226,150) : RGB(214,66,52)); }
    }
}
void draw_slopes(Frame *f, const Hole *h, const Camera *c, V3 near) {
    int R = 16;
    for (int j = -R; j <= R; j++) for (int i = -R; i <= R; i++) {
        float x = floorf((near.x+h->pin.x)/2)+i, z = floorf((near.z+h->pin.z)/2)+j, gx, gz;
        Cell q = hole_cell(h, x, z);
        if (q.green < 0.2f) continue;
        hole_grad(h, x, z, &gx, &gz);
        float s = hypotf(gx, gz), k = clampf(s*16, 0.12f, 0.8f)/fmaxf(s, 1e-4f);
        /* each tick starts at a white dot and points downhill; colour shows steepness */
        uint32_t cl = s < 0.012f ? RGB(120,220,230) : s < 0.028f ? RGB(250,226,110) : RGB(244,110,70);
        float ex = x-gx*k, ez = z-gz*k, X, Y, D;
        draw_line3(f, c, v3(x, q.h+0.02f, z), v3(ex, hole_height(h, ex, ez)+0.02f, ez), cl);
        if (project(c, v3(x, q.h+0.02f, z), &X, &Y, &D)) zput(f, (int)X, (int)Y, D-0.4f, RGB(255,255,255));
    }
}

/* ---- overhead chart: north is the direction from tee to green ---- */
static void map_axes(const Hole *h, float *s, float *c) {
    float a = atan2f(h->pin.x-h->tee.x, h->pin.z-h->tee.z); *s = sinf(a); *c = cosf(a);
}
void map_point(const Hole *h, int w, int H, float scale, float x, float z, int *mx, int *my) {
    float s, c; map_axes(h, &s, &c);
    x -= (h->tee.x+h->pin.x)/2; z -= (h->tee.z+h->pin.z)/2;
    *mx = (int)(w/2+(x*c-z*s)*scale); *my = (int)(H/2-(x*s+z*c)*scale);
}
void render_map(uint32_t *out, int w, int H, const Hole *h, float *scale) {
    float s, c; map_axes(h, &s, &c);
    float len = hypotf(h->pin.x-h->tee.x, h->pin.z-h->tee.z);
    *scale = fminf(H/(len+90), w/170.0f);
    #pragma omp parallel for
    for (int y = 0; y < H; y++) for (int x = 0; x < w; x++) {
        float r = (x+0.5f-w/2)/(*scale), u = -(y+0.5f-H/2)/(*scale);
        float X = (h->tee.x+h->pin.x)/2+r*c+u*s, Z = (h->tee.z+h->pin.z)/2-r*s+u*c;
        Cell q = hole_cell(h, X, Z);
        out[y*w+x] = pack(shade(&q, X, Z, 0, 0.8f/(*scale), 0, 0.12f));
    }
    for (int i = 0; i < h->ntree; i++) {
        int x, y; const Tree *t = &h->tree[i]; map_point(h, w, H, *scale, t->x, t->z, &x, &y);
        static const uint32_t tc[] = {RGB(30,78,72), RGB(168,130,48), RGB(94,82,84), RGB(180,170,176)};
        int R = t->h > 4 ? 2 : 1;
        for (int v = -R; v <= R; v++) for (int u = -R; u <= R; u++) if (u*u+v*v <= R*R && x+u >= 0 && y+v >= 0 && x+u < w && y+v < H)
            out[(y+v)*w+x+u] = u+v < 0 ? tc[t->kind] : darken(tc[t->kind], 0.75f);
    }
}

/* Optional look: ordered dither down to a 6x7x6 colour cube. */
void retro_dither(Frame *f) {
    static const int B[16] = {0,8,2,10, 12,4,14,6, 3,11,1,9, 15,7,13,5};
    #pragma omp parallel for
    for (int y = 0; y < RH; y++) for (int x = 0; x < RW; x++) {
        uint32_t p = f->px[y*RW+x]; float d = (B[(y&3)*4+(x&3)]+0.5f)/16;
        int r = (int)((p>>16&255)/255.0f*5+d), g = (int)((p>>8&255)/255.0f*6+d), b = (int)((p&255)/255.0f*5+d);
        f->px[y*RW+x] = RGB(r*51, g*255/6, b*51);
    }
}

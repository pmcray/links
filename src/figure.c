/* The golfer: a jointed figure posed from the swing angle and drawn as shaded capsules. */
#include "golf.h"

typedef struct { Frame *f; const Camera *c; V3 o, fx, fz; } Ctx;   /* fx: ball-ward, fz: target-ward */

static V3 W(const Ctx *k, V3 p) { return vadd(k->o, vadd(vadd(vmul(k->fx, p.x), vmul(k->fz, p.z)), v3(0, p.y, 0))); }

static void capsule(const Ctx *k, V3 a, V3 b, float ra, float rb, uint32_t col) {
    float x0, y0, d0, x1, y1, d1;
    if (!project(k->c, W(k, a), &x0, &y0, &d0) || !project(k->c, W(k, b), &x1, &y1, &d1)) return;
    float r0 = fmaxf(ra*k->c->focal/d0, 0.6f), r1 = fmaxf(rb*k->c->focal/d1, 0.6f), m = fmaxf(r0, r1)+1;
    int xa = (int)fmaxf(0, fminf(x0,x1)-m), xb = (int)fminf(RW-1, fmaxf(x0,x1)+m);
    int ya = (int)fmaxf(0, fminf(y0,y1)-m), yb = (int)fminf(RH-1, fmaxf(y0,y1)+m);
    float dx = x1-x0, dy = y1-y0, l = dx*dx+dy*dy;
    for (int y = ya; y <= yb; y++) for (int x = xa; x <= xb; x++) {
        float px = x+0.5f-x0, py = y+0.5f-y0, t = l > 0 ? clampf((px*dx+py*dy)/l, 0, 1) : 0;
        float ex = px-dx*t, ey = py-dy*t, r = mixf(r0, r1, t), q = (ex*ex+ey*ey)/(r*r);
        if (q > 1) continue;
        float nz = sqrtf(1-q), d = mixf(d0, d1, t)-nz*mixf(ra, rb, t);
        if (k->f->z[y*RW+x] < d) continue;
        /* light from the upper left with a warm rim, like the rest of the scene */
        float li = clampf(0.60f+0.42f*(-ex/r*0.75f-ey/r*0.6f)+0.12f*nz, 0.34f, 1.12f);
        k->f->z[y*RW+x] = d;
        k->f->px[y*RW+x] = RGB(fminf(255, (col>>16&255)*li*1.04f), fminf(255, (col>>8&255)*li), fminf(255, (col&255)*(li*0.9f+0.08f)));
    }
}
static V3 elbow(V3 a, V3 b, float len, V3 hint) {
    V3 m = vmul(vadd(a, b), 0.5f), d = vsub(b, a); float l = vlen(d), h2 = len*len-l*l/4;
    if (h2 <= 0 || l < 1e-3f) return m;
    d = vmul(d, 1/l); hint = vsub(hint, vmul(d, vdot(hint, d)));
    float hl = vlen(hint); return hl < 1e-3f ? m : vadd(m, vmul(hint, sqrtf(h2)/hl));
}

/* swing: 0 at address, down to -1 at the top of the backswing, 0 at impact, +1 at the finish */
void draw_golfer(Frame *f, const Hole *h, const Camera *c, V3 ball, float aim, float sw, int club, uint32_t shirt) {
    float reach = club == PUTTER ? 0.52f : club <= 2 ? 0.98f : 0.80f;     /* feet to ball */
    Ctx k = {f, c, ball, v3(cosf(aim), 0, -sinf(aim)), v3(sinf(aim), 0, cosf(aim))};
    k.o = vsub(k.o, vmul(k.fx, reach)); k.o.y = hole_height(h, k.o.x, k.o.z);
    float by = ball.y-k.o.y+0.03f;
    int putt = club == PUTTER;
    float back = fmaxf(0, -sw), fin = fmaxf(0, sw), amp = putt ? 0.22f : 1;

    /* contact shadow under the feet */
    for (int j = -28; j <= 28; j++) for (int i = -20; i <= 28; i++) {
        V3 p = W(&k, v3(i*0.025f, 0, j*0.025f)); float x, y, d;
        if (i*i/576.0f+j*j/784.0f < 1 && project(c, p, &x, &y, &d))
            for (int v = 0; v < 3; v++) for (int u = 0; u < 5; u++) { int X = (int)x+u, Y = (int)y+v-1;
                if (X >= 0 && Y >= 0 && X < RW && Y < RH && f->z[Y*RW+X] < 1e8f && f->z[Y*RW+X] > 0) { uint32_t *q = &f->px[Y*RW+X];
                    f->z[Y*RW+X] = -f->z[Y*RW+X]; *q = RGB((*q>>16&255)*0.62f, (*q>>8&255)*0.62f, (*q&255)*0.66f); } }
    }
    for (int i = 0; i < RW*RH; i++) f->z[i] = fabsf(f->z[i]);

    const uint32_t trouser = RGB(58,62,88), skin = RGB(214,158,122), shoe = RGB(236,226,210), cap = RGB(206,72,56), belt = RGB(40,34,40);
    float twist = (-back*1.35f+fin*1.5f)*amp, hips = (-back*0.6f+fin*1.35f)*amp, shift = (fin*0.13f-back*0.05f)*amp;
    float st = putt ? 0.17f : 0.27f;
    V3 pel = v3(-0.07f, 0.98f, shift), neck = v3(putt ? 0.27f : 0.17f-0.13f*fin, 1.53f+0.05f*fin, -0.03f+shift*0.7f);
    V3 hd = v3(neck.x+0.11f, neck.y+0.17f, neck.z);
    /* legs; the trailing heel lifts in the finish */
    for (int s = -1; s <= 1; s += 2) {
        V3 hip = vadd(pel, v3(sinf(hips)*-0.13f*s, 0, cosf(hips)*0.13f*s));
        V3 ank = v3(-0.03f, s < 0 ? 0.09f+0.17f*fin*amp : 0.09f, s*st+(s < 0 ? 0.05f*fin*amp : 0));
        V3 kn = elbow(hip, ank, 0.475f, v3(1, 0, s < 0 ? fin*1.4f*amp : -back*0.7f*amp));
        capsule(&k, hip, kn, 0.115f, 0.080f, trouser); capsule(&k, kn, ank, 0.080f, 0.058f, trouser);
        V3 toe = s < 0 ? v3(0.17f, 0.05f, ank.z+0.10f*fin*amp) : v3(0.20f, 0.05f, ank.z+0.05f);
        capsule(&k, v3(ank.x-0.03f, ank.y-0.03f, ank.z), toe, 0.055f, 0.045f, shoe);
    }
    /* torso */
    V3 chest = vadd(vmul(pel, 0.35f), vmul(neck, 0.65f));
    V3 sh[2];
    for (int s = 0; s < 2; s++) { float q = s ? 0.21f : -0.21f;
        sh[s] = vadd(neck, v3(-sinf(twist)*q, -0.08f-(s ? 1 : -1)*0.05f*back*amp, cosf(twist)*q));
        V3 hp = vadd(pel, v3(-sinf(hips)*q*0.55f, 0, cosf(hips)*q*0.55f));
        capsule(&k, hp, sh[s], 0.12f, 0.085f, shirt);
    }
    capsule(&k, pel, chest, 0.150f, 0.165f, shirt);
    capsule(&k, sh[0], sh[1], 0.085f, 0.085f, shirt);
    capsule(&k, v3(pel.x, pel.y-0.02f, pel.z-0.08f), v3(pel.x, pel.y-0.02f, pel.z+0.08f), 0.125f, 0.125f, belt);
    /* hands travel round the swing plane through the neck and the ball */
    V3 tgt = v3(reach-0.03f, by, 0), u = vsub(tgt, neck); float total = vlen(u); u = vmul(u, 1/total);
    float arm = 0.70f, th = (putt ? sw*0.42f : sw < 0 ? -back*2.25f : fin*2.55f);
    float wrist = putt ? 0 : sw < 0 ? -1.75f*sstep(0.1f, 1, back) : 1.95f*sstep(0.12f, 1, fin);
#define DIR(a) vadd(vmul(u, cosf(a)), v3(0, 0, sinf(a)))
    float fold = 1-0.30f*fin*amp-0.10f*back*amp;
    V3 hand = vadd(neck, vmul(DIR(th), arm*fold)); if (!putt) hand.x += 0.10f*back;
    V3 cd = DIR(th+wrist), head = vadd(hand, vmul(cd, total-arm));
    capsule(&k, hand, head, 0.012f, 0.008f, RGB(206,206,214));
    capsule(&k, vadd(hand, vmul(cd, -0.10f)), vadd(hand, vmul(cd, 0.16f)), 0.019f, 0.016f, RGB(40,36,44));
    V3 face = vadd(head, vmul(k.fx.x == 0 ? v3(1,0,0) : v3(1,0,0), club <= 2 ? 0.09f : 0.07f));
    capsule(&k, head, face, club <= 2 ? 0.045f : 0.022f, club <= 2 ? 0.055f : 0.030f, club <= 2 ? RGB(120,44,44) : RGB(176,176,186));
    for (int s = 0; s < 2; s++) {
        V3 e = elbow(sh[s], hand, 0.36f, v3(-0.15f, -1, s ? 0.25f : -0.35f));
        capsule(&k, sh[s], e, 0.066f, 0.052f, shirt); capsule(&k, e, hand, 0.046f, 0.036f, skin);
    }
    capsule(&k, hand, vadd(hand, vmul(cd, 0.07f)), 0.050f, 0.046f, RGB(240,234,224));
    /* head and cap; the head turns to watch the ball after impact */
    capsule(&k, neck, hd, 0.055f, 0.055f, skin);
    capsule(&k, hd, vadd(hd, v3(0.02f, 0.05f, 0)), 0.105f, 0.108f, skin);
    capsule(&k, vadd(hd, v3(-0.035f, 0.03f, 0)), vadd(hd, v3(-0.03f, 0.06f, 0)), 0.108f, 0.110f, RGB(94,58,40));
    capsule(&k, vadd(hd, v3(-0.01f, 0.10f, 0)), vadd(hd, v3(0.0f, 0.12f, 0)), 0.112f, 0.106f, cap);
    float ha = fin*1.2f; V3 br = v3(cosf(ha), putt || fin < 0.3f ? -0.45f : 0, sinf(ha));
    capsule(&k, vadd(hd, vadd(v3(0, 0.09f, 0), vmul(br, 0.09f))), vadd(hd, vadd(v3(0, 0.09f, 0), vmul(br, 0.19f))), 0.055f, 0.035f, cap);
}

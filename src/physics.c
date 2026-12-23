/* Ball flight (drag, lift, wind), bounce and roll. Club speeds are solved so each carries its stated distance. */
#include "golf.h"

#define G 10.73f
#define DRAG 0.00437f
#define CUP_R 0.075f

const Club clubs[NCLUBS] = {
    /* name        carry loft  lift     spin */
    {"Driver",      245, 11.5f, .0026f, 0.10f}, {"3 wood",  225, 12.5f, .0028f, 0.15f}, {"5 wood", 208, 14, .0030f, 0.20f},
    {"3 iron",      196, 14,    .0031f, 0.25f}, {"4 iron",  185, 15,    .0032f, 0.30f}, {"5 iron", 174, 16.5f, .0033f, 0.36f},
    {"6 iron",      162, 18,    .0034f, 0.43f}, {"7 iron",  150, 20,    .0035f, 0.50f}, {"8 iron", 138, 22.5f, .0036f, 0.58f},
    {"9 iron",      125, 25.5f, .0036f, 0.66f}, {"Pitching wedge", 111, 29, .0036f, 0.76f},
    {"Sand wedge",   85, 36,    .0034f, 0.88f}, {"Lob wedge", 62, 46,   .0030f, 1.00f},
    {"Putter",       40, 0, 0, 0},
};
static float vfull[NCLUBS];

float rnd(unsigned *s) {
    *s = *s*1664525u + 1013904223u;
    uint32_t x = *s; x = (x ^ (x>>15))*2654435761u; x ^= x>>13;
    return (x & 0xffffff)/16777216.0f;
}

/* acceleration in flight; side tilts the lift vector (radians, + = right) */
static V3 accel(V3 v, float lift, float side, float wx, float wz) {
    V3 r = v3(v.x-wx, v.y, v.z-wz);
    float s = vlen(r), hs = hypotf(r.x, r.z);
    V3 a = v3(0, -G, 0);
    if (s < 0.01f) return a;
    a = vadd(a, vmul(r, -DRAG*s));
    if (hs > 0.01f && lift > 0) {
        float fx = r.x/hs, fz = r.z/hs, c = cosf(side), sn = sinf(side), k = lift*s;
        V3 up = v3(-fx*r.y, hs, -fz*r.y), right = v3(fz*s, 0, -fx*s);
        a = vadd(a, vadd(vmul(up, k*c), vmul(right, k*sn)));
    }
    return a;
}
static float flat_carry(int club, float speed) {
    float a = clubs[club].loft*(float)M_PI/180, dt = 1/60.0f, lift = clubs[club].lift;
    V3 p = {0,0,0}, v = v3(0, speed*sinf(a), speed*cosf(a));
    for (int i = 0; i < 1200; i++) {
        V3 k = accel(v, lift, 0, 0, 0), m = vadd(v, vmul(k, dt/2));
        k = accel(m, lift, 0, 0, 0);
        p = vadd(p, vmul(m, dt)); v = vadd(v, vmul(k, dt)); lift *= 1-0.05f*dt;
        if (p.y <= 0) break;
    }
    return p.z;
}
static float solve(int club, float carry) {
    float lo = 0, hi = 140;
    for (int i = 0; i < 22; i++) { float m = (lo+hi)/2; if (flat_carry(club, m) < carry) lo = m; else hi = m; }
    return (lo+hi)/2;
}
void physics_init(void) { for (int i = 0; i < PUTTER; i++) vfull[i] = solve(i, clubs[i].carry); }
float launch_speed(int club, float power) {
    if (power == 1) return vfull[club];
    return solve(club, clubs[club].carry*clampf(power, 0.02f, 1.15f));
}

/* rolling deceleration (yd/s^2), bounce, grip per surface */
static const float decel[S_COUNT]  = {2.4f, 0.62f, 1.6f, 3.0f, 5.5f, 9.5f, 22, 30};
static const float bounce[S_COUNT] = {.38f, .34f, .32f, .38f, .22f, .14f, .02f, 0};
static const float keep[S_COUNT]   = {.66f, .62f, .60f, .66f, .50f, .36f, .10f, 0};

float putt_range(float d) {
    static const float r[] = {3, 6, 12, 20, 35, 60};
    for (int i = 0; i < 5; i++) if (d*1.25f < r[i]) return r[i];
    return r[5];
}
float lie_factor(int s, int club) {
    if (club == PUTTER) return 1;
    int wedge = club >= 10;
    if (s == S_ROUGH) return wedge ? 0.95f : 0.90f;
    if (s == S_HEATH) return wedge ? 0.86f : 0.70f;
    if (s == S_SAND)  return wedge ? 0.88f : club <= 2 ? 0.45f : 0.68f;
    return 1;
}

void ball_launch(Ball *b, const Hole *h, V3 from, const Shot *s, float wx, float wz) {
    *b = (Ball){0};
    b->p = b->dry = from; b->windx = wx; b->windz = wz; b->rng = s->seed;
    if (s->club == PUTTER) {
        float v = sqrtf(2*decel[S_GREEN]*fmaxf(0.02f, s->power*s->putt_scale)), a = s->aim + s->snap*0.045f;
        b->v = v3(sinf(a)*v, 0, cosf(a)*v);
        b->state = B_ROLL;
        return;
    }
    int surf = hole_surface(h, from.x, from.z);
    float lf = lie_factor(surf, s->club);
    if (lf < 1) lf *= 1 + (rnd(&b->rng)-0.5f)*0.14f;
    const Club *c = &clubs[s->club];
    float v = launch_speed(s->club, s->power*lf*(1-0.06f*fabsf(s->snap)));
    /* a mistimed snap starts slightly off line and then curves further the same way */
    float over = fmaxf(0, s->power-1)*4;
    float a = s->aim + s->snap*(0.035f + 0.03f*over) - s->shape*0.055f, l = c->loft*(float)M_PI/180;
    b->v = v3(sinf(a)*cosf(l)*v, sinf(l)*v, cosf(a)*cosf(l)*v);
    b->lift = c->lift;
    b->spin = c->spin*(surf == S_ROUGH ? 0.6f : surf >= S_HEATH ? 0.35f : 1)*clampf(s->power, 0.3f, 1);
    b->side = s->snap*(0.30f + 0.2f*over) + s->shape*0.20f;
    b->p.y = fmaxf(b->p.y, hole_height(h, from.x, from.z)) + 0.03f;
    b->state = B_FLY;
}
int ball_moving(const Ball *b) { return b->state == B_FLY || b->state == B_ROLL; }

static void hit_trees(Ball *b, const Hole *h) {
    for (int i = 0; i < h->ntree; i++) {
        const Tree *t = &h->tree[i];
        float dx = b->p.x-t->x, dz = b->p.z-t->z, d2 = dx*dx+dz*dz;
        if (d2 > t->r*t->r) { if (b->treehit == i+1) b->treehit = 0; continue; }
        float y = (b->p.y-t->y)/t->h;
        if (y > 1 || y < -0.1f) continue;
        float d = sqrtf(d2)+1e-4f, trunk = t->kind == T_STONE ? t->r : t->kind == T_JUNIPER ? 0 : 0.22f;
        if (d < trunk) {
            float nx = dx/d, nz = dz/d, vn = b->v.x*nx+b->v.z*nz;
            if (vn < 0) { b->v.x = (b->v.x-2*vn*nx)*0.45f; b->v.z = (b->v.z-2*vn*nz)*0.45f; b->events |= EV_TREE; }
            continue;
        }
        if (t->kind == T_STONE || b->treehit == i+1) continue;
        float r = t->kind == T_PINE ? t->r*1.1f*(1-y) : t->kind == T_BIRCH ? (y < 0.3f ? 0 : t->r) : t->r*(1-0.5f*y);
        if (d < r) {
            b->treehit = i+1;
            if (rnd(&b->rng) < 0.7f) {
                float k = 0.15f + 0.4f*rnd(&b->rng), s = vlen(b->v)*0.12f;
                b->v = vmul(b->v, k);
                b->v.x += (rnd(&b->rng)-0.5f)*s; b->v.z += (rnd(&b->rng)-0.5f)*s;
                b->lift *= 0.2f; b->spin *= 0.3f;
            }
            b->events |= EV_TREE;
        }
    }
}

static int try_cup(Ball *b, const Hole *h) {
    float dx = b->p.x-h->pin.x, dz = b->p.z-h->pin.z, s = vlen(b->v);
    float r = CUP_R*(1 - clampf((s-1.2f)/2.2f, 0, 1));   /* a fast ball must be more central */
    if (s > 3.4f || dx*dx+dz*dz > r*r) return 0;
    b->state = B_HOLED; b->p = h->pin; b->v = v3(0,0,0); b->events |= EV_CUP;
    return 1;
}

void ball_step(Ball *b, const Hole *h) {
    b->events = 0;
    if (!ball_moving(b)) return;
    b->t += STEP;
    if (b->state == B_FLY) {
        V3 a = accel(b->v, b->lift, b->side, b->windx, b->windz);
        b->p = vadd(b->p, vadd(vmul(b->v, STEP), vmul(a, STEP*STEP/2)));
        b->v = vadd(b->v, vmul(a, STEP));
        b->lift *= 1-0.05f*STEP;
        hit_trees(b, h);
        float g = hole_height(h, b->p.x, b->p.z);
        if (g > 0.05f) b->dry = v3(b->p.x, g, b->p.z);
        if (b->p.y > fmaxf(g, 0)) return;
        if (g < 0) { b->p.y = 0; b->state = B_WATER; b->events |= EV_SPLASH; return; }
        int s = hole_surface(h, b->p.x, b->p.z);
        b->p.y = g;
        float gx, gz; hole_grad(h, b->p.x, b->p.z, &gx, &gz);
        float nl = sqrtf(gx*gx+gz*gz+1);
        V3 n = v3(-gx/nl, 1/nl, -gz/nl);
        float vn = vdot(b->v, n);
        if (vn > 0) vn = 0;
        V3 vt = vsub(b->v, vmul(n, vn));
        float hs = hypotf(vt.x, vt.z), kt = keep[s];
        /* backspin checks the ball on short grass, and can pull it back */
        float bite = s <= S_FAIRWAY ? b->spin*clampf(-vn/14, 0, 1) : 0;
        float nt = hs*kt*(1-0.75f*bite) - 3.2f*bite*bite;
        vt = hs > 0.01f ? vmul(vt, nt/hs) : v3(0,0,0);
        b->spin *= 0.35f; b->side = 0; b->lift = 0;
        b->events |= s == S_SAND ? EV_SAND : EV_LAND;
        float up = -vn*bounce[s]*(1-clampf(-vn/60, 0, 0.5f));
        if (up > 0.9f) { b->v = vadd(vt, vmul(n, up)); b->p.y += 0.002f; }
        else { b->v = v3(vt.x, 0, vt.z); b->state = B_ROLL; }
        return;
    }
    float gx, gz; hole_grad(h, b->p.x, b->p.z, &gx, &gz);
    int s = hole_surface(h, b->p.x, b->p.z);
    float sp = hypotf(b->v.x, b->v.z), dv = decel[s]*STEP, slope = hypotf(gx, gz)*G;
    if (s == S_WATER) { b->p.y = 0; b->state = B_WATER; b->events |= EV_SPLASH; return; }
    b->dry = b->p;
    /* once it is barely moving, the ball stays put on anything short of a steep bank */
    if (sp < 0.12f && (slope < decel[s]*1.35f || b->t > 40)) { b->v = v3(0,0,0); b->state = B_STILL; return; }
    if (b->t > 90) { b->v = v3(0,0,0); b->state = B_STILL; return; }
    float k = sp > dv ? (sp-dv)/sp : 0;
    b->v.x = b->v.x*k - gx*G*STEP; b->v.z = b->v.z*k - gz*G*STEP;
    b->p.x += b->v.x*STEP; b->p.z += b->v.z*STEP;
    float ny = hole_height(h, b->p.x, b->p.z), vy = (ny-b->p.y)/STEP;
    b->p.y = ny;
    hit_trees(b, h);
    (void)vy;
    try_cup(b, h);
}

/* Penalty drop: the driest nearby spot to where the ball last crossed land, no closer to the hole. */
V3 drop_spot(const Hole *h, const Ball *b) {
    float dx = b->dry.x-h->pin.x, dz = b->dry.z-h->pin.z, d0 = hypotf(dx, dz), base = atan2f(dx, dz);
    for (float back = 1; back < 60; back += 1.5f) for (int k = 0; k < 9; k++) {
        float a = base + ((k+1)/2)*(k&1 ? 1 : -1)*0.05f, r = d0+back;
        float x = h->pin.x+sinf(a)*r, z = h->pin.z+cosf(a)*r, gx, gz;
        Cell c = hole_cell(h, x, z);
        hole_grad(h, x, z, &gx, &gz);
        if (c.h > 0.6f && c.bunk < -0.5f && hypotf(gx, gz) < 0.28f) return v3(x, c.h, z);
    }
    return h->tee;
}

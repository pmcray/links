/* Course file parsing, and turning a hole's outline into terrain. */
#include "golf.h"
#include <stdlib.h>
#include <string.h>

const char *surf_name[S_COUNT] = {"Tee", "Green", "Fringe", "Fairway", "Rough", "Heather", "Black sand", "Water"};
const V3 sun_dir = {-0.62f, 0.50f, 0.60f};

static float hash2(int x, int y, int s) {
    uint32_t h = (uint32_t)x*374761393u + (uint32_t)y*668265263u + (uint32_t)s*2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (h & 0xffffff) / 16777215.0f;
}
float noise2(float x, float y, int s) {
    float fx = floorf(x), fy = floorf(y);
    int ix = (int)fx, iy = (int)fy;
    float u = x-fx, v = y-fy;
    u = u*u*(3-2*u); v = v*v*(3-2*v);
    return mixf(mixf(hash2(ix,iy,s), hash2(ix+1,iy,s), u), mixf(hash2(ix,iy+1,s), hash2(ix+1,iy+1,s), u), v)*2 - 1;
}
float fbm(float x, float y, int s, int oct) {
    float a = 0.5f, r = 0;
    for (int i = 0; i < oct; i++) { r += a*noise2(x, y, s+i*17); x = x*2.03f+5.1f; y = y*2.03f+1.7f; a *= 0.5f; }
    return r;
}

/* ---- file format: one directive per line, '#' starts a comment (see docs/COURSES.md) ---- */
int course_load(Course *c, const char *path, char *err, int n) {
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(err, n, "cannot open %s", path); return 0; }
    memset(c, 0, sizeof *c);
    HoleDef *h = NULL;
    char line[256];
    int ln = 0;
    const char *why = NULL;
    while (!why && fgets(line, sizeof line, f)) {
        ln++;
        char *p = strchr(line, '#'); if (p) *p = 0;
        char key[16]; int used = 0;
        if (sscanf(line, "%15s%n", key, &used) != 1) continue;
        char *a = line + used;
        if (!strcmp(key, "course")) {
            if (sscanf(a, " \"%47[^\"]\"", c->name) != 1) why = "expected course \"name\"";
            continue;
        }
        if (!strcmp(key, "hole")) {
            if (c->nholes == MAX_HOLES) { why = "too many holes"; break; }
            h = &c->hole[c->nholes++];
            h->seed = c->nholes*101; h->island = 80; h->relief = 6;
            if (sscanf(a, " \"%31[^\"]\" par %d", h->name, &h->par) != 2 || h->par < 3 || h->par > 6)
                why = "expected hole \"name\" par 3..6";
            continue;
        }
        if (!h) { why = "directive before the first hole"; break; }
        if (!strcmp(key, "route")) {
            float x, z; int m;
            while (h->nroute < MAX_ROUTE && sscanf(a, " %f,%f%n", &x, &z, &m) == 2) {
                h->rx[h->nroute] = x; h->rz[h->nroute++] = z; a += m;
            }
            if (h->nroute < 2) why = "route needs at least two x,z points";
        } else if (!strcmp(key, "fairway")) {
            if (sscanf(a, "%f %f %f", &h->fw_from, &h->fw_to, &h->fw_width) != 3) why = "expected fairway from to width";
        } else if (!strcmp(key, "green")) {
            if (sscanf(a, "%f %f %f", &h->green.rx, &h->green.rz, &h->green.a) != 3) why = "expected green rx rz angle";
        } else if (!strcmp(key, "pin")) {
            if (sscanf(a, "%f %f", &h->pinx, &h->pinz) != 2) why = "expected pin dx dz";
        } else if (!strcmp(key, "bunker") || !strcmp(key, "pond")) {
            int b = key[0] == 'b', *cnt = b ? &h->nbunk : &h->npond;
            Ell e;
            if (*cnt == MAX_ELL) why = "too many bunkers or ponds";
            else if (sscanf(a, "%f %f %f %f %f", &e.x, &e.z, &e.rx, &e.rz, &e.a) != 5) why = "expected x z rx rz angle";
            else if (e.rx <= 0 || e.rz <= 0) why = "radii must be positive";
            else (b ? h->bunk : h->pond)[(*cnt)++] = e;
        } else if (!strcmp(key, "island")) { if (sscanf(a, "%f", &h->island) != 1) why = "expected a width"; }
        else if (!strcmp(key, "relief")) { if (sscanf(a, "%f", &h->relief) != 1) why = "expected a height"; }
        else if (!strcmp(key, "trees")) { if (sscanf(a, "%d", &h->trees) != 1) why = "expected a count"; }
        else why = "unknown directive";
    }
    fclose(f);
    if (why) { snprintf(err, n, "%s:%d: %s", path, ln, why); return 0; }
    if (!c->nholes) { snprintf(err, n, "%s: no holes", path); return 0; }
    for (int i = 0; i < c->nholes; i++) {
        h = &c->hole[i];
        if (h->nroute < 2 || h->green.rx <= 0 || h->green.rz <= 0) {
            snprintf(err, n, "%s: hole %d needs a route and a green", path, i+1); return 0;
        }
        h->green.x = h->rx[h->nroute-1]; h->green.z = h->rz[h->nroute-1];
        for (int k = 0; k < h->nroute; k++) if (fabsf(h->rx[k]) > 1000 || fabsf(h->rz[k]) > 1000) {
            snprintf(err, n, "%s: hole %d route is out of range", path, i+1); return 0;
        }
    }
    return 1;
}

static float ell_sd(const Ell *e, float x, float z) {
    float a = e->a*(float)M_PI/180, c = cosf(a), s = sinf(a);
    x -= e->x; z -= e->z;
    float u = x*c - z*s, v = x*s + z*c, l = sqrtf(u*u+v*v);
    float k = sqrtf(u*u/(e->rx*e->rx) + v*v/(e->rz*e->rz));
    if (k < 1e-4f) return fminf(e->rx, e->rz);
    return (1-k)*l/k;
}

static float path_dist(const Hole *h, float x, float z, int from, int to) {
    float best = 1e9f;
    for (int i = from; i < to; i++) {
        float ax = h->px[i], az = h->pz[i], bx = h->px[i+1]-ax, bz = h->pz[i+1]-az;
        float l = bx*bx+bz*bz, t = l > 0 ? clampf(((x-ax)*bx+(z-az)*bz)/l, 0, 1) : 0;
        float dx = x-ax-bx*t, dz = z-az-bz*t, d = dx*dx+dz*dz;
        if (d < best) best = d;
    }
    return sqrtf(best);
}

static void build_path(Hole *h) {
    HoleDef *d = &h->d;
    int n = d->nroute;
    for (int i = 0; i < PATH_N; i++) {
        float t = (float)i/(PATH_N-1)*(n-1);
        int k = (int)t; if (k > n-2) k = n-2;
        t -= k;
        int a = k ? k-1 : 0, e = k+2 < n ? k+2 : n-1;
#define CR(v) (0.5f*(2*v[k] + (v[k+1]-v[a])*t + (2*v[a]-5*v[k]+4*v[k+1]-v[e])*t*t + (3*v[k]-v[a]-3*v[k+1]+v[e])*t*t*t))
        h->px[i] = CR(d->rx); h->pz[i] = CR(d->rz);
    }
    d->length = 0;
    for (int i = 1; i < PATH_N; i++) d->length += hypotf(h->px[i]-h->px[i-1], h->pz[i]-h->pz[i-1]);
}
static int path_index(const Hole *h, float s) {
    for (int i = 1; i < PATH_N; i++) {
        s -= hypotf(h->px[i]-h->px[i-1], h->pz[i]-h->pz[i-1]);
        if (s <= 0) return i-1;
    }
    return PATH_N-1;
}

static float rolling(const HoleDef *d, float x, float z) {
    float b = 7 + d->relief*1.25f*fbm(x/130+d->seed, z/130, d->seed, 4);
    return b < 2.2f ? 2.2f + 0.8f*tanhf((b-2.2f)*0.3f) : b;
}

void hole_build(Hole *h, const HoleDef *def) {
    memset(h, 0, sizeof *h);
    h->d = *def;
    HoleDef *d = &h->d;
    build_path(h);
    float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f, m = d->island*1.45f + 25;
    for (int i = 0; i < PATH_N; i++) {
        x0 = fminf(x0, h->px[i]); x1 = fmaxf(x1, h->px[i]);
        z0 = fminf(z0, h->pz[i]); z1 = fmaxf(z1, h->pz[i]);
    }
    h->ox = floorf(x0-m); h->oz = floorf(z0-m);
    h->gw = (int)(x1-x0+2*m)+2; h->gh = (int)(z1-z0+2*m)+2;
    h->cell = calloc((size_t)h->gw*h->gh, sizeof(Cell));
    if (!h->cell) { fprintf(stderr, "out of memory\n"); exit(1); }

    float dirx = h->px[4]-h->px[0], dirz = h->pz[4]-h->pz[0];
    Ell tee = {h->px[0], h->pz[0], 5, 8, atan2f(dirx, dirz)*180/(float)M_PI};
    float hteee = rolling(d, tee.x, tee.z) + 1.2f, hgreen = rolling(d, d->green.x, d->green.z) + 0.8f;
    /* greens tilt gently back towards the player */
    float gx = d->green.x-h->px[PATH_N-8], gz = d->green.z-h->pz[PATH_N-8], gl = hypotf(gx, gz);
    if (gl > 0) { gx /= gl; gz /= gl; }
    int f0 = path_index(h, d->fw_from), f1 = path_index(h, d->fw_to);

    #pragma omp parallel for schedule(dynamic, 8)
    for (int j = 0; j < h->gh; j++) for (int i = 0; i < h->gw; i++) {
        float x = h->ox+i, z = h->oz+j;
        Cell *c = &h->cell[j*h->gw+i];
        float wob = fbm(x/28, z/28, d->seed+5, 3);
        float dc = path_dist(h, x, z, 0, PATH_N-1);
        float land = d->island*(1 + 0.42f*fbm(x/90, z/90, d->seed+9, 3)) - dc + wob*8;
        c->fw = d->fw_width > 0 ? d->fw_width/2 + wob*9 - path_dist(h, x, z, f0, f1 > f0 ? f1 : f0+1) : -99;
        c->green = ell_sd(&d->green, x, z) + wob*2;
        c->tee = ell_sd(&tee, x, z);
        c->bunk = -99;
        for (int k = 0; k < d->nbunk; k++) c->bunk = fmaxf(c->bunk, ell_sd(&d->bunk[k], x, z) + wob*3);
        c->bunk = fminf(c->bunk, -c->green-1.5f);
        c->tone = fbm(x/19, z/19, d->seed+31, 3);

        float y = rolling(d, x, z);
        float calm = 1 - sstep(-25, 5, c->fw);
        y += (0.9f*fbm(x/17, z/17, d->seed+3, 2) + 0.3f*fabsf(noise2(x/5, z/5, d->seed+4)))*mixf(0.35f, 1, calm);
        y = -4 + (y+4)*sstep(-6, 24, land);
        y = mixf(y, hteee, sstep(-14, -1, c->tee));
        float u = (x-d->green.x)*gx + (z-d->green.z)*gz;
        float g = hgreen + 0.016f*u + 0.13f*noise2(x/15, z/15, d->seed+77);
        y = mixf(y, g, sstep(-16, -2, c->green));
        float pond = -99;
        for (int k = 0; k < d->npond; k++) pond = fmaxf(pond, ell_sd(&d->pond[k], x, z) + wob*5);
        float guard = 1 - fmaxf(sstep(-7, -2, c->green), sstep(-6, -1, c->tee));
        y = mixf(y, -2.5f, sstep(-13, 4, pond)*guard);
        if (y > 0.9f) y = fmaxf(0.9f, y - 1.1f*sstep(-0.4f, 2.5f, c->bunk) + 0.35f*sstep(-3, -0.6f, c->bunk)*(1-sstep(-0.6f, 0.2f, c->bunk)));
        if (y < 0.5f) c->bunk = -99;
        c->h = y;
    }

    h->tee = v3(tee.x, 0, tee.z); h->tee.y = hole_height(h, tee.x, tee.z);
    h->pin = v3(d->green.x+d->pinx, 0, d->green.z+d->pinz); h->pin.y = hole_height(h, h->pin.x, h->pin.z);

    /* vegetation: clumped by noise, kept out of play corridors */
    unsigned r = (unsigned)d->seed*7919u + 13;
    float corridor = fmaxf(d->fw_width/2, 9) + 7;
    for (int tries = 0; tries < d->trees*40 && h->ntree < d->trees && h->ntree < MAX_TREES; tries++) {
        float x = h->ox + rnd(&r)*(h->gw-1), z = h->oz + rnd(&r)*(h->gh-1), q = rnd(&r), kk = rnd(&r), sz = rnd(&r);
        Cell c = hole_cell(h, x, z);
        if (c.h < 1.6f || c.fw > -7 || c.green > -13 || c.tee > -9 || c.bunk > -4) continue;
        if (path_dist(h, x, z, 0, PATH_N-1) < corridor) continue;
        if (fbm(x/45, z/45, d->seed+50, 2)*1.6f + 0.45f < q) continue;
        Tree *t = &h->tree[h->ntree++];
        t->kind = kk < 0.46f ? T_PINE : kk < 0.70f ? T_BIRCH : kk < 0.975f ? T_JUNIPER : T_STONE;
        static const float hh[T_KINDS] = {10, 8, 1.7f, 3.2f}, rr[T_KINDS] = {2.4f, 2.5f, 1.1f, 0.5f};
        float s = 0.75f + 0.5f*sz;
        *t = (Tree){x, c.h-0.1f, z, hh[t->kind]*s, rr[t->kind]*s, t->kind};
    }

    /* baked lighting: slope shading, terrain shadow, then tree shadows */
    #pragma omp parallel for schedule(dynamic, 8)
    for (int j = 0; j < h->gh; j++) for (int i = 0; i < h->gw; i++) {
        float x = h->ox+i, z = h->oz+j, y0 = fmaxf(hole_height(h, x, z), 0);
        float dx, dz; hole_grad(h, x, z, &dx, &dz);
        if (y0 <= 0) dx = dz = 0;
        float l = sqrtf(dx*dx+dz*dz+1), sl = vlen(sun_dir);
        float ndl = fmaxf(0, (-dx*sun_dir.x + sun_dir.y - dz*sun_dir.z)/(l*sl));
        float sh = 1;
        for (float t = 1.5f; t < 40; t *= 1.25f)
            sh = fminf(sh, clampf(1 - (hole_height(h, x+sun_dir.x*t, z+sun_dir.z*t) - y0 - sun_dir.y*t)*1.5f, 0, 1));
        h->cell[j*h->gw+i].light = 0.42f + 1.05f*ndl*sh;
    }
    for (int k = 0; k < h->ntree; k++) {
        Tree *t = &h->tree[k];
        float len = t->h*hypotf(sun_dir.x, sun_dir.z)/sun_dir.y;
        float ux = -sun_dir.x, uz = -sun_dir.z, ul = hypotf(ux, uz); ux /= ul; uz /= ul;
        int R = (int)(len+t->r)+2;
        for (int j = -R; j <= R; j++) for (int i = -R; i <= R; i++) {
            int gi = (int)(t->x-h->ox)+i, gj = (int)(t->z-h->oz)+j;
            if (gi < 0 || gj < 0 || gi >= h->gw || gj >= h->gh) continue;
            float x = h->ox+gi-t->x, z = h->oz+gj-t->z, a = x*ux+z*uz, b = fabsf(-x*uz+z*ux);
            float q = a/len;
            if (q < -0.05f || q > 1) continue;
            float w = t->kind == T_PINE ? t->r*(1.1f-q) : t->kind == T_BIRCH ? (q < 0.3f ? 0.5f : t->r*sinf((q-0.25f)*4)) : t->r;
            Cell *c = &h->cell[gj*h->gw+gi];
            c->light = fminf(c->light, mixf(c->light, 0.52f, sstep(w+0.6f, w-0.6f, b) ? 1-sstep(w-0.6f, w+0.6f, b) : 0));
        }
    }
}
void hole_free(Hole *h) { free(h->cell); h->cell = NULL; }

Cell hole_cell(const Hole *h, float x, float z) {
    x -= h->ox; z -= h->oz;
    if (!(x >= 0 && z >= 0 && x < h->gw-1.001f && z < h->gh-1.001f))
        return (Cell){-4, 0.95f, -99, -99, -99, -99, 0, 0};
    int i = (int)x, j = (int)z;
    float u = x-i, v = z-j;
    const float *a = (const float*)&h->cell[j*h->gw+i], *b = a+8, *c = (const float*)&h->cell[(j+1)*h->gw+i], *e = c+8;
    float w0 = (1-u)*(1-v), w1 = u*(1-v), w2 = (1-u)*v, w3 = u*v;
    Cell r; float *o = (float*)&r;
    for (int k = 0; k < 8; k++) o[k] = a[k]*w0 + b[k]*w1 + c[k]*w2 + e[k]*w3;
    return r;
}
float hole_height(const Hole *h, float x, float z) {
    x -= h->ox; z -= h->oz;
    if (!(x >= 0 && z >= 0 && x < h->gw-1.001f && z < h->gh-1.001f)) return -4;
    int i = (int)x, j = (int)z;
    float u = x-i, v = z-j;
    const Cell *a = &h->cell[j*h->gw+i], *b = a+h->gw;
    return mixf(mixf(a[0].h, a[1].h, u), mixf(b[0].h, b[1].h, u), v);
}
void hole_grad(const Hole *h, float x, float z, float *gx, float *gz) {
    *gx = (hole_height(h, x+0.7f, z) - hole_height(h, x-0.7f, z))/1.4f;
    *gz = (hole_height(h, x, z+0.7f) - hole_height(h, x, z-0.7f))/1.4f;
}
int cell_surface(const Cell *c) {
    if (c->h < 0) return S_WATER;
    if (c->green > 0) return S_GREEN;
    if (c->bunk > 0) return S_SAND;
    if (c->tee > 0) return S_TEE;
    if (c->green > -2) return S_FRINGE;
    if (c->fw > 0) return S_FAIRWAY;
    if (c->fw > -11 || c->green > -11) return S_ROUGH;
    return S_HEATH;
}
int hole_surface(const Hole *h, float x, float z) { Cell c = hole_cell(h, x, z); return cell_surface(&c); }

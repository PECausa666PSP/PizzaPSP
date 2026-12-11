#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspgum.h>
#include <math.h>
#include <string.h>
#include "renderer.h"
#include "font8x8.h"

#define BUF_W      512
#define SCR_W      480
#define SCR_H      272
#define FRAME_SIZE (BUF_W * SCR_H * 4)
#define PI_F       3.14159265f

typedef struct { u32 c; float nx, ny, nz, x, y, z; } V3;
typedef struct { unsigned short u, v; u32 c; short x, y, z; } TV;
typedef struct { u32 c; short x, y, z; } RV;

#define VT3 (GU_COLOR_8888 | GU_NORMAL_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_3D)

static unsigned int __attribute__((aligned(16))) dlist[1 << 19];       /* 2 MB de display list */
static unsigned int __attribute__((aligned(16))) fonttex[128 * 64];
static float rtime = 0.0f;
static int fog_enabled = 1;
static u32 fog_color = 0xFF000000;
static float cam_x = 0.0f, cam_z = 0.0f, cam_fx = 0.0f, cam_fz = 1.0f;

/* ------------------------------------------------------------------ */
/* Inicializacion                                                      */
/* ------------------------------------------------------------------ */
void r_init(void)
{
    int c, y, x;

    sceGuInit();
    sceGuStart(GU_DIRECT, dlist);
    sceGuDrawBuffer(GU_PSM_8888, (void *)0, BUF_W);
    sceGuDispBuffer(SCR_W, SCR_H, (void *)FRAME_SIZE, BUF_W);
    sceGuDepthBuffer((void *)(FRAME_SIZE * 2), BUF_W);
    sceGuOffset(2048 - (SCR_W / 2), 2048 - (SCR_H / 2));
    sceGuViewport(2048, 2048, SCR_W, SCR_H);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, SCR_W, SCR_H);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuEnable(GU_CLIP_PLANES);                    /* evita que caigan triangulos grandes cerca de la camara */
    sceGuFrontFace(GU_CW);
    sceGuDisable(GU_CULL_FACE);
    sceGuShadeModel(GU_FLAT);                       /* Flat shading */
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
    sceGuColorMaterial(GU_AMBIENT | GU_DIFFUSE);
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);

    memset(fonttex, 0, sizeof(fonttex));
    for (c = 0; c < 128; c++)
        for (y = 0; y < 8; y++)
            for (x = 0; x < 8; x++)
                if ((font8x8[c][y] >> x) & 1)
                    fonttex[((c / 16) * 8 + y) * 128 + (c % 16) * 8 + x] = 0xFFFFFFFF;
    sceKernelDcacheWritebackAll();
}

void r_frame_begin(u32 clear_col, int fog_on)
{
    sceGuStart(GU_DIRECT, dlist);
    fog_enabled = fog_on;
    fog_color = clear_col;
    sceGuClearColor(clear_col);
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);
    sceGuDisable(GU_BLEND);
}

void r_frame_end(void)
{
    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
}

static int clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

void r_camera(float ex, float ey, float ez, float cx, float cy, float cz, float night)
{
    ScePspFVector3 eye = {ex, ey, ez}, ctr = {cx, cy, cz}, up = {0.0f, 1.0f, 0.0f};
    ScePspFVector3 ld = {0.30f, 0.90f, 0.25f};
    float fx = cx - ex, fz = cz - ez, l = sqrtf(fx * fx + fz * fz);
    int a, d;

    cam_x = ex; cam_z = ez;
    if (l < 0.01f) { cam_fx = 0.0f; cam_fz = 1.0f; } else { cam_fx = fx / l; cam_fz = fz / l; }

    sceGumMatrixMode(GU_PROJECTION);
    sceGumLoadIdentity();
    sceGumPerspective(60.0f, 16.0f / 9.0f, 0.3f, 60.0f);
    sceGumMatrixMode(GU_VIEW);
    sceGumLoadIdentity();
    sceGumLookAt(&eye, &ctr, &up);
    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();
    sceGumUpdateMatrix();

    sceGuEnable(GU_DEPTH_TEST);
    sceGuEnable(GU_LIGHTING);
    sceGuEnable(GU_LIGHT0);
    sceGuLight(0, GU_DIRECTIONAL, GU_DIFFUSE, &ld);
    a = (int)(132.0f - 84.0f * night);
    d = (int)(255.0f - 175.0f * night);
    sceGuLightColor(0, GU_DIFFUSE, 0xFF000000 | (clamp255(d + 20) << 16) | (clamp255(d) << 8) | clamp255(d));
    sceGuAmbient(0xFF000000 | (clamp255(a + 22) << 16) | (clamp255(a) << 8) | clamp255(a));
    if (fog_enabled) {                              /* niebla suave (interior) */
        sceGuFog(22.0f, 58.0f, fog_color);
        sceGuEnable(GU_FOG);
    } else {
        sceGuDisable(GU_FOG);
    }
}

/* Descarta objetos que estan detras de la camara (con margen: nada aparece tarde) */
static int vis(float x, float z, float r)
{
    float dx = x - cam_x, dz = z - cam_z;
    return (dx * cam_fx + dz * cam_fz) > -r;
}

/* ------------------------------------------------------------------ */
/* Primitivas low poly (caras planas, normal por triangulo)            */
/* ------------------------------------------------------------------ */
static void emit(V3 **p, const float *a, const float *b, const float *c, const float *ref, u32 col)
{
    float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
    float vx = c[0] - a[0], vy = c[1] - a[1], vz = c[2] - a[2];
    float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    float l = sqrtf(nx * nx + ny * ny + nz * nz);
    const float *q[3];
    float cx, cy, cz;
    int i;
    if (l < 1e-8f) { nx = 0; ny = 1; nz = 0; } else { nx /= l; ny /= l; nz /= l; }
    cx = (a[0] + b[0] + c[0]) / 3.0f - ref[0];
    cy = (a[1] + b[1] + c[1]) / 3.0f - ref[1];
    cz = (a[2] + b[2] + c[2]) / 3.0f - ref[2];
    if (nx * cx + ny * cy + nz * cz < 0.0f) { nx = -nx; ny = -ny; nz = -nz; }
    q[0] = a; q[1] = b; q[2] = c;
    for (i = 0; i < 3; i++) {
        V3 *v = (*p)++;
        v->c = col; v->nx = nx; v->ny = ny; v->nz = nz;
        v->x = q[i][0]; v->y = q[i][1]; v->z = q[i][2];
    }
}

static void r_push(float x, float y, float z, float ry)
{
    ScePspFVector3 t = {x, y, z};
    sceGumPushMatrix();
    sceGumTranslate(&t);
    if (ry != 0.0f) sceGumRotateY(ry);
}

static void r_pop(void) { sceGumPopMatrix(); }

/* faces: bit0 techo, bit1 +x, bit2 -x, bit3 +z, bit4 -z, bit5 base */
static void r_boxf(float cx, float cy, float cz, float sx, float sy, float sz, u32 col, int faces)
{
    float hx = sx * 0.5f, hy = sy * 0.5f, hz = sz * 0.5f;
    float x0 = cx - hx, x1 = cx + hx, y0 = cy - hy, y1 = cy + hy, z0 = cz - hz, z1 = cz + hz;
    float ctr[3] = {cx, cy, cz};
    float P[8][3] = {
        {x0,y0,z0},{x1,y0,z0},{x1,y1,z0},{x0,y1,z0},
        {x0,y0,z1},{x1,y0,z1},{x1,y1,z1},{x0,y1,z1}
    };
    static const int F[6][4] = {{3,2,6,7},{1,2,6,5},{0,3,7,4},{4,5,6,7},{0,1,2,3},{0,1,5,4}};
    int f, nf = 0;
    V3 *buf, *p;
    for (f = 0; f < 6; f++) if (faces & (1 << f)) nf++;
    if (!nf) return;
    buf = (V3 *)sceGuGetMemory(nf * 6 * sizeof(V3));
    p = buf;
    for (f = 0; f < 6; f++) {
        if (!(faces & (1 << f))) continue;
        emit(&p, P[F[f][0]], P[F[f][1]], P[F[f][2]], ctr, col);
        emit(&p, P[F[f][0]], P[F[f][2]], P[F[f][3]], ctr, col);
    }
    sceGumDrawArray(GU_TRIANGLES, VT3, nf * 6, 0, buf);
}

static void r_box(float cx, float cy, float cz, float sx, float sy, float sz, u32 col)
{
    r_boxf(cx, cy, cz, sx, sy, sz, col, 31);
}

/* Prisma/cono facetado: base en y=0, tapa en y=h */
static void r_prism(int n, float rb, float rt, float h, u32 col)
{
    float B[16][3], T[16][3], ref[3], tc[3];
    V3 *buf, *p;
    int i, j, cnt;
    if (n > 16) n = 16;
    if (n < 3) n = 3;
    cnt = n * 9;
    buf = (V3 *)sceGuGetMemory(cnt * sizeof(V3));
    p = buf;
    ref[0] = 0; ref[1] = h * 0.5f; ref[2] = 0;
    tc[0] = 0; tc[1] = h; tc[2] = 0;
    for (i = 0; i < n; i++) {
        float a = (2.0f * PI_F * i) / n;
        B[i][0] = rb * cosf(a); B[i][1] = 0.0f; B[i][2] = rb * sinf(a);
        T[i][0] = rt * cosf(a); T[i][1] = h;    T[i][2] = rt * sinf(a);
    }
    for (i = 0; i < n; i++) {
        j = (i + 1) % n;
        emit(&p, B[i], B[j], T[j], ref, col);
        emit(&p, B[i], T[j], T[i], ref, col);
        emit(&p, T[i], T[j], tc, ref, col);
    }
    sceGumDrawArray(GU_TRIANGLES, VT3, cnt, 0, buf);
}

/* Rejilla de cajas pequenas (<= cell) para paredes, suelo y techo: nunca hay
   poligonos enormes cerca de la camara, asi nada desaparece al girar. */
static void tiles(float x0, float x1, float y0, float y1, float z0, float z1,
                  float cell, u32 c1, u32 c2, int faces)
{
    int nx = (int)ceilf((x1 - x0) / cell), ny = (int)ceilf((y1 - y0) / cell), nz = (int)ceilf((z1 - z0) / cell);
    int ix, iy, iz;
    float sx, sy, sz, rad;
    if (nx < 1) nx = 1;
    if (ny < 1) ny = 1;
    if (nz < 1) nz = 1;
    sx = (x1 - x0) / nx; sy = (y1 - y0) / ny; sz = (z1 - z0) / nz;
    rad = sqrtf(sx * sx + sz * sz) * 0.5f + 1.5f;
    for (ix = 0; ix < nx; ix++)
        for (iz = 0; iz < nz; iz++) {
            float cx = x0 + (ix + 0.5f) * sx, cz = z0 + (iz + 0.5f) * sz;
            if (!vis(cx, cz, rad)) continue;
            for (iy = 0; iy < ny; iy++)
                r_boxf(cx, y0 + (iy + 0.5f) * sy, cz, sx, sy, sz, ((ix + iy + iz) & 1) ? c2 : c1, faces);
        }
}

static u32 dim(u32 c)
{
    return RGB((c & 255) / 2, ((c >> 8) & 255) / 2, ((c >> 16) & 255) / 2);
}

/* ------------------------------------------------------------------ */
/* Modelos de ingredientes                                             */
/* ------------------------------------------------------------------ */
static void ing_special(int id, float R, float y)
{
    int j;
    const IngDef *d = &ING_DEFS[id];
    if (id == I_SALSAKEBAB) {                       /* zigzag blanco */
        for (j = 0; j < 8; j++) {
            r_push(-0.62f * R + j * 0.18f * R, y, 0.0f, (j & 1) ? 1.0f : -1.0f);
            r_box(0.0f, 0.02f * R, 0.0f, 0.30f * R, 0.035f * R, 0.055f * R, d->col);
            r_pop();
        }
    } else if (id == I_BURRATA) {                   /* bola blanca grande en el centro */
        r_push(0.0f, y, 0.0f, 0.0f);
        r_prism(8, 0.30f * R, 0.26f * R, 0.14f * R, d->col);
        r_push(0.0f, 0.14f * R, 0.0f, 0.4f);
        r_prism(8, 0.22f * R, 0.08f * R, 0.10f * R, d->col2);
        r_pop();
        r_pop();
    } else {                                        /* salsa secreta: espiral dorada/morada */
        for (j = 0; j < 14; j++) {
            float a = j * 0.75f, rad = 0.04f * R + j * 0.045f * R;
            r_push(cosf(a) * rad, y, sinf(a) * rad, a);
            r_prism(6, 0.09f * R, 0.08f * R, 0.04f * R, (j & 1) ? d->col2 : d->col);
            r_pop();
        }
        r_push(0.0f, y + 0.07f * R, 0.0f, rtime * 2.0f);
        r_prism(4, 0.10f * R, 0.0f, 0.12f * R, RGB(255, 241, 168));
        r_pop();
    }
}

static void r_ingredient(int id, float R, float y)
{
    const IngDef *d = &ING_DEFS[id];
    float s = d->size * R;
    int k;

    if (d->shape == SH_DISC) {                      /* salsas */
        r_push(0.0f, y, 0.0f, 0.0f);
        r_prism(d->sides, s, s * 0.97f, 0.03f * R, d->col);
        r_pop();
        r_push(0.0f, y + 0.03f * R, 0.0f, 0.5f);
        r_prism(d->sides, s * 0.55f, s * 0.40f, 0.01f * R, d->col2);
        r_pop();
        return;
    }
    if (d->shape == SH_SPECIAL) { ing_special(id, R, y); return; }

    for (k = 0; k < d->count; k++) {
        float ang = k * 2.4f + id * 1.3f;
        float rad = R * 0.70f * sqrtf((k + 0.6f) / (d->count + 0.4f));
        if (d->shape == SH_DUST) {                  /* espolvoreado fino sobre toda la pizza */
            ang = k * 2.399963f + id;
            rad = R * 0.80f * sqrtf((k + 0.5f) / d->count);
            r_push(cosf(ang) * rad, y, sinf(ang) * rad, k * 1.7f);
            r_prism(3, s, s * 0.8f, 0.012f * R, (k & 1) ? d->col2 : d->col);
            r_pop();
            continue;
        }
        if (d->shape == SH_STICK) {                 /* bastones (patatas fritas) */
            rad = R * 0.62f * sqrtf((k + 0.6f) / (d->count + 0.4f));
            r_push(cosf(ang) * rad, y, sinf(ang) * rad, k * 0.9f + 0.4f);
            r_box(0.0f, 0.025f * R, 0.0f, s * 2.6f, 0.05f * R, s * 0.30f, d->col);
            r_box(0.0f, 0.054f * R, 0.0f, s * 1.7f, 0.012f * R, s * 0.12f, d->col2);
            r_pop();
            continue;
        }
        r_push(cosf(ang) * rad, y, sinf(ang) * rad, k * 1.1f);
        if (d->shape == SH_PRISM) {
            r_prism(d->sides, s, s * 0.9f, 0.035f * R, d->col);
            r_push(0.0f, 0.035f * R, 0.0f, 0.3f);
            r_prism(d->sides, s * 0.5f, s * 0.4f, 0.010f * R, d->col2);
            r_pop();
        } else if (d->shape == SH_CONE) {
            r_prism(d->sides, s, s * 0.45f, 0.09f * R, d->col);
            r_push(0.0f, 0.09f * R, 0.0f, 0.0f);
            r_prism(d->sides, s * 0.45f, s * 0.30f, 0.010f * R, d->col2);
            r_pop();
        } else {
            r_box(0.0f, 0.02f * R, 0.0f, s * 2.2f, 0.04f * R, s * 0.7f, d->col);
            r_box(0.0f, 0.045f * R, 0.0f, s * 1.2f, 0.012f * R, s * 0.25f, d->col2);
        }
        r_pop();
    }
}

static void r_pizza(const Pizza *p, float R)
{
    int i;
    u32 dough, crust;
    if (p->stage >= 4) {
        dough = p->burnt ? RGB(70, 45, 30) : RGB(222, 170, 90);
        crust = p->burnt ? RGB(40, 28, 20) : RGB(190, 130, 60);
    } else {
        dough = RGB(236, 208, 150);
        crust = RGB(214, 180, 120);
    }
    r_prism(10, R, R * 0.93f, 0.10f * R, crust);
    r_push(0.0f, 0.002f * R, 0.0f, 0.0f);
    r_prism(10, R * 0.86f, R * 0.86f, 0.10f * R, dough);
    r_pop();
    for (i = 0; i < p->n; i++) {
        int id = p->layers[i];
        r_ingredient(id, R, 0.102f * R + ING_DEFS[id].kind * 0.025f * R);
    }
}

/* Pizza de un pedido, para mostrarla en la mesa del cliente */
static void pizza_from_mask(u32 m, Pizza *p)
{
    int k, i;
    memset(p, 0, sizeof(*p));
    p->stage = 4;
    for (k = 0; k < 4; k++)
        for (i = 0; i < NUM_ING; i++)
            if ((m & (1u << i)) && ING_DEFS[i].kind == k && p->n < MAX_LAYERS) {
                p->layers[p->n++] = (uint8_t)i;
                if (k == K_COLD) p->stage = 5;
            }
}

static void r_drink(int idx)
{
    r_prism(8, 0.13f, 0.10f, 0.30f, DRINKS[idx].col);
    r_push(0.0f, 0.12f, 0.0f, 0.0f);
    r_prism(8, 0.120f, 0.115f, 0.06f, RGB(245, 245, 245));
    r_pop();
    r_push(0.0f, 0.30f, 0.0f, 0.0f);
    r_prism(8, 0.145f, 0.145f, 0.03f, RGB(240, 240, 240));
    r_pop();
    r_box(0.04f, 0.45f, 0.0f, 0.03f, 0.28f, 0.03f, RGB(230, 60, 60));
}

static void r_fries(void)
{
    int k;
    r_box(0.0f, 0.15f, 0.0f, 0.34f, 0.30f, 0.14f, RGB(205, 40, 40));
    r_box(0.0f, 0.15f, 0.075f, 0.30f, 0.24f, 0.01f, RGB(250, 240, 200));
    for (k = 0; k < 6; k++)
        r_box(-0.12f + k * 0.048f, 0.38f + ((k * 7) % 3) * 0.03f, 0.0f, 0.035f, 0.18f, 0.035f, RGB(245, 205, 70));
}

static void r_item(const Item *it, float x, float y, float z, float ry, float s)
{
    if (it->type == H_NONE) return;
    r_push(x, y, z, ry);
    if (it->type == H_PIZZA) r_pizza(&it->pz, 0.36f * s);
    else if (it->type == H_DRINK) r_drink(it->drink);
    else r_fries();
    r_pop();
}

/* ------------------------------------------------------------------ */
/* Personas                                                            */
/* ------------------------------------------------------------------ */
static void draw_person(float x, float z, float ry, u32 shirt, u32 skin, u32 hair,
                        int hat, float anim, int apron, int sit)
{
    float bob = sit ? 0.0f : fabsf(sinf(anim)) * 0.06f;
    float sw = sinf(anim) * 0.12f;
    float dy = sit ? -0.12f : 0.0f;
    r_push(x, 0.0f, z, ry);
    if (sit) {
        r_box(-0.14f, 0.50f, 0.22f, 0.20f, 0.20f, 0.55f, RGB(50, 50, 90));
        r_box( 0.14f, 0.50f, 0.22f, 0.20f, 0.20f, 0.55f, RGB(50, 50, 90));
        r_box(-0.14f, 0.25f, 0.46f, 0.20f, 0.50f, 0.20f, RGB(50, 50, 90));
        r_box( 0.14f, 0.25f, 0.46f, 0.20f, 0.50f, 0.20f, RGB(50, 50, 90));
    } else {
        r_box(-0.14f, 0.30f, sw, 0.20f, 0.60f, 0.22f, RGB(50, 50, 90));
        r_box( 0.14f, 0.30f, -sw, 0.20f, 0.60f, 0.22f, RGB(50, 50, 90));
    }
    r_box(0.0f, 0.95f + bob + dy, 0.0f, 0.55f, 0.70f, 0.30f, shirt);
    if (apron) r_box(0.0f, 0.90f + bob + dy, 0.16f, 0.40f, 0.50f, 0.03f, RGB(245, 245, 245));
    r_box(-0.36f, 0.95f + bob + dy, 0.0f, 0.14f, 0.60f, 0.16f, shirt);
    r_box( 0.36f, 0.95f + bob + dy, 0.0f, 0.14f, 0.60f, 0.16f, shirt);
    r_box(0.0f, 1.50f + bob + dy, 0.0f, 0.36f, 0.36f, 0.34f, skin);
    r_box(-0.08f, 1.52f + bob + dy, 0.18f, 0.06f, 0.06f, 0.02f, RGB(20, 20, 20));
    r_box( 0.08f, 1.52f + bob + dy, 0.18f, 0.06f, 0.06f, 0.02f, RGB(20, 20, 20));
    if (hat == 1) {
        r_push(0.0f, 1.66f + bob + dy, 0.0f, 0.0f);
        r_prism(6, 0.20f, 0.24f, 0.32f, RGB(250, 250, 250));
        r_pop();
    } else if (hat == 2) {
        r_box(0.0f, 1.72f + bob + dy, 0.0f, 0.40f, 0.10f, 0.38f, RGB(60, 110, 200));
        r_box(0.0f, 1.68f + bob + dy, 0.24f, 0.30f, 0.04f, 0.14f, RGB(60, 110, 200));
    } else {
        r_box(0.0f, 1.70f + bob + dy, -0.02f, 0.38f, 0.10f, 0.36f, hair);
    }
    r_pop();
}

/* ------------------------------------------------------------------ */
/* Local completo (techo, suelo y paredes: 100% cerrado)               */
/* ------------------------------------------------------------------ */
static void draw_chair(float x, float z, float dir)
{
    u32 c = RGB(150, 90, 50);
    r_box(x, 0.45f, z, 0.50f, 0.06f, 0.50f, c);
    r_box(x, 0.78f, z + dir * 0.22f, 0.50f, 0.60f, 0.06f, c);
    r_box(x - 0.2f, 0.22f, z - dir * 0.2f, 0.06f, 0.44f, 0.06f, RGB(90, 55, 30));
    r_box(x + 0.2f, 0.22f, z - dir * 0.2f, 0.06f, 0.44f, 0.06f, RGB(90, 55, 30));
    r_box(x - 0.2f, 0.22f, z + dir * 0.2f, 0.06f, 0.44f, 0.06f, RGB(90, 55, 30));
    r_box(x + 0.2f, 0.22f, z + dir * 0.2f, 0.06f, 0.44f, 0.06f, RGB(90, 55, 30));
}

static void draw_shell(const Game *g)
{
    const Locale *L = &g->loc[g->cur];
    const u32 CEIL = RGB(238, 232, 220), KW = RGB(236, 238, 232), KW2 = RGB(214, 220, 214);
    const u32 RW = RGB(108, 124, 172), RW2 = RGB(96, 110, 158);
    const u32 FW = RGB(196, 224, 240), FW2 = RGB(172, 206, 228);
    const u32 AW = RGB(236, 224, 200), WOOD = RGB(130, 86, 52);

    /* suelos */
    tiles(-12.0f, 6.0f, -0.2f, 0.0f, -8.0f, 0.5f, 2.0f, RGB(226,228,232), RGB(178,184,196), 31);
    tiles(6.0f, 12.0f, -0.2f, 0.0f, -8.0f, 0.5f, 2.0f, RGB(96,108,150), RGB(84,96,138), 31);
    tiles(-18.0f, -12.0f, -0.2f, 0.0f, -8.0f, 0.5f, 2.0f, RGB(210,232,246), RGB(172,208,232), 31);
    tiles(-12.0f, 12.0f, -0.2f, 0.0f, 0.5f, 12.0f, 2.0f, L->floor1, L->floor2, 31);

    /* techo (solo la cara de abajo): el local queda sellado */
    tiles(-12.4f, 12.4f, 4.0f, 4.4f, -8.4f, 12.4f, 2.2f, CEIL, RGB(228,222,210), 32);
    tiles(-18.4f, -12.4f, 4.0f, 4.4f, -8.4f, 0.7f, 2.2f, RGB(222,240,250), RGB(204,228,244), 32);

    /* muros exteriores */
    tiles(-18.4f, -12.4f, 0.0f, WALL_H, -8.4f, -8.0f, 2.0f, FW, FW2, 31);
    tiles(-12.4f, 5.8f, 0.0f, WALL_H, -8.4f, -8.0f, 2.0f, KW, KW2, 31);
    tiles(5.8f, 12.4f, 0.0f, WALL_H, -8.4f, -8.0f, 2.0f, RW, RW2, 31);
    tiles(-18.4f, -18.0f, 0.0f, WALL_H, -8.0f, 0.7f, 2.0f, FW, FW2, 31);
    tiles(-18.0f, -12.4f, 0.0f, WALL_H, 0.3f, 0.7f, 2.0f, FW, FW2, 31);
    tiles(12.0f, 12.4f, 0.0f, WALL_H, -8.0f, 0.7f, 2.0f, RW, RW2, 31);
    tiles(12.0f, 12.4f, 0.0f, WALL_H, 0.7f, 12.4f, 2.0f, L->wall, AW, 31);
    tiles(-12.4f, 12.4f, 0.0f, WALL_H, 12.0f, 12.4f, 2.0f, L->wall, AW, 31);   /* pared frontal; la puerta se dibuja delante */

    /* muro C (cocina / congelador / comedor), con puerta al congelador */
    tiles(-12.4f, -12.0f, 0.0f, WALL_H, -8.0f, -5.0f, 2.0f, KW, KW2, 31);
    tiles(-12.4f, -12.0f, 2.6f, WALL_H, -5.0f, -3.0f, 2.0f, KW, KW2, 31);
    tiles(-12.4f, -12.0f, 0.0f, WALL_H, -3.0f, 0.7f, 2.0f, KW, KW2, 31);
    tiles(-12.4f, -12.0f, 0.0f, WALL_H, 0.7f, 12.4f, 2.0f, L->wall, AW, 31);

    /* muro A (cocina / comedor): ventanilla del mostrador y puerta de servicio */
    tiles(-12.0f, -6.0f, 0.0f, WALL_H, 0.3f, 0.7f, 2.0f, AW, KW2, 31);
    tiles(-6.0f, 0.0f, 0.0f, 1.0f, 0.3f, 0.7f, 2.0f, WOOD, WOOD, 31);
    tiles(-6.0f, 0.0f, 2.4f, WALL_H, 0.3f, 0.7f, 2.0f, AW, KW2, 31);
    tiles(0.0f, 1.5f, 0.0f, WALL_H, 0.3f, 0.7f, 2.0f, AW, KW2, 31);
    tiles(1.5f, 4.0f, 2.6f, WALL_H, 0.3f, 0.7f, 2.0f, AW, KW2, 31);
    tiles(4.0f, 12.0f, 0.0f, WALL_H, 0.3f, 0.7f, 2.0f, AW, KW2, 31);

    /* muro B (cocina / descanso), con puerta */
    tiles(5.8f, 6.2f, 0.0f, WALL_H, -8.0f, -5.0f, 2.0f, RW, RW2, 31);
    tiles(5.8f, 6.2f, 2.6f, WALL_H, -5.0f, -3.0f, 2.0f, RW, RW2, 31);
    tiles(5.8f, 6.2f, 0.0f, WALL_H, -3.0f, 0.7f, 2.0f, RW, RW2, 31);
}

void r_draw_world(const Game *g, float t)
{
    const Locale *L = &g->loc[g->cur];
    int i, lvl = g->level > 7 ? 7 : g->level;
    int head = -1, bestseq = 1 << 30;
    int night = g->night > 0.5f;
    u32 lamp = night ? RGB(120, 112, 80) : RGB(255, 250, 210);
    static const float LX[] = {-9.0f, -4.5f, 0.0f, 4.0f};
    static const float LZ[] = {-5.5f, -1.5f};
    static const float DX[] = {-8.0f, -3.0f, 3.0f, 8.0f};
    static const float DZ[] = {3.2f, 7.0f, 10.5f};
    int a, b;

    rtime = t;
    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();

    draw_shell(g);

    /* puerta de entrada y cartel ABIERTO / CERRADO */
    r_box(0.0f, 1.2f, 11.85f, 2.0f, 2.4f, 0.10f, RGB(120, 76, 44));
    r_box(0.0f, 1.2f, 11.78f, 1.5f, 2.0f, 0.04f, RGB(146, 96, 58));
    r_box(0.0f, 2.1f, 11.72f, 0.9f, 0.28f, 0.03f, g->phase == PH_REST ? RGB(220, 50, 50) : RGB(60, 210, 90));

    /* lamparas */
    for (a = 0; a < 4; a++) for (b = 0; b < 2; b++)
        if (vis(LX[a], LZ[b], 3.0f)) r_boxf(LX[a], 3.94f, LZ[b], 0.9f, 0.08f, 0.5f, lamp, 63);
    for (a = 0; a < 4; a++) for (b = 0; b < 3; b++)
        if (vis(DX[a], DZ[b], 3.0f)) r_boxf(DX[a], 3.94f, DZ[b], 0.9f, 0.08f, 0.5f, lamp, 63);
    r_boxf(9.0f, 3.94f, -4.0f, 0.9f, 0.08f, 0.5f, lamp, 63);
    r_boxf(-15.0f, 3.94f, -4.0f, 0.9f, 0.08f, 0.5f, lamp, 63);

    /* ---- mostrador ---- */
    r_box(-3.0f, 1.04f, 0.5f, 6.2f, 0.08f, 1.7f, RGB(235, 225, 200));
    r_box(-3.0f, 1.28f, 0.2f, 0.6f, 0.40f, 0.5f, RGB(60, 60, 70));
    r_box(-3.0f, 1.55f, 0.08f, 0.5f, 0.25f, 0.05f, RGB(90, 230, 160));

    /* ---- cocina ---- */
    r_box(DOUGH_X, 0.5f, DOUGH_Z, 1.2f, 1.0f, 1.2f, RGB(120, 80, 50));
    r_box(DOUGH_X, 1.02f, DOUGH_Z, 1.3f, 0.06f, 1.3f, RGB(220, 210, 190));
    r_push(DOUGH_X, 1.05f, DOUGH_Z, 0.0f);
    r_prism(8, 0.35f, 0.30f, 0.14f, RGB(240, 225, 180));
    r_pop();

    r_box(FRIDGE_X, 1.0f, FRIDGE_Z, 0.9f, 2.0f, 1.1f, RGB(230, 240, 250));
    r_box(FRIDGE_X + 0.47f, 1.0f, FRIDGE_Z, 0.05f, 1.8f, 0.9f, RGB(110, 170, 230));
    r_box(FRIDGE_X + 0.52f, 1.1f, FRIDGE_Z + 0.35f, 0.05f, 0.5f, 0.06f, RGB(60, 60, 60));
    r_box(FRIDGE_X, 2.15f, FRIDGE_Z, 0.4f, 0.2f, 0.4f, DRINKS[g->sel_drink].col);

    for (i = 0; i < MAX_OVENS; i++) {
        const Oven *o = &L->ov[i];
        float ox = OVEN_X[i];
        u32 door;
        if (!o->active || !vis(ox, MACH_Z, 3.0f)) continue;
        switch (o->state) {
        case 1:  door = (((int)(t * 8)) & 1) ? RGB(255, 140, 30) : RGB(255, 100, 20); break;
        case 2:  door = RGB(70, 220, 90); break;
        case 3:  door = RGB(220, 40, 40); break;
        default: door = RGB(40, 40, 44); break;
        }
        r_box(ox, 0.65f, MACH_Z, 1.5f, 1.3f, 1.2f, RGB(70, 72, 80));
        r_box(ox, 0.65f, MACH_Z + 0.62f, 1.1f, 0.8f, 0.05f, door);
        r_box(ox, 1.35f, MACH_Z, 1.6f, 0.10f, 1.3f, RGB(40, 40, 46));
        r_box(ox + 0.5f, 1.70f, MACH_Z - 0.3f, 0.3f, 0.6f, 0.3f, RGB(50, 50, 56));
        if (o->state > 0) {
            Pizza tp = o->pz;
            if (o->state >= 2) { tp.stage = 4; tp.burnt = (o->state == 3); }
            r_push(ox, 1.42f, MACH_Z, t * 0.5f);
            r_pizza(&tp, 0.40f);
            r_pop();
        }
    }

    for (i = 0; i < MAX_FRYERS; i++) {
        const Fryer *f = &L->fr[i];
        float fx = FRYER_X[i];
        if (!f->active || !vis(fx, MACH_Z, 3.0f)) continue;
        r_box(fx, 0.45f, MACH_Z, 1.1f, 0.9f, 1.0f, RGB(150, 155, 165));
        r_box(fx, 0.93f, MACH_Z, 0.9f, 0.06f, 0.8f, f->state == 1 ? RGB(210, 150, 40) : RGB(230, 190, 60));
        r_box(fx, 1.10f, MACH_Z - 0.5f, 0.10f, 0.40f, 0.10f, RGB(40, 40, 40));
        if (f->state == 1) {
            for (a = 0; a < 3; a++) {
                r_push(fx - 0.25f + a * 0.25f, 0.96f + fabsf(sinf(t * 6 + a)) * 0.08f, MACH_Z, 0.0f);
                r_prism(5, 0.07f, 0.06f, 0.05f, RGB(255, 230, 120));
                r_pop();
            }
        } else if (f->state == 2) {
            for (a = 0; a < 5; a++)
                r_box(fx - 0.28f + a * 0.14f, 1.10f + (a % 2) * 0.05f, MACH_Z, 0.08f, 0.25f, 0.08f, RGB(245, 205, 70));
        }
    }

    /* contenedores: comprados = color; por comprar = tenue con marca dorada; bloqueados = gris */
    for (i = 0; i < NUM_ING; i++) {
        float bx = bin_x(i);
        int owned = (g->own_mask >> i) & 1;
        int avail = ING_DEFS[i].level <= lvl;
        u32 body, top, top2;
        if (!vis(bx, BIN_Z, 2.0f)) continue;
        body = i >= NUM_KITCHEN_ING ? RGB(176, 208, 232) : RGB(150, 100, 60);
        if (owned) { top = ING_DEFS[i].col; top2 = ING_DEFS[i].col2; }
        else if (avail) { top = dim(ING_DEFS[i].col); top2 = RGB(230, 196, 60); }
        else { body = RGB(90, 90, 95); top = RGB(60, 60, 65); top2 = RGB(60, 60, 65); }
        r_box(bx, 0.35f, BIN_Z, 0.70f, 0.70f, 0.70f, body);
        r_box(bx, 0.72f, BIN_Z, 0.60f, 0.10f, 0.55f, top);
        r_box(bx, 0.79f, BIN_Z, 0.30f, 0.06f, 0.30f, top2);
    }

    /* congelador: estanteria y bloques de hielo */
    r_box(-17.7f, 1.1f, -3.2f, 0.5f, 2.2f, 5.0f, RGB(150, 186, 210));
    r_box(-17.7f, 2.25f, -3.2f, 0.52f, 0.06f, 5.0f, RGB(236, 246, 252));
    r_box(-17.7f, 1.2f, -3.2f, 0.52f, 0.05f, 5.0f, RGB(236, 246, 252));
    r_box(-15.0f, 0.3f, -1.0f, 0.9f, 0.6f, 0.9f, RGB(190, 226, 246));
    r_box(-14.2f, 0.2f, -0.6f, 0.6f, 0.4f, 0.6f, RGB(210, 238, 252));

    /* ---- sala de descanso ---- */
    r_box(BOARD_X, 0.5f, BOARD_Z + 0.1f, 2.6f, 1.0f, 0.8f, RGB(130, 86, 52));
    r_box(BOARD_X, 2.0f, -7.9f, 2.6f, 1.4f, 0.10f, RGB(40, 72, 52));
    r_box(BOARD_X - 0.8f, 2.2f, -7.82f, 0.5f, 0.35f, 0.04f, RGB(230, 196, 60));
    r_box(BOARD_X, 2.2f, -7.82f, 0.5f, 0.35f, 0.04f, RGB(220, 80, 70));
    r_box(BOARD_X + 0.8f, 2.2f, -7.82f, 0.5f, 0.35f, 0.04f, RGB(90, 170, 220));
    r_box(BOARD_X, 1.7f, -7.82f, 2.0f, 0.3f, 0.04f, RGB(236, 236, 236));
    r_box(BED_X, 0.30f, BED_Z, 1.6f, 0.40f, 2.4f, RGB(120, 80, 50));
    r_box(BED_X, 0.55f, BED_Z, 1.5f, 0.20f, 2.2f, RGB(230, 235, 245));
    r_box(BED_X, 0.70f, BED_Z - 0.9f, 1.0f, 0.12f, 0.4f, RGB(255, 255, 255));
    r_box(BED_X, 0.68f, BED_Z + 0.3f, 1.5f, 0.10f, 1.4f, RGB(200, 70, 70));
    r_box(7.0f, 0.30f, -1.0f, 0.9f, 0.60f, 2.0f, RGB(70, 90, 160));
    r_box(6.65f, 0.75f, -1.0f, 0.2f, 0.60f, 2.0f, RGB(60, 80, 148));
    r_push(11.3f, 0.0f, -7.0f, 0.0f);
    r_prism(6, 0.25f, 0.20f, 0.40f, RGB(140, 90, 60));
    r_push(0.0f, 0.4f, 0.0f, 0.0f);
    r_prism(5, 0.40f, 0.0f, 0.9f, RGB(60, 150, 70));
    r_pop();
    r_pop();

    /* ---- comedor ---- */
    for (i = 0; i < NUM_TABLES; i++) {
        float tx = TABLE_X[i], tz = TABLE_Z[i];
        if (!vis(tx, tz, 3.0f)) continue;
        r_box(tx, 0.78f, tz, 1.3f, 0.06f, 1.3f, RGB(160, 110, 70));
        r_push(tx, 0.0f, tz, 0.0f);
        r_prism(6, 0.4f, 0.4f, 0.04f, RGB(70, 50, 36));
        r_prism(6, 0.12f, 0.10f, 0.78f, RGB(90, 60, 40));
        r_pop();
        draw_chair(tx, tz + 1.35f, 1.0f);
        draw_chair(tx, tz - 1.35f, -1.0f);
    }
    /* cuadros */
    r_box(-12.0f + 0.25f, 2.3f, 6.0f, 0.08f, 0.9f, 1.4f, RGB(210, 170, 70));
    r_box(12.0f - 0.25f, 2.3f, 6.0f, 0.08f, 0.9f, 1.4f, RGB(70, 140, 200));
    r_box(-6.0f, 2.3f, 11.7f, 1.4f, 0.9f, 0.08f, RGB(200, 80, 60));
    r_box(6.0f, 2.3f, 11.7f, 1.4f, 0.9f, 0.08f, RGB(90, 160, 90));

    /* manchas */
    for (i = 0; i < MAX_STAINS; i++) {
        if (!g->stain[i].active) continue;
        r_push(g->stain[i].x, 0.01f, g->stain[i].z, 0.0f);
        r_prism(7, g->stain[i].sz, g->stain[i].sz * 0.9f, 0.02f, RGB(120, 75, 25));
        r_pop();
    }

    /* clientes */
    for (i = 0; i < MAX_CUST; i++) {
        const Customer *c = &g->cust[i];
        if (c->active && c->state <= CS_WAIT && c->seq < bestseq) { bestseq = c->seq; head = i; }
    }
    for (i = 0; i < MAX_CUST; i++) {
        const Customer *c = &g->cust[i];
        int sit;
        if (!c->active) continue;
        sit = (c->state == CS_WAIT || c->state == CS_EAT);
        draw_person(c->x, c->z, c->ry, c->shirt, c->skin, c->hair, 0, c->anim, 0, sit);
        if (c->state == CS_WAIT) {
            float frac = c->patience / c->maxpat, bw;
            u32 bc;
            if (frac < 0.0f) frac = 0.0f;
            if (frac > 1.0f) frac = 1.0f;
            bw = 0.6f * frac;
            bc = (i != head) ? RGB(150, 150, 160)
                             : (frac > 0.5f ? RGB(80, 220, 90) : (frac > 0.25f ? RGB(240, 200, 60) : RGB(230, 60, 50)));
            r_box(c->x, 1.85f, c->z, 0.62f, 0.07f, 0.07f, RGB(40, 40, 40));
            r_box(c->x - 0.3f + bw * 0.5f, 1.85f, c->z - 0.03f, bw, 0.07f, 0.07f, bc);
        }
        if ((c->state == CS_WAIT || c->state == CS_EAT) && c->table >= 0) {
            float tx = TABLE_X[c->table], tz = TABLE_Z[c->table];
            if (c->gotp) {
                Pizza tp;
                pizza_from_mask(c->mask, &tp);
                r_push(tx, 0.81f, tz, 0.0f);
                r_pizza(&tp, 0.30f);
                r_pop();
            }
            if (c->gotd) { r_push(tx + 0.45f, 0.81f, tz - 0.2f, 0.0f); r_drink(c->drink); r_pop(); }
            if (c->gotf) { r_push(tx - 0.45f, 0.81f, tz - 0.2f, 0.0f); r_fries(); r_pop(); }
        }
    }

    /* empleados */
    for (i = 0; i < MAX_EMP; i++) {
        const Emp *e = &g->emp[i];
        if (!e->active) continue;
        draw_person(e->x, e->z, e->ry, e->type == 0 ? RGB(245, 245, 245) : RGB(70, 140, 230),
                    RGB(230, 190, 150), RGB(60, 40, 20), e->type == 0 ? 1 : 2,
                    (e->state != 0) ? t * 10.0f : 0.0f, e->type == 0, 0);
    }

    /* objeto en la mano (primera persona) */
    if (g->hold.type != H_NONE) {
        float cp = cosf(g->pitch), sp = sinf(g->pitch);
        float fx = sinf(g->yaw), fz = cosf(g->yaw), rx = -fz, rz = fx;
        float hx = g->px + fx * cp * 0.70f + rx * 0.30f;
        float hy = 1.6f + sp * 0.70f - 0.36f;
        float hz = g->pz + fz * cp * 0.70f + rz * 0.30f;
        r_item(&g->hold, hx, hy, hz, g->yaw, 0.75f);
    }

    /* flecha sobre lo que estas mirando */
    if (g->hl_on) {
        r_push(g->hl_x, g->hl_y + 0.15f * sinf(t * 4.0f), g->hl_z, t * 2.0f);
        r_prism(4, 0.0f, 0.22f, 0.40f, RGB(255, 205, 60));
        r_pop();
    }
}

/* ------------------------------------------------------------------ */
/* HUD 2D                                                              */
/* ------------------------------------------------------------------ */
void r_2d_begin(void)
{
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_LIGHTING);
    sceGuDisable(GU_FOG);
    sceGuDisable(GU_CULL_FACE);
    sceGuEnable(GU_BLEND);
    sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
}

void r_rect(int x, int y, int w, int h, u32 col)
{
    RV *v = (RV *)sceGuGetMemory(2 * sizeof(RV));
    v[0].c = col; v[0].x = (short)x;       v[0].y = (short)y;       v[0].z = 0;
    v[1].c = col; v[1].x = (short)(x + w); v[1].y = (short)(y + h); v[1].z = 0;
    sceGuDisable(GU_TEXTURE_2D);
    sceGuDrawArray(GU_SPRITES, GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D, 2, 0, v);
}

void r_panel(int x, int y, int w, int h)
{
    u32 b = 0xFFE6E6E6;
    r_rect(x, y, w, h, 0xB4000000);
    r_rect(x, y, w, 1, b);
    r_rect(x, y + h - 1, w, 1, b);
    r_rect(x, y, 1, h, b);
    r_rect(x + w - 1, y, 1, h, b);
}

int r_text_w(const char *s) { return (int)strlen(s) * 8; }

void r_text_s(int x, int y, int scale, u32 col, const char *s)
{
    int n = (int)strlen(s), i;
    TV *v;
    if (n <= 0) return;
    v = (TV *)sceGuGetMemory(n * 2 * sizeof(TV));
    for (i = 0; i < n; i++) {
        unsigned ch = ((unsigned char)s[i]) & 127;
        unsigned short u0 = (unsigned short)((ch % 16) * 8), v0 = (unsigned short)((ch / 16) * 8);
        v[2 * i].u = u0;     v[2 * i].v = v0;     v[2 * i].c = col;
        v[2 * i].x = (short)(x + i * 8 * scale);  v[2 * i].y = (short)y;  v[2 * i].z = 0;
        v[2 * i + 1].u = u0 + 8; v[2 * i + 1].v = v0 + 8; v[2 * i + 1].c = col;
        v[2 * i + 1].x = (short)(x + (i + 1) * 8 * scale); v[2 * i + 1].y = (short)(y + 8 * scale); v[2 * i + 1].z = 0;
    }
    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexImage(0, 128, 64, 128, fonttex);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_16BIT | GU_COLOR_8888 | GU_VERTEX_16BIT | GU_TRANSFORM_2D, n * 2, 0, v);
    sceGuDisable(GU_TEXTURE_2D);
}

void r_text(int x, int y, u32 col, const char *s)
{
    r_text_s(x + 1, y + 1, 1, 0xFF000000, s);
    r_text_s(x, y, 1, col, s);
}

#include <pspkernel.h>
#include <pspctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "game_types.h"
#include "renderer.h"
#include "audio.h"

PSP_MODULE_INFO("PizzaLowPoly", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);

#define PI_F  3.14159265f
#define GOLD  RGB(255, 205, 60)
#define WHITE RGB(255, 255, 255)
#define GREY  RGB(170, 170, 170)
#define EYE_H 1.6f
#define PLAYER_R 0.32f
#define SHOP_PAGES 6

enum { S_NONE = 0, S_DOUGH, S_BIN, S_FRIDGE, S_OVEN, S_FRYER, S_TABLE, S_BOARD, S_BED, S_STAIN };
enum { Z_KITCHEN = 0, Z_DINING, Z_REST, Z_FREEZER };

static Game g;
static SceCtrlData pad;
static unsigned int prev_btn = 0;
static float gtime = 0.0f;

#define PRESSED(b) ((pad.Buttons & (b)) && !(prev_btn & (b)))
#define HELD(b)    (pad.Buttons & (b))

typedef struct { int type, idx; float x, y, z, score; } Near;
typedef struct { float x0, z0, x1, z1; } Rect;
typedef struct { char name[48]; int price; int state; } Row;   /* state: 0 comprar, 1 comprado, 2 bloqueado, 3 maximo */

/* ------------------------------------------------------------------ */
/* Utilidades                                                          */
/* ------------------------------------------------------------------ */
static float frand(float a, float b) { return a + (b - a) * ((float)rand() / (float)RAND_MAX); }
static int imin(int a, int b) { return a < b ? a : b; }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void msg(const char *s)
{
    snprintf(g.msg, sizeof(g.msg), "%s", s);
    g.msg_t = 3.0f;
}

static int lvl_req(int L) { return 5 * (L - 1); }          /* un nivel por jornada de 5 clientes, sin tope */

static int calc_level(void)
{
    int L = 1;
    while (L < 99 && g.served >= lvl_req(L + 1)) L++;
    return L;
}

static int is_owned(int id) { return (int)((g.own_mask >> id) & 1u); }
static int is_avail(int id) { return ING_DEFS[id].level <= imin(g.level, 7); }

static int ing_price(int id)
{
    int p = 40 + 35 * (ING_DEFS[id].level - 2);
    if (id == I_SECRETA) p *= 2;
    return p;
}

static int zone_of(float x, float z)
{
    if (z > 0.5f) return Z_DINING;
    if (x > 6.0f) return Z_REST;
    if (x < -12.0f) return Z_FREEZER;
    return Z_KITCHEN;
}

static u32 pizza_mask(const Pizza *p)
{
    u32 m = 0;
    int i;
    for (i = 0; i < p->n; i++) m |= 1u << p->layers[i];
    return m;
}

/* Orden estricto: Masa -> Salsa -> Queso -> Topping -> Horno -> Frio */
static const char *try_add(Pizza *p, int id)
{
    const IngDef *d = &ING_DEFS[id];
    if (pizza_mask(p) & (1u << id)) return "Ya lleva eso";
    if (p->n >= MAX_LAYERS) return "Pizza llena";
    switch (d->kind) {
    case K_SAUCE:
        if (p->stage != 0) return "La salsa va primero";
        p->stage = 1; break;
    case K_CHEESE:
        if (p->stage < 1) return "Primero la salsa";
        if (p->stage > 2) return "El queso va antes";
        p->stage = 2; break;
    case K_TOPPING:
        if (p->stage < 2) return "Falta salsa y queso";
        if (p->stage > 3) return "Ya esta horneada";
        p->stage = 3; break;
    default:
        if (p->stage < 4) return "Va despues del horno";
        p->stage = 5; break;
    }
    p->layers[p->n++] = (uint8_t)id;
    return NULL;
}

static int stain_count(void)
{
    int i, n = 0;
    for (i = 0; i < MAX_STAINS; i++) if (g.stain[i].active) n++;
    return n;
}

static void add_stain_at(float x, float z)
{
    int i;
    for (i = 0; i < MAX_STAINS; i++) {
        if (!g.stain[i].active) {
            g.stain[i].active = 1; g.stain[i].x = x; g.stain[i].z = z;
            g.stain[i].sz = frand(0.3f, 0.5f);
            return;
        }
    }
}

static void add_stain(void)
{
    int r = rand() % 10;
    if (r < 5)      add_stain_at(frand(-10.5f, 5.0f), frand(-6.2f, -0.8f));
    else if (r < 8) add_stain_at(frand(-10.0f, 10.0f), frand(2.0f, 11.0f));
    else            add_stain_at(frand(7.0f, 11.0f), frand(-6.0f, -0.6f));
}

/* ------------------------------------------------------------------ */
/* Inicializacion                                                      */
/* ------------------------------------------------------------------ */
static void sync_emps(void)
{
    Locale *L = &g.loc[g.cur];
    int i, k = 0;
    memset(g.emp, 0, sizeof(g.emp));
    for (i = 0; i < L->ncook && k < MAX_EMP; i++, k++) {
        Emp *e = &g.emp[k];
        e->type = 0; e->active = 1;
        e->hx = e->x = -1.0f + i * 1.4f; e->hz = e->z = -2.5f;
    }
    for (i = 0; i < L->ncleaner && k < MAX_EMP; i++, k++) {
        Emp *e = &g.emp[k];
        e->type = 1; e->active = 1;
        e->hx = e->x = 3.0f + i * 1.4f; e->hz = e->z = -2.0f;
    }
}

static void init_locale(Locale *L, const char *name, int price, float mult, u32 f1, u32 f2, u32 wall)
{
    memset(L, 0, sizeof(*L));
    L->name = name; L->price = price; L->mult = mult;
    L->floor1 = f1; L->floor2 = f2; L->wall = wall;
    L->ov[0].active = 1;
    L->fr[0].active = 1;
}

static void reset_state(void)
{
    memset(&g, 0, sizeof(g));
    g.mode = MODE_MENU;
    g.volume = 7; g.sens = 3; g.fog = 1; g.hints = 1;
    g.px = -1.5f; g.pz = -2.2f; g.yaw = PI_F; g.pitch = 0.0f;
    g.money = 0; g.day = 1; g.level = 1;
    g.own_mask = (1u << I_TOMATE) | (1u << I_MOZZA) | (1u << I_PEPPERONI) | (1u << I_CHAMPI);
    init_locale(&g.loc[0], "Pizzeria Barrio", 0, 1.0f, RGB(176,124,84), RGB(150,100,66), RGB(196,92,72));
    g.loc[0].owned = 1;
    init_locale(&g.loc[1], "Pizzeria Centro", 1500, 1.6f, RGB(200,200,206), RGB(120,126,140), RGB(78,120,176));
    init_locale(&g.loc[2], "Pizzeria Aeropuerto", 5000, 2.4f, RGB(120,160,130), RGB(88,128,98), RGB(84,84,110));
    g.cur = 0;
    g.phase = PH_DAY;
    sync_emps();
    audio_set_volume(g.volume * 10);
}

/* Escena demo del menu principal */
static void demo_populate(void)
{
    Locale *L = &g.loc[0];
    int i;
    for (i = 0; i < 2; i++) {
        Customer *c = &g.cust[i];
        c->active = 1; c->state = CS_WAIT; c->table = i; c->seq = i + 1;
        c->x = TABLE_X[i]; c->z = TABLE_Z[i] + 0.95f; c->ry = PI_F;
        c->patience = c->maxpat = 100.0f;
        c->shirt = i ? RGB(90,160,90) : RGB(200,80,120);
        c->skin = RGB(230,190,150); c->hair = RGB(60,40,25);
    }
    L->ov[0].state = 1;
    L->ov[0].pz.stage = 3; L->ov[0].pz.n = 3;
    L->ov[0].pz.layers[0] = I_TOMATE; L->ov[0].pz.layers[1] = I_MOZZA; L->ov[0].pz.layers[2] = I_PEPPERONI;
}

/* ------------------------------------------------------------------ */
/* Colisiones (el local es cerrado: paredes, mobiliario y maquinas)    */
/* ------------------------------------------------------------------ */
static void rect(Rect *r, int *n, float x0, float z0, float x1, float z1)
{
    r[*n].x0 = x0; r[*n].z0 = z0; r[*n].x1 = x1; r[*n].z1 = z1;
    (*n)++;
}

static int build_rects(Rect *r)
{
    Locale *L = &g.loc[g.cur];
    int n = 0, i;
    /* paredes exteriores */
    rect(r, &n, -18.6f, -8.6f, 12.6f, -8.0f);
    rect(r, &n, 12.0f, -8.6f, 12.6f, 12.6f);
    rect(r, &n, -18.6f, 12.0f, 12.6f, 12.6f);
    rect(r, &n, -18.6f, -8.6f, -18.0f, 0.7f);
    rect(r, &n, -18.6f, 0.3f, -12.0f, 0.7f);
    rect(r, &n, -12.6f, 0.7f, -12.0f, 12.6f);
    /* muro C (puerta del congelador en z[-5,-3]) */
    rect(r, &n, -12.4f, -8.0f, -11.8f, -5.0f);
    rect(r, &n, -12.4f, -3.0f, -11.8f, 0.7f);
    /* muro A (puerta de servicio en x[1.5,4]) */
    rect(r, &n, -12.0f, 0.3f, 1.5f, 0.7f);
    rect(r, &n, 4.0f, 0.3f, 12.0f, 0.7f);
    /* muro B (puerta del descanso en z[-5,-3]) */
    rect(r, &n, 5.8f, -8.0f, 6.2f, -5.0f);
    rect(r, &n, 5.8f, -3.0f, 6.2f, 0.7f);
    /* contenedores, estanteria del congelador, mostrador */
    rect(r, &n, -11.6f, -8.0f, 6.0f, -7.15f);
    rect(r, &n, -17.4f, -8.0f, -12.6f, -7.15f);
    rect(r, &n, -18.0f, -5.7f, -17.4f, -0.7f);
    rect(r, &n, -6.1f, -0.4f, 0.1f, 0.3f);
    rect(r, &n, -6.1f, 0.7f, 0.1f, 1.3f);
    /* cocina */
    rect(r, &n, DOUGH_X - 0.65f, DOUGH_Z - 0.65f, DOUGH_X + 0.65f, DOUGH_Z + 0.65f);
    rect(r, &n, FRIDGE_X - 0.5f, FRIDGE_Z - 0.6f, FRIDGE_X + 0.5f, FRIDGE_Z + 0.6f);
    for (i = 0; i < MAX_OVENS; i++)
        if (L->ov[i].active) rect(r, &n, OVEN_X[i] - 0.8f, MACH_Z - 0.65f, OVEN_X[i] + 0.8f, MACH_Z + 0.65f);
    for (i = 0; i < MAX_FRYERS; i++)
        if (L->fr[i].active) rect(r, &n, FRYER_X[i] - 0.6f, MACH_Z - 0.55f, FRYER_X[i] + 0.6f, MACH_Z + 0.55f);
    /* descanso */
    rect(r, &n, BOARD_X - 1.3f, -8.0f, BOARD_X + 1.3f, BOARD_Z + 0.55f);
    rect(r, &n, BED_X - 0.8f, BED_Z - 1.2f, BED_X + 0.8f, BED_Z + 1.2f);
    rect(r, &n, 6.2f, -2.0f, 7.5f, 0.0f);
    /* mesas del comedor */
    for (i = 0; i < NUM_TABLES; i++)
        rect(r, &n, TABLE_X[i] - 0.65f, TABLE_Z[i] - 0.65f, TABLE_X[i] + 0.65f, TABLE_Z[i] + 0.65f);
    return n;
}

static void resolve_collisions(void)
{
    Rect r[64];
    int n = build_rects(r), i, it;
    for (it = 0; it < 3; it++) {
        for (i = 0; i < n; i++) {
            float nx = clampf(g.px, r[i].x0, r[i].x1), nz = clampf(g.pz, r[i].z0, r[i].z1);
            float dx = g.px - nx, dz = g.pz - nz, d2 = dx * dx + dz * dz;
            if (d2 >= PLAYER_R * PLAYER_R) continue;
            if (d2 > 1e-6f) {
                float d = sqrtf(d2);
                g.px = nx + dx / d * PLAYER_R;
                g.pz = nz + dz / d * PLAYER_R;
            } else {                                  /* dentro del rectangulo: sacar por el lado mas cercano */
                float l = g.px - r[i].x0, rr = r[i].x1 - g.px, t = g.pz - r[i].z0, b = r[i].z1 - g.pz;
                float m = l;
                int side = 0;
                if (rr < m) { m = rr; side = 1; }
                if (t < m)  { m = t;  side = 2; }
                if (b < m)  { m = b;  side = 3; }
                if (side == 0) g.px = r[i].x0 - PLAYER_R;
                else if (side == 1) g.px = r[i].x1 + PLAYER_R;
                else if (side == 2) g.pz = r[i].z0 - PLAYER_R;
                else g.pz = r[i].z1 + PLAYER_R;
            }
        }
    }
    g.px = clampf(g.px, -17.6f, 11.6f);
    g.pz = clampf(g.pz, -7.6f, 11.6f);
}

/* ------------------------------------------------------------------ */
/* Clientes y pedidos                                                  */
/* ------------------------------------------------------------------ */
static int rand_ing(int kind)
{
    int ids[NUM_ING], n = 0, i;
    for (i = 0; i < NUM_ING; i++)
        if (ING_DEFS[i].kind == kind && is_owned(i) && is_avail(i)) ids[n++] = i;
    return n ? ids[rand() % n] : -1;
}

static void make_order(Customer *c)
{
    int id, i, nt, maxt;
    c->mask = 0;
    id = rand_ing(K_SAUCE);  if (id >= 0) c->mask |= 1u << id;
    id = rand_ing(K_CHEESE); if (id >= 0) c->mask |= 1u << id;
    if (g.level >= 3 && rand() % 3 == 0) { id = rand_ing(K_CHEESE); if (id >= 0) c->mask |= 1u << id; }
    maxt = 1 + g.level / 2;
    if (maxt > 3) maxt = 3;
    nt = rand() % (maxt + 1);
    for (i = 0; i < nt; i++) { id = rand_ing(K_TOPPING); if (id >= 0) c->mask |= 1u << id; }
    if (g.level >= 6 && rand() % 100 < 35) { id = rand_ing(K_COLD); if (id >= 0) c->mask |= 1u << id; }
    c->drink = (rand() % 2) ? rand() % NUM_DRINKS : -1;
    c->fries = (rand() % 100) < 35;
}

static void spawn_customer(int tut)
{
    static const u32 shirts[5] = {RGB(200,80,120), RGB(90,160,90), RGB(90,120,200), RGB(220,190,70), RGB(150,100,200)};
    static const u32 skins[3]  = {RGB(240,200,160), RGB(200,150,110), RGB(140,95,65)};
    int s;
    for (s = 0; s < MAX_CUST; s++) {
        Customer *c = &g.cust[s];
        if (c->active) continue;
        memset(c, 0, sizeof(*c));
        c->active = 1; c->state = CS_ENTER; c->table = -1; c->tut = tut;
        c->seq = ++g.seq_counter;
        c->x = DOOR_X; c->z = DOOR_Z; c->tx = QUEUE_X; c->tz = QUEUE_Z;
        c->ry = PI_F;
        c->shirt = shirts[rand() % 5];
        c->skin = skins[rand() % 3];
        c->hair = RGB(40 + rand() % 40, 30 + rand() % 30, 20);
        if (tut) {
            c->mask = (1u << I_TOMATE) | (1u << I_MOZZA);
            c->drink = -1; c->fries = 0;
            c->maxpat = 99999.0f;
        } else {
            make_order(c);
            c->maxpat = (150.0f - (float)imin(g.day, 10) * 4.0f) * (1.0f + 0.2f * (float)g.pu[0]);
        }
        c->patience = c->maxpat;
        return;
    }
}

static int walk_to(Customer *c, float dt, float speed)
{
    float dx = c->tx - c->x, dz = c->tz - c->z, d = sqrtf(dx * dx + dz * dz), st;
    if (d < 0.08f) return 1;
    st = speed * dt;
    if (st > d) st = d;
    c->x += dx / d * st; c->z += dz / d * st;
    c->ry = atan2f(dx, dz);
    c->anim += dt * 9.0f;
    return 0;
}

/* El "primero" es el cliente pendiente con menor numero de llegada */
static int head_idx(void)
{
    int i, best = -1, bs = 1 << 30;
    for (i = 0; i < MAX_CUST; i++)
        if (g.cust[i].active && g.cust[i].state <= CS_WAIT && g.cust[i].seq < bs) { bs = g.cust[i].seq; best = i; }
    return best;
}

static void finish_customer(Customer *c)
{
    float base = 15.0f, frac, tip, m;
    int i, total, old;
    char b[64];

    if (c->state >= CS_EAT) return;
    for (i = 0; i < NUM_ING; i++) if (c->mask & (1u << i)) base += ING_DEFS[i].price;
    if (c->drink >= 0) base += DRINKS[c->drink].price;
    if (c->fries) base += 4.0f;
    frac = c->patience / c->maxpat;
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    tip = base * 0.3f * frac * (1.0f + 0.5f * (float)g.pu[2]);

    g.streak++;
    m = g.loc[g.cur].mult * (1.0f + 0.1f * (float)(g.streak > 10 ? 10 : g.streak));
    total = (int)((base + tip) * m + 0.5f);
    g.money += total;
    g.served++;
    c->state = CS_EAT; c->t = 0.0f; c->happy = 1;
    if (c->tut) g.tut_served = 1; else g.shift_done++;
    audio_play(SFX_REGISTER);

    old = g.level;
    g.level = calc_level();
    if (g.level > old) {
        snprintf(b, sizeof(b), "NIVEL %d! Nuevos ingredientes en la tienda", g.level);
        msg(b);
        audio_play(SFX_LEVELUP);
    } else {
        snprintf(b, sizeof(b), "+$%d (propina $%d) combo x%d", total, (int)(tip * m), g.streak);
        msg(b);
    }
}

static void check_complete(Customer *c)
{
    if (c->state != CS_WAIT) return;
    if (c->gotp && (c->drink < 0 || c->gotd) && (!c->fries || c->gotf)) finish_customer(c);
}

static void deliver_to(int ci)
{
    Customer *c = &g.cust[ci];
    if (!c->active || c->state != CS_WAIT) { msg("Ese cliente aun no espera nada"); audio_play(SFX_ERROR); return; }
    if (g.hold.type == H_NONE) { msg("No llevas nada en la mano"); audio_play(SFX_ERROR); return; }
    if (g.hold.type == H_PIZZA) {
        if (c->gotp) { msg("Ya tiene su pizza"); audio_play(SFX_ERROR); return; }
        if (g.hold.pz.stage < 4) { msg("Falta hornearla"); audio_play(SFX_ERROR); return; }
        if (g.hold.pz.burnt) { msg("Esa pizza esta quemada!"); audio_play(SFX_ERROR); return; }
        if (pizza_mask(&g.hold.pz) != c->mask) { msg("No es lo que pidio"); audio_play(SFX_ERROR); return; }
        c->gotp = 1;
    } else if (g.hold.type == H_DRINK) {
        if (c->gotd || c->drink != g.hold.drink) { msg("Esa bebida no es la suya"); audio_play(SFX_ERROR); return; }
        c->gotd = 1;
    } else {
        if (!c->fries || c->gotf) { msg("No pidio patatas"); audio_play(SFX_ERROR); return; }
        c->gotf = 1;
    }
    g.hold.type = H_NONE;
    audio_play(SFX_PLACE);
    check_complete(c);
}

static void update_customers(float dt)
{
    int i, head = head_idx();
    for (i = 0; i < MAX_CUST; i++) {
        Customer *c = &g.cust[i];
        if (!c->active) continue;
        switch (c->state) {
        case CS_ENTER:
            if (walk_to(c, dt, 2.2f)) { c->state = CS_ORDER; c->t = 0.0f; c->ry = PI_F; c->anim = 0.0f; }
            break;
        case CS_ORDER:
            c->t += dt;
            if (c->t >= 2.5f) {                         /* pide en el mostrador y se va a sentar */
                int used[NUM_TABLES], k, free_n = 0, pick[NUM_TABLES];
                memset(used, 0, sizeof(used));
                for (k = 0; k < MAX_CUST; k++)
                    if (g.cust[k].active && g.cust[k].table >= 0) used[g.cust[k].table] = 1;
                for (k = 0; k < NUM_TABLES; k++) if (!used[k]) pick[free_n++] = k;
                c->table = pick[rand() % free_n];
                c->tx = TABLE_X[c->table]; c->tz = TABLE_Z[c->table] + 0.95f;
                c->state = CS_TOTABLE;
                audio_play(SFX_CLICK);
            }
            break;
        case CS_TOTABLE:
            if (walk_to(c, dt, 2.2f)) { c->state = CS_WAIT; c->ry = PI_F; c->anim = 0.0f; }
            break;
        case CS_WAIT:
            /* solo corre el temporizador del primer cliente; el segundo espera su turno */
            if (!c->tut && i == head) {
                float pr = 1.0f + (float)stain_count() * 0.04f;
                if (pr > 1.4f) pr = 1.4f;
                c->patience -= dt * pr;
                if (c->patience <= 0.0f) {
                    c->state = CS_LEAVE; c->happy = 0;
                    c->tx = DOOR_X; c->tz = DOOR_Z;
                    g.streak = 0;
                    g.shift_done++;
                    add_stain_at(TABLE_X[c->table], TABLE_Z[c->table] + 0.4f);
                    msg("Un cliente se fue enfadado");
                    audio_play(SFX_ERROR);
                }
            }
            break;
        case CS_EAT:
            c->t += dt;
            if (c->t >= 8.0f) { c->state = CS_LEAVE; c->tx = DOOR_X; c->tz = DOOR_Z; }
            break;
        default: /* CS_LEAVE */
            if (walk_to(c, dt, 2.4f)) c->active = 0;
            break;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Empleados IA (con rutas por las puertas)                            */
/* ------------------------------------------------------------------ */
static void build_path(Emp *e, float tx, float tz)
{
    static const float AK[2] = {2.75f, -1.2f}, AD[2] = {2.75f, 2.2f}, BK[2] = {4.8f, -4.0f}, BR[2] = {7.4f, -4.0f};
    int zs = zone_of(e->x, e->z), zt = zone_of(tx, tz);
    e->np = 0; e->pi = 0;
#define PUSHP(p) do { e->path[e->np][0] = (p)[0]; e->path[e->np][1] = (p)[1]; e->np++; } while (0)
    if (zs != zt) {
        if (zs == Z_KITCHEN && zt == Z_DINING) { PUSHP(AK); PUSHP(AD); }
        else if (zs == Z_DINING && zt == Z_KITCHEN) { PUSHP(AD); PUSHP(AK); }
        else if (zs == Z_KITCHEN && zt == Z_REST) { PUSHP(BK); PUSHP(BR); }
        else if (zs == Z_REST && zt == Z_KITCHEN) { PUSHP(BR); PUSHP(BK); }
        else if (zs == Z_DINING && zt == Z_REST) { PUSHP(AD); PUSHP(AK); PUSHP(BK); PUSHP(BR); }
        else if (zs == Z_REST && zt == Z_DINING) { PUSHP(BR); PUSHP(BK); PUSHP(AK); PUSHP(AD); }
    }
#undef PUSHP
    e->path[e->np][0] = tx; e->path[e->np][1] = tz; e->np++;
}

static int emp_walk(Emp *e, float dt, float sp)
{
    float tx, tz, dx, dz, d;
    if (e->pi >= e->np) return 1;
    tx = e->path[e->pi][0]; tz = e->path[e->pi][1];
    dx = tx - e->x; dz = tz - e->z;
    d = sqrtf(dx * dx + dz * dz);
    if (d < 0.2f) { e->pi++; return e->pi >= e->np; }
    e->x += dx / d * sp * dt; e->z += dz / d * sp * dt;
    e->ry = atan2f(dx, dz);
    return 0;
}

static void update_emps(float dt)
{
    int i, k;
    for (i = 0; i < MAX_EMP; i++) {
        Emp *e = &g.emp[i];
        if (!e->active) continue;
        if (e->type == 0) {                             /* cocinero: sirve pizzas en las mesas */
            if (e->state == 0) {
                e->t += dt;
                if (e->t >= 16.0f && g.phase == PH_DAY) {
                    for (k = 0; k < MAX_CUST; k++) {
                        Customer *c = &g.cust[k];
                        if (c->active && c->state == CS_WAIT && !c->gotp) {
                            e->ci = k;
                            build_path(e, TABLE_X[c->table] + 1.1f, TABLE_Z[c->table]);
                            e->state = 1; break;
                        }
                    }
                    if (e->state == 0) e->t = 10.0f;
                }
            } else if (e->state == 1) {
                if (emp_walk(e, dt, 3.5f)) {
                    Customer *c = &g.cust[e->ci];
                    if (c->active && c->state == CS_WAIT && !c->gotp) {
                        c->gotp = 1;
                        audio_play(SFX_PLACE);
                        check_complete(c);
                    }
                    build_path(e, e->hx, e->hz);
                    e->state = 2;
                }
            } else if (emp_walk(e, dt, 3.5f)) { e->state = 0; e->t = 0.0f; }
        } else {                                        /* limpiador */
            if (e->state == 0) {
                e->t += dt;
                if (e->t >= 1.0f) {
                    e->t = 0.0f;
                    for (k = 0; k < MAX_STAINS; k++)
                        if (g.stain[k].active) {
                            e->ci = k;
                            build_path(e, g.stain[k].x, g.stain[k].z);
                            e->state = 1; break;
                        }
                }
            } else if (e->state == 1) {
                if (emp_walk(e, dt, 3.0f)) {
                    if (g.stain[e->ci].active) { g.stain[e->ci].active = 0; g.money += 1; audio_play(SFX_CLEAN); }
                    build_path(e, e->hx, e->hz);
                    e->state = 2;
                }
            } else if (emp_walk(e, dt, 3.0f)) { e->state = 0; e->t = 0.0f; }
        }
    }
}

/* ------------------------------------------------------------------ */
/* Objetivos de interaccion (lo que miras con el stick)                */
/* ------------------------------------------------------------------ */
static void cand(Near *n, int type, int idx, float x, float z, float y, float maxd)
{
    float dx = x - g.px, dz = z - g.pz, d = sqrtf(dx * dx + dz * dz);
    float fx = sinf(g.yaw), fz = cosf(g.yaw), ang = 0.0f, score;
    if (d > maxd) return;
    if (d > 0.9f) {
        float c = (dx * fx + dz * fz) / d;
        if (c < 0.65f) return;                           /* hay que mirarlo (~50 grados) */
        ang = acosf(c > 1.0f ? 1.0f : c);
    }
    score = d * 0.4f + ang * 1.5f;
    if (score < n->score) { n->type = type; n->idx = idx; n->x = x; n->y = y; n->z = z; n->score = score; }
}

static Near find_target(void)
{
    Near n;
    Locale *L = &g.loc[g.cur];
    int i, pz = zone_of(g.px, g.pz);
    memset(&n, 0, sizeof(n));
    n.score = 99.0f;
    if (pz == Z_KITCHEN || pz == Z_FREEZER) {
        for (i = 0; i < NUM_ING; i++) {
            int bz = i < NUM_KITCHEN_ING ? Z_KITCHEN : Z_FREEZER;
            if (bz == pz) cand(&n, S_BIN, i, bin_x(i), BIN_Z, 1.25f, 2.4f);
        }
    }
    if (pz == Z_KITCHEN) {
        cand(&n, S_DOUGH, 0, DOUGH_X, DOUGH_Z, 1.6f, 2.6f);
        cand(&n, S_FRIDGE, 0, FRIDGE_X, FRIDGE_Z, 2.6f, 2.6f);
        for (i = 0; i < MAX_OVENS; i++) if (L->ov[i].active) cand(&n, S_OVEN, i, OVEN_X[i], MACH_Z, 2.3f, 2.7f);
        for (i = 0; i < MAX_FRYERS; i++) if (L->fr[i].active) cand(&n, S_FRYER, i, FRYER_X[i], MACH_Z, 1.6f, 2.6f);
    }
    if (pz == Z_DINING) {
        for (i = 0; i < MAX_CUST; i++) {
            Customer *c = &g.cust[i];
            if (c->active && c->state == CS_WAIT) cand(&n, S_TABLE, i, TABLE_X[c->table], TABLE_Z[c->table], 1.5f, 2.9f);
        }
    }
    if (pz == Z_REST) {
        cand(&n, S_BOARD, 0, BOARD_X, BOARD_Z + 0.3f, 2.6f, 3.0f);
        cand(&n, S_BED, 0, BED_X, BED_Z, 1.2f, 2.9f);
    }
    for (i = 0; i < MAX_STAINS; i++)
        if (g.stain[i].active && zone_of(g.stain[i].x, g.stain[i].z) == pz)
            cand(&n, S_STAIN, i, g.stain[i].x, g.stain[i].z, 0.7f, 1.9f);
    return n;
}

static void get_hint(const Near *n, char *b, int sz)
{
    Locale *L = &g.loc[g.cur];
    b[0] = 0;
    switch (n->type) {
    case S_DOUGH:  snprintf(b, sz, "R: Coger masa"); break;
    case S_FRIDGE: snprintf(b, sz, "R: Coger %s  (Cruceta izq/der: cambiar)", DRINKS[g.sel_drink].name); break;
    case S_BIN:
        if (!is_owned(n->idx)) {
            if (is_avail(n->idx)) snprintf(b, sz, "%s: comprala en el tablon de mejoras", ING_DEFS[n->idx].name);
            else snprintf(b, sz, "%s: bloqueado (nivel %d)", ING_DEFS[n->idx].name, ING_DEFS[n->idx].level);
        } else snprintf(b, sz, "R: Anadir %s", ING_DEFS[n->idx].name);
        break;
    case S_OVEN: {
        int st = L->ov[n->idx].state;
        if (st == 0) snprintf(b, sz, "R: Meter la pizza al horno");
        else if (st == 1) snprintf(b, sz, "Horneando...");
        else snprintf(b, sz, "R: Sacar la pizza%s", st == 3 ? " (QUEMADA)" : "");
        break;
    }
    case S_FRYER: {
        int st = L->fr[n->idx].state;
        if (st == 0) snprintf(b, sz, "R: Freir patatas");
        else if (st == 1) snprintf(b, sz, "Friendo %d%%", (int)(L->fr[n->idx].t / 7.0f * 100));
        else snprintf(b, sz, "R: Coger la caja de patatas");
        break;
    }
    case S_TABLE: snprintf(b, sz, "R: Servir en la mesa %d", g.cust[n->idx].table + 1); break;
    case S_BOARD:
        if (g.phase == PH_REST || g.tutorial) snprintf(b, sz, "R: Tablon de mejoras");
        else snprintf(b, sz, "Tablon de mejoras (solo en el descanso)");
        break;
    case S_BED:   snprintf(b, sz, "R: Terminar el descanso"); break;
    case S_STAIN: snprintf(b, sz, "R: Limpiar mancha"); break;
    default: break;
    }
}

/* ------------------------------------------------------------------ */
/* Tutorial (Nivel 0)                                                  */
/* ------------------------------------------------------------------ */
typedef struct { const char *a, *b, *c; } TutText;
#define TUT_STEPS 14
static const TutText TUT[TUT_STEPS] = {
    {"NIVEL 0: TUTORIAL (sin prisas)", "Mira alrededor moviendo el STICK analogico.", "Aqui nadie se enfada. Tomate tu tiempo."},
    {"Ahora camina con los botones de accion:", "TRIANGULO adelante    EQUIS atras", "CUADRADO izquierda    CIRCULO derecha"},
    {"Busca la MESA DE MASA (madera, a tu izquierda).", "Mirala de frente y pulsa R para coger masa.", "Lo que cojas se ve en tu mano."},
    {"Pon SALSA: mira el bote ROJO de la pared del", "fondo (Salsa Tomate) y pulsa R. Los botes", "estan alineados junto a la cocina."},
    {"Ahora MOZZARELLA: el bote BLANCO. Pulsa R.", "El orden es: masa, salsa, queso, toppings,", "horno y al final los toques en frio."},
    {"Si te equivocas, pulsa L para tirar lo que", "llevas en la mano.", "Pruebalo ahora: pulsa L!"},
    {"Muy bien. Rehaz la pizza: masa, salsa tomate", "y mozzarella (R en cada estacion).", ""},
    {"Mira el HORNO y pulsa R para meter la pizza.", "Cuando termine, el horno brillara en VERDE", "y sonara un DING."},
    {"Ha entrado un cliente: pide en el mostrador y", "se sienta a esperar. Saca tu pizza del horno", "con R cuando este lista."},
    {"Llevale la pizza a SU MESA: sal por la puerta", "de servicio (junto al mostrador) y pulsa R", "cerca de su mesa. Su pedido sale arriba."},
    {"Cobraste! Hay una MANCHA en el suelo de la", "cocina: acercate y pulsa R para limpiarla.", ""},
    {"Ve a la SALA DE DESCANSO (puerta a la derecha", "de la cocina) y pulsa R en el TABLON DE", "MEJORAS. Alli compras mejoras e ingredientes."},
    {"CRUCETA: izq/der cambia de pagina, arriba/abajo", "elige, EQUIS compra, TRIANGULO cierra.", "Cierra el tablon cuando termines."},
    {"Pulsa R en la CAMA para acabar el descanso.", "Ingredientes nuevos: CONGELADOR (puerta al fondo", "izquierda de la cocina). Bebidas: CRUCETA izq/der."}
};

static void tut_next(void)
{
    g.tut_step++;
    g.tut_yaw = 0.0f; g.tut_dist = 0.0f;
    audio_play(SFX_SELECT);
    switch (g.tut_step) {
    case 8:  spawn_customer(1); break;
    case 10: add_stain_at(-4.0f, -2.2f); break;
    case 11: if (g.money < 150) g.money = 150; break;
    default: break;
    }
}

static void end_tutorial(void)
{
    int i, j;
    g.tutorial = 0;
    g.served = 0; g.level = 1; g.day = 1; g.streak = 0;
    g.phase = PH_DAY; g.shift_spawned = 0; g.shift_done = 0; g.spawn_t = 6.0f; g.stain_t = 25.0f;
    g.hold.type = H_NONE;
    memset(g.cust, 0, sizeof(g.cust));
    memset(g.stain, 0, sizeof(g.stain));
    for (i = 0; i < NUM_LOCALES; i++)
        for (j = 0; j < MAX_OVENS; j++) { g.loc[i].ov[j].state = 0; g.loc[i].ov[j].t = 0.0f; }
    msg("Dia 1: la pizzeria esta abierta!");
    audio_play(SFX_LEVELUP);
}

static void update_tutorial(void)
{
    Locale *L = &g.loc[g.cur];
    int i, baking = 0;
    switch (g.tut_step) {
    case 0: if (g.tut_yaw > 1.5f) tut_next(); break;
    case 1: if (g.tut_dist > 5.0f) tut_next(); break;
    case 2: if (g.hold.type == H_PIZZA) tut_next(); break;
    case 3: if (g.hold.type == H_PIZZA && (pizza_mask(&g.hold.pz) & (1u << I_TOMATE))) tut_next(); break;
    case 4: if (g.hold.type == H_PIZZA && (pizza_mask(&g.hold.pz) & (1u << I_MOZZA))) tut_next(); break;
    case 6:
        if (g.hold.type == H_PIZZA && pizza_mask(&g.hold.pz) == ((1u << I_TOMATE) | (1u << I_MOZZA))) tut_next();
        break;
    case 7:
        for (i = 0; i < MAX_OVENS; i++) if (L->ov[i].active && L->ov[i].state == 1) baking = 1;
        if (baking) tut_next();
        break;
    case 8: if (g.hold.type == H_PIZZA && g.hold.pz.stage >= 4) tut_next(); break;
    case 9:
        if (g.tut_served) tut_next();
        else if (g.hold.type == H_NONE && g.msg_t <= 0.0f) {
            for (i = 0; i < MAX_OVENS; i++) if (L->ov[i].active && L->ov[i].state > 0) baking = 1;
            if (!baking) msg("Prepara otra pizza: masa, tomate y mozzarella");
        }
        break;
    case 10: if (stain_count() == 0) tut_next(); break;
    default: break;
    }
}

/* ------------------------------------------------------------------ */
/* Fases del dia: apertura, cierre tras 5 clientes y descanso          */
/* ------------------------------------------------------------------ */
static void begin_rest(void)
{
    Locale *L = &g.loc[g.cur];
    int i, n = L->ncook + L->ncleaner;
    char b[64];
    g.phase = PH_REST;
    g.rest_t = REST_TIME;
    g.last_wage = 15 * n;
    g.money -= g.last_wage;
    if (g.money < 0) g.money = 0;
    for (i = 0; i < 4; i++) add_stain();
    snprintf(b, sizeof(b), "CERRADO: descanso de 2 min%s", n ? " (sueldos pagados)" : "");
    msg(b);
    audio_play(SFX_DING);
}

static void end_rest(void)
{
    char b[64];
    g.phase = PH_DAY;
    g.day++;
    g.shift_spawned = 0; g.shift_done = 0;
    g.spawn_t = 4.0f; g.streak = 0;
    snprintf(b, sizeof(b), "Dia %d: la pizzeria esta abierta!", g.day);
    msg(b);
    audio_play(SFX_LEVELUP);
}

/* ------------------------------------------------------------------ */
/* Tienda de la sala de descanso (paginas con la cruceta)              */
/* ------------------------------------------------------------------ */
static const char *PAGE_TITLES[SHOP_PAGES] = {"EQUIPO", "POWER-UPS", "INGREDIENTES 1/4", "INGREDIENTES 2/4", "INGREDIENTES 3/4", "INGREDIENTES 4/4"};
static const char *PU_NAMES[4] = {"Paciencia clientes +20%", "Horno rapido +25%", "Propinas +50%", "Zapatillas +15% vel."};

static int active_ovens(void) { Locale *L = &g.loc[g.cur]; return L->ov[0].active + L->ov[1].active + L->ov[2].active; }
static int active_fryers(void) { Locale *L = &g.loc[g.cur]; return L->fr[0].active + L->fr[1].active; }

static int shop_rows(Row *rw)
{
    Locale *L = &g.loc[g.cur];
    int n = 0, k;
    if (g.page == 0) {
        snprintf(rw[n].name, 48, "Horno extra (%d/%d)", active_ovens(), MAX_OVENS);
        rw[n].price = 250 * active_ovens(); rw[n].state = active_ovens() >= MAX_OVENS ? 3 : 0; n++;
        snprintf(rw[n].name, 48, "Freidora extra (%d/%d)", active_fryers(), MAX_FRYERS);
        rw[n].price = 200 * active_fryers(); rw[n].state = active_fryers() >= MAX_FRYERS ? 3 : 0; n++;
        snprintf(rw[n].name, 48, "Cocinero IA (%d/2)", L->ncook);
        rw[n].price = 400 * (L->ncook + 1); rw[n].state = L->ncook >= 2 ? 3 : 0; n++;
        snprintf(rw[n].name, 48, "Limpiador IA (%d/2)", L->ncleaner);
        rw[n].price = 300 * (L->ncleaner + 1); rw[n].state = L->ncleaner >= 2 ? 3 : 0; n++;
    } else if (g.page == 1) {
        for (k = 0; k < 4; k++) {
            snprintf(rw[n].name, 48, "%s (%d/3)", PU_NAMES[k], g.pu[k]);
            rw[n].price = 150 * (g.pu[k] + 1); rw[n].state = g.pu[k] >= 3 ? 3 : 0; n++;
        }
    } else {
        for (k = 0; k < 6; k++) {
            int id = 4 + (g.page - 2) * 6 + k;
            snprintf(rw[n].name, 48, "%s%s", ING_DEFS[id].name, id >= NUM_KITCHEN_ING ? " [congelador]" : "");
            rw[n].price = ing_price(id);
            rw[n].state = is_owned(id) ? 1 : (is_avail(id) ? 0 : 2);
            n++;
        }
    }
    return n;
}

static void shop_buy(int row)
{
    Row rw[6];
    Locale *L = &g.loc[g.cur];
    int n = shop_rows(rw), i;
    if (row < 0 || row >= n) return;
    if (rw[row].state == 1) { msg("Ya lo tienes"); audio_play(SFX_ERROR); return; }
    if (rw[row].state == 2) {
        char b[64];
        snprintf(b, sizeof(b), "Bloqueado: sube de nivel (nivel %d)", ING_DEFS[4 + (g.page - 2) * 6 + row].level);
        msg(b); audio_play(SFX_ERROR); return;
    }
    if (rw[row].state == 3) { msg("Maximo alcanzado"); audio_play(SFX_ERROR); return; }
    if (g.money < rw[row].price) { msg("No tienes suficiente dinero"); audio_play(SFX_ERROR); return; }
    g.money -= rw[row].price;
    if (g.page == 0) {
        if (row == 0) { for (i = 0; i < MAX_OVENS; i++) if (!L->ov[i].active) { L->ov[i].active = 1; break; } }
        else if (row == 1) { for (i = 0; i < MAX_FRYERS; i++) if (!L->fr[i].active) { L->fr[i].active = 1; break; } }
        else if (row == 2) { L->ncook++; sync_emps(); }
        else { L->ncleaner++; sync_emps(); }
    } else if (g.page == 1) {
        g.pu[row]++;
    } else {
        g.own_mask |= 1u << (4 + (g.page - 2) * 6 + row);
    }
    audio_play(SFX_BUILD);
    msg("Comprado!");
}

static void close_shop(void)
{
    g.mode = MODE_PLAY;
    audio_play(SFX_CLICK);
    if (g.tutorial && g.tut_step == 12) tut_next();
}

/* ------------------------------------------------------------------ */
/* Interaccion con R                                                   */
/* ------------------------------------------------------------------ */
static void interact(void)
{
    Near n = find_target();
    Locale *L = &g.loc[g.cur];

    switch (n.type) {
    case S_STAIN:
        g.stain[n.idx].active = 0;
        g.money += 2;
        audio_play(SFX_CLEAN);
        msg("Mancha limpiada +$2");
        break;
    case S_DOUGH:
        if (g.hold.type == H_NONE) {
            memset(&g.hold, 0, sizeof(g.hold));
            g.hold.type = H_PIZZA;
            audio_play(SFX_PLACE);
        } else { msg("Tienes las manos ocupadas (L para soltar)"); audio_play(SFX_ERROR); }
        break;
    case S_BIN: {
        const char *err;
        if (!is_owned(n.idx)) {
            msg(is_avail(n.idx) ? "Comprala en el tablon de mejoras" : "Ingrediente bloqueado");
            audio_play(SFX_ERROR); break;
        }
        if (g.hold.type != H_PIZZA) { msg("Necesitas una masa en la mano"); audio_play(SFX_ERROR); break; }
        err = try_add(&g.hold.pz, n.idx);
        if (err) { msg(err); audio_play(SFX_ERROR); } else audio_play(SFX_PLACE);
        break;
    }
    case S_FRIDGE:
        if (g.hold.type == H_NONE) { g.hold.type = H_DRINK; g.hold.drink = g.sel_drink; audio_play(SFX_PLACE); }
        else { msg("Tienes las manos ocupadas (L para soltar)"); audio_play(SFX_ERROR); }
        break;
    case S_OVEN: {
        Oven *o = &L->ov[n.idx];
        if (g.hold.type == H_PIZZA) {
            if (o->state != 0) { msg("El horno esta ocupado"); audio_play(SFX_ERROR); }
            else if (g.hold.pz.stage < 2 || g.hold.pz.stage > 3) { msg("Necesita salsa y queso"); audio_play(SFX_ERROR); }
            else { o->pz = g.hold.pz; o->state = 1; o->t = 0.0f; g.hold.type = H_NONE; audio_play(SFX_PLACE); }
        } else if (g.hold.type == H_NONE) {
            if (o->state >= 2) {
                g.hold.type = H_PIZZA; g.hold.pz = o->pz;
                g.hold.pz.stage = 4; g.hold.pz.burnt = (o->state == 3);
                o->state = 0; audio_play(SFX_PLACE);
            } else if (o->state == 1) { msg("Aun se esta horneando"); audio_play(SFX_ERROR); }
        } else { msg("Tienes las manos ocupadas (L para soltar)"); audio_play(SFX_ERROR); }
        break;
    }
    case S_FRYER: {
        Fryer *f = &L->fr[n.idx];
        if (g.hold.type != H_NONE) { msg("Tienes las manos ocupadas (L para soltar)"); audio_play(SFX_ERROR); }
        else if (f->state == 0) { f->state = 1; f->t = 0.0f; audio_play(SFX_FRYER); }
        else if (f->state == 2) { g.hold.type = H_FRIES; f->state = 0; audio_play(SFX_PLACE); }
        else msg("Friendo...");
        break;
    }
    case S_TABLE:
        deliver_to(n.idx);
        break;
    case S_BOARD:
        if (g.phase == PH_REST || g.tutorial) {
            g.mode = MODE_SHOP; g.sel = 0; g.page = 0;
            audio_play(SFX_SELECT);
            if (g.tutorial && g.tut_step == 11) tut_next();
        } else { msg("El tablon solo se usa en el descanso"); audio_play(SFX_ERROR); }
        break;
    case S_BED:
        if (g.tutorial) {
            if (g.tut_step >= 13) end_tutorial();
            else { msg("Aun no: sigue los pasos del tutorial"); audio_play(SFX_ERROR); }
        } else if (g.phase == PH_REST) {
            if (g.bed_conf > 0.0f) { end_rest(); g.bed_conf = 0.0f; }
            else { g.bed_conf = 3.0f; msg("Pulsa R otra vez para terminar el descanso"); audio_play(SFX_CLICK); }
        } else { msg("Solo puedes dormir cuando cierra el local"); audio_play(SFX_ERROR); }
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Simulacion del mundo                                                */
/* ------------------------------------------------------------------ */
static void update_world(float dt)
{
    Locale *L = &g.loc[g.cur];
    float bake = 1.0f + 0.25f * (float)g.pu[1];
    int i, act = 0, busy = 0;
    float target;

    for (i = 0; i < MAX_OVENS; i++) {
        Oven *o = &L->ov[i];
        if (!o->active) continue;
        if (o->state == 1) {
            o->t += dt * bake;
            if (o->t >= 12.0f) { o->state = 2; audio_play(SFX_DING); }
        } else if (o->state == 2) {
            o->t += dt * bake;
            if (o->t >= 26.0f) { o->state = 3; audio_play(SFX_ERROR); msg("Una pizza se esta quemando!"); }
        }
    }
    for (i = 0; i < MAX_FRYERS; i++) {
        Fryer *f = &L->fr[i];
        if (f->active && f->state == 1) {
            f->t += dt;
            if (f->t >= 7.0f) { f->state = 2; audio_play(SFX_DING); }
        }
    }

    update_customers(dt);
    update_emps(dt);

    if (!g.tutorial && g.phase == PH_DAY) {
        for (i = 0; i < MAX_CUST; i++) {
            if (g.cust[i].active) act++;
            if (g.cust[i].active && g.cust[i].state <= CS_TOTABLE) busy++;
        }
        if (g.shift_spawned < SHIFT_CUSTOMERS) {                 /* nunca se amontonan: maximo 2, y entran de uno en uno */
            g.spawn_t -= dt;
            if (g.spawn_t <= 0.0f) {
                if (act < MAX_CUST && !busy) {
                    spawn_customer(0);
                    g.shift_spawned++;
                    g.spawn_t = frand(10.0f, 15.0f);
                } else g.spawn_t = 1.0f;
            }
        } else if (g.shift_done >= SHIFT_CUSTOMERS && act == 0) {
            begin_rest();                                         /* cierra tras 5 clientes */
        }
        g.stain_t -= dt;
        if (g.stain_t <= 0.0f) {
            g.stain_t = frand(20.0f, 35.0f);
            if (stain_count() < 4) add_stain();
        }
    }
    if (g.phase == PH_REST) {
        g.rest_t -= dt;
        if (g.rest_t <= 0.0f) end_rest();
    }
    if (g.bed_conf > 0.0f) g.bed_conf -= dt;

    target = (g.phase == PH_REST) ? 1.0f : 0.0f;                  /* de dia a noche */
    g.night += (target - g.night) * (dt * 1.5f > 1.0f ? 1.0f : dt * 1.5f);

    if (g.tutorial) update_tutorial();
    if (g.msg_t > 0.0f) g.msg_t -= dt;
}

/* ------------------------------------------------------------------ */
/* Entrada: stick = mirar, botones = caminar, R = usar, L = soltar     */
/* ------------------------------------------------------------------ */
static void update_play(float dt)
{
    float ax = ((float)pad.Lx - 128.0f) / 128.0f, ay = ((float)pad.Ly - 128.0f) / 128.0f;
    float mf, ms, fx, fz, rx, rz, vx, vz, len, rate, dyaw, speed, ox, oz;
    Near n;

    if (PRESSED(PSP_CTRL_START)) { g.mode = MODE_PAUSE; g.sel = 0; audio_play(SFX_CLICK); return; }

    /* stick analogico: mirar alrededor */
    if (fabsf(ax) < 0.20f) ax = 0.0f;
    if (fabsf(ay) < 0.20f) ay = 0.0f;
    rate = 1.0f + 0.5f * (float)g.sens;
    dyaw = ax * fabsf(ax) * rate * dt;
    g.yaw -= dyaw;
    g.pitch -= ay * fabsf(ay) * rate * 0.7f * dt;
    g.pitch = clampf(g.pitch, -1.1f, 1.1f);
    g.tut_yaw += fabsf(dyaw);
    if (g.yaw > PI_F) g.yaw -= 2.0f * PI_F;
    if (g.yaw < -PI_F) g.yaw += 2.0f * PI_F;

    /* botones de accion: caminar */
    mf = (HELD(PSP_CTRL_TRIANGLE) ? 1.0f : 0.0f) - (HELD(PSP_CTRL_CROSS) ? 1.0f : 0.0f);
    ms = (HELD(PSP_CTRL_CIRCLE) ? 1.0f : 0.0f) - (HELD(PSP_CTRL_SQUARE) ? 1.0f : 0.0f);
    fx = sinf(g.yaw); fz = cosf(g.yaw);
    rx = -fz; rz = fx;
    vx = fx * mf + rx * ms;
    vz = fz * mf + rz * ms;
    len = sqrtf(vx * vx + vz * vz);
    ox = g.px; oz = g.pz;
    if (len > 0.01f) {
        speed = 4.2f * (1.0f + 0.15f * (float)g.pu[3]);
        if (len > 1.0f) { vx /= len; vz /= len; }
        g.px += vx * speed * dt;
        g.pz += vz * speed * dt;
        g.walk += dt * 9.0f;
    }
    resolve_collisions();
    g.tut_dist += sqrtf((g.px - ox) * (g.px - ox) + (g.pz - oz) * (g.pz - oz));

    /* R: coger / interactuar / usar */
    if (PRESSED(PSP_CTRL_RTRIGGER)) interact();

    /* L: soltar o desechar lo que llevo */
    if (PRESSED(PSP_CTRL_LTRIGGER)) {
        if (g.hold.type != H_NONE) {
            g.hold.type = H_NONE;
            audio_play(SFX_CLICK);
            msg("Soltado y tirado a la basura");
            if (g.tutorial && g.tut_step == 5) tut_next();
        } else msg("No llevas nada que soltar");
    }

    /* cruceta: acciones secundarias */
    if (PRESSED(PSP_CTRL_RIGHT)) { g.sel_drink = (g.sel_drink + 1) % NUM_DRINKS; audio_play(SFX_CLICK); msg(DRINKS[g.sel_drink].name); }
    if (PRESSED(PSP_CTRL_LEFT))  { g.sel_drink = (g.sel_drink + NUM_DRINKS - 1) % NUM_DRINKS; audio_play(SFX_CLICK); msg(DRINKS[g.sel_drink].name); }
    if (PRESSED(PSP_CTRL_UP))    { g.pitch = 0.0f; audio_play(SFX_CLICK); }            /* recentrar vista */
    if (PRESSED(PSP_CTRL_DOWN))  { g.hints = !g.hints; audio_play(SFX_CLICK); }        /* mostrar/ocultar ayuda */

    n = find_target();
    g.hl_on = (n.type != S_NONE);
    g.hl_x = n.x; g.hl_y = n.y; g.hl_z = n.z;

    update_world(dt);
}

/* ------------------------------------------------------------------ */
/* Menus                                                               */
/* ------------------------------------------------------------------ */
static void nav(int n)
{
    if (PRESSED(PSP_CTRL_UP))   { g.sel = (g.sel + n - 1) % n; audio_play(SFX_CLICK); }
    if (PRESSED(PSP_CTRL_DOWN)) { g.sel = (g.sel + 1) % n;     audio_play(SFX_CLICK); }
}

static void change_volume(int d)
{
    g.volume += d;
    if (g.volume < 0) g.volume = 0;
    if (g.volume > 10) g.volume = 10;
    audio_set_volume(g.volume * 10);
    audio_play(SFX_CLICK);
}

static void change_sens(int d)
{
    g.sens += d;
    if (g.sens < 1) g.sens = 1;
    if (g.sens > 5) g.sens = 5;
    audio_play(SFX_CLICK);
}

static void goto_spawn(void)
{
    g.px = -1.5f; g.pz = -2.2f; g.yaw = PI_F; g.pitch = 0.0f;
}

static void enter_play(void)
{
    if (!g.started) {
        int i, j;
        memset(g.cust, 0, sizeof(g.cust));
        for (i = 0; i < NUM_LOCALES; i++)
            for (j = 0; j < MAX_OVENS; j++) { g.loc[i].ov[j].state = 0; g.loc[i].ov[j].t = 0.0f; }
        g.started = 1;
        g.tutorial = 1; g.tut_step = 0;                 /* Nivel 0: tutorial tranquilo */
        goto_spawn();
        msg("Bienvenido! Sigue las instrucciones de arriba");
    }
    g.mode = MODE_PLAY;
}

static void enter_locale(int i)
{
    g.cur = i;
    sync_emps();
    memset(g.cust, 0, sizeof(g.cust));
    memset(g.stain, 0, sizeof(g.stain));
    g.hold.type = H_NONE;
    goto_spawn();
    msg(g.loc[i].name);
}

static void update_menu(void)
{
    nav(4);
    if (PRESSED(PSP_CTRL_CROSS)) {
        audio_play(SFX_SELECT);
        switch (g.sel) {
        case 0: enter_play(); break;
        case 1: g.mode = MODE_LOCALES; g.sel = g.cur; break;
        case 2: g.mode = MODE_SETTINGS; g.sel = 0; break;
        default: g.mode = MODE_CONTROLS; break;
        }
    }
}

static void update_locales(void)
{
    nav(NUM_LOCALES + 1);
    if (g.msg_t > 0.0f) g.msg_t -= 0.016f;
    if (PRESSED(PSP_CTRL_TRIANGLE) || PRESSED(PSP_CTRL_CIRCLE)) { g.mode = MODE_MENU; g.sel = 1; return; }
    if (PRESSED(PSP_CTRL_CROSS)) {
        if (g.sel >= NUM_LOCALES) { g.mode = MODE_MENU; g.sel = 1; audio_play(SFX_CLICK); return; }
        if (g.loc[g.sel].owned) {
            if (g.started) enter_locale(g.sel); else { g.cur = g.sel; sync_emps(); }
            audio_play(SFX_SELECT);
        } else if (g.money >= g.loc[g.sel].price) {
            g.money -= g.loc[g.sel].price;
            g.loc[g.sel].owned = 1;
            if (g.started) enter_locale(g.sel); else { g.cur = g.sel; sync_emps(); }
            audio_play(SFX_BUILD);
            msg("Local comprado!");
        } else { msg("No tienes suficiente dinero"); audio_play(SFX_ERROR); }
    }
}

static void update_settings(void)
{
    nav(4);
    if (g.sel == 0) {
        if (PRESSED(PSP_CTRL_LEFT)) change_volume(-1);
        if (PRESSED(PSP_CTRL_RIGHT)) change_volume(1);
    } else if (g.sel == 1) {
        if (PRESSED(PSP_CTRL_LEFT)) change_sens(-1);
        if (PRESSED(PSP_CTRL_RIGHT)) change_sens(1);
    }
    if (PRESSED(PSP_CTRL_TRIANGLE) || PRESSED(PSP_CTRL_CIRCLE)) { g.mode = MODE_MENU; g.sel = 2; return; }
    if (PRESSED(PSP_CTRL_CROSS)) {
        audio_play(SFX_SELECT);
        if (g.sel == 2) g.fog = !g.fog;
        else if (g.sel == 3) { g.mode = MODE_MENU; g.sel = 2; }
    }
}

static void update_pause(void)
{
    nav(5);
    if (PRESSED(PSP_CTRL_START) || PRESSED(PSP_CTRL_TRIANGLE)) { g.mode = MODE_PLAY; return; }
    if (g.sel == 1) {
        if (PRESSED(PSP_CTRL_LEFT)) change_volume(-1);
        if (PRESSED(PSP_CTRL_RIGHT)) change_volume(1);
    } else if (g.sel == 2) {
        if (PRESSED(PSP_CTRL_LEFT)) change_sens(-1);
        if (PRESSED(PSP_CTRL_RIGHT)) change_sens(1);
    }
    if (PRESSED(PSP_CTRL_CROSS)) {
        audio_play(SFX_SELECT);
        if (g.sel == 0) g.mode = MODE_PLAY;
        else if (g.sel == 3) {
            if (g.tutorial) { end_tutorial(); g.mode = MODE_PLAY; }
            else if (g.phase == PH_REST) { end_rest(); g.mode = MODE_PLAY; }
            else { msg("Solo disponible en el descanso"); audio_play(SFX_ERROR); }
        } else if (g.sel == 4) { g.mode = MODE_MENU; g.sel = 0; g.hl_on = 0; }
    }
}

static void update_shop(void)
{
    Row rw[6];
    int n = shop_rows(rw);
    if (g.sel >= n) g.sel = n - 1;
    if (PRESSED(PSP_CTRL_UP))   { g.sel = (g.sel + n - 1) % n; audio_play(SFX_CLICK); }
    if (PRESSED(PSP_CTRL_DOWN)) { g.sel = (g.sel + 1) % n;     audio_play(SFX_CLICK); }
    if (PRESSED(PSP_CTRL_LEFT))  { g.page = (g.page + SHOP_PAGES - 1) % SHOP_PAGES; g.sel = 0; audio_play(SFX_CLICK); }
    if (PRESSED(PSP_CTRL_RIGHT)) { g.page = (g.page + 1) % SHOP_PAGES; g.sel = 0; audio_play(SFX_CLICK); }
    if (PRESSED(PSP_CTRL_CROSS)) shop_buy(g.sel);
    if (PRESSED(PSP_CTRL_TRIANGLE) || PRESSED(PSP_CTRL_CIRCLE) || PRESSED(PSP_CTRL_RTRIGGER) || PRESSED(PSP_CTRL_START))
        close_shop();
    if (g.msg_t > 0.0f) g.msg_t -= 0.016f;
}

/* ------------------------------------------------------------------ */
/* HUD y pantallas                                                     */
/* ------------------------------------------------------------------ */
static void draw_menu(const char **items, int n, int sel, int y0, int w)
{
    int i, x = (480 - w) / 2;
    char b[96];
    r_panel(x, y0 - 8, w, n * 18 + 14);
    for (i = 0; i < n; i++) {
        int bob = (int)(sinf(gtime * 3.0f + i) * 2.0f);
        snprintf(b, sizeof(b), "%s%s", i == sel ? "> " : "  ", items[i]);
        r_text(x + 12, y0 + i * 18 + bob, i == sel ? GOLD : WHITE, b);
    }
}

static void draw_title(void)
{
    int bob = (int)(sinf(gtime * 2.0f) * 3.0f);
    r_text_s(43, 22 + bob, 3, 0xFF000000, "PIZZERIA");
    r_text_s(40, 20 + bob, 3, GOLD, "PIZZERIA");
    r_text_s(163, 51 + bob, 2, 0xFF000000, "LOW POLY");
    r_text_s(160, 50 + bob, 2, WHITE, "LOW POLY");
}

static void order_text(const Customer *c, char *b, int sz)
{
    int k, i, len = 0, first = 1;
    len += snprintf(b + len, sz - len, "M%d P:", c->table + 1);
    if (c->gotp) len += snprintf(b + len, sz - len, "OK");
    else {
        for (k = 0; k < 4; k++)
            for (i = 0; i < NUM_ING; i++)
                if ((c->mask & (1u << i)) && ING_DEFS[i].kind == k) {
                    len += snprintf(b + len, sz - len, "%s%s", first ? "" : "+", ING_DEFS[i].abbr);
                    first = 0;
                }
    }
    if (c->drink >= 0) len += snprintf(b + len, sz - len, " B:%s", c->gotd ? "OK" : DRINKS[c->drink].abbr);
    if (c->fries) snprintf(b + len, sz - len, " F:%s", c->gotf ? "OK" : "Papas");
}

static void hold_text(char *b, int sz)
{
    int i, len;
    switch (g.hold.type) {
    case H_PIZZA:
        len = snprintf(b, sz, "Mano: Masa");
        for (i = 0; i < g.hold.pz.n; i++) len += snprintf(b + len, sz - len, "+%s", ING_DEFS[g.hold.pz.layers[i]].abbr);
        if (g.hold.pz.stage >= 4) snprintf(b + len, sz - len, "%s", g.hold.pz.burnt ? " [QUEMADA]" : " [HORNEADA]");
        break;
    case H_DRINK: snprintf(b, sz, "Mano: %s", DRINKS[g.hold.drink].name); break;
    case H_FRIES: snprintf(b, sz, "Mano: Patatas en caja"); break;
    default:      snprintf(b, sz, "Mano: vacia"); break;
    }
}

static void draw_hud(void)
{
    char b[128], h[160];
    int i, row = 0, y0 = 16;
    int head = head_idx();
    Near n = find_target();

    /* barra superior */
    r_panel(0, 0, 480, 14);
    if (g.tutorial) snprintf(b, sizeof(b), "TUTORIAL %d/%d   $%d", g.tut_step + 1, TUT_STEPS, g.money);
    else if (g.phase == PH_REST) {
        int s = (int)g.rest_t;
        snprintf(b, sizeof(b), "Dia %d  CERRADO  Descanso %d:%02d  $%d  Nv %d", g.day, s / 60, s % 60, g.money, g.level);
    } else snprintf(b, sizeof(b), "Dia %d  Nv %d  $%d  Clientes %d/%d  Combo x%d", g.day, g.level, g.money,
                    imin(g.shift_done, SHIFT_CUSTOMERS), SHIFT_CUSTOMERS, g.streak);
    r_text(4, 3, WHITE, b);

    /* guia del tutorial */
    if (g.tutorial && g.tut_step < TUT_STEPS) {
        const TutText *t = &TUT[g.tut_step];
        r_panel(0, y0, 480, 38);
        r_text(4, y0 + 4, GOLD, t->a);
        r_text(4, y0 + 15, WHITE, t->b);
        r_text(4, y0 + 26, WHITE, t->c);
        y0 += 40;
    }

    /* pedidos tomados (solo los clientes ya sentados) */
    for (i = 0; i < MAX_CUST; i++) {
        const Customer *c = &g.cust[i];
        float frac;
        u32 col;
        if (!c->active || c->state < CS_TOTABLE || c->state >= CS_EAT) continue;
        if (row == 0) r_panel(0, y0, 480, 28);
        order_text(c, b, sizeof(b));
        b[50] = 0;
        r_text(4, y0 + 3 + row * 12, i == head ? WHITE : GREY, b);
        if (!c->tut) {
            frac = c->patience / c->maxpat;
            if (frac < 0.0f) frac = 0.0f;
            if (frac > 1.0f) frac = 1.0f;
            col = (i != head) ? RGB(150,150,160) : (frac > 0.5f ? RGB(80,220,90) : (frac > 0.25f ? RGB(240,200,60) : RGB(230,60,50)));
            r_rect(436, y0 + 4 + row * 12, 38, 6, RGB(40,40,40));
            r_rect(436, y0 + 4 + row * 12, (int)(38 * frac), 6, col);
            if (i != head) r_text(380, y0 + 3 + row * 12, GREY, "espera");
        }
        row++;
    }

    /* mira */
    r_rect(237, 135, 7, 1, 0xFFFFFFFF);
    r_rect(240, 132, 1, 7, 0xFFFFFFFF);

    if (g.msg_t > 0.0f) {
        int w = r_text_w(g.msg) + 12;
        r_panel(240 - w / 2, 196, w, 16);
        r_text(240 - w / 2 + 6, 200, GOLD, g.msg);
    }
    r_panel(0, 240, 480, 32);
    hold_text(b, sizeof(b));
    r_text(4, 245, WHITE, b);
    snprintf(h, sizeof(h), "[<>]%s", DRINKS[g.sel_drink].abbr);
    r_text(480 - r_text_w(h) - 4, 245, GREY, h);
    if (g.hints) {
        get_hint(&n, b, sizeof(b));
        r_text(4, 257, GOLD, b);
    }
}

static void draw_shop(void)
{
    Row rw[6];
    char b[96];
    int i, n = shop_rows(rw);
    r_panel(40, 14, 400, 196);
    snprintf(b, sizeof(b), "MEJORAS - %s  (%d/%d)", PAGE_TITLES[g.page], g.page + 1, SHOP_PAGES);
    r_text_s(52, 22, 1, GOLD, b);
    snprintf(b, sizeof(b), "Dinero: $%d   Nivel %d", g.money, g.level);
    r_text(52, 36, WHITE, b);
    for (i = 0; i < n; i++) {
        const char *tag;
        char price[24];
        u32 col = (i == g.sel) ? GOLD : WHITE;
        if (rw[i].state == 1) tag = "COMPRADO";
        else if (rw[i].state == 2) tag = "BLOQUEADO";
        else if (rw[i].state == 3) tag = "MAXIMO";
        else { snprintf(price, sizeof(price), "$%d", rw[i].price); tag = price; }
        if (rw[i].state != 0 && i != g.sel) col = GREY;
        snprintf(b, sizeof(b), "%s%s", i == g.sel ? "> " : "  ", rw[i].name);
        r_text(52, 56 + i * 18, col, b);
        r_text(436 - r_text_w(tag) - 8, 56 + i * 18, col, tag);
    }
    r_text(52, 176, GREY, "Cruceta: izq/der pagina  arriba/abajo elegir");
    r_text(52, 188, GREY, "EQUIS: comprar   TRIANGULO o R: cerrar");
    if (g.msg_t > 0.0f) r_text(52, 200, GOLD, g.msg);
}

static void draw_screens(void)
{
    char b[96];
    char items[6][64];
    const char *p[6];
    int i;

    switch (g.mode) {
    case MODE_MENU: {
        const char *it[4];
        it[0] = g.started ? "CONTINUAR" : "JUGAR";
        it[1] = "LOCALES"; it[2] = "AJUSTES"; it[3] = "CONTROLES";
        draw_title();
        draw_menu(it, 4, g.sel, 120, 200);
        r_text(120, 250, GREY, "X: seleccionar   Cruceta: mover");
        break;
    }
    case MODE_LOCALES:
        r_text_s(122, 22, 2, GOLD, "LOCALES");
        for (i = 0; i < NUM_LOCALES; i++) {
            Locale *L = &g.loc[i];
            if (i == g.cur && L->owned) snprintf(items[i], 64, "%s (actual)", L->name);
            else if (L->owned) snprintf(items[i], 64, "%s - Mudarse", L->name);
            else snprintf(items[i], 64, "%s $%d", L->name, L->price);
            p[i] = items[i];
        }
        p[3] = "Volver";
        draw_menu(p, 4, g.sel, 80, 330);
        snprintf(b, sizeof(b), "Dinero: $%d   Ingresos x%.1f en el local elegido", g.money, g.loc[g.sel < NUM_LOCALES ? g.sel : 0].mult);
        r_panel(60, 200, 360, 16);
        r_text(66, 204, WHITE, b);
        if (g.msg_t > 0.0f) r_text(66, 224, GOLD, g.msg);
        break;
    case MODE_SETTINGS:
        r_text_s(122, 22, 2, GOLD, "AJUSTES");
        snprintf(items[0], 64, "Volumen: < %d%% >", g.volume * 10);
        snprintf(items[1], 64, "Sensibilidad camara: < %d >", g.sens);
        snprintf(items[2], 64, "Niebla: %s", g.fog ? "SI" : "NO");
        snprintf(items[3], 64, "Volver");
        for (i = 0; i < 4; i++) p[i] = items[i];
        draw_menu(p, 4, g.sel, 90, 340);
        break;
    case MODE_CONTROLS:
        r_panel(30, 14, 420, 214);
        r_text_s(180, 22, 2, GOLD, "CONTROLES");
        r_text(42, 48, WHITE, "Stick analogico: mirar alrededor");
        r_text(42, 62, WHITE, "TRIANGULO adelante   EQUIS atras");
        r_text(42, 74, WHITE, "CUADRADO izquierda   CIRCULO derecha");
        r_text(42, 92, WHITE, "R: coger / interactuar / usar");
        r_text(42, 104, WHITE, "L: soltar o desechar lo que llevo");
        r_text(42, 122, WHITE, "Cruceta (en juego):");
        r_text(42, 134, GREY, "  izq/der: cambiar bebida   arriba: centrar vista");
        r_text(42, 146, GREY, "  abajo: mostrar/ocultar ayuda");
        r_text(42, 158, WHITE, "Cruceta (menus): elegir y cambiar de pagina");
        r_text(42, 170, WHITE, "START: pausa     EQUIS: confirmar en menus");
        r_text(42, 188, GOLD, "Orden: Masa>Salsa>Queso>Topping>Horno>Frio");
        r_text(42, 210, GREY, "Pulsa cualquier boton para volver");
        break;
    case MODE_PAUSE:
        r_panel(120, 24, 240, 54);
        r_text_s(172, 30, 2, GOLD, "PAUSA");
        snprintf(b, sizeof(b), "Dia %d  Nv %d  Servidos %d  $%d", g.day, g.level, g.served, g.money);
        r_text(126, 54, WHITE, b);
        snprintf(items[0], 64, "Continuar");
        snprintf(items[1], 64, "Volumen: < %d%% >", g.volume * 10);
        snprintf(items[2], 64, "Sensibilidad: < %d >", g.sens);
        snprintf(items[3], 64, "%s", g.tutorial ? "Saltar tutorial" : (g.phase == PH_REST ? "Terminar descanso" : "(solo en el descanso)"));
        snprintf(items[4], 64, "Salir al menu");
        for (i = 0; i < 5; i++) p[i] = items[i];
        draw_menu(p, 5, g.sel, 100, 280);
        break;
    case MODE_SHOP:
        draw_shop();
        break;
    default: break;
    }
}

/* ------------------------------------------------------------------ */
/* Render                                                              */
/* ------------------------------------------------------------------ */
static void render(void)
{
    float ex, ey, ez, cx, cy, cz, night = g.night;
    int in_game = (g.mode == MODE_PLAY || g.mode == MODE_PAUSE || g.mode == MODE_SHOP);
    u32 clear = night > 0.5f ? RGB(22, 24, 38) : RGB(150, 140, 126);

    if (in_game) {                                   /* primera persona: los ojos del personaje */
        float cp = cosf(g.pitch);
        ex = g.px; ey = EYE_H + sinf(g.walk) * 0.025f; ez = g.pz;
        cx = ex + sinf(g.yaw) * cp; cy = ey + sinf(g.pitch); cz = ez + cosf(g.yaw) * cp;
    } else {                                         /* menu: recorrido lento por el comedor */
        float a = sinf(gtime * 0.25f);
        ex = a * 6.0f; ey = 2.4f; ez = 11.0f;
        cx = a * 3.0f; cy = 1.2f; cz = 3.0f;
        night = 0.0f;
    }

    r_frame_begin(clear, g.fog);
    r_camera(ex, ey, ez, cx, cy, cz, night);
    r_draw_world(&g, gtime);
    r_2d_begin();
    if (g.mode == MODE_PLAY) draw_hud();
    else draw_screens();
    r_frame_end();
}

/* ------------------------------------------------------------------ */
/* Callbacks y main                                                    */
/* ------------------------------------------------------------------ */
static int exit_cb(int arg1, int arg2, void *common)
{
    (void)arg1; (void)arg2; (void)common;
    sceKernelExitGame();
    return 0;
}

static int cb_thread(SceSize args, void *argp)
{
    int id = sceKernelCreateCallback("exit_cb", exit_cb, NULL);
    (void)args; (void)argp;
    sceKernelRegisterExitCallback(id);
    sceKernelSleepThreadCB();
    return 0;
}

static void setup_callbacks(void)
{
    int t = sceKernelCreateThread("cb", cb_thread, 0x11, 0xFA0, 0, NULL);
    if (t >= 0) sceKernelStartThread(t, 0, NULL);
}

int main(void)
{
    unsigned int last;

    setup_callbacks();
    srand(sceKernelGetSystemTimeLow());
    r_init();
    audio_init();
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

    reset_state();
    demo_populate();
    last = sceKernelGetSystemTimeLow();

    for (;;) {
        unsigned int now = sceKernelGetSystemTimeLow();
        float dt = (float)(now - last) / 1000000.0f;
        last = now;
        if (dt > 0.05f) dt = 0.05f;
        gtime += dt;

        sceCtrlPeekBufferPositive(&pad, 1);
        switch (g.mode) {
        case MODE_MENU:     update_menu(); break;
        case MODE_PLAY:     update_play(dt); break;
        case MODE_PAUSE:    update_pause(); break;
        case MODE_SHOP:     update_shop(); break;
        case MODE_LOCALES:  update_locales(); break;
        case MODE_SETTINGS: update_settings(); break;
        case MODE_CONTROLS:
            if (pad.Buttons && !prev_btn) { g.mode = MODE_MENU; g.sel = 3; audio_play(SFX_CLICK); }
            break;
        default: break;
        }
        render();
        prev_btn = pad.Buttons;
    }

    audio_shutdown();
    sceKernelExitGame();
    return 0;
}

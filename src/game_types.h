#ifndef GAME_TYPES_H
#define GAME_TYPES_H

#include <stdint.h>

typedef uint32_t u32;

/* Color ABGR (formato GU_COLOR_8888) */
#define RGB(r,g,b) ((u32)0xFF000000u | ((u32)(b) << 16) | ((u32)(g) << 8) | (u32)(r))

#define NUM_ING         28
#define NUM_KITCHEN_ING 22      /* en la cocina; del 22 al 27 estan en el congelador */
#define NUM_DRINKS      6
#define MAX_LAYERS      12
#define MAX_CUST        2
#define MAX_STAINS      12
#define MAX_OVENS       3
#define MAX_FRYERS      2
#define MAX_EMP         4
#define NUM_LOCALES     3
#define NUM_TABLES      6
#define SHIFT_CUSTOMERS 5
#define REST_TIME       120.0f

enum { K_SAUCE = 0, K_CHEESE, K_TOPPING, K_COLD };
enum { SH_DISC = 0, SH_PRISM, SH_BOX, SH_CONE, SH_SPECIAL, SH_STICK, SH_DUST };

enum {
    I_TOMATE = 0, I_MOZZA, I_PEPPERONI, I_CHAMPI,
    I_BACON, I_CHEDDAR, I_SALCHICHA, I_PINA,
    I_BBQ, I_POLLO, I_PATATAS, I_JAMON,
    I_KEBAB, I_SALSAKEBAB,
    I_HUANCAINA, I_LOMO, I_CHOCLO, I_ROCOTO,
    I_OREGANO, I_BURRATA, I_PAPRIKA,
    I_SECRETA,
    /* congelador (nivel 3) */
    I_CABANOSSI, I_OCOPA, I_SERRANO, I_BRASA, I_PLATANO, I_CAMOTE
};

typedef struct {
    const char *name, *abbr;
    int level, kind;
    u32 col, col2;
    int shape, sides, count;
    float size;
    int price;
} IngDef;

static const IngDef ING_DEFS[NUM_ING] = {
    /* Nivel 1 */
    {"Salsa Tomate","Tomate",   1,K_SAUCE,  RGB(200,50,31),  RGB(224,74,51),  SH_DISC,6,1,0.85f,1},
    {"Mozzarella","Mozza",      1,K_CHEESE, RGB(255,244,214),RGB(240,223,174),SH_PRISM,5,7,0.20f,2},
    {"Pepperoni","Peppe",       1,K_TOPPING,RGB(179,38,30),  RGB(127,21,16),  SH_PRISM,8,6,0.17f,3},
    {"Champinones","Champi",    1,K_TOPPING,RGB(165,104,63), RGB(234,219,192),SH_CONE,6,5,0.16f,3},
    /* Nivel 2 */
    {"Bacon","Bacon",           2,K_TOPPING,RGB(184,48,31),  RGB(243,221,214),SH_BOX,0,4,0.30f,4},
    {"Cheddar","Chedd",         2,K_CHEESE, RGB(232,115,26), RGB(245,154,43), SH_BOX,0,6,0.35f,3},
    {"Salchicha","Salchi",      2,K_TOPPING,RGB(226,132,108),RGB(184,88,70),  SH_PRISM,8,7,0.13f,3},   /* rodajas */
    {"Pina","Pina",             2,K_TOPPING,RGB(247,210,62), RGB(230,184,32), SH_PRISM,3,6,0.16f,4},
    /* Nivel 3 */
    {"Salsa BBQ","BBQ",         3,K_SAUCE,  RGB(78,38,21),   RGB(110,55,32),  SH_DISC,6,1,0.85f,2},
    {"Pollo Asado","Pollo",     3,K_TOPPING,RGB(216,162,94), RGB(185,128,63), SH_PRISM,5,5,0.17f,5},
    {"Patatas Fritas","PatFri", 3,K_TOPPING,RGB(246,208,74), RGB(222,170,40), SH_STICK,0,10,0.20f,3},  /* bastones */
    {"Jamon Cocido","Jamon",    3,K_TOPPING,RGB(244,167,166),RGB(229,138,138),SH_BOX,0,5,0.20f,4},
    /* Nivel 4 */
    {"Carne Kebab","Kebab",     4,K_TOPPING,RGB(139,90,54),  RGB(110,67,40),  SH_BOX,0,6,0.30f,6},
    {"Salsa Kebab","S.Keb",     4,K_TOPPING,RGB(255,255,255),RGB(255,255,255),SH_SPECIAL,0,1,0.70f,3},
    /* Nivel 5 */
    {"Salsa Huancaina","Huanca",5,K_SAUCE,  RGB(245,197,24), RGB(224,169,12), SH_DISC,6,1,0.85f,3},
    {"Lomo Saltado","Lomo",     5,K_TOPPING,RGB(107,63,42),  RGB(142,59,142), SH_BOX,0,5,0.34f,7},
    {"Choclo","Choclo",         5,K_TOPPING,RGB(242,226,122),RGB(232,212,94), SH_PRISM,6,8,0.10f,4},
    {"Crema Rocoto","Rocoto",   5,K_TOPPING,RGB(240,72,30),  RGB(255,110,60), SH_PRISM,4,8,0.07f,3},
    /* Nivel 6 (en frio, despues del horno) */
    {"Oregano","Oreg",          6,K_COLD,   RGB(64,118,48),  RGB(112,164,72), SH_DUST,3,26,0.055f,3},  /* espolvoreado verde */
    {"Burrata","Burrat",        6,K_COLD,   RGB(255,255,255),RGB(237,237,237),SH_SPECIAL,0,1,0.30f,6},
    {"Paprika","Paprik",        6,K_COLD,   RGB(196,38,22),  RGB(236,86,44),  SH_DUST,3,26,0.055f,4},  /* espolvoreado rojo */
    /* Nivel 7 */
    {"La Salsa Secreta","Secret",7,K_COLD,  RGB(230,180,34), RGB(106,44,145), SH_SPECIAL,0,1,0.70f,15},
    /* Congelador: nuevos de nivel 3 */
    {"Cabanossi","Caban",       3,K_TOPPING,RGB(150,58,42),  RGB(214,164,142),SH_PRISM,8,9,0.10f,5},
    {"Salsa Ocopa","Ocopa",     3,K_SAUCE,  RGB(176,196,92), RGB(138,170,66), SH_DISC,6,1,0.85f,3},
    {"Queso Serrano","Serran",  3,K_CHEESE, RGB(250,248,232),RGB(228,222,190),SH_PRISM,4,9,0.12f,3},
    {"Pollo a la Brasa","Brasa",3,K_TOPPING,RGB(190,108,44), RGB(116,58,24),  SH_PRISM,5,5,0.17f,6},
    {"Platano Frito","Platan",  3,K_TOPPING,RGB(216,152,42), RGB(150,96,26),  SH_PRISM,6,7,0.13f,4},
    {"Camote","Camote",         3,K_TOPPING,RGB(236,126,40), RGB(252,174,84), SH_PRISM,4,7,0.11f,4}
};

typedef struct { const char *name, *abbr; u32 col; int price; } DrinkDef;

static const DrinkDef DRINKS[NUM_DRINKS] = {
    {"Coca-Cola","Coca",      RGB(90,40,30),   3},
    {"Inca-Kola","Inca",      RGB(250,205,40), 3},
    {"Chicha Morada","Chicha",RGB(110,30,110), 4},
    {"Maracuya","Maracu",     RGB(250,150,30), 4},
    {"Limonada","Limon",      RGB(190,235,110),3},
    {"Ice-Tea","IceTea",      RGB(200,120,40), 3}
};

/* ------------------------------------------------------------------ */
/* Geometria del local (x derecha, y arriba, z hacia el comedor)       */
/*   Cocina    x[-12,6]    z[-8,0.5]                                   */
/*   Descanso  x[6,12]     z[-8,0.5]   (puerta en x=6,  z[-5,-3])      */
/*   Congelador x[-18,-12] z[-8,0.5]   (puerta en x=-12, z[-5,-3])     */
/*   Comedor   x[-12,12]   z[0.5,12]   (puerta cocina x[1.5,4])        */
/* ------------------------------------------------------------------ */
#define WALL_H   4.0f
#define BIN_Z    (-7.5f)
#define MACH_Z   (-4.8f)
#define DOUGH_X  (-9.5f)
#define DOUGH_Z  (-4.8f)
#define FRIDGE_X (-11.0f)
#define FRIDGE_Z (-1.8f)
#define BOARD_X  (9.0f)
#define BOARD_Z  (-7.4f)
#define BED_X    (10.7f)
#define BED_Z    (-2.2f)
#define DOOR_X   (0.0f)
#define DOOR_Z   (11.7f)
#define QUEUE_X  (-3.0f)
#define QUEUE_Z  (2.4f)

static const float OVEN_X[MAX_OVENS]   = {-6.2f, -3.8f, -1.4f};
static const float FRYER_X[MAX_FRYERS] = {1.2f, 3.6f};
static const float TABLE_X[NUM_TABLES] = {-8.0f, 8.0f, -8.0f, 8.0f, -4.0f, 4.0f};
static const float TABLE_Z[NUM_TABLES] = { 5.0f, 5.0f,  9.0f, 9.0f,  7.5f, 7.5f};

static inline float bin_x(int i)
{
    return i < NUM_KITCHEN_ING ? (-11.2f + 0.8f * i) : (-17.0f + 0.8f * (i - NUM_KITCHEN_ING));
}

/* Orden estricto: Masa(0) -> Salsa(1) -> Queso(2) -> Topping(3) -> Horno(4) -> Frio(5) */
typedef struct {
    uint8_t stage, n, burnt;
    uint8_t layers[MAX_LAYERS];
} Pizza;

enum { H_NONE = 0, H_PIZZA, H_DRINK, H_FRIES };
typedef struct { int type; Pizza pz; int drink; } Item;

typedef struct { int active, state; float t; Pizza pz; } Oven;   /* 0 vacio 1 horneando 2 listo 3 quemada */
typedef struct { int active, state; float t; } Fryer;            /* 0 libre 1 friendo 2 lista */

enum { CS_ENTER = 0, CS_ORDER, CS_TOTABLE, CS_WAIT, CS_EAT, CS_LEAVE };

typedef struct {
    int active, state, seq, table, tut;
    float x, z, tx, tz, ry;
    float patience, maxpat, t, anim;
    u32 mask;
    int drink, fries, gotp, gotd, gotf, happy;
    u32 shirt, skin, hair;
} Customer;

typedef struct { int active; float x, z, sz; } Stain;

typedef struct {
    int type;               /* 0 cocinero, 1 limpiador */
    int active, state, ci, np, pi;
    float x, z, hx, hz, t, ry;
    float path[5][2];
} Emp;

typedef struct {
    const char *name;
    int price, owned;
    float mult;
    u32 floor1, floor2, wall;
    Oven ov[MAX_OVENS];
    Fryer fr[MAX_FRYERS];
    int ncook, ncleaner;
} Locale;

enum { PH_DAY = 0, PH_REST };
enum { MODE_MENU = 0, MODE_PLAY, MODE_PAUSE, MODE_SHOP, MODE_LOCALES, MODE_SETTINGS, MODE_CONTROLS };

typedef struct {
    int mode, sel, page, started;
    int volume, sens, fog;
    float px, pz, yaw, pitch, walk;
    Item hold;
    int sel_drink;
    int money, day, level, served, streak;
    int phase, shift_spawned, shift_done, seq_counter;
    float rest_t, night, spawn_t, stain_t, bed_conf;
    u32 own_mask;
    int pu[4];                                  /* power-ups: paciencia, horno, propinas, zapatillas */
    int tutorial, tut_step, tut_served;
    float tut_yaw, tut_dist;
    Customer cust[MAX_CUST];
    Stain stain[MAX_STAINS];
    Emp emp[MAX_EMP];
    Locale loc[NUM_LOCALES];
    int cur;
    char msg[64];
    float msg_t;
    int hints, last_wage;
    int hl_on;
    float hl_x, hl_y, hl_z;
} Game;

#endif

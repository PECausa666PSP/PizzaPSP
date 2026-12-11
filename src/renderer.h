#ifndef RENDERER_H
#define RENDERER_H

#include "game_types.h"

void r_init(void);
void r_frame_begin(u32 clear_col, int fog_on);
void r_frame_end(void);
/* night: 0 = dia, 1 = noche (baja la luz ambiente y direccional) */
void r_camera(float ex, float ey, float ez, float cx, float cy, float cz, float night);

/* Local cerrado completo, clientes, empleados, objeto en mano */
void r_draw_world(const Game *g, float t);

/* HUD 2D */
void r_2d_begin(void);
void r_rect(int x, int y, int w, int h, u32 col);
void r_panel(int x, int y, int w, int h);               /* caja negra translucida + borde de 1 px */
void r_text(int x, int y, u32 col, const char *s);      /* texto con sombra paralela */
void r_text_s(int x, int y, int scale, u32 col, const char *s);
int  r_text_w(const char *s);

#endif

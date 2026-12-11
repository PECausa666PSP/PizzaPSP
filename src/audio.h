#ifndef AUDIO_H
#define AUDIO_H

typedef enum {
    SFX_CLICK = 0,   /* mover/seleccionar en menus */
    SFX_SELECT,      /* confirmar */
    SFX_PLACE,       /* colocar ingrediente / soltar item */
    SFX_DING,        /* timbre del horno / freidora lista */
    SFX_FRYER,       /* crepitar de la freidora */
    SFX_CLEAN,       /* limpiar manchas */
    SFX_REGISTER,    /* caja registradora al cobrar */
    SFX_ERROR,
    SFX_BUILD,
    SFX_LEVELUP,
    SFX_COUNT
} Sfx;

void audio_init(void);
void audio_shutdown(void);
void audio_set_volume(int v);   /* 0..100 */
int  audio_get_volume(void);
void audio_play(Sfx s);         /* seguro de llamar desde el hilo principal */

#endif

/* The Player studio: the player's settings changed where they show. A slim glass rail on the trailing edge (Subtitles,
   Seek bar, Picture size, Next episode card, Skip intro, Apply) and one glass card beside it with the stop's choices,
   over a frame of film: from Settings a still (the last thing watched, never video), from the player's subtitle tray the
   film itself, paused. What shows on the frame is the player's own drawing (its subtitle lines, its seek bar and previews,
   its next-up card and skip pill), reading each setting through the store as it always does: a choice with the focus is
   previewed (store_preview), OK keeps it, leaving puts the kept one back. Saved under the same keys as Settings. */
#ifndef SB_PSTUDIO_H
#define SB_PSTUDIO_H
#include "core/app.h"
enum { PSTUDIO_SUBS, PSTUDIO_SEEK, PSTUDIO_PICTURE, PSTUDIO_NEXT, PSTUDIO_SKIP, PSTUDIO_APPLY };
#define PSTUDIO_ROW "Player Studio"          /* its row in Settings */
#define PSTUDIO_ROW_DS "See each change on a film as you make it"
extern Screen pstudioScreen;
void pstudio_open(int stop);       /* over Settings, on that stop; closing: Settings as it was */
void pstudio_open_film(void);      /* over the film playing (it pauses), on Subtitles; closing: the player as it was */
int  pstudio_key(int k);           /* (the logical keys: Left toward the picture, Right toward the edge) */
void pstudio_ptr(float x, float y, int down); /* the pointer, over a film (elsewhere its boxes are the page's own: core/hit.h) */
void pstudio_draw(void);
int  pstudio_showing(void);        /* open, or its rail and card still leaving */
int  pstudio_covers(void);         /* open over Settings and all the way in: the page under it is not drawn */
int  pstudio_on_subs(void);        /* open on its Subtitles stop */
int  pstudio_prev_can(void);       /* this app can make seek previews here (the studio shows their switch and its sample ones) */
void pstudio_abort(void);          /* the film under it is closing: gone at once, every preview put back */
const char *pstudio_scene(int i);  /* a scene of the title (TMDB), for the seek bar's sample previews and the next card */
#endif

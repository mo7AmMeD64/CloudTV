#include "core/notify.h"
#include "core/away.h"
#include "core/cloud.h"
#include "core/sync.h"
#include "core/app.h"
#include "screens/board.h"
#include "screens/player.h"
#include "platform/plat.h"
#include <SDL2/SDL.h>

static volatile int resumed;               /* set from SDL's event watch, read once a frame */
static int rebuildWanted; static double rebuildSince;

/* events are watched here, not taken: the frame loop still sees all of them */
static int SDLCALL on_event(void *ud, SDL_Event *e) {
  (void)ud; int l = plat_lifecycle(e); away_focus(l); /* (the focus for the whole app: core/away.c) */
  if (l > 0) resumed = 1;
  return 0;
}
static void on_notify(void) { board_invalidate(); if (!rebuildWanted) { rebuildWanted = 1; rebuildSince = app_now(); } } /* new episodes or what is coming changed: the rows again, in a pause */
void sync_init(void) {
  cloud_init();
  SDL_AddEventWatch(on_event, NULL);
}
void sync_tick(void) {
  double now = app_now();
  notify_tick(on_notify);
  cloud_tick();
  if (resumed) { resumed = 0; cloud_on_resume(); extern void app_trailer_wait(void); app_trailer_wait(); } /* back from another app, or relaunched (a phone's relaunch: its play comes before any trailer) */
  if (rebuildWanted && (app_idle() >= 0.7 || now - rebuildSince >= 5)) {
    rebuildWanted = 0;
    if ((SCR == SCR_HOME || SCR == SCR_LIB) && !player_open()) board_rebuild(); /* elsewhere: rebuilt when shown */
  }
}

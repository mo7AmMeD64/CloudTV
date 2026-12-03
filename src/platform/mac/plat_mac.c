/* The formatting is rough and I'm not going to bother. Pull requests that fix it are welcome; complaints without one help neither me nor the end user. */
/* The Mac preview: a window, keyboard keys standing in for the remote. */
#include "platform/plat.h"
#include "core/keys.h"
#include "core/applog.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char assetDir[1024], dataDir[1024];
void plat_pre_init(const char *appId) { (void)appId;
  const char *a = getenv("SB_ASSETS"); snprintf(assetDir, sizeof assetDir, "%s", a ? a : "assets");
  const char *h = getenv("HOME"); snprintf(dataDir, sizeof dataDir, "%s/Library/Application Support/StremioOrigin", h ? h : "/tmp");
  char cmd[1200]; snprintf(cmd, sizeof cmd, "mkdir -p \"%s\"", dataDir); if (system(cmd)) {}
  applog_start(dataDir); /* the terminal keeps every line; the kept log gets them too */
}
void plat_post_window(SDL_Window *w) { (void)w; }
const char *plat_asset_dir(void) { return assetDir; }
const char *plat_data_dir(void) { return dataDir; }
void plat_window_size(int *w, int *h, Uint32 *flags) {
  const char *s = getenv("SB_WINDOW"); int ww = 1280, hh = 720;
  if (s && sscanf(s, "%dx%d", &ww, &hh) == 2 && ww > 100 && hh > 100) {}
  *w = ww; *h = hh; *flags = SDL_WINDOW_OPENGL | SDL_WINDOW_ALLOW_HIGHDPI;
  if (!getenv("SB_SHOW")) *flags |= SDL_WINDOW_HIDDEN; /* the preview runs in the background (screenshots come from an offscreen picture); SB_SHOW=1 opens the window */
}
int plat_map_key(const SDL_KeyboardEvent *e) {
  switch (e->keysym.sym) {
    case SDLK_LEFT: return K_LEFT; case SDLK_RIGHT: return K_RIGHT; case SDLK_UP: return K_UP; case SDLK_DOWN: return K_DOWN;
    case SDLK_RETURN: case SDLK_KP_ENTER: return K_OK;
    case SDLK_ESCAPE: case SDLK_BACKSPACE: return K_BACK;
    case SDLK_SPACE: return K_PLAYPAUSE;
    case SDLK_F1: return K_RED; case SDLK_F2: return K_GREEN; case SDLK_F3: return K_YELLOW; case SDLK_F4: return K_BLUE;
    case SDLK_COMMA: return K_REW; case SDLK_PERIOD: return K_FF;
    case SDLK_PAGEUP: return K_CH_UP; case SDLK_PAGEDOWN: return K_CH_DOWN;
    default: return K_NONE;
  }
}
const char *plat_device_name(void) { return "Mac preview"; }

int plat_text_input(void) { return getenv("SB_NO_TEXTINPUT") ? 0 : 1; } /* SB_NO_TEXTINPUT=1: preview the TV's own keyboard */

void plat_thread_background(int nice) { (void)nice; }
int plat_mem_total_mb(void) { return getenv("SB_MEMMB") ? atoi(getenv("SB_MEMMB")) : 0; } /* SB_MEMMB=641: act like a small TV */
/* the window minimised and brought back stands in for the TV sending the app away and back (focus changes
   on the Mac are only clicks around the desktop) */
int plat_lifecycle(const SDL_Event *e) {
  if (e->type == SDL_APP_DIDENTERFOREGROUND) return 1;
  if (e->type == SDL_APP_DIDENTERBACKGROUND) return -1;
  if (e->type == SDL_WINDOWEVENT) { if (e->window.event == SDL_WINDOWEVENT_RESTORED) return 1; if (e->window.event == SDL_WINDOWEVENT_MINIMIZED) return -1; }
  return 0;
}
const char *plat_ui_locale(void) { return NULL; } /* the Mac preview: $LANG decides */
char *plat_luna_call(const char *uri, const char *payload, int timeoutMs) { (void)uri; (void)payload; (void)timeoutMs; return NULL; }
unsigned long plat_luna_subscribe(const char *uri, const char *payload, PlatLunaCb cb, void *ud) { (void)uri; (void)payload; (void)cb; (void)ud; return 0; }
unsigned long plat_luna_subscribe_app(const char *uri, const char *payload, PlatLunaCb cb, void *ud) { (void)uri; (void)payload; (void)cb; (void)ud; return 0; }
int plat_luna_send_app(const char *uri, const char *payload) { (void)uri; (void)payload; return 0; }
void plat_luna_cancel(unsigned long handle) { (void)handle; }
void plat_luna_pump(void) {}
void plat_open_extensions(void) {}
char *plat_home_sources(void) { return NULL; }
void plat_home_set_source(const char *internalName) { (void)internalName; }
int plat_luna_send(const char *uri, const char *payload) { (void)uri; (void)payload; return 0; }
int plat_panel_lines(void) { return 0; }
void plat_pointer_visible(int on) { (void)on; }
int plat_pointer_can_hide(void) { return 1; } /* (the window's own pointer: the app's goes away by itself) */

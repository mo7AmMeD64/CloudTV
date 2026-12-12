/* CloudTV's Home Studio: only the appearance controls its real Home has, previewed where they are used. It is an
   overlay, so Home stays live under it (accent, spoiler blur, clock and the background trailer all read the preview). */
#include "screens/homeedit.h"
#include "screens/btrailer.h"
#include "screens/player.h"
#include "core/keys.h"
#include "core/store.h"
#include "core/i18n.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/icon.h"
#include "ui/sound.h"
#include "core/hit.h"
#include <string.h>

typedef struct { const char *v, *lb; } Choice;
typedef struct { const char *lb, *ic, *key, *def; const Choice *c; int n; } Stop;
static const Choice ACCENTS[] = {{"logo","From the logo"},{"adaptive","From the artwork"},{"purple","Purple"},{"violet","Violet"},{"fuchsia","Fuchsia"},{"pink","Pink"},{"rose","Rose"},{"red","Red"},{"orange","Orange"},{"amber","Amber"},{"gold","Gold"},{"lime","Lime"},{"green","Green"},{"emerald","Emerald"},{"teal","Teal"},{"cyan","Cyan"},{"sky","Sky"},{"blue","Blue"},{"indigo","Indigo"},{"graphite","Graphite"}};
static const Choice TRAIL[]={{ "true","On" },{ "false","Off" }};
static const Choice VOL[]={{ "10","10%" },{ "20","20%" },{ "30","30%" },{ "40","40%" },{ "50","50%" },{ "60","60%" },{ "70","70%" },{ "80","80%" },{ "90","90%" },{ "100","100%" }};
static const Choice SPOIL[]={{ "off","Off" },{ "blur","Blur pictures" },{ "hide","Blur pictures and text" }};
static const Choice CLOCK[]={{ "24","24-hour" },{ "12","12-hour" }};
static const Choice SAVER[]={{ "0","Off" },{ "1","1 min" },{ "2","2 min" },{ "5","5 min" },{ "10","10 min" }};
static const Choice LAYOUTS[]={{ "0","Classic" },{ "1","Cinema" },{ "3","Unfold" }};
static const Choice SIZES[]={{ "40","40%" },{ "50","50%" },{ "60","60%" },{ "70","70%" },{ "80","80%" },{ "90","90%" },{ "100","100%" },{ "110","110%" },{ "120","120%" },{ "130","130%" }};
static const Stop ST[] = {
  { "Accent colour", "st_colour", "accent", "logo", ACCENTS, 20 },
  { "Trailers", "st_trailer", "bgTrailer", "true", TRAIL, 2 },
  { "Trailer volume", "st_trailer", "bgTrailerVol", "70", VOL, 10 },
  { "Spoilers", "st_spoil", "spoilers", "off", SPOIL, 3 },
  { "Clock", "st_clock", "clockFormat", "24", CLOCK, 2 },
  { "Screensaver", "st_saver", "ssDelay", "5", SAVER, 5 },
  { "Home layout", "st_layout", "homeStyle", "0", LAYOUTS, 3 },
  { "Home size", "st_size", "homeScale", "100", SIZES, 10 },
  { "Apply", "check", NULL, NULL, NULL, 0 } };
enum { NSTOP = 9 };
static struct { int on, cat, card, sel; } E;

static float mx(float x, float w) { return app_rtl() ? SB_W - x - w : x; }
static int selected(const Stop *s) { const char *v = store_get(s->key, s->def); for (int i = 0; i < s->n; i++) if (!strcmp(v, s->c[i].v)) return i; return 0; }
static void preview(void) { const Stop *s = &ST[E.cat]; if (!E.card || !s->key) return;
  store_preview(s->key, s->c[E.sel].v); if (!strcmp(s->key, "accent")) accent_apply(); if (!strcmp(s->key, "bgTrailerVol")) btr_volume_apply(); }
static void unpreview(void) { store_preview_clear(); accent_apply(); btr_volume_apply(); }
static void close_edit(void) { if (!E.on) return; E.on = E.card = 0; unpreview(); app_overlay = NULL; sound_play(SND_TAB); }
static void keep(void) { const Stop *s = &ST[E.cat]; store_preview(s->key, NULL); store_set(s->key, s->c[E.sel].v);
  if (!strcmp(s->key, "accent")) accent_apply(); if (!strcmp(s->key, "bgTrailerVol")) btr_volume_apply(); sound_play(SND_TOGGLE); }
/* the pointer: a stop under it, a choice under it (the same two, as the keys) */
static void hr_focus(int type, int i) {
  if (!E.on) return;
  if (!type) { if (E.cat != i) { if (E.card) { E.card = 0; unpreview(); } E.cat = i; sound_focus(); } return; }
  if (i < 0 || i >= ST[E.cat].n) return;
  if (!E.card) { E.card = 1; E.sel = selected(&ST[E.cat]); }
  if (E.sel != i) { E.sel = i; preview(); sound_focus(); } }
static void hr_act(int type, int i) {
  if (!E.on) return;
  if (!type) { if (i == NSTOP - 1) { close_edit(); return; } if (E.card) { E.card = 0; unpreview(); } E.cat = i; E.card = 1; E.sel = selected(&ST[i]); preview(); sound_focus(); return; }
  const Stop *s = &ST[E.cat]; if (i < 0 || i >= s->n) return; E.sel = i; preview(); keep(); }
static int key(int k) {
  if (!E.on) return 1; const Stop *s = &ST[E.cat]; /* (the key arrives mirrored: Left is toward the picture, as in every screen) */
  if (!E.card) {
    if (k == K_UP && E.cat > 0) { E.cat--; sound_focus(); }
    else if (k == K_DOWN && E.cat < NSTOP - 1) { E.cat++; sound_focus(); }
    else if ((k == K_LEFT || k == K_OK) && E.cat == NSTOP - 1) close_edit(); /* Apply */
    else if (k == K_LEFT || k == K_OK) { E.card = 1; E.sel = selected(s); preview(); sound_focus(); }
    else if (k == K_BACK || k == K_YELLOW) close_edit();
    return 1;
  }
  if (k == K_UP && E.sel > 0) { E.sel--; preview(); sound_focus(); }
  else if (k == K_DOWN && E.sel + 1 < s->n) { E.sel++; preview(); sound_focus(); }
  else if (k == K_OK) keep();
  else if (k == K_RIGHT || k == K_BACK) { E.card = 0; unpreview(); sound_play(SND_TAB); }
  else if (k == K_YELLOW) close_edit();
  return 1;
}
static void draw(void) {
  if (!E.on) return; int rtl = app_rtl();
  hit_shield(0, 0, SB_W, SB_H); /* (everything under it takes no click: the studio alone does) */
  float rx = mx(1776, 96), ry = 218, rh = NSTOP * 92;
  gfx_rrect(rx, ry, 96, rh, 42, RGBA(18, 20, 28, 225)); gfx_ring(rx, ry, 96, rh, 42, 1, WHITE_A(35));
  hit_shield(rx, ry, 96, rh);
  for (int i = 0; i < NSTOP; i++) { float y = ry + 46 + i * 92; if (!E.card && i == E.cat) gfx_circle(rx + 48, y, 34, ACC2); icon_draw(ST[i].ic, rx + 24, y - 24, 48, i == E.cat ? ACC_FG : WHITE_A(185)); hit_add(rx, ry + i * 92, 96, 92, hr_focus, hr_act, 0, i); }
  const Stop *s = &ST[E.cat]; float cw = 440, cx = mx(1316, cw), ch = s->n ? 110 + (s->n > 8 ? 8 : s->n) * 66 : 190, cy = fmaxf(110, fminf(970 - ch, ry + 46 + E.cat * 92 - ch / 2));
  gfx_rrect(cx, cy, cw, ch, 30, RGBA(18, 20, 28, 235)); gfx_ring(cx, cy, cw, ch, 30, 1, WHITE_A(38));
  hit_shield(cx, cy, cw, ch);
  float ax = rtl ? cx + cw - 30 : cx + 30; int al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  text_draw(T(s->lb), ax, cy + 28, 32, 700, WHITE_A(255), 0, cw - 60, al);
  if (!s->n) { text_draw_wrapped(T("Keep these choices and return to Home."), ax, cy + 88, cw - 60, 3, 24, 400, WHITE_A(190), 0, al, 32); return; }
  int first = 0, shown = 8; if (s->n > shown) { first = E.sel - shown / 2; if (first < 0) first = 0; if (first > s->n - shown) first = s->n - shown; }
  for (int j = 0; j < shown && first + j < s->n; j++) { int i = first + j, f = E.card && i == E.sel; float y = cy + 86 + j * 66;
    if (f) gfx_rrect(cx + 20, y, cw - 40, 56, 28, WHITE_A(35));
    hit_add(cx + 20, y, cw - 40, 56, hr_focus, hr_act, 1, i);
    if (!strcmp(store_kept(s->key, s->def), s->c[i].v)) icon_draw("check", rtl ? cx + cw - 58 : cx + 34, y + 16, 24, f ? ACC3 : WHITE_A(150));
    text_draw(T(s->c[i].lb), rtl ? cx + cw - 72 : cx + 72, y + 12, 25, f ? 700 : 500, f ? WHITE_A(255) : WHITE_A(200), 0, cw - 120, al); }
}
static void tick(float dt) { (void)dt; }
static Screen homeeditScreen = { NULL, NULL, key, tick, draw, NULL, NULL, NULL, NULL, NULL };
void homeedit_open(void) { if (E.on || SCR != SCR_HOME || player_open()) return; E.on = 1; E.cat = E.card = 0; app_overlay = &homeeditScreen; sound_play(SND_TAB); }
void homeedit_open_home(void) { app_go(SCR_HOME, NULL, 1); homeedit_open(); }
int homeedit_on(void) { return E.on; }

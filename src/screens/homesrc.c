/* The Home source picker (the source icon on the top bar): a glass card with "All extensions" and every installed
   one, the current choice checked. D-pad or pointer; OK picks and closes, Back closes. */
#include "screens/homesrc.h"
#include "core/app.h"
#include "core/hit.h"
#include "core/i18n.h"
#include "core/json.h"
#include "core/keys.h"
#include "platform/plat.h"
#include "screens/sheet.h"
#include "ui/gfx.h"
#include "ui/glass.h"
#include "ui/icon.h"
#include "ui/sound.h"
#include "ui/text.h"
#include "ui/widgets.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HW 620.0f
#define HPX 32.0f
#define HIH 56.0f
#define HGAP 4.0f
#define MAXROWS 10

static struct {
  int open, closing, idx, n, all, cur, first, vis;
  char ids[64][96], names[64][96];
  Tween op, out, x; SGlass glass; FPill pill; Nudge nudge;
  float h, rowY;
} S;
static Screen picker;

static int rows(void) { return S.n + 1; }
static int cur_row(void) { return S.all ? 0 : S.cur; }
static float card_x(void) { return SB_W / 2 - HW / 2; }

/* the engine's answer: {"all":bool,"selected":[..],"items":[{id,name}]} */
static void load(void) {
  S.n = 0; S.all = 1; S.cur = 0;
  char *txt = plat_home_sources();
  if (!txt) return;
  cJSON *j = cJSON_Parse(txt);
  free(txt);
  if (!j) return;

  S.all = js_bool(j, "all", 1) ? 1 : 0;
  char sel[8][96]; int ns = 0;
  const cJSON *so;
  cJSON_ArrayForEach(so, js_arr(j, "selected")) {
    if (cJSON_IsString(so) && so->valuestring[0] && ns < 8) snprintf(sel[ns++], sizeof sel[ns], "%s", so->valuestring);
  }

  const cJSON *it;
  cJSON_ArrayForEach(it, js_arr(j, "items")) {
    if (S.n >= 64) break;
    const char *id = js_str(it, "id", ""), *nm = js_str(it, "name", "");
    if (!id[0]) continue;
    snprintf(S.ids[S.n], sizeof S.ids[S.n], "%s", id);
    snprintf(S.names[S.n], sizeof S.names[S.n], "%s", nm[0] ? nm : id);
    if (S.cur == 0) {
      for (int k = 0; k < ns; k++) if (!strcmp(sel[k], id)) { S.cur = S.n + 1; break; }
    }
    S.n++;
  }
  if (!S.all && S.cur == 0) S.cur = -1; /* (a selection that is no longer installed: nothing is checked) */
  cJSON_Delete(j);
}

static void layout(void) {
  float titleH = text_line_height(34), subH = text_line_height(23);
  float chrome = 30 + titleH + 6 + subH + 24 + 22;
  int fit = (int)((SB_H - 120 - chrome) / (HIH + HGAP));
  if (fit < 3) fit = 3;
  if (fit > MAXROWS) fit = MAXROWS;
  S.vis = rows() < fit ? rows() : fit;
  S.h = chrome + S.vis * (HIH + HGAP) - HGAP;
  S.rowY = 30 + titleH + 6 + subH + 24;
}

static void keep_visible(void) {
  if (S.idx < S.first) S.first = S.idx;
  if (S.idx >= S.first + S.vis) S.first = S.idx - S.vis + 1;
  int maxFirst = rows() - S.vis;
  if (maxFirst < 0) maxFirst = 0;
  if (S.first > maxFirst) S.first = maxFirst;
  if (S.first < 0) S.first = 0;
}

static void close_panel(void) {
  if (!S.open) return;
  S.open = 0; S.closing = 1; app_occluder_drop();
  if (app_overlay == &picker) app_overlay = NULL;
  tween_set(&S.out, S.op.v);
  tween_to(&S.out, 0, 0.18f, EASE_IN_OUT);
  tween_to(&S.x, 28, 0.2f, EASE_CSS_EASEOUT);
}

static void apply(int row) {
  fpill_press(&S.pill);
  sound_play(SND_TOGGLE);
  plat_home_set_source(row <= 0 ? NULL : S.ids[row - 1]);
  close_panel();
}

static int key(int k) {
  int i0 = S.idx;
  if (k == K_DOWN) S.idx = S.idx + 1 < rows() ? S.idx + 1 : S.idx;
  else if (k == K_UP) S.idx = S.idx > 0 ? S.idx - 1 : 0;
  else if (k == K_OK) { apply(S.idx); return 1; }
  else if (k == K_BACK || k == K_LEFT) { close_panel(); return 1; }
  if (S.idx == i0) nudge_start(&S.nudge, k);
  keep_visible();
  return 1;
}

static void item_focus(int i, int b) { (void)b; if (S.idx != i) S.idx = i; }
static void item_act(int i, int b) { (void)b; if (!S.closing) { S.idx = i; apply(i); } }
static void outside_act(int a, int b) { (void)a; (void)b; close_panel(); }

static void tick(float dt) {
  if (dt > 0.034f) dt = 0.034f; /* (a baked glass never skips the start of a motion) */
  tween_tick(&S.op, dt); tween_tick(&S.out, dt); tween_tick(&S.x, dt);
  nudge_tick(&S.nudge, dt); fpill_tick(&S.pill, dt); sglass_tick(&S.glass, dt);
  if (S.open) fpill_to(&S.pill, 0, (S.idx - S.first) * (HIH + HGAP), HW - 2 * HPX, HIH, GLIDE_DUR);
  if (S.closing && !S.out.on) S.closing = 0;
}

static void draw(void) {
  float a = (S.closing ? S.out.v : S.open ? S.op.v : 0);
  if (a <= 0.001f) return;
  int rtl = app_rtl();
  float cx = card_x(), cy = SB_H / 2 - S.h / 2;
  if (S.open && !S.closing) { hit_act(0, 0, SB_W, SB_H, outside_act, 0, 0); hit_shield(cx, cy, HW, S.h); }

  gfx_opacity_push(a); gfx_offset_push((rtl ? -1 : 1) * S.x.v, 0);
  gfx_shadow(cx, cy + 30, HW, S.h, 28, 80, BLACK_A(140));
  sglass_draw(&S.glass, cx, cy, HW, S.h, 28); gfx_ring(cx, cy, HW, S.h, 28, 1, WHITE_A(18));
  if (S.open && !S.closing && a >= 0.999f && fabsf(S.x.v) < 0.01f && S.glass.ok && S.glass.a.v >= 0.999f) app_occluder(cx + 24, cy + 24, HW - 48, S.h - 48);

  float W = HW - 2 * HPX, x0 = cx + HPX, lx = rtl ? x0 + W : x0;
  int al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float y = cy + 30;
  text_draw(T("Home source"), lx, y, 34, 700, WHITE_A(255), 0, W, al); y += text_line_height(34) + 6;
  text_draw(T("Choose which extensions feed Home"), lx, y, 23, 400, WHITE_A(190), 0, W, al);

  gfx_offset_push(x0 + nudge_x(&S.nudge), cy + S.rowY + nudge_y(&S.nudge)); fpill_draw(&S.pill, 14, 0.97f); gfx_offset_pop();
  int mark = cur_row();
  for (int k = 0; k < S.vis; k++) {
    int i = S.first + k;
    if (i >= rows()) break;
    int f = i == S.idx;
    float iy = cy + S.rowY + k * (HIH + HGAP);
    if (S.open && !S.closing) hit_add(x0, iy, W, HIH, item_focus, item_act, i, 0);
    float ix = rtl ? x0 + W - 20 - 28 : x0 + 20;
    icon_draw(i == 0 ? "p_src" : "set_addon", ix, iy + (HIH - 28) / 2, 28, f ? ACC_FG : WHITE_A(180));
    const char *label = i == 0 ? T("All extensions") : S.names[i - 1];
    float tx = rtl ? x0 + 64 : x0 + 64;
    text_draw(label, tx, iy + (HIH - text_line_height(25)) / 2, 25, 600, f ? ACC_FG : WHITE_A(230), 0, W - 128, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
    if (i == mark) icon_draw("check", rtl ? x0 + 20 : x0 + W - 20 - 28, iy + (HIH - 28) / 2, 28, f ? ACC_FG : ACC3);
  }
  gfx_offset_pop(); gfx_opacity_pop();
}

void homesrc_show(void) {
  float cur = S.closing ? S.out.v : S.open ? S.op.v : 0;
  load();
  layout();
  S.open = 1; S.closing = 0;
  S.idx = cur_row(); if (S.idx < 0 || S.idx >= rows()) S.idx = 0;
  S.first = 0; keep_visible();
  if (cur < 0.01f) {
    tween_set(&S.op, 0); tween_set(&S.x, 28); fpill_snap(&S.pill);
    sglass_bake(&S.glass, card_x(), SB_H / 2 - S.h / 2, HW, S.h);
  } else {
    tween_set(&S.op, cur);
  }
  tween_to(&S.op, 1, 0.2f, EASE_CSS_EASEOUT);
  tween_to(&S.x, 0, 0.26f, EASE_CSS_EASEOUT);
  app_overlay = &picker;
}

static Screen picker = { NULL, NULL, key, tick, draw, NULL, NULL, NULL };

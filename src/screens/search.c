/* Search: our own keyboard on the left (no system keyboard over the app), and on the right every
   enabled CloudStream extension's own search, one section per extension in registration order.
   Each extension answers and pages on its own time: one failing, empty or slow never hides or
   reorders the others. A scope chip above the results narrows the search to one extension. */
#include <SDL2/SDL.h>
#include "screens/search.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/img.h"
#include "ui/icon.h"
#include "ui/widgets.h"
#include "ui/sound.h"
#include "screens/sheet.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "core/hit.h"
#include "core/httpd.h"
#include "core/net.h"
#include "core/tmdb.h"
#include "ui/qr.h"
#include "core/app.h"
#include <math.h>

#define SKEYS "abcdefghijklmnopqrstuvwxyz1234567890"
#define NK 36
#define SCOLS 6
#define MAXP 128
#define LEFT_X 72.0f
#define TOP_Y 132.0f
#define RIGHT_X (72.0f + 620.0f)
#define GRID_W (SB_W - 72.0f - RIGHT_X)
#define HDR_H 46.0f
#define LIST_TOP (TOP_Y + HDR_H + 22.0f)
#define LIST_BOTTOM (SB_H - 40.0f)
#define SC_CARD_W 236.0f
#define SC_CARD_H 354.0f
#define SC_CARD_R 16.0f
#define SC_CARD_PITCH 272.0f
#define GROUP_GAP 26.0f
#define PHW 620.0f
#define PHPX 32.0f
#define PHIH 56.0f
#define PHGAP 4.0f
#define PMAXROWS 10

typedef struct {
  char name[96];
  Item *items; int n, cap;
  int page;                       /* last page that answered; paging asks page + 1 */
  int hasNext, loading, failed, empty;
  int reqPage;                    /* the page the in-flight request asked for */
  unsigned inflightTok, reqId;
  int col;                        /* remembered column in this row */
  Tween hx;                       /* row scroll */
} Group;

static struct {
  int zone; /* 0 keyboard (kr -1: the bar's keyboard button), 2 results, 3 scope chip */
  int typing, kr, kc;
  int gi, col;                    /* focused section and cell */
  char q[48], shownQ[48];
  unsigned tok;                   /* 24-bit query generation */
  char scope[96];                 /* "" = all extensions */
  char provNames[MAXP][96]; int nprov;
  Group groups[MAXP];
  float gy[MAXP], gh[MAXP], totalH;
  Tween listY;
  Tween kfx, kfy, kfw, caretX; double caretAt; int caretSeen;
  Timer1 in; Nudge nudge; int kfShown;
  int livePending; double liveAt;
  int phone;
  char qrUrl[300]; int qrOk; double qrAt, typedAt; int seq, seqKnown;
} S;

static struct {
  int open, closing, idx, first, vis;
  Tween op, out, x;
  SGlass glass;
  FPill pill;
  Nudge nudge;
  float h, rowY;
} P;

static int pkey(int k);
static void ptick(float dt);
static void pdraw(void);
static Screen pscr = { NULL, NULL, pkey, ptick, pdraw, NULL, NULL, NULL };

static void live(void);
static void start_req(int gi, int page);
static void on_group_result(ItemList *l, int more, void *ud);

static int rows_of(void) { return (NK + SCOLS - 1) / SCOLS; }
static int key_at(int r, int c) { if (r < rows_of()) return r * SCOLS + c; return NK + (c / 2 < 2 ? c / 2 : 2); }
static void ptr_off(void) { if (topNav.active) topNav.active = 0; }
static float panel_lo(void) { return app_rtl() ? SB_W - RIGHT_X - GRID_W : RIGHT_X; }
static float panel_hi(void) { return panel_lo() + GRID_W; }

static int trimmed_query(char *out, size_t cap) {
  char q[48]; snprintf(q, sizeof q, "%s", S.q);
  char *e = q + strlen(q); while (e > q && e[-1] == ' ') *--e = 0;
  const char *p = q; while (*p == ' ') p++;
  snprintf(out, cap, "%s", p);
  return (int)strlen(out);
}
static int find_provider(const char *name) {
  for (int i = 0; i < S.nprov; i++) if (!strcmp(S.provNames[i], name)) return i;
  return -1;
}
static int gi_scope(int gi) {
  if (gi < 0 || gi >= S.nprov) return 0;
  return !S.scope[0] || !strcmp(S.groups[gi].name, S.scope);
}
static unsigned next_tok(void) {
  S.tok = (S.tok + 1) & 0xffffffu; if (!S.tok) S.tok = 1;
  return S.tok;
}
static int any_loading(void) {
  for (int i = 0; i < S.nprov; i++) if (gi_scope(i) && S.groups[i].loading) return 1;
  return 0;
}
static void reset_group_search(Group *g) {
  if (g->reqId) { net_cancel(g->reqId); g->reqId = 0; }
  free(g->items); g->items = NULL; g->n = g->cap = 0;
  g->page = 0; g->hasNext = 0; g->loading = 0; g->failed = 0; g->empty = 0;
  g->inflightTok = 0; g->reqPage = 0; g->col = 0;
  tween_set(&g->hx, 0);
}
/* refresh the engine's extension list; 1 when the set of providers changed */
static int refresh_providers(void) {
  static char names[MAXP][96];
  sb_addons_reload(); /* newly installed, enabled, disabled or removed extensions show up here */
  int n = sb_search_providers(names, MAXP);
  int changed = n != S.nprov;
  for (int i = 0; !changed && i < n; i++) if (strcmp(names[i], S.provNames[i])) changed = 1;
  if (!changed) return 0;
  next_tok();
  for (int i = 0; i < S.nprov; i++) reset_group_search(&S.groups[i]);
  memset(S.groups, 0, sizeof S.groups);
  S.nprov = n;
  for (int i = 0; i < n; i++) {
    snprintf(S.provNames[i], sizeof S.provNames[i], "%s", names[i]);
    snprintf(S.groups[i].name, sizeof S.groups[i].name, "%s", names[i]);
  }
  if (S.scope[0] && find_provider(S.scope) < 0) S.scope[0] = 0;
  S.shownQ[0] = 0;
  if (S.zone == 2 && !(gi_scope(S.gi) && S.groups[S.gi].loading)) S.zone = 0;
  S.gi = 0; S.col = 0; S.listY.from = S.listY.to = S.listY.v = 0; S.listY.on = 0;
  return 1;
}
static int cells_of(int gi) {
  if (!gi_scope(gi)) return 0;
  Group *g = &S.groups[gi];
  return g->n + ((g->loading || g->failed || g->hasNext) ? 1 : 0);
}
static int any_focusable(void) {
  for (int i = 0; i < S.nprov; i++) if (cells_of(i) > 0) return 1;
  return 0;
}
static int focus_first_group(void) {
  for (int i = 0; i < S.nprov; i++) if (cells_of(i) > 0) {
    S.zone = 2; S.gi = i; int n = cells_of(i), c = S.groups[i].col;
    if (c >= n) c = n - 1; if (c < 0) c = 0;
    S.col = c; S.groups[i].col = c; return 1;
  }
  return 0;
}
static int focus_adj_group(int dir) {
  for (int i = S.gi + dir; i >= 0 && i < S.nprov; i += dir) if (cells_of(i) > 0) {
    S.zone = 2; S.gi = i; int n = cells_of(i), c = S.groups[i].col;
    if (c >= n) c = n - 1; if (c < 0) c = 0;
    S.col = c; S.groups[i].col = c; return 1;
  }
  return 0;
}
static void after_group_change(int gi) {
  if (S.zone != 2) return;
  if (S.gi == gi) {
    int n = cells_of(gi);
    if (n <= 0) { if (!focus_first_group()) S.zone = 0; return; }
    if (S.col >= n) S.col = n - 1; if (S.col < 0) S.col = 0;
    S.groups[gi].col = S.col;
  } else if (cells_of(S.gi) <= 0) {
    if (!focus_first_group()) S.zone = 0;
  }
}
static void start_req(int gi, int page) {
  if (gi < 0 || gi >= S.nprov) return;
  Group *g = &S.groups[gi];
  if (g->loading) return;
  char q[48]; if (!trimmed_query(q, sizeof q) || !gi_scope(gi)) return;
  g->loading = 1; g->failed = 0; g->empty = 0;
  g->reqPage = page; g->inflightTok = S.tok;
  unsigned id = sb_search_query(g->name, q, page, on_group_result, (void *)(uintptr_t)((S.tok << 8) | (unsigned)gi));
  if (!id) { g->loading = 0; g->inflightTok = 0; g->reqId = 0; g->failed = 1; }
  else g->reqId = id;
}
static void live(void) {
  S.livePending = 0;
  refresh_providers();
  char q[48]; trimmed_query(q, sizeof q);
  next_tok();
  for (int i = 0; i < S.nprov; i++) reset_group_search(&S.groups[i]);
  tween_set(&S.listY, 0);
  S.gi = 0; S.col = 0; S.phone = 0;
  if (S.zone == 2) S.zone = 0;
  snprintf(S.shownQ, sizeof S.shownQ, "%s", q);
  if (!q[0]) return;
  int nreq = 0;
  for (int i = 0; i < S.nprov; i++) if (gi_scope(i)) { nreq++; start_req(i, 1); }
  fprintf(stderr, "[search] a query of %d character(s) in %d extension(s)\n", (int)strlen(q), nreq); /* (never the words typed) */
}
static void on_group_result(ItemList *l, int more, void *ud) {
  unsigned v = (unsigned)(uintptr_t)ud; unsigned t = v >> 8; int gi = (int)(v & 255);
  if (t != S.tok || gi >= S.nprov || S.groups[gi].inflightTok != t) { if (l) itemlist_free(l); return; }
  Group *g = &S.groups[gi];
  g->inflightTok = 0; g->reqId = 0; g->loading = 0;
  if (!l) {
    g->failed = 1; after_group_change(gi);
    if (S.phone && !any_loading()) S.phone = 0;
    return;
  }
  int raw = l->n;
  for (int i = 0; i < l->n; i++) {
    Item *it = &l->items[i]; if (!it->id[0] || !it->url[0]) continue;
    int dup = 0;
    for (int k = 0; k < g->n; k++) if (!strcmp(g->items[k].url, it->url)) { dup = 1; break; } /* only within this extension's own section */
    if (dup) continue;
    if (g->n == g->cap) {
      int nc = g->cap ? g->cap * 2 : 8;
      Item *np = realloc(g->items, (size_t)nc * sizeof(Item));
      if (!np) break;
      g->items = np; g->cap = nc;
    }
    g->items[g->n++] = *it;
  }
  g->page = g->reqPage;
  g->hasNext = (more == 1 && raw > 0);
  g->failed = 0;
  g->empty = g->n == 0;
  itemlist_free(l);
  after_group_change(gi);
  if (S.phone && g->n > 0 && SCR == SCR_SEARCH) {
    S.phone = 0; topNav.active = 0; focus_first_group();
  } else if (S.phone && !any_loading()) S.phone = 0;
}
static void action_group(int gi) {
  if (gi < 0 || gi >= S.nprov) return;
  Group *g = &S.groups[gi];
  if (g->loading) return;
  if (!(g->failed || g->hasNext)) return;
  start_req(gi, g->page + 1); /* a failed page is retried; the page only advances on an answer */
}

static void set_q(const char *q) { snprintf(S.q, sizeof S.q, "%.40s", q); S.liveAt = app_now() + 0.26; S.livePending = 1; }
static void type_key(int ki) {
  char q[64]; snprintf(q, sizeof q, "%s", S.q); size_t n = strlen(q);
  if (ki < NK) { if (n < 40) { q[n] = SKEYS[ki]; q[n + 1] = 0; } }
  else if (ki == NK) { if (n && q[n - 1] != ' ') { q[n] = ' '; q[n + 1] = 0; } }
  else if (ki == NK + 1) { if (n) { n--; while (n && ((unsigned char)q[n] & 0xc0) == 0x80) n--; q[n] = 0; } }
  else if (ki == NK + 2) q[0] = 0;
  set_q(q);
}

/* the QR for typing on the phone, and what arrives from it (asked only while Search is up) */
static void phone_ask(void) { if (S.qrOk) { httpd_start(); return; } S.qrAt = app_now(); S.qrOk = httpd_url("", S.qrUrl, sizeof S.qrUrl); }
static void phone_tick(void) {
  double now = app_now();
  if (!S.qrOk && now - S.qrAt >= 2.5) phone_ask();
  { static double keepAt; if (S.qrOk && now - keepAt > 20) { keepAt = now; char u[300]; if (httpd_url("", u, sizeof u) && strcmp(u, S.qrUrl)) snprintf(S.qrUrl, sizeof S.qrUrl, "%s", u); } }
  if (!S.qrOk || now - S.typedAt < 2) return; S.typedAt = now;
  char t[96]; int sq = httpd_typed(S.seqKnown ? S.seq : 0, t, sizeof t);
  if (!S.seqKnown) { S.seqKnown = 1; S.seq = sq; return; }
  if (sq > S.seq) { S.seq = sq; app_glow_kick(); snprintf(S.q, sizeof S.q, "%.40s", t); live(); S.phone = 1; }
}

/* the scope picker: a glass card with "All extensions" and every enabled extension, the current choice checked */
static int picker_rows(void) { return S.nprov + 1; }
static void picker_layout(void) {
  float titleH = text_line_height(34), subH = text_line_height(23);
  float chrome = 30 + titleH + 6 + subH + 24 + 22;
  int fit = (int)((SB_H - 120 - chrome) / (PHIH + PHGAP));
  if (fit < 3) fit = 3;
  if (fit > PMAXROWS) fit = PMAXROWS;
  P.vis = picker_rows() < fit ? picker_rows() : fit;
  P.h = chrome + P.vis * (PHIH + PHGAP) - PHGAP;
  P.rowY = 30 + titleH + 6 + subH + 24;
}
static void picker_keep_visible(void) {
  if (P.idx < P.first) P.first = P.idx;
  if (P.idx >= P.first + P.vis) P.first = P.idx - P.vis + 1;
  int maxFirst = picker_rows() - P.vis; if (maxFirst < 0) maxFirst = 0;
  if (P.first > maxFirst) P.first = maxFirst;
  if (P.first < 0) P.first = 0;
}
static void picker_close(void) {
  if (!P.open) return;
  P.open = 0; P.closing = 1; app_occluder_drop();
  if (app_overlay == &pscr) app_overlay = NULL;
  tween_set(&P.out, P.op.v);
  tween_to(&P.out, 0, 0.18f, EASE_IN_OUT);
  tween_to(&P.x, 28, 0.2f, EASE_CSS_EASEOUT);
}
static void picker_apply(int row) {
  fpill_press(&P.pill); sound_play(SND_TOGGLE);
  const char *ns = row <= 0 ? "" : S.provNames[row - 1];
  int changed = strcmp(ns, S.scope) != 0;
  snprintf(S.scope, sizeof S.scope, "%s", ns);
  picker_close();
  if (changed) live();
}
static void picker_show(void) {
  int ch = refresh_providers();
  char q[48];
  if (ch && trimmed_query(q, sizeof q) && !S.livePending) live();
  float cur = P.closing ? P.out.v : P.open ? P.op.v : 0;
  picker_layout();
  P.open = 1; P.closing = 0;
  int row = S.scope[0] ? find_provider(S.scope) + 1 : 0;
  P.idx = row < 0 || row >= picker_rows() ? 0 : row;
  P.first = 0; picker_keep_visible();
  if (cur < 0.01f) {
    tween_set(&P.op, 0); tween_set(&P.x, 28); fpill_snap(&P.pill);
    sglass_bake(&P.glass, SB_W / 2 - PHW / 2, SB_H / 2 - P.h / 2, PHW, P.h);
  } else tween_set(&P.op, cur);
  tween_to(&P.op, 1, 0.2f, EASE_CSS_EASEOUT);
  tween_to(&P.x, 0, 0.26f, EASE_CSS_EASEOUT);
  app_overlay = &pscr;
}
static void pitem_focus(int i, int b) { (void)b; if (P.idx != i) P.idx = i; }
static void pitem_act(int i, int b) { (void)b; if (!P.closing) { P.idx = i; picker_apply(i); } }
static void p_outside(int a, int b) { (void)a; (void)b; picker_close(); }
static int pkey(int k) {
  if (!P.open) return 0;
  int i0 = P.idx;
  if (k == K_DOWN) { if (P.idx + 1 < picker_rows()) P.idx++; }
  else if (k == K_UP) { if (P.idx > 0) P.idx--; }
  else if (k == K_OK) { picker_apply(P.idx); return 1; }
  else if (k == K_BACK || k == K_LEFT) { picker_close(); return 1; }
  if (P.idx == i0) nudge_start(&P.nudge, k);
  picker_keep_visible();
  return 1;
}
static void ptick(float dt) {
  if (dt > 0.034f) dt = 0.034f;
  tween_tick(&P.op, dt); tween_tick(&P.out, dt); tween_tick(&P.x, dt);
  nudge_tick(&P.nudge, dt); fpill_tick(&P.pill, dt); sglass_tick(&P.glass, dt);
  if (P.open) fpill_to(&P.pill, 0, (P.idx - P.first) * (PHIH + PHGAP), PHW - 2 * PHPX, PHIH, GLIDE_DUR);
  if (P.closing && !P.out.on) P.closing = 0;
}
static void pdraw(void) {
  float a = P.closing ? P.out.v : P.open ? P.op.v : 0;
  if (a <= 0.001f) return;
  int rtl = app_rtl();
  float cx = SB_W / 2 - PHW / 2, cy = SB_H / 2 - P.h / 2;
  if (P.open && !P.closing) { hit_act(0, 0, SB_W, SB_H, p_outside, 0, 0); hit_shield(cx, cy, PHW, P.h); }
  gfx_opacity_push(a); gfx_offset_push((rtl ? -1 : 1) * P.x.v, 0);
  gfx_shadow(cx, cy + 30, PHW, P.h, 28, 80, BLACK_A(140));
  sglass_draw(&P.glass, cx, cy, PHW, P.h, 28); gfx_ring(cx, cy, PHW, P.h, 28, 1, WHITE_A(18));
  if (P.open && !P.closing && a >= 0.999f && fabsf(P.x.v) < 0.01f && P.glass.ok && P.glass.a.v >= 0.999f) app_occluder(cx + 24, cy + 24, PHW - 48, P.h - 48);
  float W = PHW - 2 * PHPX, x0 = cx + PHPX, lx = rtl ? x0 + W : x0;
  int al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float y = cy + 30;
  text_draw(T("Search source"), lx, y, 34, 700, WHITE_A(255), 0, W, al); y += text_line_height(34) + 6;
  text_draw(T("Choose which extensions answer Search"), lx, y, 23, 400, WHITE_A(190), 0, W, al);
  gfx_offset_push(x0 + nudge_x(&P.nudge), cy + P.rowY + nudge_y(&P.nudge)); fpill_draw(&P.pill, 14, 0.97f); gfx_offset_pop();
  int mark = S.scope[0] ? find_provider(S.scope) + 1 : 0;
  for (int k = 0; k < P.vis; k++) {
    int i = P.first + k;
    if (i >= picker_rows()) break;
    int f = i == P.idx;
    float iy = cy + P.rowY + k * (PHIH + PHGAP);
    if (P.open && !P.closing) hit_add(x0, iy, W, PHIH, pitem_focus, pitem_act, i, 0);
    float ix = rtl ? x0 + W - 20 - 28 : x0 + 20;
    icon_draw(i == 0 ? "p_src" : "set_addon", ix, iy + (PHIH - 28) / 2, 28, f ? ACC_FG : WHITE_A(180));
    const char *label = i == 0 ? T("All extensions") : S.provNames[i - 1];
    text_draw(label, x0 + 64, iy + (PHIH - text_line_height(25)) / 2, 25, 600, f ? ACC_FG : WHITE_A(230), 0, W - 128, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
    if (i == mark) icon_draw("check", rtl ? x0 + 20 : x0 + W - 20 - 28, iy + (PHIH - 28) / 2, 28, f ? ACC_FG : ACC3);
  }
  gfx_offset_pop(); gfx_opacity_pop();
}

static void enter(const void *p) {
  (void)p;
  int ch = refresh_providers();
  if (ch) {
    char q[48];
    if (trimmed_query(q, sizeof q) && !S.livePending) live();
  }
  if (S.zone == 2) {
    if (!gi_scope(S.gi) || cells_of(S.gi) <= 0) { if (!focus_first_group()) S.zone = 0; }
    else { int n = cells_of(S.gi); if (S.col >= n) S.col = n - 1; if (S.col < 0) S.col = 0; S.groups[S.gi].col = S.col; }
  } else S.zone = 0;
  timer_start(&S.in, 0.42f);
  S.typedAt = app_now() - 0.8;
  phone_ask();
}
static void kbd_stop(void);
static void leave(void) { kbd_stop(); }

static const Item *focused(void) {
  if (S.zone != 2 || S.gi < 0 || S.gi >= S.nprov) return NULL;
  Group *g = &S.groups[S.gi];
  if (!gi_scope(S.gi) || S.col < 0 || S.col >= g->n) return NULL;
  return &g->items[S.col];
}

static void kbd_start(void) { S.typing = 1; S.zone = 0; S.kr = -1; S.caretAt = app_now(); SDL_StartTextInput(); fprintf(stderr, "[search] the system keyboard asked for\n"); }
static void kbd_stop(void) { if (!S.typing) return; S.typing = 0; SDL_StopTextInput(); }
static void text_in(const char *u) {
  if (!S.typing || !u) return;
  char q[64]; snprintf(q, sizeof q, "%s", S.q); size_t n = strlen(q);
  for (const char *p = u; *p && n < 40; p++) { unsigned char c = (unsigned char)*p; q[n++] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)c; }
  q[n] = 0; set_q(q);
}
void search_typed(const char *u) {
  if (!u || !*u || S.typing) return;
  if (!strcmp(u, "\b")) { type_key(NK + 1); return; }
  if (!strcmp(u, " ")) { type_key(NK); return; }
  char q[64]; snprintf(q, sizeof q, "%s", S.q); size_t n = strlen(q);
  for (const char *p = u; *p && n < 40; p++) { unsigned char c = (unsigned char)*p; q[n++] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)c; }
  q[n] = 0; set_q(q);
}
static void kbd_tap(int i, int b) { (void)i; (void)b; ptr_off(); if (!S.typing) { S.zone = 0; S.kr = -1; } }
static void chip_focus(int a, int b) { (void)a; (void)b; ptr_off(); if (S.zone != 3) S.zone = 3; }
static void chip_act(int a, int b) { (void)a; (void)b; ptr_off(); if (!P.open) picker_show(); }
static void cell_focus(int gi, int c) {
  ptr_off();
  if (gi < 0 || gi >= S.nprov) return;
  int n = cells_of(gi); if (n <= 0) return;
  if (c >= n) c = n - 1; if (c < 0) c = 0;
  S.gi = gi; S.col = c; S.groups[gi].col = c; S.zone = 2;
}
static void cell_act(int gi, int c) {
  if (gi < 0 || gi >= S.nprov) return;
  if (c >= S.groups[gi].n) {
    S.zone = 2; S.gi = gi; S.col = c; S.groups[gi].col = c;
    action_group(gi);
  }
}

static int key(int k) {
  int rows = rows_of();
  int z0 = S.zone, gi0 = S.gi, col0 = S.col, kr0 = S.kr, kc0 = S.kc;
  if (S.typing) {
    if (k == K_OK) { kbd_stop(); if (any_focusable()) focus_first_group(); return 1; }
    if (k == K_BACK) { if (S.q[0]) { type_key(NK + 1); return 1; } kbd_stop(); return 1; }
    kbd_stop();
  }
  if (S.zone == 0 && S.kr < 0) {
    if (k == K_OK) { kbd_start(); return 1; }
    if (k == K_DOWN) { S.kr = 0; return 1; }
    if (k == K_UP) { topnav_focus(); return 1; }
    if (k == K_BACK) return 0;
    nudge_start(&S.nudge, k); return 1;
  }
  if (S.zone == 0) {
    if (k == K_LEFT) { if (S.kr == rows) S.kc = S.kc >= 2 ? S.kc - 2 : 0; else S.kc = S.kc > 0 ? S.kc - 1 : 0; }
    else if (k == K_RIGHT) {
      int edge = S.kr == rows ? S.kc >= 4 : S.kc >= SCOLS - 1;
      if (edge) { if (any_focusable()) { focus_first_group(); return 1; } S.zone = 3; return 1; }
      S.kc = S.kc + (S.kr == rows ? 2 : 1) < SCOLS ? S.kc + (S.kr == rows ? 2 : 1) : SCOLS - 1;
    }
    else if (k == K_UP) { if (S.kr > 0) S.kr--; else S.kr = -1; }
    else if (k == K_DOWN) { if (S.kr < rows) S.kr++; }
    else if (k == K_OK) type_key(key_at(S.kr, S.kc));
    else if (k == K_BACK) return 0;
    if (k != K_OK && z0 == S.zone && kr0 == S.kr && kc0 == S.kc) nudge_start(&S.nudge, k);
  } else if (S.zone == 3) {
    if (k == K_OK) { picker_show(); return 1; }
    else if (k == K_DOWN) { if (focus_first_group()) return 1; nudge_start(&S.nudge, k); }
    else if (k == K_UP) { topnav_focus(); return 1; }
    else if (k == K_LEFT || k == K_BACK) { S.zone = 0; return 1; }
    else nudge_start(&S.nudge, k);
  } else {
    if (S.gi < 0 || S.gi >= S.nprov || cells_of(S.gi) <= 0) { if (!focus_first_group()) { S.zone = 0; return 1; } }
    Group *g = &S.groups[S.gi]; int cells = cells_of(S.gi);
    int moved = 0;
    if (k == K_LEFT) { if (S.col > 0) { S.col--; g->col = S.col; moved = 1; } else { S.zone = 0; return 1; } }
    else if (k == K_RIGHT) { if (S.col + 1 < cells) { S.col++; g->col = S.col; moved = 1; } }
    else if (k == K_UP) { if (focus_adj_group(-1)) return 1; S.zone = 3; return 1; }
    else if (k == K_DOWN) { if (focus_adj_group(1)) return 1; }
    else if (k == K_OK) {
      if (S.col >= g->n) { action_group(S.gi); return 1; }
      if (S.col >= 0 && S.col < g->n) { app_open_item(&g->items[S.col]); return 1; }
    }
    else if (k == K_BACK) { S.zone = 0; return 1; }
    if (!moved && z0 == S.zone && gi0 == S.gi && col0 == S.col) {
      if (k == K_LEFT || k == K_RIGHT || k == K_UP || k == K_DOWN) nudge_start(&S.nudge, k);
    }
  }
  return 1;
}

static void key_rect(int ki, float *x, float *y, float *w) {
  float kx = LEFT_X, ky = TOP_Y + 76 + 18;
  if (ki < NK) { *x = kx + (ki % SCOLS) * 92; *y = ky + (ki / SCOLS) * 74; *w = 84; }
  else { *x = kx + (ki - NK) * 184; *y = ky + rows_of() * 74; *w = 176; }
  if (app_rtl()) *x = SB_W - *x - *w;
}
static void key_focus(int ki, int b) {
  (void)b; int kr = ki < NK ? ki / SCOLS : rows_of(), kc = ki < NK ? ki % SCOLS : (ki - NK) * 2;
  ptr_off();
  if (S.zone != 0 || S.kr != kr || S.kc != kc) { S.zone = 0; S.kr = kr; S.kc = kc; }
}

static float group_header_h(void) { return (float)text_line_height(24); }
static float cell_row_h(void) { return SC_CARD_H + 12.0f + text_line_height(25) + text_line_height(18); }
static float group_height(int gi) {
  Group *g = &S.groups[gi];
  if (cells_of(gi) <= 0) return group_header_h();
  (void)g;
  return group_header_h() + 12.0f + cell_row_h();
}
static void layout_list(void) {
  float y = 0;
  for (int i = 0; i < MAXP; i++) { S.gy[i] = -1; S.gh[i] = 0; }
  if (!S.shownQ[0]) { S.totalH = 0; return; }
  for (int i = 0; i < S.nprov; i++) {
    if (!gi_scope(i)) continue;
    float h = group_height(i);
    S.gy[i] = y; S.gh[i] = h;
    y += h + GROUP_GAP;
  }
  S.totalH = y > 0 ? y - GROUP_GAP : 0;
  if (S.totalH < 0) S.totalH = 0;
}
static const char *group_status(int gi) {
  Group *g = &S.groups[gi];
  if (g->n > 0) return NULL;
  if (g->loading) return T("Searching…");
  if (g->failed) return T("Search failed");
  if (g->empty) return T("Nothing found.");
  return NULL;
}
static void hint_text(char *out, size_t cap) {
  char q[48]; trimmed_query(q, sizeof q);
  if (!q[0]) { snprintf(out, cap, "%s", T("Type to search films and series")); return; }
  if (S.nprov == 0) { snprintf(out, cap, "%s", T("Search needs an enabled extension")); return; }
  int nscope = 0, loading = 0, failed = 0, items = 0;
  for (int i = 0; i < S.nprov; i++) if (gi_scope(i)) {
    nscope++; Group *g = &S.groups[i];
    if (g->loading) loading = 1;
    if (g->failed) failed++;
    items += g->n;
  }
  if (nscope == 0) { snprintf(out, cap, "%s", T("Search needs an enabled extension")); return; }
  if (S.livePending || loading || !S.shownQ[0] || strcmp(S.shownQ, q)) { snprintf(out, cap, "%s", T("Searching…")); return; }
  if (items > 0) snprintf(out, cap, "%s", T1("Results for “{q}”", "q", S.shownQ));
  else if (failed == nscope) snprintf(out, cap, "%s", T("Search is unavailable right now. Try again in a moment"));
  else snprintf(out, cap, "%s", T1("No results for “{q}”", "q", S.shownQ));
}

static void draw_card_item(const Item *it, float x, float y, int focus) {
  int rtl = app_rtl(); int al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  char pu[512]; pu[0] = 0;
  const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  const char *src = L && L->poster && L->poster[0] ? L->poster : sb_poster_of(it, pu, sizeof pu);
  GLuint tex = src[0] ? img_get_shaped(src, (int)SC_CARD_W, (int)SC_CARD_H, SC_CARD_R, 0) : 0;
  int gone = !src[0] || (tex == 0 && img_shaped_failed(src, (int)SC_CARD_W, (int)SC_CARD_H, SC_CARD_R, 0));
  if (gone) card_standin(it, x, y, SC_CARD_W, SC_CARD_H, SC_CARD_R, 0, 0);
  else ph_picture(tex, x, y, SC_CARD_W, SC_CARD_H, SC_CARD_R, WHITE_A(255));
  const char *title = L && L->name && L->name[0] ? L->name : it->name;
  float tx = rtl ? x + SC_CARD_W - 2 : x + 2;
  text_draw(title, tx, y + SC_CARD_H + 12, 25, 600, focus ? WHITE_A(255) : WHITE_A(217), 0, SC_CARD_W - 4, al);
  if (it->source[0]) text_draw(it->source, tx, y + SC_CARD_H + 12 + text_line_height(25), 18, 500, WHITE_A(140), 0, SC_CARD_W - 4, al);
}
static void draw_action_tile(Group *g, float x, float y, int focus) {
  gfx_rrect(x, y, SC_CARD_W, SC_CARD_H, SC_CARD_R, WHITE_A(focus ? 24 : 16));
  gfx_ring(x, y, SC_CARD_W, SC_CARD_H, SC_CARD_R, 1, WHITE_A(34));
  const char *label = g->loading ? T("Searching…") : g->failed ? T("Retry") : T("Load more");
  const char *ic = g->loading ? "search_box" : g->failed ? "restart" : "p_next";
  uint32_t col = focus ? WHITE_A(255) : WHITE_A(205);
  icon_draw(ic, x + SC_CARD_W / 2 - 24, y + SC_CARD_H / 2 - 46, 48, col);
  text_draw(label, x + SC_CARD_W / 2, y + SC_CARD_H / 2 + 10, 24, 600, col, 0, SC_CARD_W - 32, ALIGN_CENTER);
}
static void draw_chip(int act) {
  int rtl = app_rtl();
  const char *label = S.scope[0] ? S.scope : T("All extensions");
  float tw = text_width(label, 22, 600, 0);
  float cw = 20 + 22 + 10 + tw + 18;
  if (cw < 150) cw = 150;
  if (cw > 400) cw = 400;
  float x = rtl ? panel_lo() : panel_hi() - cw;
  float y = TOP_Y;
  int f = act && S.zone == 3;
  float nx = f ? nudge_x(&S.nudge) : 0, ny = f ? nudge_y(&S.nudge) : 0;
  gfx_offset_push(nx, ny);
  if (f) gfx_rrect(x, y, cw, HDR_H, HDR_H / 2, ACC);
  else { gfx_rrect(x, y, cw, HDR_H, HDR_H / 2, WHITE_A(18)); gfx_ring(x, y, cw, HDR_H, HDR_H / 2, 1, WHITE_A(32)); }
  const char *ic = S.scope[0] ? "set_addon" : "p_src";
  uint32_t fg = f ? ACC_FG : WHITE_A(225);
  float ix = rtl ? x + cw - 20 - 22 : x + 20;
  icon_draw(ic, ix, y + (HDR_H - 22) / 2, 22, fg);
  float tx = rtl ? x + cw - 20 - 22 - 10 : x + 20 + 22 + 10;
  text_draw(label, tx, y + (HDR_H - text_line_height(22)) / 2, 22, 600, fg, 0, cw - 70, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  gfx_offset_pop();
  hit_add(x, y, cw, HDR_H, chip_focus, chip_act, 0, 0);
}
static void draw_results(void) {
  int rtl = app_rtl();
  float viewH = LIST_BOTTOM - LIST_TOP;
  float nx = S.zone == 2 ? nudge_x(&S.nudge) : 0, ny = S.zone == 2 ? nudge_y(&S.nudge) : 0;
  gfx_clip_push(panel_lo() - 22, LIST_TOP - 10, GRID_W + 44, viewH + 20);
  for (int gi = 0; gi < S.nprov; gi++) {
    if (!gi_scope(gi)) continue;
    float gy = S.gy[gi]; if (gy < 0) continue;
    float ghh = S.gh[gi];
    float gyy = LIST_TOP + gy + S.listY.v + ny;
    if (gyy > LIST_BOTTOM + 20 || gyy + ghh < LIST_TOP - 20) continue;
    Group *g = &S.groups[gi];
    const char *status = group_status(gi);
    float nameMax = GRID_W - 12;
    if (status) { float sw = text_width(status, 20, 500, 0); nameMax = GRID_W - sw - 20; if (nameMax < 120) nameMax = 120; }
    if (!rtl) {
      text_draw(g->name, panel_lo(), gyy, 24, 700, WHITE_A(238), 0, nameMax, ALIGN_LEFT);
      if (status) text_draw(status, panel_hi(), gyy + text_line_height(24) - text_line_height(20), 20, 500, WHITE_A(150), 0, 0, ALIGN_RIGHT);
    } else {
      text_draw(g->name, panel_hi(), gyy, 24, 700, WHITE_A(238), 0, nameMax, ALIGN_RIGHT);
      if (status) text_draw(status, panel_lo(), gyy + text_line_height(24) - text_line_height(20), 20, 500, WHITE_A(150), 0, 0, ALIGN_LEFT);
    }
    int cells = cells_of(gi);
    if (cells <= 0) continue;
    float cy = gyy + group_header_h() + 12;
    int fc = (S.zone == 2 && S.gi == gi && S.col >= 0 && S.col < cells) ? S.col : -1;
    float hp = app_hold_progress();
    for (int pass = 0; pass < 2; pass++) {
      for (int c = 0; c < cells; c++) {
        float local = c * SC_CARD_PITCH + g->hx.v;
        float x = rtl ? panel_lo() + GRID_W - SC_CARD_W - local : panel_lo() + local;
        x += nx;
        if (x + SC_CARD_W < panel_lo() - 8 || x > panel_lo() + GRID_W + 8) continue;
        int f = c == fc;
        if ((f ? 1 : 0) != pass) continue;
        unsigned long long lk = lift_key(&S.groups[gi], c);
        lift_begin(lk, f, f ? hp : 0, x, cy, SC_CARD_W, SC_CARD_H, SC_CARD_R);
        if (c < g->n) {
          draw_card_item(&g->items[c], x, cy, f);
          if (f && hp > 0) hold_trace_draw(x, cy, SC_CARD_W, SC_CARD_H, SC_CARD_R, ease_apply(EASE_IN_OUT, hp));
        } else draw_action_tile(g, x, cy, f);
        lift_end(lk, x, cy, SC_CARD_W, SC_CARD_H, SC_CARD_R);
        /* hit rects are not clipped by gfx_clip: keep pointer hits inside the visible results viewport */
        float hx0 = x, hy0 = cy, hx1 = x + SC_CARD_W, hy1 = cy + SC_CARD_H + (c < g->n ? 65.0f : 0.0f);
        float vy0 = LIST_TOP - 10, vy1 = vy0 + viewH + 20, vx0 = panel_lo() - 22, vx1 = vx0 + GRID_W + 44;
        if (hx0 < vx0) hx0 = vx0; if (hx1 > vx1) hx1 = vx1;
        if (hy0 < vy0) hy0 = vy0; if (hy1 > vy1) hy1 = vy1;
        if (hx1 > hx0 && hy1 > hy0) {
          if (c < g->n) hit_add(hx0, hy0, hx1 - hx0, hy1 - hy0, cell_focus, NULL, gi, c);
          else hit_add(hx0, hy0, hx1 - hx0, hy1 - hy0, cell_focus, cell_act, gi, c);
        }
      }
    }
  }
  gfx_clip_pop();
}

static void tick(float dt) {
  { static unsigned seen; unsigned h = httpd_hits(); if (h != seen) { if (seen && SCR == SCR_SEARCH) app_glow_kick(); seen = h; } }
  if (S.livePending && app_now() >= S.liveAt) live();
  layout_list();
  timer_tick(&S.in, dt); nudge_tick(&S.nudge, dt);
  tween_tick(&S.kfx, dt); tween_tick(&S.caretX, dt); tween_tick(&S.kfy, dt); tween_tick(&S.kfw, dt);
  tween_tick(&S.listY, dt);
  for (int i = 0; i < S.nprov; i++) if (gi_scope(i)) tween_tick(&S.groups[i].hx, dt);
  float x, y, w; key_rect(key_at(S.kr, S.kc), &x, &y, &w);
  if (!S.kfShown) { tween_set(&S.kfx, x); tween_set(&S.kfy, y); tween_set(&S.kfw, w); S.kfShown = 1; }
  else { tween_to(&S.kfx, x, 0.14f, EASE_OUT); tween_to(&S.kfy, y, 0.14f, EASE_OUT); tween_to(&S.kfw, w, 0.14f, EASE_OUT); }
  float viewH = LIST_BOTTOM - LIST_TOP;
  if (S.zone == 2 && S.gi >= 0 && S.gi < S.nprov && cells_of(S.gi) > 0 && S.gy[S.gi] >= 0) {
    float gy = S.gy[S.gi], gh = S.gh[S.gi];
    float cur = -S.listY.to;
    if (gy < cur) cur = gy;
    else if (gy + gh > cur + viewH) { cur = gy + gh - viewH; if (cur > gy) cur = gy; }
    if (cur < 0) cur = 0;
    float maxScroll = S.totalH > viewH ? S.totalH - viewH : 0;
    if (cur > maxScroll) cur = maxScroll;
    tween_to(&S.listY, -cur, 0.28f, EASE_OUT);
  }
  for (int i = 0; i < S.nprov; i++) if (gi_scope(i)) {
    Group *g = &S.groups[i]; int n = cells_of(i);
    if (n <= 0) continue;
    int c = (S.zone == 2 && S.gi == i) ? S.col : g->col;
    if (c >= n) c = n - 1; if (c < 0) c = 0;
    tween_to(&g->hx, c > 3 ? -(c - 3) * SC_CARD_PITCH : 0, 0.26f, EASE_OUT);
  }
  { static double at0; double now = app_now(); if (now - at0 >= 0.5 && S.zone == 2 && S.gi >= 0 && S.gi < S.nprov) {
      at0 = now; Group *g = &S.groups[S.gi];
      for (int c = S.col - 2; c <= S.col + 2; c++) if (c >= 0 && c < g->n) { char lu[512]; sb_logo_of(&g->items[c], lu, sizeof lu); if (lu[0]) img_prefetch_pri(lu, 520, 175); }
    } }
  phone_tick();
}

static void draw(void) {
  int rtl = app_rtl(); float ia = ease_apply(EASE_CSS_EASE, timer_x(&S.in)), iy = 22 * (1 - ia); int act = !topNav.active;
  gfx_opacity_push(S.in.on ? ia : 1); gfx_offset_push(0, S.in.on ? iy : 0);
  /* the query box */
  const float QW = 552 - 76 - 12;
  float qx = rtl ? SB_W - LEFT_X - QW : LEFT_X, qy = TOP_Y;
  gfx_rrect(qx, qy, QW, 76, 20, WHITE_A(S.typing ? 26 : 18)); gfx_ring(qx, qy, QW, 76, 20, S.typing ? 2 : 1, S.typing ? col_alpha(ACC2 | 0xff000000u, 0.85f) : WHITE_A(26));
  icon_draw("search_box", rtl ? qx + QW - 24 - 32 : qx + 24, qy + 22, 32, WHITE_A(153));
  { float bx = rtl ? SB_W - LEFT_X - 552 : LEFT_X + QW + 12; int bf = act && S.zone == 0 && S.kr < 0 && !S.typing;
    if (bf) gfx_rrect(bx, qy, 76, 76, 20, ACC); else { gfx_rrect(bx, qy, 76, 76, 20, WHITE_A(S.typing ? 30 : 18)); gfx_ring(bx, qy, 76, 76, 20, 1, WHITE_A(26)); }
    icon_draw("kbd", bx + 76 / 2 - 18, qy + 76 / 2 - 18, 36, bf ? ACC_FG : WHITE_A(S.typing ? 255 : 200)); hit_add(bx, qy, 76, 76, kbd_tap, NULL, 0, 0); }
  float tx = rtl ? qx + QW - 24 - 32 - 16 : qx + 24 + 32 + 16, th = text_line_height(32);
  float cw = 0;
  if (S.q[0]) cw = text_draw(S.q, tx, qy + (76 - th) / 2, 32, 600, WHITE_A(255), 0, QW - 120, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  else text_draw(T("Search films and series"), rtl ? tx - 14 : tx + 14, qy + (76 - th) / 2, 32, 500, WHITE_A(133), 0, QW - 120, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  { float want = S.q[0] ? cw + 4 : 0; if (S.caretX.to != want) { if (!S.caretSeen) tween_set(&S.caretX, want); else tween_to(&S.caretX, want, 0.12f, EASE_OUT); S.caretAt = app_now(); } S.caretSeen = 1;
    double since = app_now() - S.caretAt; float ca = S.typing || since < 0.6 ? 1 : 0.35f + 0.65f * (0.5f + 0.5f * cosf((float)((since - 0.6) * 6.2832 / 1.1)));
    float cx = rtl ? tx - S.caretX.v - 3 : tx + S.caretX.v; gfx_rrect(cx, qy + 20, 3, 36, 1.5f, col_alpha(ACC2 | 0xff000000u, ca)); }
  /* the keyboard: the accent block slides under the focused key */
  for (int i = 0; i < NK + 3; i++) { float x, y, w; key_rect(i, &x, &y, &w); hit_add(x, y, w, 66, key_focus, NULL, i, 0); gfx_rrect(x, y, w, 66, 14, WHITE_A(15)); }
  if (act && S.zone == 0 && S.kr >= 0 && !S.typing) { gfx_offset_push(nudge_x(&S.nudge), nudge_y(&S.nudge)); gfx_rrect(S.kfx.v, S.kfy.v, S.kfw.v, 66, 14, ACC); gfx_offset_pop(); }
  for (int i = 0; i < NK + 3; i++) { float x, y, w; key_rect(i, &x, &y, &w); int f = act && S.zone == 0 && key_at(S.kr, S.kc) == i;
    float nx = f ? nudge_x(&S.nudge) : 0, ny = f ? nudge_y(&S.nudge) : 0;
    uint32_t fg = f ? ACC_FG : WHITE_A(219);
    if (i < NK) { char s[2] = { (char)(SKEYS[i] >= 'a' ? SKEYS[i] - 32 : SKEYS[i]), 0 }; text_draw(s, x + w / 2 + nx, y + (66 - text_line_height(28)) / 2 + ny, 28, 700, fg, 0, 0, ALIGN_CENTER); }
    else if (i == NK + 2) text_draw(T("Clear"), x + w / 2 + nx, y + (66 - text_line_height(24)) / 2 + ny, 24, 700, fg, 0.4f, w - 16, ALIGN_CENTER);
    else if (i == NK) text_draw(T("Space"), x + w / 2 + nx, y + (66 - text_line_height(24)) / 2 + ny, 24, 700, fg, 0.4f, w - 16, ALIGN_CENTER);
    else icon_draw("backspace", x + w / 2 - 15 + nx, y + 18 + ny, 30, fg); }
  /* the QR for typing on the phone, under the keyboard */
  if (S.qrOk) { float qy2 = TOP_Y + 76 + 18 + (rows_of() + 1) * 74 + 30, qx2 = rtl ? SB_W - LEFT_X - 150 : LEFT_X;
    if (!qr_draw(S.qrUrl, qx2, qy2, 150, 14, 8)) gfx_rrect(qx2, qy2, 150, 150, 14, WHITE_A(20));
    const char *t1 = T("Type on your phone"), *t2 = T("Scan with your phone's camera, then type there"); float tw = 552 - 150 - 22, lh2 = 31;
    static int n2; static unsigned n2Lg; if (n2Lg != i18n_gen()) { n2Lg = i18n_gen(); n2 = text_wrap_count(t2, tw, 3, 23, 400, 0); }
    float th2 = text_line_height(24) + 6 + n2 * lh2, ty = qy2 + 75 - th2 / 2, tx2 = rtl ? qx2 - 22 : qx2 + 150 + 22;
    text_draw(t1, tx2, ty, 24, 700, WHITE_A(255), 0, tw, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
    text_draw_wrapped(t2, tx2, ty + text_line_height(24) + 6 + (lh2 - text_line_height(23)) / 2, tw, 3, 23, 400, WHITE_A(191), 0, rtl ? ALIGN_RIGHT : ALIGN_LEFT, lh2); }
  /* the right side: hint and scope chip, then the sections */
  {
    char h[220]; hint_text(h, sizeof h);
    float chipW = 150;
    { const char *label = S.scope[0] ? S.scope : T("All extensions"); float tw = text_width(label, 22, 600, 0); chipW = 20 + 22 + 10 + tw + 18; if (chipW < 150) chipW = 150; if (chipW > 400) chipW = 400; }
    float hintMax = GRID_W - chipW - 24; if (hintMax < 80) hintMax = 80;
    float hx = rtl ? panel_hi() : panel_lo();
    text_draw(h, hx, TOP_Y + (HDR_H - text_line_height(24)) / 2, 24, 600, WHITE_A(191), 0, hintMax, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
    draw_chip(act);
    if (S.shownQ[0] && S.nprov > 0) { layout_list(); draw_results(); }
  }
  gfx_offset_pop(); gfx_opacity_pop();
}
void search_dev_query(const char *q) { snprintf(S.q, sizeof S.q, "%.40s", q); S.livePending = 0; live(); }
Screen searchScreen = { enter, leave, key, tick, draw, focused, NULL, text_in };

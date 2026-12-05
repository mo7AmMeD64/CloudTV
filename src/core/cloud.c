/* The CloudStream account on the TV: sign in with the email and password made on the phone,
   keep the refresh token, and merge the favorites_backup row with the library. The row is a
   full snapshot (the phone replaces it on every change), so the merge is three-way against the
   keys last synced: a local add or remove and a remote one both survive, and a favorite whose
   extension is not on this TV passes through untouched instead of being deleted. */
#include "core/cloud.h"
#include "core/app.h"
#include "core/addons.h"
#include "core/i18n.h"
#include "core/json.h"
#include "core/net.h"
#include "core/store.h"
#include "core/stremio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SUPA "https://zrxoabfaftrywgseqxed.supabase.co"
#define SUPA_KEY "sb_publishable_M3a2A-SK7AbtDdoc8mWAjA_dKnmlUXE"
#define KEY_MAX 1200

typedef struct {
  char access[4096]; double accessUntil;
  int busy, retried; double busyAt;
  int wantSync; double wantAt;
  double lastPull;
  int manual;
  unsigned serial, epoch; /* epoch: an answer that outlived its account is dropped, never mixed */
  /* the merge kept between the pull's answer and the push */
  cJSON *remote, *snap, *tomb;
  int pendingN, appliedN; /* remote favorites this merge still has to put in the library */
} Cloud;
static Cloud cloud;
static int stale(void *ud) { return (unsigned)(uintptr_t)ud != cloud.epoch; }

const char *cloud_uid(void) { return store_get("cloudUid", ""); }
const char *cloud_email(void) { return store_get("cloudEmail", ""); }
int cloud_signed_in(void) { const char *r = store_get("cloudRefresh", NULL); return r && *r && *cloud_uid(); }
unsigned cloud_serial(void) { return cloud.serial; }

static void cstr(char *d, size_t c, const char *s) { if (!c) return; if (!s) { d[0] = 0; return; } size_t n = strlen(s); if (n >= c) n = c - 1; memmove(d, s, n); d[n] = 0; }
static void jset_str(cJSON *o, const char *k, const char *v) { cJSON_DeleteItemFromObjectCaseSensitive(o, k); cJSON_AddStringToObject(o, k, v ? v : ""); }
static void jset_bool(cJSON *o, const char *k, int v) { cJSON_DeleteItemFromObjectCaseSensitive(o, k); cJSON_AddBoolToObject(o, k, v); }
static int has(const cJSON *o, const char *k) { return cJSON_GetObjectItemCaseSensitive(o, k) != NULL; }

static int key_of(const cJSON *o, char *out, size_t cap) { /* apiName + url, the phone's favorite key */
  const char *a = js_str(o, "apiName", ""), *u = js_str(o, "url", "");
  if (!*a || !*u) { out[0] = 0; return 0; }
  snprintf(out, cap, "%s\n%s", a, u); return 1;
}
static int item_key(const cJSON *item, char *out, size_t cap) {
  const cJSON *c = js_obj(item, "_cloud"); return c ? key_of(c, out, cap) : 0;
}
static void api_hdr(char *out, size_t cap, int auth) {
  if (auth) snprintf(out, cap, "apikey: %s\nAuthorization: Bearer %s", SUPA_KEY, cloud.access);
  else snprintf(out, cap, "apikey: %s", SUPA_KEY);
}
static int local_base(char *out, size_t cap) {
  cJSON *l = sb_addons(); const cJSON *a;
  if (l) cJSON_ArrayForEach(a, l) if (sb_addon_is_local(a)) { addon_base(a, out, cap); return out[0] != 0; }
  return 0;
}
static void free_merge(void) {
  cJSON_Delete(cloud.remote); cJSON_Delete(cloud.snap); cJSON_Delete(cloud.tomb);
  cloud.remote = cloud.snap = cloud.tomb = NULL;
}
static void retry_later(int secs) {
  cloud.busy = 0; cloud.wantSync = 1; cloud.wantAt = app_now() + secs;
  if (cloud.manual) { cloud.manual = 0; toast(T("Couldn’t sync favorites"), 3000, NULL); }
  free_merge();
}

/* ---- the account -------------------------------------------------------------------------- */
static const char *auth_error(int st, const cJSON *j) {
  const char *code = js_str(j, "error_code", NULL), *msg = js_str(j, "msg", NULL);
  if (!code) code = js_str(j, "error", NULL);
  if (code && !strcmp(code, "email_not_confirmed")) return T("Confirm your email on the phone first");
  if (code && (!strcmp(code, "invalid_credentials") || !strcmp(code, "invalid_grant"))) return T("Wrong email or password");
  if (st == 429 || (code && !strcmp(code, "over_request_rate_limit"))) return T("Too many attempts. Try again in a minute");
  if (st == 0) return T("No internet connection");
  if (msg && *msg && strcmp(msg, "Invalid login credentials")) return msg;
  return T("Sign-in failed");
}
static int apply_session(cJSON *j) {
  const char *at = js_str(j, "access_token", NULL), *rt = js_str(j, "refresh_token", NULL);
  const cJSON *u = js_obj(j, "user");
  const char *uid = js_str(u, "id", NULL), *em = js_str(u, "email", NULL);
  if (!uid || !*uid) uid = cloud_uid();
  if (!at || !rt || !uid || !*uid) return 0;
  cstr(cloud.access, sizeof cloud.access, at);
  double exp = js_num(j, "expires_in", 3600);
  cloud.accessUntil = app_now() + (exp > 180 ? exp - 120 : 30);
  store_set("cloudRefresh", rt); store_set("cloudUid", uid); if (em && *em) store_set("cloudEmail", em);
  store_flush();
  return 1;
}
static void cloud_purge(void) { /* a different account: the last one's tagged favorites go first */
  cJSON *lib = lib_all(); cJSON *it = lib ? lib->child : NULL; int ch = 0;
  while (it) { cJSON *next = it->next; if (js_obj(it, "_cloud")) { cJSON_DeleteItemFromObjectCaseSensitive(lib, it->string); ch = 1; } it = next; }
  if (ch) lib_save_all();
  store_remove("cloudBase"); store_flush();
}

typedef struct { int signin; unsigned epoch; void (*cb)(int, const char *, void *); void *ud; } TokenReq;
static void resolve_local(void);
static void pull(void);
static void refresh_send(void);

static void on_login(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n; TokenReq *r = ud; cJSON *j = st == 200 ? net_json(b) : NULL;
  if (r->epoch != cloud.epoch) { net_json_free(j); free(r); return; }
  if (j && apply_session(j)) {
    const char *uid = cloud_uid(), *last = store_get("cloudLastUid", "");
    if (*last && strcmp(last, uid)) cloud_purge();
    store_set("cloudLastUid", uid); store_flush();
    cloud.lastPull = 0; cloud.wantSync = 1; cloud.wantAt = app_now();
    cloud.serial++; cloud.epoch++;
    if (r->cb) r->cb(1, NULL, r->ud);
  } else if (r->cb) r->cb(0, auth_error(st, j), r->ud);
  net_json_free(j); free(r);
}
static void on_refresh(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n; TokenReq *r = ud; cJSON *j = st == 200 ? net_json(b) : NULL;
  if (r->epoch != cloud.epoch) { net_json_free(j); free(r); return; }
  if (j && apply_session(j)) { net_json_free(j); free(r); resolve_local(); return; }
  net_json_free(j); free(r);
  if (st == 400 || st == 401 || st == 403) {
    store_remove("cloudRefresh"); store_remove("cloudUid"); store_remove("cloudEmail"); store_flush();
    cloud.access[0] = 0; cloud.busy = 0; cloud.wantSync = 0; cloud.serial++; cloud.epoch++;
    toast(T("Session expired. Sign in again."), 3000, NULL);
  } else retry_later(30);
}
static void token_send(const char *grant, const char *body, TokenReq *r) {
  char url[256], hdr[256]; snprintf(url, sizeof url, SUPA "/auth/v1/token?grant_type=%s", grant);
  snprintf(hdr, sizeof hdr, "apikey: %s", SUPA_KEY);
  net_post_hdr_t(url, body, "application/json", hdr, 20000, r->signin ? on_login : on_refresh, r);
}
void cloud_sign_in(const char *email, const char *password, void (*cb)(int, const char *, void *), void *ud) {
  cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "email", email); cJSON_AddStringToObject(o, "password", password);
  char *body = cJSON_PrintUnformatted(o); cJSON_Delete(o);
  TokenReq *r = calloc(1, sizeof *r); r->signin = 1; r->epoch = cloud.epoch; r->cb = cb; r->ud = ud;
  token_send("password", body, r); free(body);
}
void cloud_sign_out(void) {
  if (cloud.access[0]) { char hdr[4300]; api_hdr(hdr, sizeof hdr, 1); net_post_hdr_t(SUPA "/auth/v1/logout", "", NULL, hdr, 15000, NULL, NULL); }
  store_remove("cloudRefresh"); store_remove("cloudUid"); store_remove("cloudEmail"); store_flush();
  cloud.access[0] = 0; cloud.accessUntil = 0; cloud.busy = 0; cloud.wantSync = 0; cloud.manual = 0;
  free_merge(); cloud.serial++; cloud.epoch++;
}
static void refresh_send(void) {
  const char *rt = store_get("cloudRefresh", NULL);
  if (!rt || !*rt) { retry_later(30); return; }
  cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "refresh_token", rt);
  char *body = cJSON_PrintUnformatted(o); cJSON_Delete(o);
  TokenReq *r = calloc(1, sizeof *r); r->epoch = cloud.epoch;
  token_send("refresh_token", body, r); free(body);
}

/* ---- local engine ids -> apiName/url ------------------------------------------------------ */
static void on_local_ids(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n; if (stale(ud)) return; cJSON *j = st == 200 ? net_json(b) : NULL;
  const cJSON *arr = js_arr(j, "ids"); int ch = 0;
  if (arr) { const cJSON *r; cJSON *lib = lib_all();
    cJSON_ArrayForEach(r, arr) { const char *id = js_str(r, "id", NULL), *an = js_str(r, "apiName", ""), *u = js_str(r, "url", "");
      if (!id || !*an || !*u) continue;
      cJSON *it = cJSON_GetObjectItemCaseSensitive(lib, id);
      if (!it || js_bool(it, "removed", 1)) continue;
      cJSON *c = cJSON_CreateObject(); cJSON_AddStringToObject(c, "apiName", an); cJSON_AddStringToObject(c, "url", u);
      cJSON_AddStringToObject(c, "src", "local"); cJSON_AddStringToObject(c, "uid", cloud_uid());
      cJSON_DeleteItemFromObjectCaseSensitive(it, "_cloud"); cJSON_AddItemToObject(it, "_cloud", c); ch = 1; } }
  if (ch) lib_save_all();
  net_json_free(j); pull();
}
static void resolve_local(void) {
  cJSON *lib = lib_all(), *ids = cJSON_CreateArray(); int n = 0;
  const cJSON *it; cJSON_ArrayForEach(it, lib) {
    if (js_bool(it, "removed", 1) || js_bool(it, "temp", 0)) continue; /* (temp: a watched title, not a favorite) */
    const char *id = js_str(it, "_id", "");
    if (strncmp(id, "cs-", 3) || js_obj(it, "_cloud")) continue;
    cJSON_AddItemToArray(ids, cJSON_CreateString(id)); if (++n >= 300) break;
  }
  char base[600];
  if (!n || !local_base(base, sizeof base)) { cJSON_Delete(ids); pull(); return; }
  cJSON *o = cJSON_CreateObject(); cJSON_AddItemToObject(o, "ids", ids);
  char *body = cJSON_PrintUnformatted(o); cJSON_Delete(o);
  char url[700]; snprintf(url, sizeof url, "%s/resolve.json", base);
  net_post_hdr_t(url, body, "application/json", NULL, 60000, on_local_ids, (void *)(uintptr_t)cloud.epoch); free(body);
}

/* ---- the merge ---------------------------------------------------------------------------- */
static void add_conv(cJSON *snap, const cJSON *lf) {
  const cJSON *c = js_obj(lf, "_cloud");
  cJSON *o = cJSON_CreateObject();
  cJSON_AddStringToObject(o, "apiName", js_str(c, "apiName", "")); cJSON_AddStringToObject(o, "url", js_str(c, "url", ""));
  cJSON_AddStringToObject(o, "name", js_str(lf, "name", ""));
  const char *poster = js_str(lf, "poster", ""); if (*poster) cJSON_AddStringToObject(o, "posterUrl", poster);
  double at = sb_time_ms(cJSON_GetObjectItemCaseSensitive(lf, "_ctime"));
  if (!at) at = sb_time_ms(cJSON_GetObjectItemCaseSensitive(lf, "_mtime"));
  if (at > 0) cJSON_AddNumberToObject(o, "addedAt", at);
  cJSON_AddItemToArray(snap, o);
}
static void mark_removed(const cJSON *lf) { /* the phone removed it: the TV's copy goes too */
  cJSON *real = lib_get(js_str(lf, "_id", ""));
  if (!real) return;
  jset_bool(real, "removed", 1);
  cJSON_DeleteItemFromObjectCaseSensitive(real, "_cloud");
  lib_save_all();
}
static void after_merge(void);
static void on_resolve(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n; if (stale(ud)) return; cJSON *j = st == 200 ? net_json(b) : NULL;
  const cJSON *arr = js_arr(j, "items"); int ch = 0;
  if (arr) { const cJSON *r;
    cJSON_ArrayForEach(r, arr) {
      const cJSON *i = cJSON_GetObjectItemCaseSensitive(r, "i");
      const cJSON *rf = i ? cJSON_GetArrayItem(cloud.remote, i->valueint) : NULL;
      const char *id = js_str(r, "id", NULL), *ty = js_str(r, "type", "movie");
      if (!id || !rf) continue;
      cJSON *l = lib_get(id);
      if (!l) { Item it; memset(&it, 0, sizeof it); cstr(it.id, sizeof it.id, id); cstr(it.type, sizeof it.type, ty); cstr(it.name, sizeof it.name, js_str(rf, "name", ""));
        cstr(it.poster, sizeof it.poster, js_str(rf, "posterUrl", "")); l = lib_new_item(&it); }
      jset_bool(l, "removed", 0); jset_bool(l, "temp", 0);
      if (!js_str(l, "name", "")[0]) jset_str(l, "name", js_str(rf, "name", ""));
      jset_str(l, "type", *ty ? ty : "movie");
      const char *poster = js_str(rf, "posterUrl", "");
      if (*poster && !js_str(l, "poster", "")[0]) { jset_str(l, "poster", poster); jset_str(l, "posterShape", "poster"); }
      cJSON *c = cJSON_CreateObject(); cJSON_AddStringToObject(c, "apiName", js_str(rf, "apiName", "")); cJSON_AddStringToObject(c, "url", js_str(rf, "url", ""));
      cJSON_AddStringToObject(c, "src", "pull"); cJSON_AddStringToObject(c, "uid", cloud_uid());
      cJSON_DeleteItemFromObjectCaseSensitive(l, "_cloud"); cJSON_AddItemToObject(l, "_cloud", c); ch = 1;
      cloud.appliedN++;
    } }
  if (ch) lib_save_all();
  net_json_free(j);
  /* An extension that is down leaves its favorites unresolved: keep them pending instead of calling the merge
     done, or they would be recorded as synced and never tried again. */
  if (cloud.appliedN < cloud.pendingN) { retry_later(10); return; }
  after_merge();
}
static void resolve_remote(cJSON *pending) {
  char base[600];
  if (!local_base(base, sizeof base)) { cJSON_Delete(pending); retry_later(60); return; } /* the engine is still starting: nothing is lost, and no Supabase pull every few seconds */
  cJSON *items = cJSON_CreateArray(), *p;
  cJSON_ArrayForEach(p, pending) {
    const cJSON *rf = cJSON_GetArrayItem(cloud.remote, p->valueint); if (!rf) continue;
    cJSON *o = cJSON_CreateObject(); cJSON_AddNumberToObject(o, "i", p->valueint);
    cJSON_AddStringToObject(o, "apiName", js_str(rf, "apiName", "")); cJSON_AddStringToObject(o, "url", js_str(rf, "url", ""));
    cJSON_AddStringToObject(o, "name", js_str(rf, "name", ""));
    cJSON_AddItemToArray(items, o);
  }
  cJSON_Delete(pending);
  if (!cJSON_GetArraySize(items)) { cJSON_Delete(items); cloud.pendingN = cloud.appliedN = 0; after_merge(); return; }
  cJSON *o = cJSON_CreateObject(); cJSON_AddItemToObject(o, "items", items);
  char *body = cJSON_PrintUnformatted(o); cJSON_Delete(o);
  char url[700]; snprintf(url, sizeof url, "%s/resolve.json", base);
  net_post_hdr_t(url, body, "application/json", NULL, 90000, on_resolve, (void *)(uintptr_t)cloud.epoch); free(body);
}
static void merge(cJSON *remote) {
  cJSON *lib = lib_all(), *localFav = cJSON_CreateObject(), *tomb = cJSON_CreateObject();
  char k[KEY_MAX]; const cJSON *it;
  cJSON_ArrayForEach(it, lib) {
    if (!item_key(it, k, sizeof k)) continue;
    const cJSON *c = js_obj(it, "_cloud");
    if (c && strcmp(js_str(c, "uid", ""), cloud_uid())) continue; /* another account's tag: never merged into this one */
    if (js_bool(it, "removed", 1)) cJSON_AddItemToObject(tomb, k, cJSON_CreateTrue());
    else cJSON_AddItemToObject(localFav, k, cJSON_Duplicate(it, 1));
  }
  cJSON *base = store_node("cloudBase"), *baseMap = cJSON_CreateObject(), *remoteMap = cJSON_CreateObject();
  if (cJSON_IsArray(base)) { const cJSON *b; cJSON_ArrayForEach(b, base) if (cJSON_IsString(b)) cJSON_AddItemToObject(baseMap, b->valuestring, cJSON_CreateTrue()); }
  cJSON_ArrayForEach(it, remote) if (key_of(it, k, sizeof k)) cJSON_AddItemToObject(remoteMap, k, cJSON_CreateTrue());

  cJSON *snap = cJSON_CreateArray(), *pending = cJSON_CreateArray(); int ri = 0;
  cJSON_ArrayForEach(it, remote) {
    if (!key_of(it, k, sizeof k)) cJSON_AddItemToArray(snap, cJSON_Duplicate(it, 1)); /* not a favorite this app made: kept as it is */
    else if (!has(tomb, k)) {
      const cJSON *lf = cJSON_GetObjectItemCaseSensitive(localFav, k);
      if (lf) add_conv(snap, lf);
      else { cJSON_AddItemToArray(snap, cJSON_Duplicate(it, 1)); cJSON_AddItemToArray(pending, cJSON_CreateNumber(ri)); } /* (not here: the library was cleared, or its extension is missing) */
    }
    ri++;
  }
  cJSON *lf; cJSON_ArrayForEach(lf, localFav) {
    if (has(remoteMap, lf->string)) continue;
    if (has(baseMap, lf->string)) { mark_removed(lf); continue; } /* the phone removed it */
    add_conv(snap, lf); /* added here */
  }
  cJSON_Delete(localFav); cJSON_Delete(baseMap); cJSON_Delete(remoteMap);
  cloud.remote = remote; cloud.snap = snap; cloud.tomb = tomb;
  cloud.pendingN = cJSON_GetArraySize(pending); cloud.appliedN = 0;
  if (cloud.pendingN) resolve_remote(pending); else { cJSON_Delete(pending); after_merge(); }
}
static void on_pull(int st, const unsigned char *b, size_t n, void *ud) {
  (void)n; if (stale(ud)) return;
  if ((st == 401 || st == 403) && !cloud.retried) { cloud.retried = 1; cloud.access[0] = 0; refresh_send(); return; }
  cJSON *j = st == 200 ? net_json(b) : NULL;
  if (!j || !cJSON_IsArray(j)) { net_json_free(j); retry_later(st == 0 ? 30 : 60); return; }
  const cJSON *row = cJSON_GetArrayItem(j, 0), *fav = js_arr(row, "favorites");
  cJSON *remote = fav ? cJSON_Duplicate(fav, 1) : cJSON_CreateArray();
  net_json_free(j); merge(remote);
}
static void pull(void) {
  char url[512], hdr[4400]; snprintf(url, sizeof url, SUPA "/rest/v1/favorites_backup?select=favorites,updated_at&user_id=eq.%s", cloud_uid());
  api_hdr(hdr, sizeof hdr, 1); net_get_hdr(url, hdr, on_pull, (void *)(uintptr_t)cloud.epoch);
}

/* ---- push --------------------------------------------------------------------------------- */
static int keys_differ(cJSON *a, cJSON *b) {
  cJSON *am = cJSON_CreateObject(), *bm = cJSON_CreateObject(); char k[KEY_MAX]; const cJSON *o;
  cJSON_ArrayForEach(o, a) if (key_of(o, k, sizeof k)) cJSON_AddItemToObject(am, k, cJSON_CreateTrue());
  cJSON_ArrayForEach(o, b) if (key_of(o, k, sizeof k)) cJSON_AddItemToObject(bm, k, cJSON_CreateTrue());
  int diff = cJSON_GetArraySize(am) != cJSON_GetArraySize(bm);
  if (!diff) { cJSON_ArrayForEach(o, am) if (!has(bm, o->string)) { diff = 1; break; } }
  cJSON_Delete(am); cJSON_Delete(bm); return diff;
}
static void finish(int ok) {
  if (ok) {
    cJSON *base = cJSON_CreateArray(); const cJSON *o; char k[KEY_MAX];
    cJSON_ArrayForEach(o, cloud.snap) if (key_of(o, k, sizeof k)) cJSON_AddItemToArray(base, cJSON_CreateString(k));
    store_set_node("cloudBase", base);
    cJSON *lib = lib_all(); int ch = 0; const cJSON *it;
    cJSON_ArrayForEach(it, lib) {
      if (!item_key(it, k, sizeof k) || !has(cloud.tomb, k) || !js_bool(it, "removed", 1)) continue;
      cJSON_DeleteItemFromObjectCaseSensitive((cJSON *)it, "_cloud"); ch = 1;
    }
    if (ch) lib_save_all();
    store_flush(); cloud.lastPull = app_now(); cloud.serial++;
    if (cloud.manual) { toast(T("Favorites synced"), 2000, NULL); cloud.manual = 0; }
  }
  cloud.busy = 0; free_merge();
}
static void on_push(int st, const unsigned char *b, size_t n, void *ud) {
  (void)b; (void)n; if (stale(ud)) return;
  if ((st == 401 || st == 403) && !cloud.retried) { cloud.retried = 1; cloud.access[0] = 0; free_merge(); refresh_send(); return; }
  if (st >= 200 && st < 300) { finish(1); return; }
  retry_later(30);
}
static void push(void) {
  cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "user_id", cloud_uid());
  cJSON_AddItemToObject(o, "favorites", cJSON_Duplicate(cloud.snap, 1));
  char *body = cJSON_PrintUnformatted(o); cJSON_Delete(o);
  char hdr[4400]; api_hdr(hdr, sizeof hdr, 1); size_t L = strlen(hdr);
  snprintf(hdr + L, sizeof hdr - L, "\nPrefer: resolution=merge-duplicates,return=minimal");
  net_post_hdr_t(SUPA "/rest/v1/favorites_backup?on_conflict=user_id", body, "application/json", hdr, 30000, on_push, (void *)(uintptr_t)cloud.epoch); free(body);
}
static void after_merge(void) { if (keys_differ(cloud.snap, cloud.remote)) push(); else finish(1); }

/* ---- start / timing ----------------------------------------------------------------------- */
static void sync_start(void) {
  if (cloud.busy || !cloud_signed_in()) return;
  if (sb_lib_syncing()) { cloud.wantSync = 1; cloud.wantAt = app_now() + 2; return; } /* one library writer at a time */
  cloud.busy = 1; cloud.busyAt = app_now(); cloud.retried = 0;
  if (cloud.access[0] && app_now() < cloud.accessUntil) resolve_local(); else refresh_send();
}
void cloud_init(void) { cloud.wantSync = cloud_signed_in(); cloud.wantAt = app_now() + 2.5; }
void cloud_on_resume(void) { if (cloud_signed_in()) { cloud.lastPull = 0; cloud.wantSync = 1; cloud.wantAt = app_now() + 1; } }
void cloud_touch(void) { if (cloud_signed_in()) { cloud.wantSync = 1; cloud.wantAt = app_now() + 4; } }
void cloud_sync_now(void) { if (cloud_signed_in()) { cloud.manual = 1; cloud.wantSync = 1; cloud.wantAt = app_now(); } }
void cloud_tick(void) {
  double now = app_now();
  if (cloud.busy && now - cloud.busyAt > 240) { cloud.busy = 0; cloud.wantSync = 1; cloud.wantAt = now + 15; free_merge(); } /* (the resolve may take 90 s, the push 30) */
  if (!cloud_signed_in() || cloud.busy) return;
  if (cloud.wantSync && now >= cloud.wantAt) { cloud.wantSync = 0; sync_start(); return; }
  if (now - cloud.lastPull >= 300 && app_idle() > 20) { cloud.lastPull = now; sync_start(); }
}

# AGENTS.md — CloudTV

Instructions for any AI coding agent working on this repository. Read this file first,
then the code you are about to change.

---

## 1. What this project is

**CloudTV** is an Android TV video app: a fork of [Stremio Origin](https://github.com/stremio-origin/androidtv)
(the native C app: SDL2 + OpenGL ES, custom UI/player, GPL-3.0) with a vendored
[CloudStream](https://github.com/recloudstream/cloudstream) KMP engine and a local Stremio addon
bridge bolted on so `.cs3` CloudStream extensions work inside the same C UI.

- **App name / label:** `CloudTV`
- **Package / applicationId:** `com.mo7ammed64.cloudtv`
- **Java namespace (internal, keep it):** `app.stremioorigin.tv` (Java sources still live under
  `androidtv/app/src/main/java/app/stremioorigin/tv/`, and `src/platform/androidtv/atv.h` has
  `ATV_PKG "app/stremioorigin/tv"` — keep the two in step)
- **Repo (fork):** `https://github.com/mo7AmMeD64/CloudTV.git` — git remote `cloudtv`
- **Upstream (read-only reference):** `https://github.com/stremio-origin/androidtv.git` — remote `origin`.
  Never push there and never merge upstream wholesale; the fork has diverged heavily.
- **License:** GPL-3.0. Keep attribution to Stremio Origin, CloudStream and the other credits in
  `README.md` and `third_party/licenses/`.
- **Current release:** `1.3.1` — commit `60c2130`, tag `v1.3.1`, CI run `51577137319` (success),
  asset `cloudtv-androidtv-1.3.1.apk`, release:
  `https://github.com/mo7AmMeD64/CloudTV/releases/tag/v1.3.1`

Related local folders (outside the repo, do not edit unless asked):

- `/mnt/sdcard/All/c3_tv/androidtv_newFeatures/` — newer upstream snapshot, useful as reference
  when cherry-picking upstream ideas (e.g. the 1.2.2 Unfold geometry came from there).
- `/mnt/sdcard/All/c3_tv/cloudSTREAM3-main/` — KodaStream/CloudStream source that `:engine:library` came from.
- `/mnt/sdcard/All/c3_tv/Plan.md` — original Arabic build plan. Historical; where it disagrees with
  the code or this file, the code wins.

---

## 2. Ground rules

1. **Only implement what was explicitly approved.** The owner approves features one by one
   (upstream parity, new screens, etc.). Do not pull extra upstream changes, refactors, or
   "while I'm here" features into a scoped fix release. In particular, the other upstream
   Unfold/Home parity items (glass, hero words, dynamic accent, poster edge melt, etc.) were
   explicitly **not** in scope for 1.2.2.
2. **Preserve existing behaviour unless the task says otherwise:** architecture, UI, navigation,
   auth, database/store keys, favorites, CloudStream engine, Stremio login, app id, label,
   signing key, ABIs. The 1.2.1 release kept Classic/Cinema Unfold etc. byte-for-byte stable.
3. **Do not use adb typing/key injection on the owner's devices.** No automated input injection.
   Device checks are manual by the owner, or via normal screenshots.
4. **No local Android build exists in this workspace by default** (see §4): verify through
   GitHub Actions and static checks, and say plainly what is still unverified on a real TV.
5. Keep the user's native language in mind: the owner writes in English/Arabic; UI supports 28
   languages including Arabic RTL.

---

## 3. Repository map

```
pkg/appinfo.json              version (single source of truth), id, title, icons
assets/                       icons*.json, i18n/*.json, guide/, fonts/, sounds/, whatsnew.json
src/main.c                    window/GL frame loop, startup, screen registration
src/core/                      app state, store, stremio API, CloudStream account sync, addons,
                              updates, HTTP, cast, player helpers, live, torrents, etc.
src/ui/                        gfx, text (FreeType/HarfBuzz/FriBidi), img, icon, glass, widgets...
src/screens/                   board.c (Home/Discover/Library), player.c, detail.c, settings.c,
                              homeedit.c (Home Studio), pstudio.c (Player Studio), welcome.c,
                              login.c, livehub.c, search.c, lib.c...
src/platform/androidtv/        JNI glue (atv.h, plat_atv.c, video_atv.c, homerows_atv.c)
androidtv/app/                 Gradle app module (Gradle 9.4.1, AGP, compileSdk 37, minSdk 23,
                              targetSdk 36), MainActivity (SDL), VideoPlane (Media3), HomeRows,
                              ApkProvider, UpdatedReceiver, StartReport, CardActivity
androidtv/engine/              Kotlin engine module: EngineBridge, LocalAddonServer (NanoHTTPD),
                              ExtensionsActivity, CatalogService/MetaService/StreamService,
                              HomeCatalogs, IdStore; :engine:library = vendored CloudStream KMP
androidtv/engine/library/      CloudStream library (namespace com.lagradost.api) — avoid changes
tools/                         build.sh (native), androidtv/apk.sh, build-deps.sh, optional libs
tests/*/run.sh                 standalone C test programs (not a full UI test suite)
.github/workflows/androidtv.yml  tag-triggered APK build + GitHub release
docs/                          install.md, compatibility.md
```

### How it fits together

- **C app:** `src/main.c` registers screens (`Screen` struct in `src/core/app.h`: enter/leave/key/
  tick/draw/focused/open/origin/out) and runs the SDL loop. Android TV launches straight to Home
  because `sb_local_mode()` returns 1 on `SB_ANDROIDTV` (no Stremio sign-in required to start).
- **Store:** `src/core/store.c` keeps one JSON document at `<files>/data/state.json` (all settings,
  library, auth, caches). `store_preview(key, val)` overlays a temporary value read by
  `store_get()` without saving — used by Home Studio and Player Studio; `store_kept()` always reads
  the saved value.
- **Engine:** `EngineBridge.start()` runs `LocalAddonServer` on `127.0.0.1:18477` (random session
  token persisted in `cloudtv_engine` SharedPreferences; falls back to an ephemeral port) and writes
  `<files>/data/cloudtv_addon.json` (`transportUrl` + generated addon manifest). Loading/enabling
  `.cs3` extensions happens through CloudStream's `PluginManager`; catalog/meta/stream requests are
  routed to loaded providers. `src/core/stremio.c` merges this loopback addon into the app's addon
  list as a local, non-synced addon when the file is present.
- **Extensions UI:** Settings > Addons > CloudStream extensions opens the Java/Kotlin
  `ExtensionsActivity` (install from file / installed list / add repository / update all /
  remove). Home source picker uses `EngineBridge.homeSources()` / `setHomeSource()` via
  `MainActivity.homeSources()` / `setHomeSource()`.
- **Player:** VideoPlane + Media3/ExoPlayer on the Java side; C side is `src/screens/player.c`.
- **Updates (Android TV):** `src/core/update.c` queries
  `https://api.github.com/repos/mo7AmMeD64/CloudTV/releases?per_page=8` and picks the newest
  non-draft/non-prerelease asset matching `cloudtv-androidtv-<x.y.z>.apk` with a `sha256:` digest.
  `MainActivity.updateStart()` downloads, checks SHA-256, and opens the system installer through
  `ApkProvider`; `UpdatedReceiver` reopens the app. Settings > About shows version/update/What's new/
  Share logs. `SB_UPD_GH` / `SB_UPD_MAN` env overrides work only in debug or `SB_DEVHOOKS=1` builds.
- **What's New:** `src/screens/welcome.c` loads `assets/whatsnew.json`
  (`{"version","items":[{"icon","title","text"}],"note"?}`; up to 8 items, older string-only items
  also accepted). The page shows once per version, keyed by the store value `whatsNewSeen`; the
  version must match the app version for a new release to show it. Unknown/absent icons fall back
  to `g_spark`; icon names come from `assets/icons*.json`.
- **Sequential launch / first run:** `welcome.c` runs the tour on first launch and the What's New
  page for a new version once Home is idle.

### Home layouts (1.2.1) and Unfold (1.2.2)

- `src/screens/board.c` is the engine for Home, Discover and Library. Home layout is store key
  `homeStyle`: `0` Classic, `1` Cinema, `3` Unfold (`2` is read as Classic). Size is store key
  `homeScale`: 40–130 (Classic caps at 100; Discover/Library always use Classic sizing).
- Home Studio (`src/screens/homeedit.c`, settings row `__homeedit`) is an overlay over live Home and
  edits those same store keys. It previews accent, trailers, trailer volume, spoilers, clock,
  screensaver, Home layout and Home size via `store_preview`. Player Studio (`src/screens/pstudio.c`)
  does the same for player settings over a film still / paused film.
- **1.2.2 Unfold fixes (approved scope; keep these exact semantics unless asked):**
  - Per-row `Tween ufc` moves the unit's column independently of `uk` (row-open state). `uk.v`
    is still the open amount 0..1.
  - `uf_slots(r) = (SB_W - 96 - UF_UW*k) / (((r->wide ? UF_NW : UF_SW) + 20) * k)` — upstream's
    art-width slot rule, deliberately not the 166 px card step. `slide_row` scrolls the row only
    when the unit passes a slot edge; `lo = sm > 0` clamp keeps one card before the unit in view.
  - `uf_carry_col` / `uf_carry` carry the nearest column across rows on Up/Down and Home's
    Back-to-top (logic ported from upstream; wired before `b->rowIdx` changes; guards
    `b->kind == 0` and `home_style() == LY_UNFOLD`).
  - Unit grows out of the focused card's rect (`cw/ch` → `UF_UW/UF_UH` via `ufu`) instead of a
    fixed panel crossfade; card/unit opacity crossfade stays; words fade in with
    `textA = clamp((u-0.68)/0.27)`.
  - Poster-only fallback (when `!it->background[0] || sb_is_imdb(it->id)`): blurred poster fill
    (`img_get_shaped(..., 0, 11)`) plus the whole poster at the leading edge
    (`img_get_shaped(..., CARD_R*hk, 0)`), staying while wide art loads/fades.
  - Unit art is requested at fixed sizes scaled by `home_k()` (`UF_AW×UF_SH`, `UF_BW×UF_BH`,
    `UF_SW×UF_SH`), **never** the animated rect. `img_get_shaped` keys by exact `w×h`, so animated
    sizes would decode a new texture every frame.
  - Poster textures already have rounded corners baked by `img_get_shaped`; draw them with radius
    `0`.
  - `slide_row` uses `0.18f` / `EASE_ROW` for `off` and `ufc`; pointer focus snaps `ufc`.
  - `ufc` position override applies only while `fabsf(r->ufc.v - r->col) > 0.01f`; at rest the
    card's own place (including `move_x`) is used, preserving the Continue Watching reorder glide.
  - `board_tick` snaps `ufc` to `col` only while `uk.v < 0.02`, so a newly opened row shows its
    unit at the carried column without gliding from stale state.
  - Live round rows keep `off = col*step` and snap `ufc`.
  - Known visible trade-off: the unit updates to the destination title as it glides (upstream's
    per-card handoff/poster melt is not ported).

### Important constants (board.c)

`SB_W 1920`, `SB_H 1080`; Unfold: `UF_PW/PH 150/225`, `UF_WW/WH 300/169`, `UF_RD 120`,
`UF_UW/UH 1180/360`, `UF_AW 640`, `UF_SW/SH 240/360`, `UF_NW 480`, `UF_BW/BH 320/180`,
`UF_GAP 16`, `UF_TOP 138`, `CARD_R 14`. At 100% size `uf_slots` gives 2 poster slots / 1 wide
slot; at 130% poster slots = 0 (row scrolls every move).

---

## 4. Build and verification

### Local workspace reality (checked 2026-12-16)

- No `~/origin-build`, no `ANDROID_HOME`, no zig, no SDL2 dev headers. **A full local APK build is
  not possible here.** CI (GitHub Actions, `gh` CLI authenticated) builds the APK.
- Signing material exists at `/storage/emulated/0/Download/cloud3-signing/cloud3-release.jks`
  (alias `cloud3`, credentials in `credentials.txt` there) — never commit it or print its secrets.
  CI stores the same key in the repository secrets `ANDROID_KEYSTORE_BASE64`,
  `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS`, `ANDROID_KEY_PASSWORD`.
- `adb` may show a phone emulator (`emulator-5554`) or nothing; there is no usable Android TV
  device attached. `192.168.0.37:5555` was unreachable. Do not assume a device is available.

### What can be run locally

- Standalone pure-C tests with plain `cc` (e.g. `bash tests/audorig/run.sh`,
  `bash tests/supcard/run.sh`); several others need the Mac build/fixtures/toolchain
  (`tests/best/run.sh <web app dir>`, `tests/dts/run.sh <file.mkv>`, etc. — read the header of
  each script).
- `git`, `python3`, `jq`-like JSON validation via `python3 -m json.tool`, `aapt`/`apksigner` for
  inspecting a downloaded APK (`apksigner` and `aapt` are on PATH).

### Full local Android build (when a machine has the private build folder)

Configured via `ORIGIN_BUILD` (default `$HOME/origin-build`), containing Android SDK/NDK
`27.2.12479018`, platform `android-37.0`, build-tools `37.0.0`, CMake `3.22.1`, ninja, and sources
for SDL2 2.30.12, mbedTLS 3.6.2, curl 8.11.1. Order:

```bash
export NDK="$ANDROID_HOME/ndk/27.2.12479018"
export ORIGIN_BUILD="$HOME/origin-build"
export PATH="$ANDROID_HOME/cmake/3.22.1/bin:$PATH"
tools/androidtv/build-deps.sh arm64-v8a
tools/androidtv/build-deps.sh armeabi-v7a
tools/build.sh atv-arm64
tools/build.sh atv-armv7
tools/androidtv/apk.sh release    # -> dist/publish/cloudtv-androidtv-<version>.apk
```

`apk.sh` requires both ABIs' `libmain.so` to be fresh, checks identical library sets in
`arm64-v8a` and `armeabi-v7a`, rejects other ABIs, and verifies every shared library has no
undefined symbols missing from Android 6 (API 23). Optional libs (`libsbengine.so` torrents,
`libsbdts.so` Dolby Vision/audio converter, `libsbprev.so` seek previews) are built by
`tools/build-engine.sh`, `tools/build-ffmpeg.sh`, `tools/androidtv/build-prev.sh`. **CI does not
build these three**, so the current published APK contains only `libSDL2.so`, `libcurl.so`,
`libmain.so` plus Java/Media3 libs (`libconscrypt_jni.so`, `libffmpegJNI.so`). Do not assume
torrents/DV conversion/seek previews are present in the release APK.

Mac preview (needs SDL2/mac deps in `~/origin-build`, unavailable here): `tools/build.sh mac`.
`tools/package.sh` and `tools/release.sh` are legacy webOS packaging/release helpers, not the
Android TV release path.

### CI and release procedure

Workflow: `.github/workflows/androidtv.yml` — triggers on pushed tags `v*` and `workflow_dispatch`.
Steps: SDK packages → decode keystore secrets → `build-deps.sh` for both ABIs → `tools/build.sh
atv-arm64` + `atv-armv7` → `apk.sh release` + `apksigner verify` → upload artifact
`cloudtv-androidtv` → `softprops/action-gh-release@v2` creates the GitHub release with
auto-generated notes and the asset `cloudtv-androidtv-<version>.apk`. Concurrency group
`cloudtv-${{ github.ref }}` cancels in-progress runs for the same ref — beware retagging while a
run for that tag is still building.

Release checklist:

1. Implement only the approved change set; update docs if needed.
2. Bump `pkg/appinfo.json` `"version"` (semver `x.y.z`). Android `versionCode` is derived as
   `x*10000 + y*100 + z` (so `1.2.2` → `10202`), and the same version is used by the updater and
   runtime `update_current()`.
3. Update `assets/whatsnew.json` with the new version and approved items (valid JSON; existing icon
   names only).
4. Commit on `main`, create an annotated tag `vX.Y.Z`, push both:
   ```bash
   git push cloudtv main
   git push cloudtv refs/tags/vX.Y.Z
   ```
5. Watch CI:
   ```bash
   gh run list --repo mo7AmMeD64/CloudTV --limit 5
   gh run watch <run-id> --repo mo7AmMeD64/CloudTV --exit-status --interval 20
   ```
   (Run `gh run watch --exit-status` with a generous timeout or in the background.)
6. Confirm release exists and verify the APK before reporting success:
   ```bash
   gh release view vX.Y.Z --repo mo7AmMeD64/CloudTV --json tagName,url,assets,body
   mkdir -p /tmp/opencode/cloudtv-<ver> && cd /tmp/opencode/cloudtv-<ver>
   gh release download vX.Y.Z --repo mo7AmMeD64/CloudTV --pattern '*.apk'
   apksigner verify --print-certs cloudtv-androidtv-<ver>.apk
   aapt dump badging cloudtv-androidtv-<ver>.apk | grep -E "^package:|application-label:|native-code"
   unzip -l cloudtv-androidtv-<ver>.apk | grep -E '^(lib/|.*whatsnew.json)'
   unzip -p cloudtv-androidtv-<ver>.apk assets/whatsnew.json | python3 -m json.tool
   sha256sum cloudtv-androidtv-<ver>.apk
   ```
   Verify: versionName/versionCode, label `CloudTV`, package `com.mo7ammed64.cloudtv`, both ABIs,
   signer SHA-256 `4fa84f913f9123d6b82bfb9aa884f96377f9f50efcd8da5554c84de4596c37dc`, packaged
   `assets/whatsnew.json` matches the release, CI green.
7. The owner usually wants the verified APK copied to `/storage/emulated/0/Download/` and the
   release URL reported. Check whether it is already there first (`ls -l` + compare sha256).
8. Update §1 "Current release" in this file if it is still accurate to do so.

### Release naming contract

- Tag: `v<x.y.z>` (annotated).
- Release asset: `cloudtv-androidtv-<x.y.z>.apk` (in-app updater matches this exact prefix/suffix
  and requires the release asset's `sha256:` digest from the GitHub API — do not rename or strip).
- APK package: `com.mo7ammed64.cloudtv`; label `CloudTV`; ABIs `arm64-v8a` + `armeabi-v7a` in one
  APK; signing certificate SHA-256 must stay
  `4fa84f913f9123d6b82bfb9aa884f96377f9f50efcd8da5554c84de4596c37dc`.
- `versionCode = major*10000 + minor*100 + patch` (keep minor/patch two digits).
- App version is bundled from `pkg/appinfo.json`; Gradle derives `versionName`/`versionCode` from
  it (unless `SB_VERSION` overrides for test builds). Android build.gradle has `APP_ID` namespace
  `app.stremioorigin.tv` and `NEW_ID` applicationId `com.mo7ammed64.cloudtv` — do not conflate.

---

## 5. Code conventions and traps

- **C style:** plain C11, terse, no frameworks. Keep changes close to surrounding style; comments
  explain "why" only. New pure logic needs at least one small test/self-check if practical.
- **Store keys are compatibility surface:** `state.json` carries user settings, library, auth and
  progress. Do not rename/remove existing keys; add new ones deliberately.
- **Translations:** English source strings are dictionary keys via `T()`, `T1()`, `T2()`
  (`src/core/i18n.h`). Dictionaries are `assets/i18n/<lang>.json` plus per-feature
  `<lang>.<part>.json` files merged at load (28 languages, Arabic RTL via `app_rtl()`; mirror
  layout and use `mx()` patterns where the code does). Wrapping new UI text in `T()` and adding
  the English/translations (or letting fallback to English work) is expected; reuse existing
  strings where possible.
- **Images:** `img_get_shaped(url, w, h, radius, fit)` keys on exact `w×h` and bakes rounded
  corners into the texture alpha (`fit`: 0 stretch, 1 cover, 11 cover+blur). Never pass animated
  dimensions (decode every frame). If radius was baked in, draw with `gfx_image(..., 0, ...)`
  (no second rounding). `img_get`/`img_loaded`/`img_failed` exist for plain textures.
- **Textures/memory:** the app is memory constrained on 1–2 GB TV boxes; `home_k()` scales sizes,
  memory-aware budgets live in `main.c`/`img.c`, avoid allocating large textures per frame.
- **Home board:** `Row` has `off` (row scroll), `uk` (unit open 0..1), `ufc` (unit column glide);
  rows are rebuilt/updated in place; preserve `move_x`/reorder glide, focus pop, RTL mirroring,
  and the slot/carry rules above. Discover/Library share `board.c` — test all three tabs mentally
  and ideally on a device.
- **Home Studio / Player Studio:** previews use `store_preview` and must be cleared on close; only
  `OK`/`keep()` writes with `store_set`. Known gap (out of scope for 1.2.2): Home Studio "Trailers
  Off" preview does not stop an already-playing background trailer (`btrailer.c` deliberately lets
  keys pass through while `homeedit_on()`).
- **Engine boundaries:** `EngineBridge` writes `cloudtv_addon.json` atomically (tmp + rename) and
  its fingerprint includes installed/enabled plugins, Home selection and loaded providers; keep it
  so the manifest is rewritten when providers change. `LocalAddonServer` validates its token path;
  don't weaken that or expose it beyond loopback. The C side expects a valid loopback URL and
  object manifest.
- **Android TV Java side:** `MainActivity` extends SDLActivity, copies APK assets to
  `<files>/assets` per version, writes `appinfo.json` version for the C side, links system fonts,
  sets up VideoPlane, HomeRows, cast, updates. `COMPAT` headers live in
  `src/platform/androidtv/compat.h`. Release hooks (`env` Intent extras) must remain debug-only /
  `SB_DEVHOOKS=1` only.
- **Assets:** Android Gradle packages `../../assets` directly; `assets/whatsnew.json`,
  `icons*.json` and all `i18n/*.json` must exist and be valid JSON. `welcome.c` loads them from
  `<files>/assets` at runtime.
- **Do not commit** generated `build/`, `dist/`, `androidtv/app/src/main/jniLibs/`,
  `local.properties`, keystores or credentials — see `.gitignore`.

---

## 6. Regression checklist for UI/board changes

No automated visual tests exist. Before reporting done, verify as far as the environment allows
(CI build + APK inspection; device check by owner when no TV is attached):

- Home layouts **Classic**, **Cinema**, **Unfold** at default and non-default sizes (Home Studio
  previews and Settings > Appearance obey the same keys); focus movement in rows, row scrolling,
  Continue Watching reorder glide, RTL/Arabic layout.
- **Discover** (spotlight, filters, grid, paging) and **Library** (collections, watched, sorting)
  still render and navigate.
- **Home Studio** previews (layout/size/accent/trailers/spoilers/clock/screensaver) and
  **Player Studio** (when player code touched).
- Update check / What's New page on version bump; release APK verification above.
- Known unverified on device: the 1.2.2 visual pass (all Home layouts, Discover, Library, Home
  Studio previews) — no usable TV over adb in this workspace.

---

## 7. Version history (CloudTV fork)

| Version | Highlights |
|---|---|
| 1.0.x / fork base (`2d747c6`) | CloudStream `.cs3` engine, local loopback addon, Android TV packaging, CI |
| 1.1.0 | Drop Cinemeta/Trakt, manage extensions (CloudStream extensions screen) |
| 1.1.1–1.1.11 | Install extensions from file, choose Home rows/source, live TV on Home from live extensions, CloudStream account + favorites sync both ways, account sign-in box fit, start/restart fixes, addon URL fixes, steadier connections + memory-aware player buffer, playback speed, next stream on format refusal, subtitles up to 300%, Settings > Account rework |
| 1.2.0 | Player Studio, Home Studio |
| 1.2.1 | Three Home layouts (Classic, Cinema, Unfold), Home size (40–130%) |
| 1.2.2 | Unfold: card grows into the unit, unit travels within 0–2 slots and carries column across rows, poster-only titles show whole poster at leading edge over blur |
| 1.2.3 | CloudStream-only sign-in; new CloudTV app icon, TV banner, home-row logo and splash icon |
| 1.3.0 | Returns to the stable 1.2.3 release; 1.2.4 and 1.2.5 were withdrawn |
| 1.3.1 | Per-provider CloudStream search grouped by extension, with independent paging/retry and source picker |

Keep this table and §1 current when releasing.

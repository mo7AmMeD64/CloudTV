# Compatibility

| Android | Status |
|---|---|
| Android TV 12 (64-bit), emulators | Upstream Stremio Origin was developed and tested here. |
| Android 6.0 to 11, 13 and later | Should work; the APK declares `minSdk 23` (Android 6.0). |
| Android 5.x | Not supported (`minSdk 23`). |
| 32-bit and 64-bit ARM TVs | One APK carries `arm64-v8a` and `armeabi-v7a`; no x86 build. |

CloudTV release APKs are built and signature/package-verified by GitHub Actions. On-TV visual regressions are checked by the owner when a TV is available; see `AGENTS.md` for the current verification status.

## Limits
- Dolby Vision, HDR and sound passthrough depend on the Android TV and what it is connected to.
- The current CI release does not bundle the optional torrent engine (`libsbengine.so`), Dolby Vision converter (`libsbdts.so`) or seek-preview decoder (`libsbprev.so`); features that need them stay hidden or unavailable.
- Dolby Vision profile 7 conversion and torrent playback require those optional native libraries to be built into the APK.

If you try it, tell me how it went: Settings > About > Share logs gives a short code to paste in an issue.

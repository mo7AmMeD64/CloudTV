<h1 align="center">CloudTV for Android TV</h1>

<p align="center">A native C app for Android TV that runs CloudStream <code>.cs3</code> extensions through a local Stremio-compatible addon bridge.</p>

<p align="center"><em>Stremio™ is a trademark of its owner. CloudTV is an independent, unofficial fork of <a href="https://github.com/stremio-origin/androidtv">Stremio Origin</a> and is not affiliated with, endorsed by or sponsored by Stremio, CloudStream or Android. Android is a trademark of its owner.</em></p>

CloudTV keeps Stremio Origin's native C interface and player (SDL2 + OpenGL ES) and adds a vendored CloudStream KMP engine so `.cs3` extensions can be installed, managed and browsed from the TV. A small loopback HTTP server exposes installed extensions to the app over the Stremio addon protocol.

## Features
- CloudStream `.cs3` extensions: install from file, add repositories, update all, remove, choose which extensions feed Home
- Native Home, Discover, Library and Search with addons from your Stremio account (optional on Android TV — the app starts in local mode)
- Three Home layouts — **Classic**, **Cinema**, **Unfold** — with Home size 40–130%
- **Home Studio** and **Player Studio**: preview appearance and player settings where they are used
- Seek previews where the preview decoder library is present
- Film collections in order, next film after the credits, auto-play next episode
- Live TV and sports from live extensions, with All channels, Favorites, Recent and a preview as you browse
- Best stream picked in one press, and a sources tray with a tab for each addon
- Styled subtitles (ASS/SSA), fonts including Arabic, size, colour, position, brightness, sync, forced-only subtitles
- Chapters, skip intro/recap, next-episode card, trailer behind Home, spoiler blur, upcoming episodes
- Viewer notice before a film starts (age and reasons from IMDb's Parents Guide)
- Titles and descriptions in your language (28 languages, Arabic RTL included)
- Library, watched state and Continue Watching synced with Stremio; CloudStream account favorites synced both ways
- Playback speed, subtitle size up to 300%, accent colour, 12/24-hour clock, interface sounds
- Dolby Vision, HDR10 and HLG where the Android TV supports them; Dolby Digital, DTS and TrueHD passthrough or in-app decode where possible
- Picture size, screensaver, in-app updates and Share logs

## Install
Download the latest APK from [Releases](https://github.com/mo7AmMeD64/CloudTV/releases) and install it on your Android TV (Downloader or USB). Allow installs from unknown apps when Android asks. One APK covers 32-bit and 64-bit ARM TVs. [Step by step](docs/install.md). Updates can be installed from Settings > About in the app.

## Compatibility
Android 6.0 or later. Built for Android TV remotes and 1920×1080/4K screens. [More](docs/compatibility.md).

## Notes on bundled native libraries
The current CI release ships `libSDL2.so`, `libcurl.so` and `libmain.so` for both ABIs, plus the Java/Media3 libraries. Optional native libraries for the torrent engine, Dolby Vision conversion and the seek-preview decoder are not built by CI, so those extras are unavailable in CI-built APKs. Everything else (including the CloudStream engine and local addon bridge) is included.

## Privacy
- Sign-in goes directly to Stremio or CloudStream; accounts and tokens stay on the Android TV.
- CloudStream extensions run locally; no analytics are sent to the developer.
- Logs stay on the Android TV. Sharing them is your choice: Settings > About > Share logs.

## For developers and AI agents
Read [AGENTS.md](AGENTS.md) before changing anything. It documents the architecture, release checklist, signing/verification requirements, Home layouts and Unfold invariants, known gaps, and the current release state.

## Support
- Report bugs or request features: [mo7AmMeD64/CloudTV/issues](https://github.com/mo7AmMeD64/CloudTV/issues)

## Credits
- Upstream app: [Stremio Origin](https://github.com/stremio-origin/androidtv) (GPL-3.0)
- Extension engine: [CloudStream](https://github.com/recloudstream/cloudstream) KMP library (GPL-3.0)
- Interface sounds: [Interface Sounds](https://kenney.nl/assets/interface-sounds) by Kenney (CC0)
- The glass look: [liquid-glass-react](https://github.com/rdev/liquid-glass-react) by rdev; the app ships a modified version
- Torrents: [Nuvio Engine](https://github.com/NuvioMedia/nuvio-engine) (GPL-3.0); the app ships a modified version when built
- Video: [AndroidX Media3](https://github.com/androidx/media) (Apache-2.0), with [Jellyfin's FFmpeg audio decoder](https://github.com/jellyfin/jellyfin-androidx-media)

## Licence
GPL-3.0, see [LICENSE](LICENSE). Third-party components and their licences: [third_party/licenses/README.txt](third_party/licenses/README.txt).

Provided as is, for personal use on devices you own.

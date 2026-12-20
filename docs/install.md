# Install CloudTV on an Android TV

## Steps
1. On the Android TV, install **Downloader by AFTVnews** from the store (or copy the APK to the TV over USB/your network).
2. Open the [latest CloudTV release](https://github.com/mo7AmMeD64/CloudTV/releases/latest) on a phone or computer and copy the download link of the asset named `cloudtv-androidtv-<version>.apk`.
3. In Downloader, enter that link and choose **Go** (or open the APK directly if you copied it to the TV).
4. **Install.** If Android asks, allow Downloader/unknown sources to install apps, then go back and install again.
5. **Open CloudTV.** Add CloudStream extensions under Settings > Addons > CloudStream extensions. Optionally sign in to your CloudStream account under Settings > Account to sync favorites.

## Good to know
- **Updating:** open Settings > About > Check for updates (or Install version … when offered). The app downloads the APK from GitHub Releases, checks its SHA-256, and asks Android to install it. You can also install the newer APK manually.
- **One APK:** it contains both 32-bit and 64-bit ARM libraries; Android picks the right one.
- **Requirements:** Android 6.0 (API 23) or later, OpenGL ES 2.0, ARM device.

# Compose app, milestone 1: feel comparison

Date: 8 December 2026. Device: Pixel (1280x2856, 120 Hz). Both apps showed the same Gelbooru
gallery (empty search) with the owner's credentials.

Builds compared:
- **Compose:** `org.panbooru.compose`, release build type (R8, resource shrinking, signed with
  the local debug key), branch `compose-experiment`.
- **Qt 6:** `org.panbooru.app`, the build already installed from the `native` branch (Android
  preset; not a stripped release build).

Measured with `compose/tools/measure.sh` (5 cold starts with `am start -W`, then ten scripted
flings with `input swipe` from 80% to 40% of the screen height in 70 ms).

## Results

| | Qt 6 | Compose |
|---|---|---|
| Cold start, median of 5 (`TotalTime`) | 195 ms | 108 ms |
| Cold starts, all runs | 393, 178, 195, 176, 196 ms | 227, 108, 106, 94, 140 ms |
| APK size | 149.2 MB | 4.7 MB |
| Frames composed during the flings (SurfaceFlinger) | 1642 | 1358 |
| Janky frames (SurfaceFlinger frame timeline) | not reported | 14 |
| Janky frames (`gfxinfo`, HWUI) | not available | 21 of 1329 (1.6%) |
| Frame time p50 / p90 / p99 (`gfxinfo`) | not available | 6 / 9 / 27 ms |

Notes on the numbers:
- `TotalTime` ends at the activity's first frame. For the Qt build that frame comes before QML
  has loaded the gallery, so its real time to content is longer than shown.
- Qt renders into its own EGL surface outside HWUI, so `gfxinfo` sees none of its frames, and
  SurfaceFlinger's frame timeline reported no jank data for it. The fling comparison therefore
  rests on the owner's judgement below, not on a like-for-like jank count.
- The Qt APK is not a stripped release build. A release Qt build would be smaller, but it would
  still bundle the Qt libraries.

## Owner's verdict

> The Jetpack Compose app feels so much snappier than the Qt 6 one.

Decision: Android continues as the Jetpack Compose app only. Qt 6 stays the desktop app. The
Qt-on-Android phone-layout work on `native` (plan Tasks 7 to 10 and its addendum) is not
pursued.

## Found during the comparison

Thumbnails did not load at first. There were two bugs, both fixed with regression tests in
`4d38df7`:
- A second `components { }` call replaced Coil's registry and dropped the media fetcher.
- The Kotlin `SafeClient` was missing the Qt fetcher's `User-Agent`, `Accept` and media
  `Referer` headers, so Gelbooru's image hosts answered with redirects, which the policy refuses.

## Next

Milestone 2 (library: SQLite store with the shared migrations, items, favorites, albums, saved
searches, local query syntax), planned separately as the M1 plan lists.

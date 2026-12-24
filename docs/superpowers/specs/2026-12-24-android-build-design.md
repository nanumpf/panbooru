# Android build

**Why:** use Panbooru on the owner's Pixel 11 Pro. The phone layout is done; this puts the same app on
the phone.

## Goals

- An optimised arm64 app, signed with the machine's Android debug key and installed directly.
- `tools/dev/android` builds, signs, installs and starts it on a phone or emulator.
- What the build removed on 22 December had: secrets in the Android Keystore, HTTPS, drawing behind the
  system bars, Back closing layers before it goes back, logs in logcat.
- Checked in the emulator: it starts, a search shows posts, Back works.

## Not now

- Downloads in the phone's gallery, backup and restore through Android's file picker, and pausing
  tasks in the background ("Platform gaps" in [Phone layout](../../features/phone-layout.md)). They
  come once the owner is happy with how the app feels.
- Play Store, release key, other processors, syncing the desktop library (the app starts empty).

## Approaches

- **The Qt app again, optimised (picked).** One UI for both; most of it is in git (c40d967 reverted).
- **The same as a debug build.** Quicker to build, but slow to use. The earlier preset was one, which
  may be why the Compose app felt snappier.
- **A new Compose app.** Every feature would be built twice.

## Status

Built, and checked in the API 37 emulator: first start, search, scrolling, viewer, rotation, Back. Not
tried yet: a real phone, and videos anywhere (the emulator cannot play any).

## Decisions

- The `android` preset is a Release build. Nothing about speed is judged on a debug build.
- Qt 6.12.0 with qtimageformats, since boorus serve WebP.
- The navigation pill follows the window width alone, on Android too: it holds the sidebar toggle, which
  a phone held sideways needs. A phone held upright is too narrow for it.
- On-screen keyboards type a line break for Enter in the search field; an edit that adds exactly one
  counts as Enter.
- The manifest names the permissions itself: QtMultimedia would add camera, microphone and Bluetooth.
- The launcher icon is a vector drawable with the shapes of `packaging/icon/panbooru.svg`.

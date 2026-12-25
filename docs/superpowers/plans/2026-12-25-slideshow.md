# Viewer Slideshow Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The viewer advances on its own through the current view, on the Mac, Linux and the phone.

**Architecture:** `SlideshowController` (C++, one per viewer) is a clockwork without I/O: QML tells it what is on screen and whether the next post is ready, it says when to move on, skip or stop. `viewer/ViewerSlideshow.qml` connects it to `Viewer.qml` (next post, preloading, what pauses it, Escape layer) and `viewer/SlideshowBar.qml` draws the bar. `DisplayWake` keeps the display on.

**Tech Stack:** Qt 6.12, QML, C++20, Qt Test (offscreen); IOKit, Qt DBus (Linux), JNI (Android).

**Spec:** `docs/features/slideshow.md`, phase 1, with the owner's decisions of 25 December 2026 below. Where they differ, the decisions win.

## Global Constraints

- No screensaver, no change to collection Random, no prefetch scheduler, no "Next after add" rule.
- No crossfade and no pulsing: posts switch at once, and the hairline stays full while waiting. The bar fades like the viewer's other controls (`controlsShown`, `Theme.fadeMs`).
- Defaults: interval 5 s (1 to 600), videos to the end on, longest video 2 min. A post not ready after 10 s is skipped.
- Phone (`Shell.compact`): every control at least 48 px, fits 360 wide, nothing in the insets, all of it reachable without a keyboard.
- No "·" in UI text. `qsTr`, sentence case.
- Tests are offline and drive the controller's clock by hand (`setManualClock`, `advanceBy`).
- New code in new files. `bughunt2/*` also edits `Viewer.qml`, `ViewerStage.qml`, `videoplayback.*`, `SettingsPage.qml`: keep edits there to a few lines.
- Never log post ids or URLs.
- Disk: check `df` before each large build, `-j4`, `nice`, pause under about 5 GB, no asan build under 12 GB unless the bug hunt has merged.

## Decisions the spec leaves open

- The next still or animated post is loaded while the current one stays, and only then shown. A video is switched to when it is due, since only its poster is preloaded; its time starts once it plays.
- A post that fails (codec, network) stays for one interval and is then left. A next post that fails is passed over after 1 s.
- It gives up, with a toast, when no post could be shown for a whole list, or 30 in a row; and when more posts have not arrived after 2 min.
- "Paused by something" has three inputs. `holds` (side panel, zoom): Play overrides them. `blocked` (popover, picker, sheet, minimized, app in the background): cannot be overridden. `busy` (open and close flight, removal, swipe): time stands still but the display stays on.
- At the end of Explore the bar stays with "End"; Play there starts over from the first post.
- P in the viewer also stops it. On the phone the viewer's ⋮ menu gets "Slideshow", and the tile entry is in the selection bar's ⋮, which a long-press leads to.
- A GIF or WebP plays at least one loop if that takes under 30 s, estimated from its frames.

## Review Focus

1. **Leaving a blurred post for one that loads slowly** (a video): the held picture of the blurred post must not be drawn sharp. (Task 4)
2. **The one post left**, or every other one broken: it repeats, a video from its start, without spinning. (Tasks 1 and 4)
3. **Everything pauses it, then goes away while the user has paused it as well:** it stays paused. (Task 1)
4. **Fullscreen entered after the slideshow started:** Escape still stops the slideshow first. (Task 4)
5. **Interval changed while the post has already been up longer:** the interval starts over, no jump. (Task 1)

---

### Task 1: SlideshowController

**Files:** Create `src/app/slideshowcontroller.{h,cpp}`, `tests/tst_slideshowcontroller.cpp`.

**Interfaces, produces:**
- `enum Next { NoNext, NextLoading, NextReady, NextFailed, NextComing }` (`NextComing`: the list ends here for now)
- Writable: `int intervalMs`, `bool videosToEnd`, `int longestVideoMs`, `bool shown`, `bool failed`, `bool video`, `qint64 position`, `qint64 duration`, `double loopProgress`, `Next next`, `int count`, `int holds`, `bool blocked`, `bool busy`
- Read-only: `active`, `paused`, `ended`, `running`, `standing` (paused by anything), `awake`, `progress`
- `start()`, `stop()`, `togglePause()`, `restart()` (another post is on screen), `videoEnded()`
- Signals `advance()`, `skipNext()`, `moreWanted()`, `gaveUp(bool noMorePosts)`
- `setManualClock(bool)`, `advanceBy(int ms)`, `setDisplayWake(std::function<void(bool)>)`

- [ ] Write tests, one per rule: interval starts when `shown`; waits while the next loads and advances the moment it is ready; next skipped after 10 s; failed next skipped after 1 s; unready current left after 10 s; failed current left after the interval; gives up after `count` failures, and after 30; a shown post clears the failures; video to the end, at the cap, at the cap from where it was started; muted-interval videos by the clock; loop rule (short loop finished, 30 s limit, long loop leaves at the interval); pause, holds and override, blocked, busy; `awake` in each; `NextComing` asks for more every 2 s and gives up after 2 min; `NoNext` ends; restart clears `ended`; interval change starts over; nothing is emitted after `stop()`.
- [ ] Run: fails to compile, then fails; implement; passes. Commit with Task 2.

### Task 2: DisplayWake and Prefs

**Files:** Create `src/app/displaywake.{h,cpp}`, `tests/tst_displaywake.cpp`. Modify `src/app/prefs.*`, `tests/tst_prefs.cpp`, `src/app/CMakeLists.txt` (IOKit; `Qt6::DBus` on Linux only), `CMakeLists.txt`.

**Interfaces, produces:** `class panbooru::app::DisplayWake { ~DisplayWake(); void set(bool on); bool on() const; }`. macOS `IOPMAssertionCreateWithName(PreventUserIdleDisplaySleep)`; Linux asynchronous `org.freedesktop.ScreenSaver.Inhibit` (a cookie that arrives after release is given back); Android `FLAG_KEEP_SCREEN_ON`. `Prefs.slideshowInterval` (seconds, "slideshow/interval"), `slideshowVideosToEnd` ("slideshow/videosToEnd"), `slideshowLongestVideo` (seconds, "slideshow/longestVideo"); `Prefs.set` on those keys signals too.

- [ ] macOS test: the process holds the assertion after `set(true)` and not after `set(false)` or destruction. Prefs: defaults, clamps, signals.
- [ ] Implement, run, commit "Slideshow: controller, display wake and settings".

### Task 3: Video plays once

**Files:** Modify `src/app/videoplayback.{h,cpp}`, `src/app/qml/viewer/VideoSurface.qml`, `VideoBar.qml`; test `tests/tst_videoplayback.cpp`.

**Interfaces, produces:** `VideoPlayback.loop` (default true), signal `ended()`; `VideoSurface.slideshow`, `loop`, `forceMuted`, `var playbackToggle`, `signal ended()`, `replay()`, `forgetHold()`. In a slideshow it opens at 0, playing, and saves no position.

- [ ] Tests: `loop: false` ends once, `playing` turns false, no stall or restart follows, `play()` starts over; loop switched off while playing.
- [ ] Implement, run, commit.

### Task 4: The slideshow in the viewer

**Files:** Create `src/app/qml/viewer/ViewerSlideshow.qml`, `SlideshowBar.qml`, `tests/tst_slideshow.cpp`. Modify `Viewer.qml`, `ViewerStage.qml` (`hold()` never keeps a blurred post), `ViewerChrome.qml` (tooltip), `viewerlogic.*`, `shortcutscontroller.cpp`, `tests/CMakeLists.txt`, `tests/tst_phoneviewer.cpp` (menu ids), `tests/tst_shortcuts.cpp`.

**Interfaces, produces:** `ViewerLogic.nextShown(posts, from, delta, revealed, loop) -> int`; `Viewer.moreComing`, `Viewer.startSlideshow()`, `Viewer.slideshow` (the `ViewerSlideshow`; its `controller`); shortcut id `slideshow`, default P.

- [ ] Tests over the real `Viewer.qml` with a manual clock: advances and loops in a collection; stops with "End" in Explore, goes on when posts arrive; steps, swipes and removal restart the interval; blurred posts are never a target and never drawn sharp; Escape order, also with fullscreen entered later; panel, picker, interval list, ⋮ menu and zoom pause; closing, another `viewKey`, safe mode and an emptied list stop it; broken files end it; phone: bar fits 411 and 360, clear of the video bar and the insets, 48 px, tap toggles it.
- [ ] Implement, run, commit.

### Task 5: Starting from a gallery, and Settings

**Files:** Modify `Gallery.qml`, `ExplorePage.qml`, `CollectionView.qml`, `Shell.qml`, `AppShell.qml`, `SettingsPage.qml`; tests in `tests/tst_slideshow.cpp`, `tests/tst_phonesettings.cpp`.

**Interfaces:** `Gallery.slideshowRequested(int index)`, `Gallery.startSlideshow()`, `Shell.gallery`.

- [ ] Tests: "Slideshow from here" in the tile menu and the phone's selection ⋮ opens the viewer on that post and plays; P takes the first selected post, else the first that is not blurred; Settings rows save.
- [ ] Implement, run, commit.

### Task 6: Finish

- [ ] Docs: `docs/features/slideshow.md` (status, what differs), features README, `phone-layout.md` (viewer ⋮).
- [ ] Syntax-check `displaywake.cpp` for Linux (Homebrew's QtDBus) and Android (NDK).
- [ ] Full `ctest --preset dev`, separate review agent, fix findings, `tools/dev/reload`, commit.
- [ ] If the bug hunt is in `native`: merge `native` here, asan, everything again, merge into local `native`.

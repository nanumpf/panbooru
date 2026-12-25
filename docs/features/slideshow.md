# Slideshow

The viewer advances on its own at a set interval, in the current view's order. Videos play to the
end, up to a cap. Everything is controlled from one small glass bar that fades away. An in-app
idle mode later reuses the same engine as a screensaver over a saved collection.

> **Status (25 December 2026):** phase 1 is built, on macOS, Linux and Android. Phase 2 (the
> screensaver and the change to collection Random) is not started. The sections below describe what
> was built; the mockups are the original ones. What changed from the first design:
>
> - Posts switch at once, without a crossfade, and a hairline that waits stays full instead of
>   pulsing.
> - There is no prefetch scheduler: the slideshow loads the next post itself.
> - It works on phones, where the ⋮ menus start it.
> - Holding off display sleep on Windows is left out. So is "Next after add", which does not exist
>   yet.

## What the owner asked for

> "Yeah why not. Could later even be used as a screensaver. Although when starting a slideshow on
> a regular search, why choose shuffle if you can sort by random? Also, shuffle would need special
> handling for loading new posts, right?"

## The shuffle question, answered

**Short answer:** no shuffle toggle anywhere. A slideshow plays the view in its current order, and
the order already offers **Random** in both Explore and collections (`SearchRow.qml`,
`CollectionData.qml`).

**Explore.** Panbooru's Random sort already sends `sort:random:<seed>` (`exploresearch.cpp`).
Gelbooru's cheatsheet says: `sort:random` reshuffles on every request; a seed from 0 to 10000
keeps the order "consistent for a search", but the seed "stops working once an image in the
database is added, deleted, or modified." Gelbooru gets new uploads every few minutes, so pages
loaded minutes apart come from **different permutations**. In practice:

- the same post can come back on a later page; `mergePage` in `exploresearch.cpp` already drops
  ids it has seen, so it never shows twice;
- some posts are **never** reached (they moved to a page already loaded), and a page can come
  back shorter after dedupe;
- for a slideshow this is harmless: it never repeats and never ends early as long as pages keep
  coming. The viewer already loads more batches ahead (`ViewerLogic.wantsMore`).

A **local shuffle** of an infinite result list could only shuffle what is loaded. Each new page
would have to be shuffled into the not-yet-shown remainder, and that is biased: posts from page
1 can land anywhere, while posts from page 7 can only appear late. It is also not reproducible.
The owner's instinct is right: server-side Random is the better tool for Explore, and it is
already there.

**Collections** (albums and Favorites) are finite and local, so a true shuffle is easy and
useful, and Random already exists there too. Each seed gives its own order: the posts are sorted by
a 64-bit mix of the seed and the whole item id (`core::randomOrderKey`). The same seed gives the
same order, also after a restart, on another platform and page by page. Every search submitted in
Random order draws a new seed; the page keeps it in its route, so a reload and back or forward show
the same sequence.

Until 25 December 2026 this was broken twice. The order was ported from TypeScript, where the seed
only **rotated** about 16 groups of ids, and the pages never passed a seed at all, so the order was
always the same. The owner approved departing from TypeScript for collection Random only; the other
sorts still match it.

## Design

### Running (pointer just moved)

![Slideshow running in the viewer: the usual chrome plus the slideshow bar at the bottom center](img/slideshow-playing.png)

The **slideshow bar** is a 52 px glass pill, bottom center, 20 px from the bottom. It uses the
same surface as `VideoBar` and **floats over the image without reserving space**, so the image
never resizes when controls come and go. From left to right:

- **Previous / Pause-Play / Next.** Stepping restarts the interval.
- **Interval chip** ("5 s"). Click to open the interval list.
- **Position** "12 / 240". In Explore with more pages to come, it shows "12" only, per the spec's
  rule: never invent a total.
- **x Stop.** Stops the slideshow and leaves you in the normal viewer on the current post.
- A **2 px hairline** inside the bottom edge of the pill fills over the interval. For videos it
  follows playback position, up to the cap.

The back button and the icon bar behave as in the viewer. The previous/next edge buttons are
hidden while playing; the bar has its own. Over a video, the bar sits above the video bar.

On a phone it is a pill like the video bar, with 48 px targets. It fits a 360 px wide screen and
stays clear of the system bars.

### At rest

![Slideshow at rest: everything faded except the interval hairline along the window's bottom edge](img/slideshow-idle.png)

After 2 s without pointer movement, everything fades (as viewer controls already do); on a phone a
tap shows or hides it all. Only a
**2 px hairline** along the window's bottom edge remains, at 35% white, so the progress stays
readable. The cursor hides too. In fullscreen, that is the whole UI.

### Interval list

![Interval list opened from the chip: 3 s to 1 min, and the video rule](img/slideshow-interval.png)

A `PopupSurface` above the chip with five intervals (3 s, 5 s, 10 s, 20 s, 1 min) and a **Play
videos to end** switch ("At most 2 min"). Changes take effect at once and are remembered. There
are no custom intervals in the popover; the Settings box allows any value from 1 to 600 s.

### Settings

![Settings: new Slideshow section with interval, videos, longest video and the screensaver rows](img/slideshow-settings.png)

A **Slideshow** section after Playback. The two screensaver rows ship in phase 2.

## Behavior and rules

**Starting**

- **P** in the viewer starts from the current post (customizable; listed under Keyboard
  shortcuts). **P** in a gallery starts from the first selected post, or from the first post
  when nothing is selected.
  Neither starts on a blurred post when there is another. P in the viewer also stops it.
- Tile context menu: **Slideshow from here**.
- On a phone: **Slideshow from here** in the ⋮ menu of the selection bar while one post is selected
  (a long-press selects it), and **Slideshow** in the viewer's ⋮ menu.
- No new button in the viewer's icon bar: six icons is the limit, and the bar is for actions on
  the post. The tooltip on the fullscreen button mentions **P**.
- Starting does not force fullscreen. **F** toggles it as usual, and stopping restores whatever
  was there before.

**Timing**

- The interval starts when the post is **displayed**, not when navigation begins. Slow networks
  stretch the interval; they never cut it short. A new interval starts the current post's over.
- If the next post is not ready when the interval ends, the current one stays, and the hairline
  stays full. After 10 s, that post is skipped, and the dev log says so. A next post that fails is
  passed over after 1 s, up to five of them ahead of time. Of a video only the poster loads ahead, so it is gone to
  when it is due, and left again if it does not play within 10 s.
- When a whole list (or 30 posts in a row) cannot be shown, the slideshow stops with a message.
- Posts switch at once, as when stepping by hand. No crossfade, pan or zoom effects.
- Animated GIF and WebP: the interval, but at least one full loop when the loop is shorter than
  30 s (estimated from its frames).

**Videos**

- "Play videos to end" on: the video plays once (looping is off during a slideshow), then the
  slideshow advances. Videos longer than **Longest video** (default 2 min) advance at the cap,
  counted from where the video started. It always starts at the beginning, not at a remembered
  place, except the video that was open when the slideshow began.
- Off: the video plays muted for one interval.
- Sound follows the remembered mute and volume state (spec 6.4). The screensaver is always muted.
- A codec failure skips after the interval, never stalls.

**Interaction while playing**

- Left/Right, A/D and a swipe step and restart the interval. Space pauses the slideshow (and the
  video), as do the video bar's Play and a click on the video. J/L still seek inside a video.
- Opening the album picker, the side panel, the interval list or the ⋮ menu **pauses**, and closing
  it resumes. Zooming pauses; resetting zoom resumes. Play goes on beside the open side panel or
  while zoomed, until something else pauses it.
- A blurred post (tag blacklist) is never the next one. Started on one, it stays blurred for one
  interval.
- **Escape** stops the slideshow first (topmost-layer rule). The next Escape exits fullscreen,
  then the viewer. Android's Back does the same.
- Closing the viewer, another view or workspace, and an emptied list stop it.
- Removing the current post from the viewed collection follows the existing automatic advance
  rules.

**End of list**

- Collections loop. Explore keeps loading pages until Gelbooru runs out, then stops on the last
  post with "End" in the position slot. Stopping on the last post is better than looping a
  search that changes underneath. Play there starts over from the first post. If more posts do not
  arrive within 2 min, it stops with a message; until then it asks again, also after a failure (in a
  Multi-Booru search, when every booru failed).

**System**

- While playing, display sleep is held off (macOS `IOPMAssertionCreateWithName`, Linux
  `org.freedesktop.ScreenSaver.Inhibit`, Android `FLAG_KEEP_SCREEN_ON`; nothing on Windows) and
  released on stop, pause, at the end, and when the window is minimized or the app is hidden, which
  also pauses.

### Screensaver (phase 2): in-app idle mode

- A system `.saver` bundle or Windows `.scr` is **out of scope**: it would need a second process
  with its own access to the library.
- Instead: when Panbooru is the **foreground** app and receives no input for N minutes (Off,
  5, 10, 30 min), with no video playing, no dialog open and no job asking for input, it enters a
  fullscreen slideshow of the chosen source (Favorites or one album), sorted Random with a new
  seed, muted, without chrome, with a slightly slower 10 s interval.
- **Saved items only:** it never touches the network, so it works offline and leaks nothing on
  shared screens beyond what the owner saved.
- Any key, click or real mouse movement (more than 8 px) ends it and restores the exact previous
  state: page, view, viewer post and fullscreen. The key that ends it is swallowed.
- Rating filter: it uses the source's own filter, the same as opening that album.

## Architecture fit

- **No backend changes for phase 1.** The slideshow is viewer state. `SlideshowController` (C++, one
  per viewer, no I/O) is its clock: it is told what is on screen and whether the next post is ready,
  and says when to go on, skip or stop. Tests move its clock by hand.
- `viewer/ViewerSlideshow.qml` connects it to the viewer: the next post (`ViewerLogic.nextShown`) and
  its loading, what pauses and stops it, and the Escape layer. `viewer/SlideshowBar.qml` draws the
  bar.
- `DisplayWake` holds off display sleep. `apphidden` tells of Cmd+H, which no window state shows. `VideoPlayback.loop` and `ended` let a video play once.
- **Screensaver:** idle detection with an application-wide event filter in `main.cpp`'s app object
  (input events only), plus a source query through the existing collection service on `DbThread`.
- **Collection Random (built):** `core::randomOrderKey` (`core/collectionsort.cpp`), applied where a
  collection's rows are loaded (`backend/library/search.cpp`). It sorts there and not in SQL: all
  rows are read anyway, and a SQLite function would have to be registered on every connection. The
  screensaver passes its own seed.

## Alternatives considered

- **A shuffle toggle in the bar:** the duplicate and bias problems above, and a second order
  concept next to Sort. Rejected.
- **Ken Burns pan and zoom:** decorative, and it crops artwork. Rejected (UI principles).
- **A Slideshow button in the viewer icon bar:** clutter for an occasional action. The P key, the
  context menu and the tooltip hint are enough. Revisit if the owner misses it.
- **Reserving space for the bar** like `VideoBar`: makes the image jump whenever controls appear.
  Rejected.

## Risks and open questions

1. Approve breaking TypeScript parity for collection Random (reseeding should really reshuffle)?
2. A default cap of 2 min for long videos: right number? **Yes** (25 December 2026).
3. Should the screensaver also start when the app is in the background but visible (a second
   monitor)? That needs OS idle time instead of app input. Proposed: no.
4. Show Gelbooru's `sort:random` caveat ("order changes as Gelbooru updates") anywhere? Proposed:
   no, since dedupe hides it. **No** (25 December 2026).

## Phases and effort

Sizes, owner time and risk flags as defined in [Effort](README.md#effort). Qn is open question n above.

| Phase | Scope | Agent | Owner | Risk |
|---|---|---|---|---|
| 1. Slideshow (**built**) | Controller, bar, interval list, video rules, P, context menu, sleep inhibit, Settings rows, phone | M | Q2, Q4; heavy feel | `platform` (sleep inhibit) |
| 2. Screensaver and Random fix | Idle filter, source picker, restore state; seeded hash for collection Random and its vector | S | Q1, Q3; light feel | `invariant` (breaks TypeScript parity, Q1) |

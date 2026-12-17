# Smart prefetch

Make stepping through the viewer feel instant. Fetch the posts the owner is about to see before
they get there. Pick a resolution tier for each post that will arrive in time, based on measured
speed. When a lower tier is on screen, sharpen to the original in place. The only UI is one
Settings choice and a small chip that appears while a lower tier than preferred is showing.

## What the owner asked for

> "Yeah, the user should experience as few hiccups of images not loading as possible. Maybe even
> automatically load a resolution tier lower if the original would take too long to load
> (dependent on measured previous load times)."

## Where the code is today (read first)

- `core/prefetch.{h,cpp}` (port of `prefetch.ts`) **plans** the warm-up: the current post, then
  `preloadCount` (default 3) posts in the direction of travel, then one behind. Thumb, sample and
  optionally original requests come from `panbooru-viewer-size` (`sample` | `original`).
  `MediaLogic::neighborWarmPlan` retargets those requests to Gelbooru's own preview and sample
  refs. `WarmedSet` deduplicates.
- **The plan is never carried out.** `ViewerSupport::warm()` is a no-op ("Cache warming went with
  the HTTP layer; media is served from the local store"). For remote posts, every step is a cold
  fetch unless the file is already in `<cache>/media/` (1 GiB, pruned at start) or in the
  provider's memory LRU. This is the main source of the hiccups today, and fixing it is the
  cheapest win.
- `ViewerStage.qml` shows the 320 px preview, fades in `fg` (sample, or the original when
  `library || viewerSize === "original"`), and loads `orig` on top **only when zoom needs it**
  (`zoomCtl.needsOriginal`). All three fill the same `imageBox`, which is sized from the post's
  `width`/`height`, so a tier swap is already pixel-aligned. The held-still logic keeps the
  previous frame instead of flashing black.
- `DerivativeService::request()` already has `priority`, `cancel(id)` and a `progress(got,
  total)` callback for raw remote downloads. That is everything a scheduler and a bandwidth
  meter need.
- Gelbooru tiers per post: **preview** (~250 px thumbnail), **sample** (when `sample` = 1; about
  1080 px tall in the fixture, `sample_width` 1792), and **original**. The API gives
  `width`/`height` but **no `file_size`** (the fixture has none), so the original's byte size is
  unknown until a HEAD request or the transfer starts.

## Design

### The algorithm

**1. Tiers and budget.** For each post, the tiers are T0 preview, T1 sample (skipped when the
post has none; then the original is the sample), and T2 original. A tier is **sufficient** when
its pixels reach at least 0.8 of what the fitted image needs on this screen at device pixel
ratio. A sample that already covers the display is as good as the original until zoom, so
there is nothing to upgrade.
The **budget** is the time from a step to the first sharp frame: **250 ms** for the current
post. For a post *k* steps ahead, it is the predicted time until the user gets there.

**2. Prediction (direction and dwell).** Keep the last 8 steps (direction and the time between
steps).

- *Direction:* the sign of the last step. After 3 steps in the same direction, the stepping is
  **steady**. One reverse step does not flip the window; two do.
- *Dwell:* the EWMA (alpha 0.3) of the time spent per post, clamped to 0.2 to 30 s. In a
  slideshow, the interval is the dwell, exactly.

**3. Window.** The number of posts ahead is `clamp(ceil(H / dwell), 2, 12)` with a horizon
H = 4 s. Behind, 1 post (2 after a reversal). Fast flicking widens the window but lowers the
tier (next step); slow reading narrows it and raises the tier. The window also triggers the next
results page before it runs past the loaded results (the existing `wantsMore`).

**4. Bandwidth estimate per host.** For each media host (key: the host name, kept in the
backend):

- `rate`: the EWMA (alpha 0.3) of bytes/s over transfers larger than 64 KB, measured from the
  first byte to the end and multiplied by the number of transfers that ran in parallel, so it
  is the host's total throughput;
- `latency`: the EWMA of the time to the first byte;
- `bytesPerPixel`: one EWMA per format (jpg, png, webp, gif) and tier, to estimate sizes the
  API does not give;
- `decodeMsPerMP`: one EWMA per format, from the image provider's decode timings.

Cold start uses the last values saved in QSettings when they are under 10 minutes old, else a
cautious default (2 MB/s, 150 ms). Estimates are never logged with URLs.

**5. Tier choice.** Estimated time to display:

`ETD(post, tier) = queueAhead + latency + bytes(tier) / (rate / activeTransfers) + decode(tier)`

where `bytes` is known from the Content-Length or estimated from pixels times `bytesPerPixel`.

| Mode | Current post | Posts ahead |
|---|---|---|
| **Prefer speed** | Sample (preview if no sample yet); original only on zoom. This is today's `sample` behavior. | Sample |
| **Balanced** (default) | The best tier with ETD ≤ 250 ms, or already cached. If it is not sufficient, show it and keep loading the sufficient tier in the background, as long as the user is predicted to stay (dwell ≥ ETD of the upgrade). | Within the window: the best sufficient tier that arrives before the user does (ETD ≤ k × dwell, accumulated in queue order); else sample. |
| **Prefer quality** | Original; the preview shows meanwhile. This is today's `original` behavior. | Original for the next 2, sample beyond. |

Library posts are local: the network tiers do not apply, but decoding very large originals
(over 16.7 MP) uses the `display` derivative first under Speed and Balanced.

**6. Progressive upgrade.** A sample on screen is replaced by the original **in the same box**
(it already uses `imageBox`). There is a 120 ms opacity crossfade from `fg` to `orig`, with no
layout change. Zoom and pan are kept, because only the texture changes. While zoomed, the
upgrade is immediate, as today.

**7. Decode ahead.** Network prefetch is not enough: a cache hit still has to decode. The next
post's chosen tier is also **decoded** into the provider's memory LRU, so the step paints in one
frame (the spec's under-2 ms cache-hit budget). Only the next 1 post in each direction is
decoded; everything further stays on disk.

**8. Cancellation and priority.** Priorities are current post > next 1 > next 2 ... > behind >
gallery lookahead. On a reversal, a jump (thumbnail click, related strip), or leaving the viewer,
speculative transfers outside the new window are cancelled, except ones more than 70% done
(sunk cost). The current post's upgrade is cancelled when the user leaves it, unless it is more
than 70% done. At most 4 transfers per host at once.

**9. Budgets.**

- Speculative bytes in flight: 64 MB.
- Decoded prefetch in memory: 256 MB (an original can decode to 67 MB at the 16.7 MP limit, so
  originals are decoded only for the current post and the next one).
- Disk: the existing 1 GiB media cache. Speculative files are ordinary entries, pruned LRU.
- **Metered or slow connections** (rate below 300 KB/s for a minute): the window shrinks to 2,
  previews only beyond the next post.

**10. Video.** The poster (preview) only, as the spec requires (no speculative full-video
downloads). Open question: allow a 2 MB range request for the very next video, so playback
starts at once?

### The UI

![Low-tier chip, at rest and hovered: "Sample" with a ring for the original's progress; hovered it offers Load original and says why](img/smart-prefetch-indicator.png)

**Low-tier chip** (viewer, bottom left, 20 px in):

- Shown **only** when the image on screen is below the mode's target *and* not sufficient. Under
  Prefer speed it never shows; a deliberate choice needs no notice. A sample that covers the
  display does not count.
- At rest: a 30 px glass pill with a 14 px ring (the original's download progress, when it is
  loading) and "Sample", or "Preview" in muted text. It fades with the other controls. When the
  original arrives, the chip fades out at the moment of the crossfade.
- Hovered: it widens to show **Load original**, which moves the original to the top priority,
  past the "will the user stay" check. A tooltip gives the reason in one line: "Sample, 1280 ×
  1829" and "Original 6.2 MB, about 9 s at the current speed". "Original size unknown" appears
  when there is no estimate.
- Keyboard: **O** loads the original (customizable).

![Settings, Viewer section: "Image quality" with Prefer speed, Balanced and Prefer quality](img/smart-prefetch-settings.png)

**Settings:** **Image quality** (Prefer speed / Balanced / Prefer quality) replaces two rows,
*Viewer image size* and *Image preload count*. The adaptive window replaces the fixed count.
Migration: `panbooru-viewer-size=original` becomes Prefer quality; `sample` (or unset) becomes
Balanced. The old preload key is read once as the window's upper bound when it was set below 2,
for anyone who turned prefetch off on purpose (a value of 0 keeps prefetch off).

## Measuring success

- **Metric: time to first sharp frame (TTFSF):** from the step (key press or click) to the first
  frame showing a sufficient tier. Secondary: the **hiccup rate**, the share of steps with
  TTFSF over 250 ms; **preview frames**, the steps that showed only the preview first;
  **wasted bytes**, the share of speculative bytes never shown.
- Recorded in the app as counters (no URLs) and shown in a dev-only overlay
  (`PANBOORU_DEBUG_PREFETCH=1`).
- **Bench:** `tests/bench_viewerprefetch.cpp` (skipped by the dev preset, run under `ctest --preset
  bench`). It uses the fake-upstream server from NATIVE-PLAN section 14 with throttled profiles
  (50 Mbit/20 ms, 10 Mbit/80 ms, 2 Mbit/200 ms) and scripted traces (steady 1 step/s, flicking
  5 steps/s, read-reverse-read, slideshow 5 s). It prints p50/p95 TTFSF, the hiccup rate and
  wasted bytes per profile against budgets: **hiccup rate ≤ 5% at 10 Mbit with steady 1/s;
  p95 TTFSF ≤ 250 ms; wasted bytes ≤ 30%.**
- **Unit tests:** the scheduler is pure (`core/prefetchplanner`), so `tst_prefetchplanner` checks
  the window size, tier choice, cancellation sets and reversal handling with no network.
  `tst_prefetch` stays as the vector test for the ported planner.

## Architecture fit

- `src/core/prefetchplanner.{h,cpp}` (new, QtCore only, native rather than ported). The input is
  the posts around the current index (id, size, kind, which tiers exist, which tiers are cached),
  the step history, the estimates and the mode. The output is an ordered list of `{postId,
  tier, priority, decode}`, the display tier for the current post, and the cancel set.
  `core/prefetch` stays for TypeScript parity and vectors, and is no longer called by the viewer.
- `src/backend/media/bandwidthmeter.{h,cpp}` (new, thread-safe): fed by `DerivativeService` from
  the existing `progress` callback and the transfer start and end. It saves its snapshot to
  QSettings. The media fetch goes through `SafeFetcher` as now; the scheduler only decides
  *which* requests to make.
- `src/app/viewerprefetch.{h,cpp}` (new controller, takes its `BackendClient`): runs the planner
  on each step and on estimate changes (throttled to 10 Hz), issues and cancels
  `DerivativeService` requests with priorities, asks `MediaImageProvider` to pre-decode, and
  exposes `displayTier`, `upgradeProgress`, `lowTier` and `forceOriginal()` to QML. It replaces
  `ViewerSupport.warm` and `MediaLogic.neighborWarmPlan` in `Viewer.qml`.
- `MediaImageProvider`: a `predecode(path, sourceSize)` entry that fills the memory LRU at a low
  priority (decode pool, never the GUI thread).
- `ViewerStage.qml`: `fgSource`/`origSource` follow `displayTier`, with a crossfade on upgrade,
  plus the new `viewer/LowTierChip.qml`. `SettingsPage.qml` and `prefs.*` get the quality row and
  the migration.
- No SQL is involved. The GUI thread only runs the planner (microseconds for 20 posts) and never
  blocks on I/O. QML only ever sees `/api/media/<ref>` paths.

## Alternatives considered

- **Just make `warm()` real with today's fixed plan:** fixes most cold steps cheaply. Do it first
  (phase 1), but it cannot choose tiers or adapt to flicking.
- **Always sample, never adapt:** this is Prefer speed. It looks soft on large screens when the
  connection is fast.
- **Progressive JPEG or partial decode of the original:** Gelbooru originals are mixed formats,
  and Qt's decoders do not paint partial frames. Rejected.
- **A global "low bandwidth mode" switch:** the meter detects this automatically. Rejected.

## Risks and open questions

1. Gelbooru gives no `file_size` and the CDN's Content-Length behavior is unverified. The size
   estimate relies on learned bytes per pixel until the first bytes arrive; a HEAD request for the
   current post's original costs one round trip.
2. Several media hosts (`img*.gelbooru.com`): measure per host, or per domain? Per host is the
   proposal, with a domain-level fallback for a new host.
3. Concurrency limit per host and Gelbooru's tolerance for speculative media requests (rate limits
   on media hosts are undocumented).
4. A 2 MB head start for the next video: allowed by the spec's "no speculative *full* video"?
5. 250 ms target: tune with the bench, perhaps 150 ms on fast connections.

## Phases and effort

Sizes, owner time and risk flags as defined in [Effort](README.md#effort). Qn is open question n above.

| Phase | Scope | Agent | Owner | Risk |
|---|---|---|---|---|
| 1. Make warm real | The existing plan through `DerivativeService` with priority and cancellation, pre-decoding of the next post | Done | | |
| 2. Meter and planner | `bandwidthmeter`, `prefetchplanner` with unit tests, `ViewerPrefetch`, Balanced mode, the Settings migration | M | Q2, Q3, Q4 | `live` (Q1, Q3) |
| 3. UI and bench | Low-tier chip, O key, debug overlay, `bench_viewerprefetch` with the fake upstream | S | Q5; light feel | None |

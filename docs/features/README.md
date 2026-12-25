# Feature designs

Design proposals for Panbooru written on 1 December 2026, after the owner reviewed a first list of
ideas. Each document covers what the owner asked for, the design with mockups, how it fits the
architecture (see [NATIVE-PLAN.md](../NATIVE-PLAN.md)), alternatives, open questions and rough
phases. The Status column was last checked against the code on 17 December 2026.

Mockups are QML built from the app's real `Panbooru` module and rendered to PNG; see
[mockups/README.md](mockups/README.md) for the kit, the render command and the UI principles they
follow. They use abstract placeholder art, never library content.

## Features

| Feature | Status | Headline decision | Mockups |
|---|---|---|---|
| [For you](for-you.md) | Not started | A shelf at the top of a blank New search view, grouped as artists, characters, tag combinations and "from your albums". Every card gives one reason ("You've saved 41 posts by wlop"). Scored by how much more often you save a tag than Gelbooru has it, weighted toward recent saves. | 5 |
| [Visual search](visual-search.md) | Not started | A "Similar" card in the viewer panel and a Similar view. Quiet album suggestions and dropping an image to search by it. ONNX Runtime on a low-priority worker; brute-force search over fp16 vectors. | 9 |
| [Find on Gelbooru](../superpowers/specs/2026-12-22-find-on-gelbooru-design.md) | Built (25 December 2026) | Drop or paste an image to find its Gelbooru post: first by the exact file, then through SauceNAO with your own key. Recent posts are missing from SauceNAO and found only by the exact file; heavy crops and screenshots are not found. | 6 |
| [Search field](search-field.md) | Partly built: colored tags and OR groups. Live count and zero-result hints are left. | Tags colored by category as plain text (no pills). A live count beside the query. For zero results, "No posts" in the count plus a wavy underline on the tag that causes it, with a hover explanation. | 6 |
| [Command palette](command-palette.md) | Not started | Cmd+K over views (open and recently closed), albums (Tab searches inside one), saved searches, settings and context actions. `>` filters to actions; shortcut caps follow the user's bindings. | 5 |
| [View lineage](view-lineage.md) | Not started | Children are indented under their parent, and connecting lines show only while a family is hovered. Close branch, Close others and "close stale views". Closing a parent moves its children up. | 4 |
| [Tag blacklist](tag-blacklist.md) | Built, without the alias and unknown-tag check | One tag per line, in a global list and a per-workspace list, with a per-workspace switch for the global one. Gelbooru searches send the tags as `-tag` (fixed per search, so totals and review progress stay exact); albums and favorites blur matches. | 5 |
| [Metadata refresh](metadata-refresh.md) | Not started (only tag categories refresh) | Hybrid: small tag changes apply automatically as revisions. Rating changes, replaced files and large tag removals wait for review. "Deleted on Gelbooru" after two clean checks at least 24 h apart. Safe mode uses the stricter rating. | 6 |
| [Library stats and tasks](library-stats-and-jobs.md) | Partly built: the task popover lists failures first and a Recent section. Album info, Storage and the Tasks page are left. | An info panel per album (space used only by that album vs shared). A Storage page with a size breakdown, albums by size and growth per month. A separate Tasks page with running, failed and finished tasks, reached from the task strip. | 4 |
| [Related posts and reading](related-posts-and-reading.md) | Not started | A glass strip of parent and child posts that appears only when relations exist. A reading mode that scrolls or turns pages. Pools have no API: `pool:<id>` works, membership needs the HTML page. | 4 |
| [Slideshow](slideshow.md) | Built (25 December 2026), without the idle screensaver (phase 2) | No shuffle toggle: it plays the view's order, and Random sort already exists. Auto-hiding glass bar, a hairline progress line, videos play to the end (capped), an in-app idle screensaver. | 4 |
| [Smart prefetch](smart-prefetch.md) | Partly built: neighbors preload (phase 1). Prediction, bandwidth meter and the Sample chip are left. | Neighbor warming was a no-op; making it real is phase 1. Then a prediction based on viewing direction and dwell time, a bandwidth estimate per host, and choosing the image size from the expected wait. A quiet "Sample" chip; one "Image quality" setting. | 2 |
| [Color sort and filter](color-sort.md) | Not started | Hue and Brightness in the sort popover (Explore: loaded posts only; collections: the whole library), plus 11 color swatches to filter by. | 3 |
| [Album picker](album-picker.md) | Built, except "Next after add" | Albums the post is in above a separator line, the rest below; no check marks. Quick add owns each row's right edge. A focused "Find or create album" field; clicks show at once and save in order. | 1 |
| [Drag and hover actions](drag-and-hover-actions.md) | Partly built: hover keys and dragging files out. Tile pulse and pill, the fanned stack, dropping or pasting links and file promises are left. | Keys act on the hovered tile, or on the whole selection when it is under the pointer. Drag tiles out as files; drop or paste Gelbooru links to open them. | 4 |
| [Export, import and sharing](interop-and-sharing.md) | Partly built: sidecars and embedded tags (through search downloads), importing a Panbooru download folder. The Export and Import sheets, sharing, CBZ, web gallery and other apps are left. | One Export sheet (Files with sidecars, CBZ, Web gallery, Panbooru) and one Import sheet (Panbooru, Hydrus, Eagle, gallery-dl folder). Album sharing as a small link file (default) or a full package. | 7 |
| [Search downloads](search-downloads.md) | Built (13 December 2026) | Download a whole search or saved search into a plain folder, in Downloads or a chosen folder, never into the library. A durable task that walks by id (past Gelbooru's 20,000-post cap), pauses and resumes. A Panbooru manifest makes the folder importable into another Panbooru. | 0 |
| [Other boorus](../superpowers/specs/2026-12-17-multi-booru-design.md) | Built (December 2026): Gelbooru-engine sites added in Settings (Safebooru, TBIB, Xbooru, HypnoHub, Rule34.xxx or any address that passes the probe); search, save, import and download from one booru at a time. Multi-Booru, a switch in the booru menu and the filter list, asks every usable booru at once and shows one feed without duplicates, marks boorus that failed and matches tag names per booru. | Add a site by its address; the app probes it first. Each view and saved search belongs to one booru or is Multi-Booru; each import and download belongs to one booru. Posts are told apart by a key (`rule34.xxx:123`), so the same number on two sites never clashes. Limits: on other boorus tag categories are looked up one tag at a time with caps, so some tags stay uncategorized for a while; rule34.xxx has no General or Sensitive rating; safe workspaces search Gelbooru only; a Multi-Booru search can't be added or downloaded as a whole; a failed icon fetch is not retried. | 0 |
| [Local folders, auto-tagging, other boorus](local-sources-and-autotagging.md) | Not started | Folders are copied in (an APFS clone). The tagger suggests tags at once, and a SauceNAO match (opt-in per folder) replaces them with the real Gelbooru post. A review screen handles uncertain matches. | 7 |

Research notes behind these: [boorus](research/boorus.md) (25 sites by engine, API facts, adapter
order), [interop formats](research/interop.md), [Gelbooru API, SauceNAO and models](research/gelbooru-and-models.md).

## Effort

AI agents write the code, so phases are not estimated in developer days. Each phase gives three
things instead: how long an agent gets, how much of the owner's time it needs, and its risks.

**Agent size.** The size is also the agent's time box. An agent that reaches twice its box
stops, commits nothing half-finished and reports what is blocking it, so the phase can be
re-planned or split.

| Size | What it is | Time box | Calibration (built, agent time from the commit history) |
|---|---|---|---|
| XS | A direct change, no plan | 30 min | Album picker split list (about 0.2 h); safe-mode tag suggestions (about 0.3 h) |
| S | One short plan | 2 h | Gelbooru notes (about 1.3 h); phone layout, first part (about 1.5 h) |
| M | One full plan with tests and a review | 4 h | Tag blacklist (about 3.5 h); search downloads (about 3.4 h); gesture physics (about 3.4 h, before tuning) |
| L | Several plans, or tracks in parallel worktrees | 1 day | Compose app milestones 1 and 2 (about 3.9 h, in parallel) |
| XL | Too big for one go | | Split it until every part is L or smaller |

Agent time was measured between commits, leaving out gaps over 90 minutes, so the
figures leave out the design work before the first commit. Lines of code do not predict the
size: the Compose milestones added 17,000 lines in about the time gesture physics took for 3,500.

**Owner time.** This is the scarce part.

- **Decisions:** the design's open questions that must be answered before or while building,
  written as Q1, Q2 and so on.
- **Feel:** none; **light** (one look in the running app); **heavy** (motion, gestures or layout
  that will be tuned over several rounds after the build, like the viewer swipe).

**Risk flags.** These decide how the work is checked, not how long it takes:

| Flag | Meaning | Check |
|---|---|---|
| `migration` | Changes the schema | Try it on a copy of the library first (AGENTS.md) |
| `network` | Adds a host to the destination policy or a new kind of request | Review the policy change on its own |
| `dependency` | Adds a library or a model download | Owner approves the size and packaging |
| `live` | Behavior of an outside service is unverified (Gelbooru, SauceNAO, Hydrus, Komga) | Check against the real service before building on it |
| `platform` | macOS-, Linux- or Android-specific code | Build and run on each platform it touches |
| `invariant` | Touches an AGENTS.md invariant (safe mode, secrets, QML and URLs, TypeScript parity) | A separate review agent |

## Problems in the current code found along the way

Found independent of any feature. Five are fixed; parent and child metadata is still missing (25 December 2026):

- Fixed (`f107fba`): `ViewerSupport::warm()` was a no-op ("Cache warming went with the HTTP
  layer"), so every step to a remote post fetched cold. The viewer preloads neighbors again.
  ([smart-prefetch](smart-prefetch.md))
- Fixed: `gelboorunormalize.cpp` `totalCount()` dropped `count == 0`, so a real zero looked the same as
  a missing count. ([search-field](search-field.md))
- `gelboorunormalize.cpp` drops `parent_id` and `has_children`. ([related-posts-and-reading](related-posts-and-reading.md))
- Fixed: saving the same post again after its tags changed on Gelbooru created a second item, because
  the metadata hash includes the tags (`itemstore.cpp`). It now finds the item by source and id. ([metadata-refresh](metadata-refresh.md))
- Fixed: the gallery drag put post JSON on `text/plain`. It now carries the post payload and
  `text/uri-list` only. ([drag-and-hover-actions](drag-and-hover-actions.md))
- Fixed: collection Random order was always the same: the pages passed no seed, and a seed would only
  have rotated about 16 groups of ids. Every Random search now draws a new order.
  ([slideshow](slideshow.md))

## Settled between designs

- **Cmd+K** belongs to the command palette. View lineage's "Go to view" becomes the palette's
  Views section.
- SauceNAO has its own request kind that reaches one address ([Find on
  Gelbooru](../superpowers/specs/2026-12-22-find-on-gelbooru-design.md)). Other designs still need **new hosts** in the destination policy (Hugging Face for model
  downloads, which redirects to a CDN). Decide once: allow one rechecked redirect hop, or host the
  pinned model files ourselves.
- **ONNX Runtime** is shared by visual search and the local tagger: one dependency, one worker, one
  model-download path.

## Not covered here

- Skipped by the owner: offline views, Spotlight indexing. Deferred: sync between devices.
- Proposed in the first list but not yet discussed: followed tags with an inbox, near-duplicate
  detection (the pipeline is sketched in [visual-search](visual-search.md)), personal tags and notes,
  smart albums.
- Noted for later (21 December 2026): a plain-language query language, where a search reads as a
  sentence: "top scoring videos rated general, from the past week, on Gelbooru, ignoring the
  blacklist". It came up as a design for the filter controls; the owner didn't want grammar as a GUI
  but liked it as something to type.

# Search bar and filters redesign

Design agreed with the owner on 21 and 22 December 2026, after eleven mockup rounds. The clickable
reference mockup is `2026-12-22-search-bar-filters-mockup.html` next to this file (open it in a
browser). Where this text and the mockup differ, this text wins; the mockup shows Explore with one
booru only and uses stand-in letters for booru icons.

## Why

The top row had grown to a sidebar toggle, a back/forward pill, a save button, the query, a post
count, a "Blacklist on" pill, five filter icons (two of them with a blue count badge that meant
"nothing filtered"), a Search button, a separator and a gallery options button. The owner: "The
search bar row is now getting very cluttered." The bar should show the query and only what the
owner chose to keep in sight; everything else is one click away in a compact list.

## Goals

- One slim search bar in which the query leads.
- The owner picks which filters stay in the bar (pins). Changing the order is always quick.
- A filter list that is small, readable without learning symbols, and needs little mouse travel.
- Motion on this panel (the owner asked for it; an exception to the no-animation default).

## Non-goals

- No change to what a search sends, to query editing, autocomplete, tag colors, OR groups, the
  selection bar or the tag match card.
- No redesign of the compact layout (window under 700 px, or a phone): see "Narrow windows".
- The plain-language query language (noted in `docs/features/README.md`) is not part of this.

## Anti-goals

Things the owner rejected during the rounds; do not drift back to them:

- A tall form of labelled rows with text chips, or large tiles per filter.
- Invented symbols that must be learned, and icons in several visual styles.
- Text in the bar that appears or disappears with the window width; long labels in the bar.
- A popover that opens beside the list (extra mouse travel).
- A separator line between an open section's row and its choices.
- Empty space reserved for hover names.
- Thumbnail size and rounded corners in the filter panel.
- Circular hover backgrounds inside rounded rows.
- Icon transitions that bend one icon's strokes into another's (crumpled in-between frames).

## Constraints

- Project invariants in `AGENTS.md` apply. QML never builds post keys or URLs; booru icons come
  only from `image://booru/<id>`.
- No "·" separators in UI text.
- Filters still stage: Rating, Media and Posted wait for Search. A view keeps its booru.
- The system's reduced-motion setting turns every animation here off (`reducedmotion.h`).
- `SearchRow` keeps its public properties and signals, so `ExplorePage` and `CollectionView` keep
  working with small changes only.

## Approaches

1. **Rework `SearchRow` in place, new parts in their own files (chosen).** `SearchRow` stays the
   owner of the draft state and of the signals. Its row layout is rebuilt, and the new parts are
   separate components (bar item, filter list, list rows, animated order icon). Pages change very
   little. Trade-off: `SearchRow.qml` stays large.
2. **A new `SearchBar` component replacing `SearchRow`.** Cleaner file, but every signal, the query
   editor, autocomplete and the tag card would move or be duplicated, for no visible gain.
3. **Tidy only** (drop the misleading badges, shrink Search to an icon, keep five icons). Rejected
   by the owner as still busy.

The owner left the how to the builder; 1 is the builder's call recorded here.

## The top row

Left to right, desktop (not compact):

1. **Navigation pill**: one pill, 38 px high, holding the sidebar toggle, Back and Forward (three
   30 px buttons). It replaces today's separate `SidebarToggle` circle and `NavPill`. Under 700 px
   window width the toggle is left out, as today. It stays in `AppShell`, above the page loader.
2. A **6 px gap**. `Shell.navInset` shrinks accordingly; the other pages (Albums, Saved, Settings,
   collection headers) follow it.
3. **Search bar**: one pill, 38 px high, fully rounded, field colors. Inside, left to right:
   - save-search button (bookmark; blue when saved; hidden where `showSaveSearch` is false),
   - the query input (takes the remaining width; it shrinks first),
   - the post count ("42 posts", or "42/49 posts" when the blacklist hid some; unchanged),
   - failed boorus of a Multi-Booru search (today's crossed-out icons, always shown),
   - the pinned filter items,
   - the filter button (sliders icon),
   - the search button (magnifier icon; fills with the pending color while the draft differs from
     the applied search; same rule as today's Search button). A 4 px gap separates it from the
     filter button, so the two filled circles never touch when the list is open and a search
     is pending.

Removed from the row: the "Search" text button, the "Blacklist on/off" pill, the separator, the
gallery options button, the booru chip at the field's left, and the opaque backing behind the row
while it floats (the pill is its own opaque surface). Hide-on-scroll is unchanged.

**Selection bar** (builder's call, not shown to the owner): during a multi-selection the bar's
contents are replaced by today's selection controls inside the same pill shape, in the toolbar
colors, so it is opaque over thumbnails without the old backing. Its controls and behaviour do not
change.

## Narrow windows

Builder's calls, not shown to the owner in a mockup:

- **Compact (under 700 px, or a phone)** uses the same pill, without pinned items. The filter
  button opens today's `FiltersSheet`, whose rows open today's popovers; the search button shows
  only while the draft is dirty, as today. So there is one row layout, and the old popovers stay
  for the sheet only.
- **A desktop window that is too narrow for everything** (a wide sidebar in a small window): the
  query never gets narrower than 120 px. To keep that, the post count hides first, then all pinned
  items together (the bar then behaves as if nothing were pinned, and the badge counts every
  changed filter). No animation is needed for this width-driven change.

## Filter items in the bar

Only pinned filters show in the bar. Pins are one preference for the whole app (Explore, Favorites,
albums), stored in `Prefs` (key `panbooru-search-pins`, default `["rating", "order"]`). A pinned
filter that a page does not have is skipped there. Order in the bar is fixed: Rating, Media,
Posted, Order, Booru, Blacklist.

An item is 30 px high with 7 px side padding; an item that is only an icon is a 30 px circle.
A changed filter's item gets a filled, outlined look (`set`); an item whose popover is open gets
the active fill. Items never contain text; Posted shows no label either.

| Filter | In the bar | Click |
|---|---|---|
| Rating | shield icon, then four 7 px dots, 3 px apart (5 px after the shield), in fixed positions (General, Sensitive, Questionable, Explicit; green, yellow, orange, red). Included: filled. Excluded: faint outline. | small popover |
| Media | three icons in fixed positions (image, play, film). Included: normal. Excluded: faint. | small popover |
| Posted | calendar icon; blue when a range is set | popover (presets, From, To) |
| Order | the current order's icon, animated on change | popover: list of orders with words |
| Booru | layers icon; the booru's own icon when the view is on a non-default booru; blue layers when Multi-Booru | today's `BooruMenu` |
| Blacklist | eye icon; struck through when off | toggles at once, no popover |

The tooltip of each item is "<Filter>: <value in words>". The Blacklist item, and the Blacklist
row in the list, keep today's rich tooltip instead (`blacklistTooltip`: posts left out, the tags
left out and the ones not left out).

The **small popover** of Rating and Media has a title ("Rating", "Media") over the same controls
as the list row. Hovering or focusing a choice turns the title into that choice's name. "Reset"
appears at the title's right while the filter is changed. A popover opened from an item stays open
until clicked out of or Escape, also when the filter returns to its default.

**Filter button badge**: the number of changed filters that are not pinned (blue badge, existing
`Badge` look). Hidden at zero.

## The filter list

Opens under the filter button, right-aligned to the bar, as a `Popover`. Width about 304 px.
Rows are 34 px high with a 10 px radius hover background. The distance from the panel edge to the
icons is the same on all four sides (16 px in the mockup); `tst_evenpadding` should cover it.

Each row: icon, name, its control, and a pin button at the right end (28 px rounded square, 3 px
inside the row on top, right and bottom; blue when pinned; tooltip "Keep in the search bar" /
"Remove from the search bar"). A changed filter's row icon is blue. The Order row's icon is
always the plain sort icon.

| Row | Control | Applies |
|---|---|---|
| Rating | four color dots (filled = included, outline in the dimmed color = excluded) | on Search |
| Media | three icon toggles (image, play, film) | on Search |
| Posted | value in words and a chevron; opens in place | on Search |
| Order | one icon per order, single choice | at once |
| Booru | booru icon, name and a chevron; opens in place | at once |
| Blacklist | a switch | at once |

- **Toggle rule** for Rating and Media is today's: a click flips one choice; flipping the last one
  off selects all.
- **At once** means: picking an order submits the whole draft (as pressing Search does). Booru and
  Blacklist emit today's signals (`booruPicked`, `multiToggled`, `leftOutToggled`,
  `blacklistToggleRequested`).
- **Hover names**: hovering or keyboard-focusing a dot or icon in the Rating, Media or Order row
  replaces the row's name with that choice's name ("Questionable", "Animated", "Top score") until
  the pointer leaves. No tooltip delay, no reserved space.
- **Hit areas** of neighbouring choices touch (no dead strip between them) and reach the full row
  height, without changing how they look.
- **Posted and Booru open in place**: a click anywhere on the row except the pin opens or closes
  it; only one is open at a time. The open section is one lighter, outlined, 10 px rounded box
  around the row and its choices, with no line between them, and 6 px of space above and below it.
  The row itself must not move when it opens. Posted holds the six quick ranges as chips, then
  From and To fields (today's validation and summary behaviour). Booru holds the Multi-Booru switch
  and the booru list with check marks, counts, the failed mark and Retry (today's `BooruMenu`
  content).
- **Blacklist row**: a click anywhere on it except the pin flips the switch.
- **Search button**: while the draft differs from the applied search, a full-width "Search" button
  in the pending color slides in at the bottom of the list. It submits and closes the list.
- The list closes on outside click or Escape. Staged changes stay staged.

### Which rows exist

- Rating: where `showRating`. **In a safe workspace Rating is hidden completely**: no row, no bar
  item (even if pinned), not counted in the badge. Typed `rating:` tokens are still absorbed as
  today. One case would otherwise be stuck: a view whose own rating filter has no General shows
  "This filter has no General ratings, and this is a safe workspace". That empty state gets a
  "Show General" button that adds General to the view's filter and searches (builder's call).
- Media: where `showMedia`. Posted: where `showDates`.
- Booru: where `showBooruChoice`, and also whenever the view is on a booru other than the default
  (today's `showBooruChip`), so a view on a switched-off or removed booru can still be moved.
  Blacklist: where `blacklistState` is not empty.
- Order: always. Favorites and albums have five orders ("Date added" first, their default); it
  needs its own icon (a new Lucide icon, builder's pick) and joins the Order row and popover.

### Entry points that used to target removed controls

- "Choose a booru" in an unavailable booru's empty state (`openBooruMenu`) opens the filter list
  with the Booru section open, or the Booru item's menu if Booru is pinned.
- A click on a failed booru in the bar does the same.

## Keyboard

Tab order in the bar: query, pinned items, filter button, search button. In the list: Up and Down
move between rows, Left and Right between a row's choices, Space or Enter toggles a choice or opens
a section, Escape closes the list and returns focus to the query. Details beyond this are the
builder's, consistent with `Popover` and `BooruMenu`.

## Motion

All with a strong ease-out (OutQuint unless noted) and all off under reduced motion.

| What | Motion | Time |
|---|---|---|
| List and popovers open | grow from the opener with a fade (scale 0.95, 6 px up) | 220 ms |
| List and popovers close | fade and shrink slightly | 110 ms |
| Posted / Booru section opens or closes | height, the 6 px margins, the box and the chevron together | 260 ms |
| Search button in the list | height slide | 260 ms |
| A bar item appears or disappears | width, padding and opacity; neighbours and the count slide | 260 ms |
| A rating dot or media icon changes state in the bar | fill / color fade | about 120 ms |
| Order icon changes (bar item only) | see below | about 600 ms |

Animations must end exactly at the resting layout: no jump when a leaving item is removed.

**Order icon.** The reference timeline is in the mockup (`DRAW`, `starPath`, `drift`, `flip`,
`morphFrame`). One warp, OutQuint over the whole duration, so the old icon is gone in roughly the
first 80 ms and the new one settles softly.

- Newest and Oldest: the arrow flips like a coin (vertical scale through zero) while the three
  lines slide 8 units, slightly staggered.
- Arrow icons otherwise: erased in reverse drawing order and drawn in drawing order (shaft, then
  the head opening from the tip; lines shortest first).
- Top score: the star blooms from a small round bud; its five points grow while it turns about 54
  degrees into place. Never drawn as a line.
- Random: its two arrows drift in from the left as whole shapes with a fade, the second slightly
  behind the first.
- Old and new overlap: the old icon leaves during the first 45% of the warped progress, the new
  one arrives from 20%.

Show the normal `Icon` at rest and the animated drawing only during a change, so the resting icon
is pixel-identical to the others. Qt Quick Shapes or a painted item: builder's call. The owner may
ask for a shorter duration after seeing it in the app.

## Thumbnail size and rounded corners

Both leave the search row on desktop and stay in Settings. New: View menu entries "Larger
thumbnails" and "Smaller thumbnails" with Cmd/Ctrl + and Cmd/Ctrl - (15 px steps within the
existing 110 to 300 range). The compact layout's filters sheet keeps its "Gallery options" row.

## Accessibility

- Every dot, icon toggle, pin and item has an accessible name and pressed/checked state.
- Rating is readable without color: fixed positions in the bar and in the list, filled against
  outline.
- Controls keep at least 3:1 contrast against their background in every state, including the
  unpinned pin and excluded dots (the mockup's values for those two are slightly too faint; raise
  them).

## Left to the builder

- Component split and names, the animated icon's technique, the "Date added" icon, exact colors
  where the mockup's contrast is too low, keyboard details.
- `tst_boorumenu` and `tst_evenpadding` refer to `booruButton`, `booruChip`, `ratingButton`,
  `navPill` and `sidebarToggle`; update them. Add tests for: pins preference and its default, the
  badge count, Rating hidden in a safe workspace, an order pick submitting the draft, the Search
  button appearing with a dirty draft, the row not moving when a section opens, and even padding.
- `docs/NATIVE-PLAN.md` gets the change; `docs/spec/` is a snapshot and is not edited.

## Checks the owner does

Feel is heavy here: the motion and spacing were tuned by eye in the mockup and will need a look in
the running app, especially the order icon's duration and the bar item animation.

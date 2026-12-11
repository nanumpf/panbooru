# Sidebar album banners

Status: design, 9 December 2026; revised 11 December 2026 (square cover instead of banner, see
"Revision"). Mockup: `docs/features/mockups/sidebar-albums/rows.qml`
(column B), rendered in `docs/features/img/sidebar-albums-rows.png`.

## Why

The owner wants the album's image to carry the sidebar's album list, and the sidebar to line up:
today the cover is a 25 px thumbnail, rows sit 20 px in from the edge ("too much padding on the
left"), and the header, New search and album rows each use their own left edge.

## Goals

- Each album row in the sidebar's ALBUMS section shows its cover as a banner across the whole row.
- One left grid for every sidebar row: icon or cover column at 6, text at 44 (row coordinates),
  with the list 8 px in from the sidebar edge, so icons sit 14 px from the edge (now 20).
- Every row kind (New search, views, ALBUMS header, albums, destinations) uses that grid.

Non-goals: the album picker (next), the Albums page cards, the Compose app's drawer.

Anti-goals: rows that are hard to read over a bright cover; a loud, decorated sidebar that
outshines the gallery.

## Approaches

Four were drawn (mockup columns A to D): A, a bigger 30 px thumbnail with a post count; B, the
cover filling the row as a banner; C, a 2x2 mosaic of the four cover slots; D, a two-up grid of
cover cards. The owner picked **B**.

## Design (B)

- **Row:** 42 px tall, 4 px apart, full list width, squircle corners (radius 9). The first cover
  slot (`Sidebar.coverSrc`, the face the album card leads with) fills it, cropped to fill.
- **Legibility scrim:** a horizontal fade from the sidebar color: about 90% opaque at the left
  edge, 60% at the middle, 25% at the right. Text never sits on a bare image. (A scrim for
  legibility, not decoration, so it fits "no decorative gradients".)
- **Name:** at x 44, `Theme.fontSize`, near-white (`#d6d9e0`), one line, elided.
- **Active:** the scrim lightens (about 40% / 6% in the middle and right), the name turns white
  and semi-bold, and a 1 px `#c4d0e4` outline.
- **Temporary (open, unpinned):** the dashed outline stays, lighter (`#8a93a3`) so it shows over
  an image.
- **Drop target:** today's look (fill `#34465a` over the banner at about 70%, `#90a9c5` outline).
- **Hover:** the scrim lightens a step (between rest and active).
- **No cover / unavailable:** a quiet `#1b1e25` row with the album icon centred in the icon column
  (x 6 to 36) and the name at 44.
- **Blacklisted cover:** the banner is blurred as `BlurredCover` does for covers today.
- **Close button, context menu, middle click, keyboard focus ring, tooltip, drop handling:**
  unchanged from `NavRow`.

## Alignment

- Sidebar list inset 8 (now 10); every `NavRow` puts its icon slot at 6, 30 wide (15 px icon
  centred), and its text at 44.
- ALBUMS header at x 6 (the cover edge). New search: icon centred in the same slot, text at 44.
- Views and destinations stay 33 px tall; album banners are 42.

## Left to the builder

- Whether the banner is a mode of `NavRow` or its own `AlbumBanner` component.
- The image size to request so the banner stays sharp at 2x (the cover face's preview size).
- Matching `MockSidebar` in the mockup kit to the new grid.

## Revision (11 December 2026)

Built and tried, the banner did not hold up; the owner chose a square cover on the left instead
(mockup column A, without the post count). The grid above stays. Album rows are now
`sidebar/AlbumRow.qml`:

- **Row:** 40 px tall, 2 px apart, NavRow's look: fill `#252a35` when active, `#1b1e25` on hover,
  transparent otherwise; radius 8.
- **Cover:** 30 px square (radius 7) in the icon column at x 6; the first cover slot, cropped,
  decoded once at 30 px times max(2, device pixel ratio) so resizing the sidebar never reloads it.
- **Name:** at x 44, `Theme.fontSize`, `#a5a9b4`, `#f1f1f7` when active; elided before the close
  button.
- **Temporary:** dashed outline `#424957`. **Drop target:** fill `#34465a`, outline `#90a9c5`
  (wins over active).
- **No cover / not loaded / failed:** a `#1b1e25` square with a `#282c35` border and the album icon.
  **Blacklisted cover:** blurred (`BlurredCover`).
- The banner, scrim and its colors above no longer apply.

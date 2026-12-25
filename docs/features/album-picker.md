# Album picker

The picker that opens from a tile's or the viewer's `book-image` button, Shift+S, or the
selection bar. It replaces the check-mark list of UI Decisions section 6; the rest of that
section (immediate saves, stays open for several albums, the quick add album, the toggle
behaviour of the button and S) still holds.

## What the owner asked for

- The quick add button sat left of the check mark, so rows of albums the post is not in had an
  empty gap at the right edge. Swapping them would look worse.
- Fills, outlines and badges for membership were tried and rejected; the split list was
  chosen: "split list, yeah".
- "S" on its own reads like part of a name: say what quick add is, not just its key.
- No separate list for choosing the quick add album: arm it in the main list.
- No "In" and "Add to" headings: "A separator line suffices."

## Design

![Left: just opened, the albums the post is in above the line, Wallpapers is the quick add album, the pointer on Night scenes. Right: typing a name no album has offers to create it](img/album-picker-picker.png)

- **Find or create album** is always the first row and has focus when the picker opens (not in
  the phone layout, where it would bring up the keyboard). Typing filters; Up/Down move the
  highlight, Enter acts on it. The highlight goes with the album it acted on, so a second Enter
  takes the change back, also when the pointer had highlighted the row; rows that come under a resting pointer do not take it. The first Escape
  clears the text, the next closes the picker. While the field has focus, S and Shift+S type
  letters: Escape or the button closes.
- **Albums the posts are in come first**, then a separator line, then the others. There are no
  check marks: the side of the line is the state. With a selection, an album only some of the
  posts are in stays above the line and says how many ("2 of 5"); clicking it adds the rest.
- **Clicking a row** adds the posts or removes them, and the row moves across the line at once.
  Saves run one after another in the background, so quick clicks on several albums all count.
  The list stays scrolled where it is. A failed save moves the row back and shows "Album could
  not be updated".
- **Quick add** owns each row's right edge, 2 px from the row's right, top and bottom: the green
  target icon on the quick add album, always shown; a muted one on the highlighted row
  elsewhere ("Quick add here", with the album shortcut in the tooltip). In the phone layout and
  on Android every row shows it, since a finger does not hover. The gallery's status pill says
  "Quick add to *album*".
- **Creating**: a name no album has (ignoring case) adds a last row, "Create album “name”".
  Clicking it, or Enter while it is highlighted, creates the album and adds the posts.
- **In the viewer** the picker offers quick add for the view the viewer was opened from. With a
  quick add album, S and the album button toggle the post in it (the button turns green while
  the post is in it, for Explore posts, and its tooltip names the album); Shift+S always opens
  the picker. An album that was deleted disarms and opens the picker. In an album or Favorites
  the viewer stays on its post while the picker is open, even when the picker takes that post out
  of the album; closing the picker then goes on to the next post. "Next after add" (UI
  Decisions section 6) is not built yet.
- **Whole-query selections** keep the "Add matching posts" heading and a plain list without
  quick add; choosing an album starts the import.

Rows stay 28 px with a 20 px cover 4 from the left, top and bottom and the name at 32; the
separator is a 1 px line in a 9 px row. In the phone layout rows and quick add buttons are 48 px
(the cover 14 from each edge, the name at 52) and the picker is 280 wide instead of 240, so that
names keep their room. Mockup: `mockups/album-picker/picker.qml`.

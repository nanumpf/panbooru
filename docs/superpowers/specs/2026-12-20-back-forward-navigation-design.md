# Back and forward without side buttons

## Why

Back and forward (`Shell.back()` / `forward()`) were reachable only with a mouse's side buttons,
Cmd/Ctrl+[ and ] and the View menu. Plain mice and trackpads had no direct way.

## Behavior

- **Pill:** ‹ and › in a pill of their own at the left of the page's top row, in the same spot on
  every page. It always shows: it stays when Explore's and a collection's search row scroll away,
  in selection mode and with the sidebar hidden. Only an open viewer covers it. A button with
  nowhere to go is dimmed. Not on Android (it has its own Back, and the phone layout decided
  against a Forward) and not in windows under 480 px, where the search row has no room for it.
- **Sidebar toggle:** a round button left of the pill hides and shows the sidebar (also
  Cmd/Ctrl+\ and the View menu). Under 700 px it opens the
  sidebar's drawer.
- **Trackpad swipe:** two fingers right goes back, left goes forward, whatever the natural-scrolling
  setting. A round arrow follows the fingers in from the page's edge and lights up once lifting
  will navigate; moving back before lifting cancels. The page does not slide.
- One gesture is at most one step. A gesture that starts vertical, or toward a side without
  history, is ordinary scrolling for its whole length. Momentum never navigates and does not
  scroll the new page.
- **Viewer:** unchanged. A swipe there still goes to the previous / next post. The swipe is also
  off while a popup, dialog or selection is open.
- Needs gesture phases (macOS; Linux where the desktop reports them). Mouse wheels never swipe.

## Approaches

- **One pill in `AppShell`, above the page; page rows leave `Shell.navInset` free (picked).** The
  owner asked for a separate, always-shown pill; the rows themselves scroll away.
- Buttons inside each page's row: they would disappear with the row.
- Buttons in the sidebar's brand row: crowded, and gone when the sidebar is hidden.
- The swipe filters the window's events (`SwipeNavigation`, like `MouseNavigation`) because
  `WheelHandler` drops purely horizontal events. `SwipeTracker` was not reused: its short-flick
  commit suits flipping posts, but over a scrolling gallery it would navigate by accident.

# Phone screens: finish the compact layout

Approved by the owner on 22 December 2026. Continues `docs/features/phone-layout.md`, whose first
half (drawer, search row, filters sheet, gallery, dialogs, menus) is built.

## Intent

Panbooru should be comfortable on a phone screen. Reference: Pixel 11 Pro, 1280 x 2856 pixels,
estimated at 411 x 918 logical pixels. The owner did not say why now, or what was wrong with the
earlier phone versions.

## Goals

- **Viewer:** tap shows or hides the controls. Swipe sideways for the next or previous post, down
  to close. Pinch or double-tap zooms. Details and tags open in a bottom sheet. Every
  keyboard-only action has a button.
- **Albums, favorites, saved searches:** fit the width, no sideways scrolling. Long-press opens
  the menu that right-click opens on desktop. Albums get Move up and Move down.
- **Settings:** a list of sections, each opening full screen with a back arrow (and Back). Labels
  sit above their controls.
- **Everywhere in compact:** touch targets of at least 48; nothing under the camera cutout or
  the gesture bar.

## Non-goals

- The Android build. Restoring it is the likely next step, and a separate decision.
- A tablet layout, iOS, new features.

## Anti-goals

- Anything moving or behaving differently at desktop widths (700 and wider).
- A forked phone copy of a desktop screen.
- New animations, other than content following the finger.

## Approaches

- **Finish the compact layout in the Qt app, Android build left out (picked).** Checkable in a
  narrow window today. Touch feel stays unproven until it runs on a phone.
- **Restore the Android build first.** Real touch feedback from the start, but reverses a removal
  made the same day.
- **A new phone app in another stack.** This work would not carry over to it.

## Checking

Each screen at 411 x 918 and 360 wide, and at 1280 for no change. Qt Tests cover the logic and the
layout. How gestures feel can only be judged on a phone.

## Left to the builder

Which viewer actions go in the overflow menu, paddings, swipe thresholds, order of work.

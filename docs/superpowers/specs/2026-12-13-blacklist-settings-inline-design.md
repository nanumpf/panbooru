# Blacklist settings: lists edited in place

## Why

Settings > Blacklist hides both lists behind dialogs and shows only a tag count, so the owner
can't see what is hidden in the current workspace without opening anything. The goal is to see
it at a glance and edit it in the same place.

## Goals

- Both lists are visible and editable directly in Settings > Blacklist, on desktop and phone.
- A line may hold several tags: spaces and line breaks both separate tags.

## Non-goals

- No change to what a tag does: each tag (or rating) still hides every post that has it.
  No combinations, exceptions or wildcards (docs/features/tag-blacklist.md, Decisions).
- No change to searches, blurring, the viewer or storage. The stored text is still the editor
  text as typed.
- No tag check (aliases, unknown tags); it stays a later step.

## Anti-goals

- A scroll area inside the scrolling Settings page.
- A pasted Gelbooru list being rewritten or flagged: it is taken as it is, with no note.

## Approaches

- **A. Tag preview under each list, editor stays a dialog.** Least work; still a dialog to edit.
- **B. Both lists edited in place (picked by the owner).** Most direct: see and edit without a
  click. Costs rebuilding the editor as a field and fitting two fields in the page.
- **C. One combined "Hidden in <workspace>" list.** Clearest summary, but hides which list a tag
  lives in, which makes editing confusing.

## Design

```
Blacklist
Gelbooru searches leave out posts with these tags.

Global                                    Use in Main  [on]
All workspaces that use it.
┌──────────────────────────────────────────────────────────┐
│ # body horror                                            │
│ gore blood guts                                          │
│ -comic monochrome                 Ignored: no exceptions │
└──────────────────────────────────────────────────────────┘
Main
Only in Main.
┌──────────────────────────────────────────────────────────┐
│ comic                                                    │
└──────────────────────────────────────────────────────────┘

In albums and favorites                           [Blur ▾]
```

### Settings > Blacklist

- The global list on top, the workspace's list below, always open. Same order on phone.
- The **Use in <workspace>** switch sits in the Global heading. Off: the global field stays
  editable (the list still applies to other workspaces) and is drawn dimmed.
- Saved as you type (600 ms debounce, as now); "Saved" flashes in the page header like other
  settings. Saving failures show the page's existing error.
- Removed: the two edit buttons and their tag counts, Clear and its undo toast, and
  `BlacklistEditorDialog`. Select all and delete empties a list; Cmd+Z undoes it.
- Settings search finds the section by the same words as today.
- Text fixes: the intro no longer says albums and favorites blur (that depends on the setting
  below); the "In albums and favorites" hint matches the app (a plain click opens the viewer
  still blurred; the Show pill reveals the post in place).

### The field

- One component used for both lists, made from the dialog's editor: category colors,
  the search field's autocomplete (same popover and keys), Cmd+Z.
- It grows with its content, with no maximum height (minimum about three lines), so the page is
  the only scroller and the autocomplete stays next to the caret. On phone, the line being typed
  stays above the on-screen keyboard.

### Tags per line

- Spaces and line breaks both separate tags. A line starting with `#` is a comment, whole line.
- Space types a space; accepting a suggestion inserts the tag and a space.
- Ignored terms (`-tag`, wildcards) are underlined one by one; the line's right end shows the
  reason, and both reasons if the line has two different ones.
- Pastes are inserted as they are: no splitting, no note, no Undo.
- `src/core/blacklist.cpp`: `parseList` tokenizes each non-comment line on whitespace; the
  "one tag per line" error goes; line errors carry the term's position so the field can underline
  it. `splitPaste` and its tests go. Existing stored lists (one tag per line) parse the same.

### Docs

- `docs/features/tag-blacklist.md`: Settings and Editor sections rewritten for the above;
  the "One tag per line" decision becomes "One tag per term" (the semantics did not change);
  the screenshots marked as outdated or replaced.

## Left to the builder

- Spacing, heading styles and how the dimmed state looks, within the existing Settings look.
- How the field keeps the caret line visible inside the page's scroll (desktop and phone).
- Whether `BlacklistController` needs changes beyond dropping what only the dialog used.

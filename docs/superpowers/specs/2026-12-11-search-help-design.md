# Search help panel

## Intent

The search syntax (excluding tags, OR groups, wildcards, meta-tags) is explained only in planning
docs. Someone using the app has no way to learn it. Add a small reference that opens from the
search field, on Explore, Favorites and albums. This is the first piece of in-app help; a wider
Help section may follow later and is not part of this.

## Goals

- A help button in the search row opens a panel of short "example, meaning" rows.
- The panel shows only what works where it is opened (Explore differs from Favorites and albums).
- Clicking an example puts it into the search field.

## Non-goals

- Help for anything other than search (shortcuts, albums, workspaces, imports).
- A Help page, a sidebar entry, or long-form text.
- Any change to how search itself parses or runs.

## Anti-goals

- The panel must never show syntax that does not work in the place it was opened.
- It must not get in the way of typing: it opens only when asked.

## Approaches

1. **Help button and panel in the search row (picked).** Stays in context, findable without a
   shortcut, reuses `Popover`.
2. Hints in the suggestion dropdown when the field is empty. Rejected: shows on every focus and
   disappears once typing starts.
3. A reference page in the sidebar. Rejected for now: takes the user away from the search being
   written; fits better once there is more than search to document.

## Design

**Button.** An `IconButton` with a question-mark icon, label "Search help", in `SearchRow.qml`
after the media filter button, same size as the other embedded filter buttons (30 x 30, icon 17).
On the phone layout the embedded buttons are hidden, so the filters sheet (`FiltersSheet.qml`) gets
a "Search help" row at the bottom that opens the same panel. `F1` while the search field has focus
also opens it. The panel counts toward `menuOpen`, so suggestions hide while it is open.

**Panel.** A `Popover` anchored to the button; on the phone layout it becomes a bottom sheet as
`Popover` already does when too wide. New file `src/app/qml/explore/SearchHelp.qml`. Title "Search
help", then grouped rows. Each row: the example in the monospace query style on the left, the
meaning on the right. No middle dots anywhere.

**Content.** One list in a QML data file (`SearchHelpData.qml` or a JS array in `SearchHelp.qml`),
each entry `{ example, meaning, group, where }` with `where` being `both`, `explore` or `local`.
The panel filters by the row's `localSyntax`. Text goes through `qsTr`.

| Group | Example | Meaning | Where |
|---|---|---|---|
| Tags | `blue_hair smile` | Posts with both tags | both |
| Tags | `-hat` | Posts without this tag | both |
| Tags | `{cat ~ dog}` | Posts with either tag | both |
| Tags | `{cat ~ -dog}` | Either with cat or without dog | both |
| Tags | `*_hair` | Any tag ending in _hair | both |
| Filters | `rating:g` | General only; also s, q, e | both |
| Filters | `score:>=50` | Score of 50 or more | both |
| Filters | `width:>=1920` `height:<1080` | By image size | both |
| Filters | `id:>1000` | By post id | both |
| Filters | `md5:abc*` | By file hash | local |
| Filters | `date:2024-05` | Posted in May 2024 | explore |
| Filters | `date:2024-05..2024-07` | Posted in this range | explore |
| Filters | `sort:random` | Random order | explore |

A closing note line, also filtered by place: on Explore, "Filters cannot go inside { } groups."; on
Favorites and albums, "date:, sort:, user: and similar are not available here." The builder must
check each row against `src/core/querytokens.cpp`, `tst_localquery` and docs/NATIVE-PLAN.md before
shipping it, and drop or fix any row that does not hold (for example whether `width:` and
`height:` pass through on Explore).

**Click to insert.** Clicking a row appends the example to the draft query with a separating
space (replacing nothing), closes the panel and focuses the field. It does not run the search.
Rows are reachable by Tab and activate with Enter or Space.

## Testing

- A Qt test loads the help data and checks: every entry has all fields, no entry contains a middle
  dot, and every `local` or `both` example parses without an "unsupported" explanation in the
  local query parser, while every `explore`-only example is flagged by it.
- `tools/dev/reload`, then by hand: the button and panel on Explore and on an album, click to
  insert, F1, Escape returning focus, and the phone layout row.

## Left to the builder

Exact icon artwork, panel width, row spacing, and the final wording of each meaning.

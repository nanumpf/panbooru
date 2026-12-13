# Blacklist settings: lists edited in place — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Settings > Blacklist shows both lists as editable fields in the page, and a list's tags are separated by any whitespace.

**Architecture:** `core::parseList` becomes term-based (whitespace-separated terms, each with its position). `BlacklistController` exposes those terms to QML and its text helpers work on the term at the cursor. The dialog's editor becomes `BlacklistField.qml`, used twice inline in `SettingsPage.qml`; the dialog, counts and Clear go.

**Tech Stack:** Qt 6, C++20, QML, Qt Test.

**Spec:** `docs/superpowers/specs/2026-12-13-blacklist-settings-inline-design.md`

## Global Constraints

- The database is touched only from `DbThread`; the GUI thread never runs SQL (unchanged here).
- No middle dot "·" in any UI text or doc.
- Build and test: `cmake --build --preset dev && ctest --preset dev` (warnings are errors).
- After the QML task: `tools/dev/reload` (a QML file is added and one removed, so it restarts).
- Commit per task, only the files the task touched; message ends with
  `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- Error messages keep their wording: "Ignored: no exceptions", "Ignored: no wildcards",
  "Ignored: unknown rating". "Ignored: one tag per line" is removed.

## Review Focus

- Lists saved before this change (one tag per line, blank lines, `#` comments, CRLF) give the
  same `BlacklistList` as before. Test in Task 1 (`parseOldFormatUnchanged`).
- Tabs and runs of several spaces between tags are separators, and positions still point at the
  right characters. Test in Task 1 (`termPositions`).
- `#` in the middle of a line (`gore #note`) is not a comment: `#note` is a tag. Test in Task 1.
- Autocomplete on a line with several tags completes only the term under the caret and keeps the
  rest of the line. Test in Task 2 (`suggestionReplacesTermOnly`).
- When the switch is turned off the global field stays editable and saving still works. Checked
  by the existing controller test for edits plus Task 3's manual check list.

---

### Task 1: Term-based parser

**Files:**
- Modify: `src/core/blacklist.h`, `src/core/blacklist.cpp`
- Test: `tests/tst_blacklist.cpp`

**Interfaces:**
- Produces:
  ```cpp
  struct BlacklistTerm {
      enum class Kind { Tag, Rating, Error };
      Kind kind = Kind::Tag;
      QString term;     // lowercase tag, or normalized rating; empty for errors
      QString message;  // errors only, same wording as before
      int line = 0;     // 0-based line index in the text
      int start = 0;    // offset of the term's first character in the whole text
      int length = 0;   // characters of the term as typed
      bool operator==(const BlacklistTerm &) const = default;
  };
  struct ParsedBlacklist { BlacklistList list; QList<BlacklistTerm> terms; };
  ParsedBlacklist parseList(const QString &text);
  ```
  `BlacklistLine`, `SplitPaste` and `splitPaste` are removed. Blank and `#` lines produce no
  terms (a line is a comment when its first non-space character is `#`).

- [ ] **Step 1: Rewrite the parse tests.** Replace `parseLines`, `parseEmpty` and the
  `splitPaste` tests with:
  - `parseTerms`: `"# taste\nGore  blood\n\n  long_hair\trating:e \r\n-comic blo*d rating:nope\ngore #note"`
    gives terms, in order: Tag gore (line 1), Tag blood (1), Tag long_hair (3), Rating explicit (3),
    Error "Ignored: no exceptions" (4), Error "Ignored: no wildcards" (4), Error "Ignored: unknown
    rating" (4), Tag gore (5), Tag #note (5). `list.tags == {gore, blood, long_hair, #note}`,
    `list.ratings == {explicit}`.
  - `termPositions`: for `"a\n  bb\tccc"`, terms have (line, start, length) (0,0,1), (1,4,2),
    (1,7,3); for `"x\r\ny"` the second term is (1,3,1).
  - `parseOldFormatUnchanged`: `"# c\ngore\n\nrating:explicit\r\nlong_hair"` gives
    `tags {gore, long_hair}`, `ratings {explicit}`.
  - `parseEmpty`: empty text gives no terms and an empty list.
- [ ] **Step 2: Run `ctest --preset dev -R tst_blacklist$`.** Expected: build fails (no
  `BlacklistTerm`).
- [ ] **Step 3: Implement.** Split on `\n` (drop a trailing `\r`), skip blank and comment lines,
  walk each line's non-space runs; classify each run with the existing rules (leading `-`,
  contains `*`, `rating:` prefix). Update the header comment ("terms separated by whitespace")
  and `BlacklistList::size()`'s comment (no more edit-button counts). Delete `splitPaste`.
- [ ] **Step 4: Run `ctest --preset dev`.** Expected: `tst_blacklist` passes; other blacklist
  tests may fail only where they use removed API (fixed in Task 2). `blacklistservice.cpp`
  builds unchanged (it only uses `.list`).
- [ ] **Step 5: Commit** `src/core/blacklist.*`, `tests/tst_blacklist.cpp`:
  "Blacklist: tags separated by any whitespace".

### Task 2: Controller and highlighter on terms

**Files:**
- Modify: `src/app/blacklistcontroller.h`, `src/app/blacklistcontroller.cpp`
- Test: `tests/tst_blacklistcontroller.cpp`

**Interfaces:**
- Consumes: `core::parseList`, `BlacklistTerm` (Task 1).
- Produces (QML-visible):
  - `Q_INVOKABLE QVariantList parseTerms(const QString &text) const` — one map per term:
    `{kind: "tag"|"rating"|"error", term, message, line, start, end}` (`end = start + length`).
    Replaces `parseLines`.
  - `Q_INVOKABLE QString termAt(const QString &text, int cursor) const` — the whitespace-free run
    touching `cursor` (cursor may sit right after it); empty on a comment line or between terms.
  - `Q_INVOKABLE QVariantMap acceptSuggestion(const QString &text, int cursor, const QString &name) const`
    — replaces that run with `name` (a leading `-` is kept) followed by one space, unless a space
    already follows it; `{text, cursor}` with the cursor after the space.
  - Removed: `splitPaste`, `typeSpace`, `replaceLine`, `clearWorkspace`, `undoClear`,
    `canUndoClear`, `globalCount`, `workspaceCount` (and `ListState::count`, the clear-undo
    members). Kept: `loaded`, `useGlobal`, `setUseGlobal`, `globalText`, `workspaceText`, `edit`,
    `flush`, `lookupCategories`, `tagCategories`, `clipboardText` (drop it too if Task 3's field
    no longer calls it; the plain TextArea paste is enough).

- [ ] **Step 1: Update tests.** Delete `pasteSplits`, `spaceStartsLine`, `replaceLine`, the
  Clear/undo test and count assertions (keep the save assertions around them). Add:
  - `parseTerms`: `c.parseTerms("# x\ngore -comic\nrating:e")` has 3 entries; [1] is
    `{kind:"error", message:"Ignored: no exceptions", line:1, start:9, end:15}`; [2] has
    `term "explicit"`.
  - `suggestionReplacesTermOnly`: `acceptSuggestion("gore insec blood", 10, "insect")` →
    text `"gore insect blood"`, cursor 12; `acceptSuggestion("gore insec", 10, "insect")` →
    `"gore insect "`, cursor 12; `acceptSuggestion("-insec", 6, "insect")` → `"-insect "`.
  - `termAtWord`: `termAt("gore insec", 10) == "insec"`, `termAt("gore insec", 4) == "gore"`,
    `termAt("gore  x", 5) == ""`, `termAt("# ins", 5) == ""`.
  - `lookupCategories` test (existing, with the fake server) passes a multi-tag line
    `"gore blood"` and expects both names in the request.
- [ ] **Step 2: Run `ctest --preset dev -R tst_blacklistcontroller`.** Expected: build fails.
- [ ] **Step 3: Implement.** `lookupCategories` collects `Kind::Tag` terms. `BlacklistHighlighter::highlightBlock`
  colors per whitespace run: whole line faint for `#` lines; per run, `rating:` muted, leading
  `-` faint then the rest in its tag color. Update the class comment's usage block.
- [ ] **Step 4: Run `ctest --preset dev`.** Expected: all pass except nothing QML-related
  (SettingsPage still references removed properties until Task 3, but QML isn't compiled into
  tests; if `qmllint`/qmlcachegen fails the build, do Task 3 before building).
- [ ] **Step 5: Commit** controller and its test: "Blacklist controller: terms, not lines".

### Task 3: Inline fields in Settings

**Files:**
- Create: `src/app/qml/components/BlacklistField.qml`
- Delete: `src/app/qml/components/BlacklistEditorDialog.qml`
- Modify: `src/app/qml/pages/SettingsPage.qml`

**Interfaces:**
- Consumes: Task 2's `parseTerms`, `termAt`, `acceptSuggestion`, `edit`, `lookupCategories`.
- Produces: `BlacklistField { controller: blacklist; list: "global"|"workspace"; label: string; dimmed: bool; scrollTarget: Flickable }`.

- [ ] **Step 1: Build `BlacklistField.qml`** from the dialog's field: the bordered `TextArea`
  with `BlacklistHighlighter`, the suggestion popup and keys (Up/Down, Tab/Enter accept, Escape
  dismisses), the wavy underline per error term (`from = start`, `to = end`). No Flickable and
  no height cap: height = max(3 lines, content). Per line, the right-end reason text joins the
  line's distinct messages with ", ". Space and paste are the TextArea's own (remove the custom
  Space and paste handling, `note`, `pasteUndo`). Load text from `controller.globalText` /
  `workspaceText` when `controller.loaded` turns true or the workspace changes, never while the
  field has focus. `onTextChanged` → `controller.edit(list, text)`, category lookup after
  600 ms. On focus loss → `controller.flush()`. `dimmed` sets the field's opacity to 0.55 (it
  stays enabled). On cursor moves, keep the caret line visible in `scrollTarget` (adjust its
  `contentY` using `area.cursorRectangle` mapped to the flickable; on phone also leave
  `Shell.keyboardHeight` free). `Accessible.name` = label.
- [ ] **Step 2: Rewrite the Blacklist section** in `SettingsPage.qml`:
  - Note: "Gelbooru searches leave out posts with these tags." plus a second line:
    "Space or a new line separates tags; # starts a comment line."
  - Heading row "Global" with `PbSwitch` "Use in %1" (Workspace.currentName) on the right, hint
    "All workspaces that use it."; then `BlacklistField { list: "global"; dimmed: !blacklist.useGlobal }`.
  - Heading "%1" (Workspace.currentName), hint "Only in %1."; then the workspace field.
  - "In albums and favorites" row unchanged except the hint:
    "How your own saved posts with these tags are shown. Blurred posts open blurred; Show reveals one."
  - Each heading/field wrapper keeps a `searchText` with the old keywords (blacklist, tags,
    global, workspace) so settings search still finds them.
  - Remove `BlacklistEditorDialog`, `clearWorkspaceBlacklist()`, the `CountButton` component if
    nothing else uses it, and the edit buttons.
- [ ] **Step 3: Build and reload:** `cmake --build --preset dev && ctest --preset dev && tools/dev/reload`.
  Expected: build and tests pass, reload exits 0 with no QML errors in `build/dev/dev-reload/app.log`.
- [ ] **Step 4: Commit** the three QML files: "Settings > Blacklist: lists edited in place".
  Leave the user this check list: typing and autocomplete in both fields; switch off dims the
  global field and it still saves; long list grows the page and the caret stays visible; phone
  layout with the keyboard up.

### Task 4: Feature doc

**Files:**
- Modify: `docs/features/tag-blacklist.md`

- [ ] **Step 1:** Rewrite "Settings > Blacklist" and "Editor" for the inline fields and
  whitespace-separated tags; remove Clear, the counts, the paste split and "Space starts a new
  line"; rename the decision "One tag per line" to "One tag per term" (semantics unchanged:
  each term hides every post that has it; several tags on a line are not combined). Mark the
  settings and editor screenshots as showing the earlier design until retaken. Update the
  Architecture fit line for `SettingsPage.qml` / `BlacklistField.qml`.
- [ ] **Step 2:** `tools/docs/build` succeeds.
- [ ] **Step 3: Commit** "Tag blacklist doc: lists edited in place".

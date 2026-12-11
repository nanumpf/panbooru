# Search field: colored tags, live count, early zero-result hints

The explore search field gains three quiet signals while you type: each tag takes its category
color (plain text, no pills), a small live result count sits right of the query, and when that
count is 0 the field says so and points at the tag responsible. Nothing pops up on its own, and
Search-to-update stays exactly as it is.

## What the owner asked for

- **Colored tags.** Gelbooru's approach: no pills or chips, pure text, but category colors in the
  bar: artist red, character green, copyright pink, metadata yellow, general blue. Unknown tags
  plain. Negated `-tag` and meta-tags (`score:>10`, `rating:`, `sort:`) styled sensibly.
- **Live result count.** "Yeah, that's a great idea." Debounced, quiet, in or near the field.
- **Zero results.** "Maybe no rigid popup that warns the user, but maybe something more minimal
  when the total count is detected as 0. Come up with multiple ways to inform the user early,
  without adding unneeded clutter."

## Status

Section 1 (colored tags) is built: `QueryHighlighter` and the `QuerySyntax` singleton in
`src/app/querysyntax.h` over the pure tokenizer `src/core/querytokens.h` (tested by
`tst_querytokens`). Beyond the table below, OR groups are styled: `{`, `}` and `~` in
`Theme.queryOr`, and broken syntax (an unbalanced brace, a `~` without a term on each side) in
`Theme.danger` with a wavy underline. Collection search also flags what the local search cannot
apply (parentheses, `or`, `score:`, `id:`, `date:`). Autocomplete works on the tag at the caret and
keeps its `-`, `{`, `~` and closing `}`. OR groups close themselves: typing `{` before a space or
the end inserts `{ ~ }` with the caret in the first slot, Space or a picked suggestion moves to the
second slot and then out of the group, Backspace in an untouched `{ ~ }` removes it, `{` over
a selection wraps the selected words in one group (`cat dog` -> `{cat ~ dog}`), and Search
tidies empty slots away (`{cat ~ }` -> `cat`). A group still waiting for a term is not underlined
while the field has focus. Explore colors through `SourceController.tagCategories`,
collections through the local tag cache only (`CollectionController.tagCategories`). Sections 2
and 3 (live count, zero-result hints) are not built.

## What existed before

The search field does **not** color tags. `src/app/qml/explore/SearchRow.qml` uses a plain
`TextInput` with one `color: Theme.text`. The category colors live only in the autocomplete popup
(`categoryColors`: artist/character/copyright/metadata/general, plus gray for deprecated) and in
the viewer tag panel. The sidebar colors a view title by its **first** tag only (UI Decisions §16).
There is no count while typing. The applied search already gets Gelbooru's total in
`searchFinished(..., total, ...)`, and the progress pill uses it (§27).

One backend detail matters here: `gelboorunormalize.cpp` `totalCount()` returns `nullopt` for
`count == 0`. So today "zero matches" looks the same as "no count given". This must change before
any zero-result signal can work.

## Design

![The field in use: colored query, live count, autocomplete for the tag at the caret](img/search-field-overview.png)

### 1. Colored tags

![Token kinds and their styling](img/search-field-colors.png)

| Token | Style |
|---|---|
| Known tag | Its category color: artist `Theme.red`, character `Theme.green`, copyright `Theme.pink`, metadata `Theme.yellow`, general `Theme.blue`. Deprecated tags gray (`#888f99`, the autocomplete value). |
| Unknown tag (not looked up yet, or still being typed) | `Theme.text`, plain. |
| Exclusion `-tag` | The `-` in `Theme.textFaint`. The tag keeps its category color. No strike-through: it would read as "deleted". |
| Meta-tag `key:value` (`score:`, `sort:`, `id:`, `width:`, `md5:` …) | Key in `Theme.textMuted`, the `:` and any operator (`>`, `>=`, `<`, `..`) in `Theme.textFaint`, value in `Theme.text`. Meta-tags are **not** yellow. Yellow means Gelbooru's *metadata* tag category (`highres`, `absurdres`), and mixing the two would mislead. |
| `rating:x` / `date:…` while typing | Meta-tag style until the space, when they become filters and leave the text (current rule). |
| Wildcard `*` | Meta-tag operator style (faint `*`). The rest is plain, because a pattern has no category. |
| Tag that empties the result | Wavy underline in `Theme.danger` (see section 3). |

Rules:

- Color comes only from data the app already has, so typing never waits on the network. Sources
  in order: the in-memory category map, then the `source_tags` cache (24 h), then a batched
  `lookupTags` for tags missing from both. Every autocomplete reply also fills the map, because
  autocomplete returns `{name, category, count}`.
- The token at the caret stays plain until it matches a known tag exactly. So `blue_h` does not
  flicker through colors while you type. A tag colors as soon as the space is typed or the
  autocomplete is accepted.
- Selection uses the current `#664d6a96` highlight. Selected text keeps its own color, so the
  categories stay readable while you select. If Qt forces one `selectedTextColor`, use `Theme.text`.
- Collection search (albums, Favorites) colors the same way. Categories come from the local items'
  tag data, so no remote lookups happen there.

**Implementation.** Replace the `TextInput` with a single-line `TextEdit` and attach a C++
`TagHighlighter : QSyntaxHighlighter` to `TextEdit.textDocument` (QQuickTextDocument). It lives
in `src/app` (QtGui is fine there, not in `src/core`) and is registered as a QML type:
`TagHighlighter { document: input.textDocument; categories: TagCategories }`. The tokenizer is a
pure function in `src/core` (`querytokens.h`: spans of {start, length, kind, name}) with a vector
test. It shares rules with the existing tag-at-caret logic that autocomplete replacement uses.

Why not an overlay (transparent `TextInput` with a styled `Text` drawn over it)? An overlay has to
track the input's horizontal scroll, preedit (IME) text, selection and font metrics exactly. It
drifts by a pixel at fractional scale, and the hidden glyphs still flash during IME composition.
The highlighter changes only character formats in the real document, so caret, selection, IME
preedit, undo and accessibility stay native.

What the `TextEdit` switch costs, all in `SearchRow.qml`:

- Single-line behavior: handle Return/Enter in `Keys` (already done for submit), strip newlines
  on paste (`onTextChanged` or an input filter), and use `wrapMode: TextEdit.NoWrap`.
- Horizontal scrolling: put the `TextEdit` in a clipped `Flickable` and keep
  `cursorRectangle` visible (`contentX` follows the caret). TextInput does this on its own.
- Re-highlighting is cheap (one block, under 100 tokens) and runs on the GUI thread with no I/O.
  When a category arrives, `rehighlight()` runs once per batch, not once per tag.
- Placeholder, focus ring, autocomplete key handling, the `-` prefix rule and `rating:`/`date:`
  absorption all carry over unchanged.

### 2. Live result count

![Count states](img/search-field-count-states.png)

- **Where:** inside the field, right-aligned after the query and before the filter buttons.
  12 px, `Theme.textFaint`, tabular figures, with a hairline divider before the icons. It never
  pushes the icons, and long queries scroll under it (the count area is reserved only while a
  count shows).
- **What it counts:** the **draft**, meaning the exact query and filters that Search would send,
  including the rating/media terms and the resolved date ids (`id:>=`/`id:<`, already
  pre-resolved in the background). The tag still being typed at the caret is **left out** until it
  is a complete known tag, or the caret leaves it. So typing `blue_h` never reports a false 0.
- **When draft = applied:** show the applied total from the last search. That costs no request.
- **Format:** `1,284`. Above 999,999 use a compact form, `6.2M`. Hover tooltip: `1,284 posts`,
  plus `(about 20,000 reachable)` when the count is above Gelbooru's paging cap. The research
  notes `limit*pid > 20000` errors, so the count can promise more than scrolling can reach.
- **Typing:** after **450 ms** with no keystroke, the old number gives way to three faint dots
  until the new count arrives. If it arrives within 150 ms, the dots never show.
- **Unavailable** (rate-limited, offline, no API key, upstream error): show nothing. Never show an
  error or a spinner in the field. The app's existing rate-limit indicator covers that state.
- **Empty query:** no count.

**Request discipline** (Gelbooru publishes no limits, see research A4):

1. Debounce 450 ms (inside the 400–600 ms range). Single-flight: a new draft cancels the
   in-flight count (`SourceController.cancel(token)`).
2. Cache per **normalized** query (sorted tags, lowercased, filters folded in). LRU of 200 entries
   with a 10 min TTL, in `SourceService`. Typing back to an earlier query costs nothing.
3. **Single-tag query with no filters:** use the autocomplete `post_count` already in the
   category map. No extra request.
4. Otherwise one `index.php?page=dapi&s=post&q=index&json=1&limit=1&tags=…` call, reading
   `@attributes.count`. Use `limit=1`, because `limit=0` is unreliable.
5. Count requests use their own low-priority `FetchKind` lane in `SafeFetcher`'s backoff
   (`count`). A 429 on a count never puts searches or media into backoff. While any lane is
   limited, counts pause entirely.
6. At most one count request per 1.5 s sustained (a token bucket, burst 2). If the bucket is
   empty, the newest draft waits. It is never queued behind older drafts.

### 3. Zero results: four options

![Four treatments of a zero count](img/search-field-zero-options.png)

| | Treatment | For | Against |
|---|---|---|---|
| **A** | Count slot reads **No posts** in `Theme.danger` | Already in view, needs no new surface, says it in words | Says *that*, not *why* |
| **B** | Search button's pending fill softens to a dim outline | Ties the warning to the action | Overloads the pending highlight, whose one meaning is "changed, not applied". It is easy to miss and does not say why. The spec forbids changes to the button's dimensions; this keeps them but muddies the signal. |
| **C** | Wavy underline on the tag that empties the result, with an explanation on hover | Says *which* tag; familiar spell-check idiom; no extra surface | Needs per-tag information (below) |
| **D** | One-row "Did you mean …" hint under the tag | Gives the fix directly | It is a popup appearing unasked, the kind of interruption the owner wants to avoid |

**Recommendation: A + C, with D folded into C.** The count says *No posts*, the culprit tag gets
the wavy underline, and the fix is offered in two places: the hover tooltip on the tag, and the
autocomplete when the caret goes back into it (its top row is the suggested tag, marked *Did you
mean*, and Tab accepts it). Nothing appears that the owner did not point at. B is rejected.

![Recommended: No posts in the count, wavy culprit, hover explains](img/search-field-zero-recommended.png)

![Fixing from the autocomplete, and the conflict case](img/search-field-zero-details.png)

**Finding the culprit**, cheapest first, after a draft count of 0:

1. **Unknown tag:** a tag with no category after lookup, or with `count == 0`, is the culprit at
   once. The tooltip says `No tag hatsune_mikku. Did you mean hatsune_miku`. The suggestion is the
   closest by edit distance (≤ 2) among `source_tags` names and the autocomplete reply for the
   tag's first 3 characters, preferring the higher post count. If no candidate exists, the tooltip
   is `No tag hatsune_mikku`.
2. **Conflict** (every tag exists): run leave-one-out counts, one per tag, newest tag first,
   cached and subject to the same bucket. Stop at the first tag whose removal gives > 0. The
   tooltip reads `No posts together. Without animated: 412`. Run this only for 2–6 positive tags.
   Beyond that, or if the bucket is dry, show A alone. Negated tags and meta-tags are never blamed
   for a conflict, because removing them only widens the result.
3. Filters (rating, media, dates) can be the cause too. If the tag query alone is > 0 but the
   draft is 0, the underline goes nowhere. Instead the active filter icon gets the danger tint and
   the tooltip `No posts with this filter`.

The underline clears as soon as the draft changes. Pressing Search anyway works as today: the
gallery shows the quiet **No results**.

### Interactions summary

| Input | Result |
|---|---|
| Typing | Colors apply per finished tag; count dots after 450 ms; count updates |
| Hover a colored tag | Nothing (tooltips only on the culprit, to stay quiet) |
| Hover the culprit tag | Tooltip with the reason and the suggestion |
| Caret into the culprit tag | Autocomplete opens with the suggestion first, marked *Did you mean* |
| Tab / Enter on it | Replaces the tag (existing insertion rules); count re-runs |
| Hover the count | `1,284 posts` (plus the reachable note when capped) |
| Escape | Closes autocomplete as today; the underline stays |

### Search help

A help button (circled question mark) sits in the field after the media filter, or F1 in the
field. On phones it is the "Search help" row of the Filters sheet, and the panel opens as a bottom
sheet. The panel lists example queries in two groups, Tags and Filters, each with its meaning,
and a closing note. The list depends on the place: Explore shows `date:` and `sort:`, Favorites
and albums show `md5:` instead and say which filters they cannot apply.

Clicking an example (or Enter or Space on it) appends it to the query as if typed and closes the
panel; it never searches. `rating:` and `date:` examples are staged into the rating and date
filters like typed ones. A safe workspace leaves out the `rating:` example, since a typed rating
changes nothing there. On phones, picking an example also closes the Filters sheet, so the field
shows the text with focus, as on desktop. Escape or F1 closes the panel and returns focus to where
it was opened from.

Focus starts on the first example; Tab or Up and Down move between them. The example column is as
wide as the longest example, so none is cut off. When the window is too short for every row (a
phone, or a short desktop window) the rows scroll between the fixed title and note; rows are at
least a touch target tall on phones.

The examples live in `src/core/searchhelp.cpp`. `tst_searchhelp` checks each one against the
query tokenizer for every place it is shown in.

## Behavior and rules

- The count and the zero hints never change the query or filters, and never submit (UI Decisions §2).
- In a safe workspace the count is what the safe search would return: the count request carries
  the same General-only intersection as search (`SourceService` already applies it).
- Album and Favorites search count locally (SQL count on DbThread, same debounce, no bucket). Zero
  hints work the same way, with suggestions drawn from the collection's own tags.
- Accessibility: the count is announced as `1,284 posts` through `Accessible.description` on the
  field, at most once per settled count. The culprit's tooltip text is added to the description.

## How it fits the architecture

- **`src/core/querytokens.{h,cpp}`** (new): tokenizer and normalizer for the cache key. Vector
  tests in `tests/`.
- **`src/backend/source/sourceservice`**: `count(query, filters)` returns `{count}`, with the LRU
  cache, the token bucket, and the `count` `FetchKind` through `SafeFetcher`. `totalCount()` must
  return `0` for a real zero (keep `nullopt` only for a missing field). The UI never sees the URL.
- **`src/backend/net/gelboorufetcher`**: a third backoff lane for counts.
- **`src/app/sourcecontroller`**: `count(query, filters) -> token; countFinished(token, ok, count)`.
  Plus `culprit(query, filters)`, which runs the leave-one-out sequence in the backend and answers
  `{tag, reason: "unknown"|"conflict", without?, suggestion?}`.
- **`src/app/tagcategories`** (new, GUI-side model): name → category map, filled from autocomplete,
  `tagCategories` and `lookupTags`, and emits `changed(names)`. Reads `source_tags` only through
  the existing async `tagCategories` (DbThread). Never SQL on the GUI thread.
- **`src/app/taghighlighter`** (new): `QSyntaxHighlighter`.
- **`src/app/qml/explore/SearchRow.qml`**: `TextEdit` + Flickable, count slot, underline drawn by
  the highlighter (`QTextCharFormat::WaveUnderline` with `underlineColor`), and the culprit
  tooltip (`PbToolTip` with rich text).
- **Schema:** none. `source_tags` already holds category and count.

## Alternatives considered

- **Pills/chips per tag.** Rejected by the owner and the UI principles.
- **Coloring the whole query in the first tag's color** (like the sidebar). Cheap, but loses the
  information that makes coloring useful.
- **Count below the field, or in the progress pill.** Below the field costs vertical space on a
  row that hides on scroll. The pill shows *viewed / total* for the applied search. Mixing draft
  counts into it would confuse.
- **Counting on every keystroke.** Too many full SQL searches upstream. Gelbooru throttles
  without telling.
- **Auto-correcting typos.** The spec says never alter the query automatically.

## Risks and open questions for the owner

1. **Request budget.** A count is a full upstream search. With the bucket at about 1 per 1.5 s and
   caching, a normal typing session costs 3–6 extra requests. Is that acceptable? An off switch
   would be *Settings › Gallery › Live result count*.
2. **Leave-one-out costs up to 6 more requests per zero.** Keep it, or only blame unknown tags (no
   extra requests) and let conflicts show plain *No posts*?
3. **`TextEdit` instead of `TextInput`** is the only real engineering risk: single-line scroll and
   paste need care. A spike of half a day should confirm IME (Japanese input) works with the
   highlighter.
4. **Compact numbers above 1M** (`6.2M`) vs. always full (`6,214,330`)? The progress pill uses
   full numbers.
5. Should meta-tag values be validated (e.g. `score:>abc` gets the underline)? This is proposed
   for later.

## Phases

1. **Colors** (2–3 days): tokenizer and vectors, category map, `TextEdit` switch, highlighter.
2. **Count** (2 days): `totalCount` zero fix, `SourceService::count` with cache, bucket and lane,
   field slot and states.
3. **Zero hints** (2–3 days): unknown-tag culprit with suggestion, tooltip, autocomplete *Did you
   mean* row; then conflicts via leave-one-out and the filter case.

# Explore: how many posts the blacklist hid

## Why

The owner wants to see whether the blacklist costs anything in a search without turning it off.

## Goals and non-goals

- Goal: the "Blacklist on" label says how many posts the blacklist removed from the whole search:
  "Blacklist on, 312 hidden".
- Non-goal: changing how the blacklist is applied. It stays sent upstream as `-tag` terms, so
  totals, progress and paging stay exact (tag-blacklist.md, Decisions).
- Anti-goal: a number that is only a guess, or one that grows as pages load.

## Approaches

- **A. Filter in the app and count what was dropped.** Rejected: brings back wrong totals,
  progress and short pages; only counts loaded pages. Benchmarked on 12 saved searches: one page
  saw 10 of 151 hidden posts, and extrapolating page 1 gave 283 instead of 151.
- **B. Difference of Gelbooru totals (picked).** Total of the search without the blacklist minus
  the total with it, from one extra request per new search. Exact on all 12 searches checked
  (Gelbooru's totals equalled the posts actually fetched). Unverified for searches of tens of
  thousands of posts.

## Design

- When the first page of an Explore search that sent blacklist terms arrives with a total, the app
  asks Gelbooru once more for the same search without the blacklist, one post, total only (same
  safe-mode rewrite and rating filter). Hidden = that total minus the page's total, never below 0.
- The label reads "Blacklist on, N hidden" (N with thousands separators) when N > 0; "Blacklist
  on" while the count is pending, after it failed, or when N is 0. The tooltip's first line reads
  "N posts left out of this search". The phone filters sheet shows the same label.
- The number belongs to the view and its search; later pages don't change it. A new search counts
  again. It is kept in memory only (not the checkpoint): after a restart it shows again once the
  search is re-run. "Blacklist off" views show no count.
- A failed count request is not retried and shows nothing.

## Left to the builder

- Names and where the request lives (a count call next to `SourceService::search`).

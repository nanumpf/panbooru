# Safe mode: hide explicit tag suggestions

## Why

In a safe workspace no unsafe post, cover or media reaches the screen, but Explore autocomplete
still suggests every tag, including ones that are almost only used on explicit posts
(SAFE-MODE-PLAN.md §5: "Autocomplete / tag lookup isn't filtered, because Gelbooru has no
per-tag rating"). The owner wants those suggestions gone too.

## Goals, non-goals, anti-goals

- Goal: in a safe workspace, Explore suggestions (and the blacklist field, which uses the same
  `SourceService::autocomplete`) leave out tags that are mostly explicit.
- Goal: a suggestion's count in a safe workspace is its General count.
- Non-goal: workspaces without safe mode. They behave as today and send no extra requests.
- Non-goal: the Compose app, including its copy of the migrations (owner's call, for now).
- Non-goal: typed queries. A typed tag still searches; the existing rewrite forces
  `rating:general`.
- Anti-goal: an unsafe tag shown because a check failed, timed out or hasn't run (fail closed).
- Anti-goal: a suggestion list that changes under the arrow keys.

## Approaches

- **Bundled tag list** (names or hashes, built offline): no runtime cost, but misses rare tags,
  goes stale, and makes the project a distributor of an extract of Gelbooru's database (EU
  database right, ToS). Hashing doesn't change that. Rejected.
- **Hosted list, crawled centrally and fetched live (signed):** full coverage, but adds the
  project's first hosted infrastructure and the same distribution question. Kept as a possible
  later layer that could feed the same cache.
- **In-app check per tag, cached, with a background warm-up (picked).** Each install asks
  Gelbooru itself, with the user's own key, only in safe workspaces. No server, nothing
  redistributed.

## Design

**Judging a tag.** Its General count is the `count` of a post search `<tag> rating:general` (one
request, no posts needed; use `limit=0` if Gelbooru returns the count with it, otherwise
`limit=1`). With the tag's total count from the autocomplete response:

- hidden when the General count is 0, or when General / total < 10%;
- otherwise shown. A small tag with some General posts stays: its name already appears on that
  post in a safe workspace.
- hidden when the post the check got doesn't carry the tag: the booru searched an alias as its
  target (Gelbooru: `yuri_sex` finds `yuri`'s posts), so the count isn't the tag's (added
  2026-12-18, schema 13 forgets the checks stored before).

The rule is a pure function in `src/core` (native behaviour, no TypeScript original) with unit
tests.

**Autocomplete in a safe workspace.** `SourceService::autocomplete` fetches suggestions as today,
then looks up each tag's stored check. Tags without a usable check are checked in parallel. The
reply goes out once all checks are back, or after 1.5 s; tags still unchecked then are left out
(their check keeps running and is stored). Failed checks leave the tag out. The reply carries
the General count as `count`. A newer request supersedes an older one as today.

**Cache.** A new table (migration) keyed by (source, name): General count, the total at check
time, and when it was checked. A stored check is used until the tag's current total differs from
the stored total by more than 20%, or it is older than 90 days. All SQL on `DbThread`.

**Warm-up.** From startup on, whatever the workspace's safe mode is, a background task in
`SourceService` walks Gelbooru's tag list by count, highest first, up to 20,000 tags, and checks
each tag that has no usable stored check. About one request per second; it yields to user requests,
pauses while the fetcher reports rate limiting and while Gelbooru is switched off or has no complete
credentials, and stores its progress so it resumes after a restart. When it has finished, it doesn't
run again; staleness is handled lazily by the 20%/90-day rule.
It is no job in the jobs table, but since 2026-12-18 it shows in the task bar and its popover
("Checking tags for safe mode", tags walked of 20,000) while it can run, without controls.

**Network.** All requests through the existing `GelbooruClient`/`SafeFetcher`.

**Compose.** Out of scope for now. Its `MigrationsTest` compares its copy of the migrations with
`src/store/migrations.cpp`, so it will report v10 as missing until the migration is copied there.

**Docs.** SAFE-MODE-PLAN.md §5: replace the "isn't filtered" line with this behaviour.

## Tests

With a fake Gelbooru: an explicit tag is hidden, a mixed tag is shown with its General count, a
failed or slow check hides the tag, a stored check is reused, a 20% total change re-checks, a
non-safe workspace's suggestions make no checks, and the warm-up runs in any workspace, resumes from
its stored progress, and pauses on rate limiting and while Gelbooru is switched off.

## Left to the builder

Table and column names, where the warm-up progress is stored, how the warm-up yields to user
requests, and whether `limit=0` works.

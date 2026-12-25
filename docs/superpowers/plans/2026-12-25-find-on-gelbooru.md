# Find on Gelbooru Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Drop, paste or pick an image and open its Gelbooru post: by exact file first, then through SauceNAO with the owner's key.

**Architecture:** `src/backend/lookup/` holds the image preparation, the SauceNAO client and the lookup service (a state machine for one lookup at a time). `SafeFetcher` gains one POST with its own `FetchKind`. A QML singleton controller turns states into properties; a C++ drop item, a dialog, a Settings section and a menu entry sit on top.

**Tech Stack:** Qt 6 (Core, Gui, Network, Quick), C++20, Qt Test.

**Spec:** `docs/superpowers/specs/2026-12-22-find-on-gelbooru-design.md`

## Global Constraints

- The POST reaches exactly `https://saucenao.com/search.php`; no other kind reaches that host; nothing comes from `BooruRegistry`.
- Never upload without a key, after an exact match (also one hidden by safe mode), or after a failed MD5 check.
- The upload is a JPEG of at most 1000 px on the longest side without metadata; the part is always called `image.jpg`.
- The key is `saucenao.api_key` in `SecretStore`, sent only in the form body. The key, file names, hashes and replies are never logged. The key never reaches QML.
- A match hidden by a safe workspace says only "No match found."
- One SauceNAO request per lookup, no automatic retry; reply cap 1 MB; limits are read from replies.
- Request: `output_type=2`, `dbmask=16777216` (Gelbooru, measured), `numres=4`, `hide=0`.
- New UI has no animation except the spinner; no middle dot as a separator; fits the phone layout (< 700 px, touch targets 48 px).
- Small edits in shared files (Shell, SettingsPage, Gallery, gelboorufetcher); new code in new files.

## Review Focus

- A folder, an unreadable or zero-byte file is dropped: "This file can't be read as an image.", with no request.
- A large PNG over the decode limit that is on Gelbooru: still found by its MD5; without a match a readable error, no upload.
- Retry after the matches failed to load from Gelbooru: no second SauceNAO search.
- Cloudflare answers SauceNAO's address with an HTML page: "SauceNAO can't be reached.", not "refused the key".
- The workspace changes while a lookup runs: the lookup ends, nothing of it shows in the next workspace.

## Tasks

### Task 1: the POST and its policy

**Files:** modify `src/backend/net/{safefetcher.h,destinationpolicy.*,gelboorufetcher.*}`; test `tests/tst_lookupnetwork.cpp` (new).

**Produces:** `FetchKind::ImageLookup`; `SafeFetcher::post(const QUrl &, FetchKind, const QByteArray &contentType, const QByteArray &body, QObject *context, Done, qint64 maxBytes) -> std::function<void()>` (the returned function aborts). `kImageLookupUrl` in the policy.

- [ ] Tests: the exact address is accepted with any destination list, also an empty one; `http`, another path, a query, a port, a subdomain, `gelbooru.com` are rejected; `Api`, `Media` and `Icon` reject saucenao.com, also when a booru's options try to name it for `ImageLookup`; `fetch`/`download`/`fetchRange` with `ImageLookup` and `post` with any other kind end in `POLICY_REJECTED`; a post through the fake server carries method, body and content type, no Referer or Cookie; a redirect, a private address and a reply over the cap fail; a 429 keeps its body; abort answers `ABORTED`.
- [ ] Run (fails to compile), implement, run (passes), commit.

### Task 2: the image and the SauceNAO client

**Files:** create `src/backend/lookup/lookupimage.{h,cpp}`, `src/backend/lookup/saucenaoclient.{h,cpp}`; tests `tests/tst_saucenao.cpp`, fixtures `tests/fixtures/saucenao/*.json`.

**Produces:**
- `LookupImage prepareFile(const QString &path, const std::atomic_bool &cancelled)` with `{md5, kind: Image|Video|Unreadable, tooLarge, QImage picture}`; `QImage lookupPicture(const QImage &)` (fits 1000 px, sRGB, on white, no text or profile); `QByteArray lookupJpeg(const QImage &)`.
- `SauceNaoReply parseSauceNao(int httpStatus, const QByteArray &body)` with `{Outcome: Ok|KeyRefused|ShortLimit|DailyLimit|Unreachable, matches: [{postId, similarity}], shortLeft, dailyLeft}`; `SauceNaoClient::search(jpeg, key, context, done) -> abort`.

- [ ] Tests: MD5 of a known file; GIF first frame; EXIF rotation applied and no EXIF, comment, ICC or file name in the JPEG; alpha on white; never above 1000 px; empty, missing and text files unreadable; video by content; an image over the pixel limit keeps its MD5; the reply fixtures (match, no match, refused key, short and daily limit, HTML page, truncated JSON); matches under the reply's minimum dropped, duplicates merged, id read from the gelbooru.com link when `gelbooru_id` is missing; the form body has exactly the five fields and the file.
- [ ] Run (fails), implement, run (passes), commit.

### Task 3: the lookup service

**Files:** create `src/backend/lookup/imagelookupservice.{h,cpp}`; modify `src/backend/services.cpp`; test `tests/tst_imagelookup.cpp`.

**Produces:** `ImageLookupService` with `lookUpFile(path)`, `lookUpImage(QImage)`, `lookUpPost(PostSource{md5, mediaRef, video})`, `retry()`, `cancel()`, `status()`, `keyStatus()`, `saveKey(key, Reply)`, `removeKey(Reply)`, `refreshKey()`, signals `changed()`, `found(postKey)`, `keyChanged()`. States: `Idle, CheckingGelbooru, AskingSauceNao, Matches, NoMatch, NoMatchVideo, NoKey, KeyUnreadable, LimitReached, KeyRefused, SauceNaoUnreachable, GelbooruFailed, Unreadable, TooLarge`.

- [ ] Tests: one per row of the outcome table; no upload without a key, after an exact match, after a hidden exact match, after a failed MD5 check; safe mode hides exact and SauceNAO matches as `NoMatch`; deleted posts left out before strong or weak is decided; cancel and replace drop the older lookup and abort its upload; retry resumes at the failed step without a second search; a safe-mode change ends the lookup; nothing secret in the log.
- [ ] Run (fails), implement, run (passes), commit.

### Task 4: an `id:` search is not cut by the blacklist

**Files:** modify `src/core/exploresearch.cpp`; test in `tests/tst_blacklistupstream.cpp`.

- [ ] Test: `searchBlacklistTerms("id:123", {}, list, false).terms` is empty; `id:>123` and `id:123 cat` still get the terms. Implement, commit.

### Task 5: controller, drop and paste

**Files:** create `src/app/imagelookupcontroller.{h,cpp}` (singleton `ImageLookup`), `src/app/imagedroparea.{h,cpp}`, `src/app/lookupimageprovider.{h,cpp}`; modify `src/app/appcontext.cpp`; test `tests/tst_imagelookupcontroller.cpp`.

**Produces:** `ImageLookup.{open, state, busy, message, detail, isError, canRetry, wantsSettings, picture, video, matches, searchesLeft, keySaved, keyUnreadable}`, `offers(post)`, `findPost(post)`, `paste()`, `retry()`, `close()`, `saveKey(key)`, `removeKey()`; signals `postFound(key)`, `keySaveFailed()`. `LookupInput::from(const QMimeData *)` decides what counts.

- [ ] Tests: MIME data with a local image file, a video file, image data, image data next to a web address, a file next to its icon, a web address only, text, a PDF, a folder, tiles dragged inside the app; `offers` for Gelbooru, another booru, a merged tile with a Gelbooru copy; the texts of every state; no property holds the key, a path or a URL.
- [ ] Run (fails), implement, run (passes), commit.

### Task 6: the window, Settings, menu and shell

**Files:** create `src/app/qml/shell/LookupDialog.qml`, `src/app/qml/shell/LookupDropZone.qml`, `src/app/qml/pages/ImageLookupSection.qml`; modify `AppShell.qml`, `SettingsPage.qml`, `Gallery.qml`, `Shell.qml`; test `tests/tst_lookupdialog.cpp`, `tests/tst_phonesettings.cpp`.

- [ ] Tests over the real module at 1280 and 411 px: opens at once without a transition, every state's text and buttons, four matches fit, a click and a tap open the post in a new view with the viewer, Escape and Android Back close and cancel, touch targets, the Settings section with and without a key, the tile menu entry on both layouts, paste outside and inside a text field.
- [ ] Run (fails), implement, run (passes), commit.

### Task 7: docs, review, both suites

- [ ] Design (status, measured results), features README, AGENTS.md, NATIVE-PLAN's allow-list line.
- [ ] Review by a separate agent, findings fixed with a test each; `ctest --preset dev`, `ctest --preset asan`, `tools/dev/reload`; merge when the bug hunt is in `native`.

# Booru Support Implementation Plan (Multi-Booru, part 1 of 2)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add Gelbooru-engine boorus in Settings and search, save, import and download from any single one of them, with Gelbooru-only use unchanged.

**Architecture:** A post is identified by an opaque key (`123` on Gelbooru, `rule34.xxx:123` elsewhere) everywhere outside `src/backend/source/`. A `BooruRegistry` holds one `BooruProfile` per booru; `SourceService` keeps one `GelbooruClient` per profile and translates Gelbooru query syntax for it. XML replies are converted to the JSON shape the existing normalizers read, so there is one normalizer.

**Tech Stack:** C++20, Qt 6 (Core, Network, Sql, Quick, Test), SQLite, QML.

**Spec:** `docs/superpowers/specs/2026-12-17-multi-booru-design.md`

**Scope:** steps 1 and 2 of the spec's build order. Steps 3 and 4 (merged feed, toggle, failed-booru marks, tag matching, hover card) are part 2, planned when this part is merged because they consume its interfaces. Until then the layers icon opens the booru menu on click, and the menu has no Multi-Booru switch.

## Global Constraints

- UI says **Booru**, code and database say `source`. Never use the middle dot character in UI, docs or mockups. No animations.
- Only `DbThread` touches the database; the GUI thread never runs SQL or blocks on I/O.
- All network access goes through `SafeFetcher`: HTTPS only, no redirects, checked and pinned DNS answers, no private addresses.
- URLs and keys never reach QML or logs. Credentials go only to the booru they belong to.
- Migrations are append-only. This plan adds version 12 only. Try it on a copy: `tools/dev/worktree-data <dir>`.
- Ported functions with vectors: add a vector case before changing behavior. `metadataHash` must stay byte-identical for existing inputs.
- The Compose app is out of planning: its store test compares migrations with `src/store/migrations.cpp` and will fail from version 12 on. Leave `compose/` alone.
- No test uses the network. No status text, hints or footnotes in the booru menu.
- Build and test: `cmake --build --preset dev && ctest --preset dev -R '^<name>$' --output-on-failure`. New `tests/tst_<name>.cpp` files are picked up automatically after `cmake --preset dev`.
- Work in a worktree on branch `booru-support` off `native`. End commit messages with the session's `Co-Authored-By` line.

## Facts about the sites (checked live, 17 December 2026)

- `safebooru.org`, `tbib.org`, `xbooru.com`, `hypnohub.net` answer without a key. `rule34.xxx` needs one; its API host is `api.rule34.xxx`, but `https://api.rule34.xxx/autocomplete.php?q=` answers without.
- XML posts carry `created_at`, `md5`, and `<posts count="N">`. JSON lacks `created_at` and the count. Empty numbers come as `score=""`.
- The tag API honors `name=` and **ignores `names=` and `orderby`, returning unrelated tags**. `autocomplete.php?q=` returns `[{"label":"hatsune_miku (115182)","value":"hatsune_miku"}]`, without categories.
- OR is `( a ~ b )`. TBIB returns 0 for every OR form. `rating:general` exists on safebooru.org and tbib.org, not on xbooru.com or hypnohub.net.
- Media directories are numbers on most sites (`/images/4449/<file>`), two hex pairs on hypnohub.net (`/images/b1/2e/<file>`). TBIB's file names are not the md5. xbooru.com serves from `img.xbooru.com` too.
- A missing key answers `<error>Missing authentication. ...</error>` (XML) or a bare JSON string, with HTTP 200.
- All serve `/favicon.ico` as `image/x-icon`.
- rule34.xxx, checked with a key: XML has the same attributes as the others (`created_at`, `md5`, `count`), `( a ~ b )` works (exact union), `{a ~ b}` returns 0, and `-tag`, wildcards, `id:<n`, `sort:id`, `sort:score`, `id=`, `name=` and notes work. A wrong key gives the same `<error>` as a missing one. Media comes from `api-cdn.rule34.xxx` and `api-cdn-mp4.rule34.xxx`, numbered directories, with or without a Referer. About a sixth of file names are not the md5.
- rule34.xxx rates posts only questionable or explicit: `rating:safe`, `rating:general` and `rating:sensitive` all return 0. Its search index lags behind the posts: excluding questionable and explicit returned 31 posts whose own rating is `q`.
- `sort:random:<n>` repeated its order on every site, except once on rule34.xxx, where two identical requests differed. Plain `sort:random` usually differs. Always send the seed, and rely on dropping posts by key, not on the order.

## Review Focus

1. **Odd pasted addresses** (`HTTP://WWW.Rule34.xxx/index.php?page=post`, a port, an IP, an address already added): normalized, or refused with a clear reason. Task 8.
2. **A wrong or missing key answered with HTTP 200:** reported as rejected credentials, never as "no results". Task 4.
3. **The same number on two boorus:** favoriting `rule34.xxx:5` must not mark Gelbooru's `5`. Task 2.
4. **A booru switched off or removed while its import or download runs:** the task fails with a readable message, can be retried after switching it back on, and nothing crashes. Task 10.
5. **Escaped and empty XML attributes** (`tags="&amp;#039; a&amp;b"`, `score=""`, `parent_id=""`): tags are decoded and missing numbers are absent rather than 0 or a parse failure. Task 4.

## File structure

| File | Responsibility |
|---|---|
| `src/core/postkey.{h,cpp}` (new) | Post key: booru + id, text form, post page URL |
| `src/core/booruprofile.{h,cpp}` (new) | `BooruProfile`, known sites, address parsing, JSON |
| `src/core/booruquery.{h,cpp}` (new) | Gelbooru query syntax to a profile's syntax |
| `src/backend/posthashes.{h,cpp}` (new) | md5 per remote post key, in memory |
| `src/backend/source/dapixml.{h,cpp}` (new) | XML reply to the JSON shape of `gelboorunormalize` |
| `src/backend/source/booruregistry.{h,cpp}` (new) | Stored boorus, default, usable, icons |
| `src/backend/source/boorusetup.{h,cpp}` (new) | Probe and add a booru |
| `src/app/booruscontroller.{h,cpp}` (new) | QML face of the registry and setup |
| `src/app/qml/explore/BooruMenu.qml`, `src/app/qml/components/BooruIcon.qml`, `src/app/qml/pages/BoorusSection.qml` (new) | Booru menu, icon with letter tile, Settings section |
| `sourceservice`, `gelbooruclient`, `tagsafety`, `destinationpolicy`, `gelboorufetcher` | Become per booru |
| `itemstore`, `itemservice`, `itemjson`, `album`, `notesservice`, `exportservice`, `jobservice` | Read and write post keys |
| `core/exploresearch`, `core/workspace`, `workspacecontroller`, `exploresearch`, `saved`, `collectioninput` | A search's booru |
| `collectionimport*`, `searchdownload*`, `sidecars`, `downloadmanifest` | Whole-search actions per booru |

---

### Task 1: Post key

**Files:**
- Create: `src/core/postkey.h`, `src/core/postkey.cpp`; add to `src/core/CMakeLists.txt`
- Modify: `src/core/viewernav.{h,cpp}`, `src/core/sidecars.{h,cpp}` and their callers
- Test: `tests/tst_postkey.cpp`, `tests/tst_viewernav.cpp`, `tests/tst_sidecars.cpp`

**Interfaces (produces, namespace `panbooru::core`):**

```cpp
inline const QString kGelbooru = QStringLiteral("gelbooru");
struct PostKey {
    QString booru = kGelbooru; ///< "gelbooru", else the site's host ("rule34.xxx")
    QString id;                ///< the booru's own id
    static PostKey parse(const QString &key); ///< no ':' means Gelbooru; splits at the last ':'
    QString toString() const;                 ///< bare id on Gelbooru; "" when id is empty
    bool operator==(const PostKey &) const = default;
};
/// https://gelbooru.com/... or https://<booru>/index.php?page=post&s=view&id=<id>; "" when the
/// booru is neither "gelbooru" nor a host name (a foreign source from an imported archive).
QString postPageUrl(const PostKey &post);
```

`viewerDownloadName` keeps its signature but names files by the bare id. `viewerExternalUrl` and the sidecars use `postPageUrl`; `sidecars.h`'s one-argument version is removed.

- [ ] **Step 1: Write the failing tests**

```cpp
void roundTrip() {
    QCOMPARE(PostKey::parse("123"), (PostKey{"gelbooru", "123"}));
    QCOMPARE(PostKey::parse("rule34.xxx:123"), (PostKey{"rule34.xxx", "123"}));
    QCOMPARE((PostKey{"gelbooru", "123"}).toString(), "123");
    QCOMPARE((PostKey{"rule34.xxx", "123"}).toString(), "rule34.xxx:123");
    QCOMPARE((PostKey{"rule34.xxx", ""}).toString(), "");
}
void pages() {
    QCOMPARE(postPageUrl({"gelbooru", "5"}), "https://gelbooru.com/index.php?page=post&s=view&id=5");
    QCOMPARE(postPageUrl({"rule34.xxx", "5"}), "https://rule34.xxx/index.php?page=post&s=view&id=5");
    QCOMPARE(postPageUrl({"local", "5"}), "");
}
// tst_viewernav
QCOMPARE(viewerDownloadName("rule34.xxx:5", "x", "image/png"), "5.png");
```

- [ ] **Step 2:** Run `postkey`. Expected: does not compile, `core/postkey.h` missing.
- [ ] **Step 3:** Implement. A host name here means it contains a dot and matches `^[a-z0-9.-]+$`.
- [ ] **Step 4:** Run `postkey|viewernav|sidecars|embedxmp|searchdownload`. Expected: PASS.
- [ ] **Step 5:** Commit: `Core: post keys name the booru a post is from`

### Task 2: Library rows by post key, recognized by md5

**Files:**
- Create: `src/backend/posthashes.{h,cpp}`
- Modify: `src/store/migrations.cpp`, `src/core/collectionsort.cpp`, `src/backend/backend.h` (`PostHashes &postHashes()`), `src/backend/library/{itemstore,itemservice,itemjson,album,albumservice,notesstore}.*`, `src/backend/jobs/{jobservice,exportservice,collectionimportstore,archiveimport,originalstore}.cpp`, `src/app/qml/explore/Favorites.qml`, `tools/import-legacy/`, `docs/library-shapes.md`
- Test: `tests/tst_store.cpp`, `tests/tst_libraryitems.cpp`, `tests/tst_albums.cpp`, `tests/tst_collectionsort.cpp`

**Interfaces:**
- Consumes: `core::PostKey`.
- Produces:

```cpp
class PostHashes { // thread-safe, bounded to 50'000 like RatingRegistry
public:
    void remember(const QString &postKey, const QString &md5);
    QString md5(const QString &postKey) const; ///< "" when unknown
};
// itemstore.h
struct PostMetadata { /* existing */ QString md5; }; ///< not part of the hash or the snapshot
struct PostRef { QString key; QString md5; };
/// Item id per key: the item of exactly that post, else the oldest saved item with that md5.
QHash<QString, QString> itemsForPosts(QSqlDatabase &db, const QList<PostRef> &posts);
/// Fills md5 and posted_at where null (migration 12, legacy and archive imports).
bool fillItemColumns(QSqlDatabase &db, QString *error);
```

- The field named `remoteId` in JSON and QML now always holds a post key. `saved_items.source` and `remote_id` keep booru and bare id. `LibraryDelta::remoteId` is a key.

**Migration 12** (data step `fillItemColumns` runs after it):

```sql
ALTER TABLE saved_items ADD COLUMN md5 text;
ALTER TABLE saved_items ADD COLUMN posted_at integer;
CREATE INDEX saved_items_md5 ON saved_items (md5);
CREATE TABLE boorus (
	id text primary key,
	profile text not null,
	enabled integer not null default 1,
	is_default integer not null default 0,
	position integer not null,
	icon blob
);
INSERT INTO boorus (id, profile, enabled, is_default, position) VALUES ('gelbooru', '{}', 1, 1, 0);
ALTER TABLE saved_searches ADD COLUMN booru text not null default 'gelbooru';
DROP INDEX saved_searches_applied;
CREATE UNIQUE INDEX saved_searches_applied
	ON saved_searches (query, rating, media, sort, posted_from, posted_to, booru);
ALTER TABLE collection_imports ADD COLUMN booru text not null default 'gelbooru';
```

`fillItemColumns`: `md5` is the snapshot `fileUrl`'s base name when it is exactly 32 hex digits. `posted_at` is the snapshot's `postedAt`; without one, a Gelbooru item takes the largest known `posted_at` among Gelbooru items and `posted_id_samples` with a smaller or equal id. Anything still unknown stays null.

`collectionOrder` for Newest becomes `saved_items.posted_at desc, cast(saved_items.remote_id as integer) desc, saved_items.id desc`, and the mirror image for Oldest, since ids aren't comparable between boorus.

- [ ] **Step 1: Write the failing tests**

```cpp
// tst_store: a v11 database with one Gelbooru item whose fileUrl ends in /<32 hex>.jpg
void v12FillsMd5AndPostedAt();   // md5 == the 32 hex digits, posted_at == snapshot.postedAt
void v12EstimatesMissingDates(); // ids 10 (dated 1000), 20 (undated), 30 (dated 3000) -> 20 gets 1000
void v12KeepsSavedSearches();    // booru == "gelbooru"; the same search with another booru inserts

// tst_libraryitems
void sameNumberOnTwoBoorusIsTwoPosts() {
    // favorite {remoteId: "rule34.xxx:5", md5 A}; then look up both keys
    // lookupFavorites({"5", "rule34.xxx:5"}) returns only "rule34.xxx:5"
}
void sameFileFromAnotherBooruIsTheSameItem() {
    // favorite "5" (md5 A), postHashes().remember("rule34.xxx:9", A)
    // lookupFavorites({"rule34.xxx:9"}) -> that item id, under key "rule34.xxx:9"
    // favoriting "rule34.xxx:9" adds no saved_items row and reports the same itemId
}
void savedRowsNameTheirBooru(); // source "rule34.xxx", remote_id "9"; item JSON remoteId "rule34.xxx:9"

// tst_collectionsort
QVERIFY(collectionOrder("Newest", "t", 0).startsWith("saved_items.posted_at desc"));
```

- [ ] **Step 2:** Run `store|libraryitems|collectionsort`. Expected: FAIL on the new cases.
- [ ] **Step 3:** Add the migration with its data step, `PostHashes` and `itemsForPosts`.
- [ ] **Step 4:** Replace every `source = 'gelbooru' and remote_id in (...)` in the listed files with `PostKey::parse` plus `itemsForPosts`, and every emitted `remote_id` with `PostKey{source, remote_id}.toString()`. Album lookups and memberships follow the same rule as favorites.
- [ ] **Step 5:** In `ensureItem`, before inserting: when `md5` is known and an item **from another source** has it, return that item. Same-source saves keep today's behavior. `ItemService` fills `PostMetadata::md5` from `postHashes()`.
- [ ] **Step 6:** In `Favorites.qml`, a removal deletes every key whose value is that `itemId`, not just the named one.
- [ ] **Step 7:** Hash what the migration couldn't: at startup `OriginalStore` takes ready originals with null `md5`, one at a time on its worker, and stores the result. Test `originalsWithoutMd5AreHashed` in `tst_libraryitems`.
- [ ] **Step 8:** Call `fillItemColumns` at the end of `import-legacy` and archive imports. Run the full suite. Expected: PASS. Then start the app once on a copy made with `tools/dev/worktree-data` and confirm `library.v11-backup.sqlite` appears and Favorites opens in the same order.
- [ ] **Step 9:** Commit: `Library: posts by key, recognized across boorus by md5`

### Task 3: Profiles and query translation

**Files:**
- Create: `src/core/booruprofile.{h,cpp}`, `src/core/booruquery.{h,cpp}`
- Test: `tests/tst_booruprofile.cpp`, `tests/tst_booruquery.cpp`

**Interfaces (produces, namespace `panbooru::core`):**

```cpp
enum class OrStyle { None, Braces, Parens };
struct BooruProfile {
    QString id, name;           ///< id: "gelbooru" or the site host
    QString siteHost, apiHost;  ///< "rule34.xxx", "api.rule34.xxx"
    bool xml = true;            ///< false only for Gelbooru
    OrStyle orStyle = OrStyle::None;
    bool hasGeneral = false;    ///< rating:general exists; required in a safe workspace
    bool needsKey = false;
    bool operator==(const BooruProfile &) const = default;
};
BooruProfile gelbooruProfile();             ///< json, Braces, hasGeneral, needsKey
const QList<BooruProfile> &knownBoorus();   ///< the five sites, values from "Facts"
QJsonObject profileToJson(const BooruProfile &);
std::optional<BooruProfile> profileFromJson(const QString &id, const QJsonObject &);

struct BooruAddress { bool ok = false; QString host; QString reason; };
BooruAddress parseBooruAddress(const QString &text); ///< scheme optional; drops "www.", path, query

/// Gelbooru syntax to the profile's. Nullopt when it can't be expressed (OR with OrStyle::None).
std::optional<QString> translateQuery(const QString &query, const BooruProfile &profile);
/// "s"/"safe"/"sensitive" -> "sensitive", "g" -> "general", "q", "e"; others unchanged.
QString normalizeBooruRating(const QString &rating);
```

rule34.xxx is `Parens`, `hasGeneral = false`, `needsKey = true`.

- [ ] **Step 1: Write the failing tests**

```cpp
// parens = safebooru.org profile, none = tbib.org, gel = gelbooruProfile()
QCOMPARE(translateQuery("{a ~ b} c", gel), "{a ~ b} c");
QCOMPARE(translateQuery("{a ~ b} -c", parens), "( a ~ b ) -c");
QCOMPARE(translateQuery("~a ~b c", parens), "( a ~ b ) c");
QCOMPARE(translateQuery("{a ~ b}", none), std::nullopt);
QCOMPARE(translateQuery("a b", none), "a b");
QCOMPARE(translateQuery("name_(series) id:<5 sort:score a*", parens), "name_(series) id:<5 sort:score a*");
QCOMPARE(translateQuery("a rating:sensitive", parens), "a -rating:general -rating:questionable -rating:explicit");
QCOMPARE(translateQuery("a -rating:sensitive", parens), "a -rating:sensitive -rating:safe");
QCOMPARE(translateQuery("a rating:general", parens), "a rating:general");

QCOMPARE(parseBooruAddress("HTTP://WWW.Rule34.xxx/index.php?page=post").host, "rule34.xxx");
QCOMPARE(parseBooruAddress(" safebooru.org/ ").host, "safebooru.org");
for (auto bad : {"", "localhost", "127.0.0.1", "https://a.b:8443", "user@a.b", "not a host"})
    QVERIFY(!parseBooruAddress(bad).ok);
QCOMPARE(profileFromJson(p.id, profileToJson(p)), p); // every known booru
```

- [ ] **Step 2:** Run `booruprofile|booruquery`. Expected: does not compile.
- [ ] **Step 3:** Implement. Use `tokenizeQuery` for groups so tag names with parentheses stay intact.
- [ ] **Step 4:** Run both. Expected: PASS.
- [ ] **Step 5:** Commit: `Core: booru profiles and query translation`

### Task 4: One client per booru, XML replies

**Files:**
- Create: `src/backend/source/dapixml.{h,cpp}`, `tests/fixtures/boorus/{safebooru.org,tbib.org,xbooru.com,hypnohub.net}/{posts,tags,empty}.xml`, `tests/fixtures/boorus/rule34.xxx/{posts,error}.xml` and `autocomplete.json`
- Modify: `src/backend/source/gelbooruclient.{h,cpp}`, `gelboorunormalize.{h,cpp}`, `src/backend/secretstore.h`, `secretstore_platform.cpp`
- Test: `tests/tst_dapixml.cpp`, `tests/tst_source.cpp`, `tests/tst_gelboorucredentials.cpp`

**Interfaces:**
- Consumes: `BooruProfile`, `normalizeBooruRating`.
- Produces:

```cpp
/// `{"@attributes": {count}, "post": [...]}` or `{"tag": [...]}`; nullopt when not such XML.
/// `authError` is set for `<error>` replies that mention authentication.
std::optional<QJsonObject> dapiXmlToJson(const QByteArray &xml, bool *authError);

GelbooruClient(Backend &, core::BooruProfile profile, QObject *parent = nullptr);
const core::BooruProfile &profile() const;
QUrl buildUrl(const Params &) const; // no longer static: the profile's host; json=1 only for JSON
/// GET https://<apiHost>/autocomplete.php?q=<text>, never with credentials.
void requestAutocomplete(const QString &text, QObject *context, std::function<void(UpstreamResult)>);

struct BooruSecretKeys { QString userId, apiKey, validated; };
BooruSecretKeys secretKeys(const QString &booru); // "gelbooru.userId", "booru.rule34.xxx.userId", ...

namespace gelbooru {
struct Post { /* existing */ QString md5; }; // id stays the bare id
QList<Post> normalizePosts(const QJsonValue &json, const core::BooruProfile &profile = core::gelbooruProfile());
}
// SecretStore
virtual void preload(const QStringList &keys) {} // the cached store reads them on its loader thread
```

- For boorus other than Gelbooru, `normalizePosts` normalizes ratings, strips queries from media URLs, and clears any media URL whose host is neither `siteHost` nor a subdomain of it. This is what keeps one booru from pointing at another's hosts.
- `request` hands XML profiles' replies through `dapiXmlToJson`, so callers always get the JSON shape.

- [ ] **Step 1:** Record the fixtures with `rating:safe` searches and `limit=3`, for example `curl 'https://tbib.org/index.php?page=dapi&s=post&q=index&limit=3&tags=rating:safe'`. Replace `source` attributes with `https://example.com/`. Write rule34.xxx's `posts.xml` by hand from the facts above, with made-up tags and ids; it needs no key.
- [ ] **Step 2: Write the failing tests**

```cpp
// tst_dapixml, data-driven over the four sites
void postsHaveDateMd5AndCount();  // each post: postedAt set, md5 32 hex digits, width > 0; totalCount set
void escapedAndEmptyAttributes() {
    // <posts count="1"><post id="7" tags="&amp;#039;quote a&amp;amp;b" score="" parent_id="" rating="s" .../></posts>
    // tags == {"'quote", "a&b"}, json has no "score", rating == "sensitive"
}
void errorsAreAuth();             // rule34 error.xml -> nullopt, authError == true
void foreignMediaHostIsDropped(); // file_url on img3.gelbooru.com in a tbib.org reply -> fileUrl empty

// tst_source
void missingKeyWith200IsAuth();   // XML and the bare JSON string both give Reason::Auth
void credentialsStayWithTheirBooru() {
    // both boorus have keys; the safebooru.org request contains its user id and not Gelbooru's
    // the autocomplete request contains neither
}
```

- [ ] **Step 3:** Run `dapixml|source`. Expected: FAIL.
- [ ] **Step 4:** Implement with `QXmlStreamReader`. Decode entities through the existing `decodeEntities`.
- [ ] **Step 5:** Extend `tst_redact` with `user_id` and `api_key` on `api.rule34.xxx`. Run `dapixml|source|redact|secretstore|gelboorucredentials|notes`. Expected: PASS.
- [ ] **Step 6:** Commit: `Source: a client per booru, with XML replies`

### Task 5: Network policy and backoff per booru

**Files:**
- Modify: `src/backend/net/{destinationpolicy,gelboorufetcher}.{h,cpp}`, `src/backend/net/safefetcher.h`
- Test: `tests/tst_destinationpolicy.cpp`, `tests/tst_gelboorufetcher.cpp`

**Interfaces:**

```cpp
enum class FetchKind { Api, Media, Icon }; // Icon: https://<siteHost>/favicon.ico only
struct DestinationOptions { /* existing, plus */
    QString booru = "gelbooru";
    QStringList mediaDomains;      ///< the host and its subdomains (other boorus)
    QStringList extraApiPaths;     ///< "/autocomplete.php"
    QString iconHost;
    bool numberedMediaDirs = false;
    static DestinationOptions forProfile(const core::BooruProfile &);
};
/// The options that accept `url`, or the last rejection.
struct Routed { Verdict verdict; QString booru; };
Routed route(const QUrl &url, FetchKind kind, const QList<DestinationOptions> &all);
// SafeFetcher
virtual void setDestinations(const QList<DestinationOptions> &) {}
// GelbooruFetcher
RateLimit rateLimit(FetchKind kind, const QString &booru = "gelbooru") const;
void setTestHostOverride(const QString &host, const QUrl &target); // may be called per host
```

- [ ] **Step 1: Write the failing tests**

```cpp
// accepted for tbib.org / xbooru.com / hypnohub.net / rule34.xxx profiles
"https://tbib.org/images/9516/eaefbf.png", "https://img.xbooru.com/images/607/a.gif",
"https://hypnohub.net/images/b1/2e/b12e.png", "https://wimg.rule34.xxx/thumbnails/12/thumbnail_a.jpg",
"https://api.rule34.xxx/autocomplete.php?q=a", "https://tbib.org/favicon.ico" /* Icon */
// rejected
"https://eviltbib.org/images/1/a.png", "https://tbib.org.evil.com/images/1/a.png",   // host
"https://tbib.org/images/1/../2/a.png", "https://tbib.org/admin/a.png",              // path
"https://gelbooru.com/autocomplete.php?q=a", "http://tbib.org/images/1/a.png"        // path, scheme
void gelbooruRulesAreUnchanged();     // every existing case still passes with only Gelbooru's options
void backoffIsPerBooru();             // 429 from tbib.org limits it; a gelbooru.com call is still sent
void refererOnlyForGelbooru();        // gelbooru.com media sends it, tbib.org media has no Referer
```

- [ ] **Step 2:** Run `destinationpolicy|gelboorufetcher`. Expected: FAIL.
- [ ] **Step 3:** Implement. `m_state` becomes a hash keyed by booru and kind. DNS checks and pinning apply to all boorus alike.
- [ ] **Step 4:** Run both. Expected: PASS.
- [ ] **Step 5:** Commit: `Network: destinations and backoff per booru`

### Task 6: Booru registry

**Files:**
- Create: `src/backend/source/booruregistry.{h,cpp}`; install it in `src/backend/services.cpp` before `SourceService`
- Test: `tests/tst_booruregistry.cpp`

**Interfaces:**

```cpp
class BooruRegistry : public Service { // GUI-thread state, stored in `boorus`
public:
    struct Entry { core::BooruProfile profile; bool enabled; bool isDefault; QByteArray iconPng; };
    QList<Entry> entries() const;                             ///< by position
    std::optional<core::BooruProfile> profile(const QString &id) const;
    bool usable(const QString &id, bool safe) const; ///< enabled, key present if needed, hasGeneral if safe
    QString defaultBooru(bool safe) const;           ///< the default, else the first usable one
    void add(const core::BooruProfile &, const QByteArray &iconPng, Reply);
    void remove(const QString &id, Reply);     ///< CONFLICT for Gelbooru and for the default
    void setEnabled(const QString &id, bool, Reply); ///< CONFLICT when switching off the default
    void setDefault(const QString &id, Reply);       ///< BAD_REQUEST unless enabled
    void whenLoaded(std::function<void()>);
signals:
    void changed();
};
```

- [ ] **Step 1: Write the failing tests:** `startsWithGelbooruAsDefault`, `storesAndReloads` (add, reopen the backend, same entry), `defaultCantBeSwitchedOffOrRemoved`, `removeDeletesItsCredentialsAndKeepsSavedPosts`, `needsKeyWithoutKeyIsNotUsable`, `safeWorkspaceNeedsGeneral` (xbooru.com unusable and, when it is the default, `defaultBooru(true) == "gelbooru"`).
- [ ] **Step 2:** Run `booruregistry`. Expected: does not compile.
- [ ] **Step 3:** Implement. Load on `DbThread`; until loaded, the registry answers with Gelbooru alone. Every change calls `fetcher()->setDestinations(...)` with all enabled boorus and `secrets().preload(...)` with their keys. `profile` is `{}` for Gelbooru and means `gelbooruProfile()`. A disabled booru keeps its media destination so saved posts still queued for download finish.
- [ ] **Step 4:** Run. Expected: PASS.
- [ ] **Step 5:** Commit: `Source: booru registry`

### Task 7: Source service per booru

**Files:**
- Modify: `src/backend/source/{sourceservice,tagsafety}.{h,cpp}`, `src/backend/notes/notesservice.cpp`, `src/backend/library/tagrefresh.cpp`
- Test: `tests/tst_source.cpp`, `tests/tst_tagsafety.cpp`, `tests/tst_notes.cpp`

**Interfaces:**
- Consumes: `BooruRegistry`, `translateQuery`, `PostHashes`, `itemsForPosts`.
- Produces on `SourceService` (the existing methods stay and forward with `"gelbooru"`):

```cpp
void searchOn(const QString &booru, const QString &query, const QStringList &ratings, qint64 page,
              const std::optional<core::BlacklistList> &blacklist, Reply);
void countOn(const QString &booru, const QString &query, const QStringList &ratings, Reply);
void tagsOn(const QString &booru, const QStringList &names, Reply);
void autocompleteOn(const QString &booru, const QString &pattern, Reply);
void dateBoundsOn(const QString &booru, const QString &from, const QString &to, const QString &timeZone, Reply);
GelbooruClient *clientFor(const QString &booru); ///< null when not registered or switched off
static Result failureFor(const UpstreamResult &, const QString &booruName = "Gelbooru");
```

- `postById` and `fetchPost` take post keys. Post JSON `id` is the key.
- New error codes: `BOORU_UNAVAILABLE` (off, removed, no key, or not usable in a safe workspace) and `BOORU_UNSUPPORTED` (`translateQuery` gave nothing). Neither sends a request.

- [ ] **Step 1: Write the failing tests**

```cpp
void searchesAnotherBooru() {
    // registry has safebooru.org; searchOn("safebooru.org", "{a ~ b}", {}, 0, ...)
    // request: host safebooru.org, tags "( a ~ b )", no json=1; posts[0].id == "safebooru.org:<id>"
    // postHashes().md5(posts[0].id) is the fixture's md5; total from count
}
void unsupportedSendsNothing();   // "{a ~ b}" on tbib.org -> BOORU_UNSUPPORTED, 0 requests
void switchedOffSendsNothing();   // BOORU_UNAVAILABLE, 0 requests
void safeWorkspaceDropsSafeRated(); // reply with rating="s" and "general": only "general" is returned
void ratingsAreCheckedLocally(); // ratings {sensitive} on rule34.xxx, reply has rating="q": left out
void blacklistIsCheckedLocally(); // another booru returns a post with a blacklisted tag: left out
void savedElsewhereUsesItemRef(); // Gelbooru item with the same md5 -> mediaRef is that item's ref
void tagsAskOneByOne() {
    // names {a, b}; a is cached for Gelbooru -> its category is reused, only b is requested,
    // with name=b; unrelated tags in the reply are ignored; rows are stored under "safebooru.org"
}
void autocompleteFallsBackToLabels(); // "hatsune_miku (115182)" -> name, count 115182, cached category or "unknown"
void dateBoundsKeepBoorusApart(); // samples stored under "safebooru.org"; Gelbooru's walk is untouched
```

- [ ] **Step 2:** Run `source`. Expected: FAIL.
- [ ] **Step 3:** Implement. One `GelbooruClient` and one `TagSafety` per booru, created on demand and dropped on `BooruRegistry::changed`. `TagSafety` takes the booru id for its SQL; only Gelbooru's runs the warm-up. `m_resolved`, `m_newest` and `m_newestAt` move into a struct per booru. At most 4 single-tag requests run at once per booru. The local rating and blacklist checks apply to other boorus only.
- [ ] **Step 4:** `NotesService` parses the key and asks `clientFor(key.booru)`; with a null client a post has no notes rather than an error. Library tag refresh stays Gelbooru only.
- [ ] **Step 5:** Run `source|tagsafety|notes|safemode.*|blacklist.*`. Expected: PASS.
- [ ] **Step 6:** Commit: `Source: search, tags, dates and notes on any booru`

### Task 8: Add a booru

**Files:**
- Create: `src/backend/source/boorusetup.{h,cpp}`, `src/app/booruscontroller.{h,cpp}`
- Modify: `src/backend/source/sourceservice.*` (credential methods take a booru), `src/app/settingscontroller.*`
- Test: `tests/tst_boorusetup.cpp`, `tests/tst_booruscontroller.cpp`

**Interfaces:**

```cpp
class BooruSetup : public Service {
public:
    /// Finds the profile and adds the booru. Data: {id}. Errors: BAD_REQUEST (address),
    /// CONFLICT (already there), SOURCE_AUTH_REQUIRED (needs or rejects a key), UPSTREAM_*,
    /// NOT_A_BOORU.
    void add(const QString &address, const QString &userId, const QString &apiKey, Reply);
};
// SourceService
void validateSettingsOn(const QString &booru, const QString &userId, const QString &apiKey, Reply);
void clearSettingsOn(const QString &booru, Reply);

class BoorusController : public QObject, public panbooru::app::BackendClient { // QML_SINGLETON
    Q_PROPERTY(QVariantList boorus ...)  // {id, name, icon, enabled, isDefault, needsKey, configured, removable}
    Q_PROPERTY(QVariantList usable ...)  // {id, name, icon}, for the held workspace
    Q_PROPERTY(QString defaultBooru ...)
    Q_PROPERTY(bool busy ...)
    Q_INVOKABLE void add(const QString &address, const QString &userId, const QString &apiKey);
    Q_INVOKABLE void validate(const QString &id, const QString &userId, const QString &apiKey);
    Q_INVOKABLE void clearCredentials(const QString &id);
    Q_INVOKABLE void setEnabled(const QString &id, bool on);
    Q_INVOKABLE void setDefault(const QString &id);
    Q_INVOKABLE void remove(const QString &id);
    Q_INVOKABLE QVariantMap entry(const QString &id) const; // {id, name, icon}, also when off
signals:
    void added(const QString &id);
    void keyRequired();              // the form shows the key fields
    void failed(const QString &message);
};
```

`icon` is a `data:image/png;base64,...` URL or empty.

**Probe order:** parse the address; refuse a host equal to, above or below an existing booru's host; take the known profile or `{apiHost = siteHost}`; fetch 20 posts; take two different tags from two posts and try `( a ~ b )`, then `{a ~ b}`, else `None`; `rating:general` with `limit=1` sets `hasGeneral`; fetch the favicon and convert it to a 32 px PNG (failure is fine). The measured `orStyle` and `hasGeneral` replace the known values. During the probe the fetcher's destinations include the candidate, and they are restored on every outcome. Credentials are stored only after the probe succeeded.

- [ ] **Step 1: Write the failing tests:** `addsKnownSiteWithoutKey`, `findsOrStyle` (data rows: parens works, braces works, neither gives `None`), `findsGeneral`, `asksForKey` (200 with `<error>` gives `SOURCE_AUTH_REQUIRED` and stores nothing), `refusesDuplicates` (`www.gelbooru.com`, `https://safebooru.org/x` twice), `refusesOrdinaryWebsite` (HTML reply gives `NOT_A_BOORU`), `failureRestoresDestinations`, `missingIconIsFine`; in `tst_booruscontroller`: `listsOnlyUsable`, `followsSafeMode`, `neverExposesCredentials`.
- [ ] **Step 2:** Run `boorusetup|booruscontroller`. Expected: does not compile.
- [ ] **Step 3:** Implement. `SettingsController` keeps its Gelbooru API by forwarding to the `...On` methods.
- [ ] **Step 4:** Run those plus `source|gelboorucredentials`. Expected: PASS.
- [ ] **Step 5:** Commit: `Boorus: add a site by its address`

### Task 9: A search's booru

**Files:**
- Modify: `src/core/{exploresearch,workspace}.{h,cpp}`, `src/app/{workspacecontroller,exploresearch,sourcecontroller}.{h,cpp}`, `src/backend/library/{collectioninput,saved}.{h,cpp}`, `src/app/savedsearchescontroller.*`
- Test: `tests/tst_exploresearch.cpp`, `tests/tst_workspace.cpp`, `tests/tst_workspacecontroller.cpp`, `tests/tst_sourcecontroller.cpp`, `tests/tst_savedsearchescontroller.cpp`

**Interfaces:**

```cpp
struct SearchFilters { /* existing */ QString booru = kGelbooru; };
struct CheckpointView { /* existing */ QString booru; }; // JSON "booru", written only when not Gelbooru
struct AppliedSearch { /* existing */ QString booru = kGelbooru; };
// WorkspaceController
QString newView(const QString &query, bool background, const QString &booru = {}); // {} = default booru
Q_INVOKABLE void setViewBooru(const QString &viewId, const QString &booru);
// SourceController: search, countPosts, suggest, dateBounds, lookupTags, tagCategories
//   each gain a trailing `const QString &booru = kGelbooru`
// ExploreSearch
Q_PROPERTY(QString errorCode READ errorCode NOTIFY stateChanged)
```

The view owns its booru, separately from the applied search: `viewFilters` reads `view.booru` whether or not `applied` matches. `filtersToMap`, `savedSearchPayload`, `searchScope`, `submittedFilters` and `tagActionFilters` carry it.

- [ ] **Step 1: Write the failing tests**

```cpp
// tst_exploresearch
void booruComesFromTheView();       // {query:"a", booru:"rule34.xxx", applied:null} -> filters.booru
void oldViewsAreGelbooru();         // no booru key -> "gelbooru"
void tagActionsKeepTheBooru();      // keep = false: filters are defaults, booru unchanged
void changingBooruDropsPostIds();   // fromId/toId cleared, postedFrom/postedTo kept
void dateWindowsArePerBooru();      // the same days on two boorus make two lookups
void unavailableBooruSaysSo();      // errorCode "BOORU_UNAVAILABLE", posts empty, no retry loop
// tst_workspace
void booruSurvivesTheCheckpoint();  // round trip; a Gelbooru view's JSON has no "booru"
// tst_workspacecontroller
void newViewsUseTheDefaultBooru(); void branchedViewsInheritTheBooru();
// tst_savedsearchescontroller
void sameSearchOnTwoBoorus();       // both save; matchSaved finds the right one
void openingKeepsTheBooru();        // exploration.booru present
```

- [ ] **Step 2:** Run the five tests. Expected: FAIL on the new cases.
- [ ] **Step 3:** Implement. `SourceController::isTransient` is false for both `BOORU_*` codes.
- [ ] **Step 4:** Run them plus `libraryvectors|selection`. Expected: PASS.
- [ ] **Step 5:** Commit: `Explore: each view and saved search has a booru`

### Task 10: Whole-search actions on any booru

**Files:**
- Modify: `src/backend/jobs/{collectionimportservice,collectionimportstore}.*`, `src/backend/downloads/{searchdownloadservice,searchdownloadstore,downloadposts}.*`, `src/core/{selection,downloadmanifest}.cpp`, `src/app/searchdownloadscontroller.cpp`
- Test: `tests/tst_collectionimport.cpp`, `tests/tst_searchdownload.cpp`, `tests/tst_downloadmanifest.cpp`

**Interfaces:**
- Consumes: `clientFor`, `translateQuery`, `searchScope` with `booru`, `collection_imports.booru`.
- Produces: requests carry `booru` (absent means Gelbooru). Imports store it in their column, downloads in the `search` descriptor JSON. `excluded_ids` stay bare ids: both services convert incoming keys with `PostKey::parse` and ignore keys of other boorus.

- [ ] **Step 1: Write the failing tests**

```cpp
void importsFromAnotherBooru();   // items saved with source "safebooru.org"; request host is safebooru.org
void excludedKeysAreBare();       // excluded "safebooru.org:7" skips 7; excluded "7" does not
void switchedOffMidImportFails(); // state "failed", error "safebooru.org is switched off"; retry works after enabling
void switchedOffMidDownloadFails();
void unsupportedQueryIsRefused(); // "{a ~ b}" on tbib.org: BAD_REQUEST when created, no row
void sidecarsNameTheBooru();      // source "safebooru.org", page URL on safebooru.org
void oldRowsResume();             // a row written before version 12 runs on Gelbooru
```

- [ ] **Step 2:** Run `collectionimport|searchdownload|downloadmanifest`. Expected: FAIL.
- [ ] **Step 3:** Implement. The Gelbooru favorites import stays Gelbooru only. A saved original is copied only for an item of exactly that post or md5 (`itemsForPosts`).
- [ ] **Step 4:** Run those plus `searchdownloadscontroller|archiveimport|crashresume`. Expected: PASS.
- [ ] **Step 5:** Commit: `Imports and downloads: from any booru`

### Task 11: Booru menu and Settings

**Files:**
- Create: `src/app/qml/explore/BooruMenu.qml`, `src/app/qml/components/BooruIcon.qml`, `src/app/qml/pages/BoorusSection.qml`, `src/app/icons/layers.svg`
- Modify: `src/app/qml/explore/{SearchRow,FiltersSheet}.qml`, `src/app/qml/pages/{ExplorePage,SettingsPage,SavedPage}.qml`, `src/app/CMakeLists.txt`
- Test: `tests/tst_boorumenu.cpp` (links `panbooru_appplugin` like `tst_noteslayer`)

**Interfaces:**
- `SearchRow`: `property string booru`, `property var boorus` (`BoorusController.usable`), `property string defaultBooru`, `signal booruPicked(string id)`.
- `BooruIcon`: `property string icon`, `property string name`, `property int size: 16`. Without an icon, the name's first letter on a rounded tile.

**Behavior:**
- The layers icon is the first filter icon. It is hidden while fewer than two boorus are usable. A click or right-click opens the menu: one row per usable booru with icon, name and a check mark on the current one. Nothing else.
- When the view's booru is not the default, its icon and name sit at the left of the field with a hairline after them. Clicking them opens the same menu.
- Picking a booru calls `Workspace.setViewBooru` and searches the typed text at once.
- `errorCode` `BOORU_UNAVAILABLE`: the normal empty state, titled "<name> isn't available", with a "Choose a booru" button that opens the menu. `BOORU_UNSUPPORTED`: "<name> can't run this search" with "It doesn't support OR groups."
- Settings: the section `gelbooru` becomes `boorus`, titled "Boorus". One row per booru: icon, name, "Default" or a "Make default" button, switch, and a disclosure with the existing credential fields and Remove. The default's switch is disabled. Below: "Add booru" with an address field; the key fields appear only after `keyRequired`. "Import favorites" stays inside Gelbooru's disclosure. Keep "gelbooru", "credentials" and "api key" as search keywords.

- [ ] **Step 1: Write the failing tests:** `hiddenWithOneBooru`, `defaultShowsNoName`, `otherBooruShowsIconAndName`, `menuListsOnlyUsable` (row texts equal the names exactly, no other text items), `pickEmitsTheId`, `letterTileWithoutIcon`.
- [ ] **Step 2:** Run `boorumenu`. Expected: FAIL.
- [ ] **Step 3:** Implement with `Popover`, `IconButton`, `SettingRow` and `PbSwitch`.
- [ ] **Step 4:** Run the full suite. Expected: PASS. Then `tools/dev/reload`. Expected: exit code 0.
- [ ] **Step 5:** Commit: `Boorus: menu in the search field and in Settings`

### Task 12: Check the real sites and document

**Files:**
- Modify: `AGENTS.md`, `docs/NATIVE-PLAN.md` (section 6), `docs/features/README.md`, `docs/features/research/boorus.md`, `src/core/booruprofile.cpp` if a fact was wrong

- [ ] **Step 1:** `AGENTS.md`: posts are addressed by key, the allow-list is per booru and grows only through `BooruSetup`, and credentials stay with their booru. `NATIVE-PLAN.md`: the same in the source section. `boorus.md`: the facts listed at the top of this plan. `README.md`: the status row for other boorus.
- [ ] **Step 2:** Run the whole suite with `dev`, then `cmake --preset asan && cmake --build --preset asan && ctest --preset asan`. Expected: PASS.
- [ ] **Step 3:** Commit: `Docs: boorus beyond Gelbooru`
- [ ] **Step 4:** Ask the owner to check in the app: add `safebooru.org` (no key) and `rule34.xxx` (with their key); on each, search, open an image and a video, favorite one, and use a date filter; confirm Gelbooru looks and feels as before.

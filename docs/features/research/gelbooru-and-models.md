# Research: Gelbooru API depth, reverse search, local models, vector and hash search

Status: research notes, 2026-12-01. Nothing here is decided; see `docs/NATIVE-PLAN.md` for decisions.

How to read this. Each claim is marked as one of:

- **[verified]**: checked against a live endpoint or a primary source on 2026-12-01.
- **[secondary]**: from a maintained third-party client, dataset or model card, not from the operator.
- **[estimate]**: worked out from model size or FLOPs. Measure it before relying on it.

One finding affects everything in section A. The Gelbooru `dapi` endpoints now return **HTTP 401
without `api_key` + `user_id`** **[verified]**. I tested without a key on purpose and did not use the
user's keychain key, so I could not confirm the post fields against a live response. Before building
on them, run one keyed request (`json=1&limit=1&tags=id:<known>`) through `SafeFetcher` and save it
as a test fixture.

---

## A. Gelbooru API

Official doc page: <https://gelbooru.com/index.php?page=wiki&s=view&id=18780>. It covers only
`s=post`, deleted posts, `s=tag`, `s=user` and `s=comment`. It does **not** mention notes, pools,
autocomplete, the `@attributes` block, or numeric rate limits **[verified]**.

### A1. Parent/child, has_notes / has_comments / has_children

- **Post fields.** The post JSON (Gelbooru 0.2.5 shape) has `id, created_at, score, width, height, md5,
  directory, image, rating, source, change, owner, creator_id, parent_id, sample, preview_width,
  preview_height, sample_url, sample_width, sample_height, preview_url, file_url, tags, title,
  has_notes, has_comments, has_children, status, post_locked` **[secondary]**. Sources:
  - The Rust `gelbooru-api` `Post` struct includes `parent_id: Option<u64>`, `sample_*`, `preview_*` and `post_locked`
    (<https://docs.rs/crate/gelbooru-api/0.4.0/source/src/api.rs>).
  - booru-getter and AirBooru show `has_children` and `has_comments` as **strings** `"true"`/`"false"`, not
    booleans (<https://github.com/Flicksie/booru-getter>,
    <https://github.com/qii/AirBooru/blob/master/AirBooru/Sources/Api/Servers/Gelbooru.m>).
  - h-booru types `has_comments` as optional (<https://github.com/Fuuzetsu/h-booru/blob/master/src/HBooru/Parsers/Gelbooru.hs>).
  - **Parse defensively:** accept `"true"`, `true` and `1`; treat a missing field as unknown; treat `parent_id` `0`, `""` or
    `null` as no parent.
- **`parent:<id>` search.** The official search cheatsheet
  (<https://gelbooru.com/index.php?page=wiki&s=view&id=26263>, updated 05/02/26) does **not** list
  `parent:` **[verified]**. The post page's "child posts" notice links to `tags=parent:<id>`, but that
  is from memory and was not re-verified. To be safe, take children from `parent:<id>` and check the
  result against `has_children` / `parent_id` on the posts you already hold.
- **How reliable relations are in practice.** Gelbooru imports much of Danbooru's content, but its
  parent/child links are sparser and less curated than Danbooru's. Many variant sets on Gelbooru have
  no parent at all. Treat parent/child as a hint, not as the structure of a set.

### A2. Pools and sequences

- **Gelbooru has pools.** `index.php?page=pool&s=list` returns 200 with a "Pool Listing" page
  **[verified]**.
- **No documented dapi pool endpoint.** `s=pool` is absent from the API docs, and `page=dapi&s=pool&q=index`
  returns 401 like every other dapi call, so it is inconclusive **[verified]**.
  - gallery-dl, the best-maintained scraper, reads Gelbooru pools by **HTML scraping** of
    `page=pool&s=show&id=N`: it reads the `<h3>Now Viewing: ` title and the `id="p<id>"` thumbnails,
    45 per page, then fetches each post through the API
    (<https://github.com/mikf/gallery-dl/blob/master/gallery_dl/extractor/gelbooru.py>) **[secondary]**.
- **Workaround through the API.** The cheatsheet documents the metatag **`pool:<id>`**, roughly 50k
  posts searchable **[verified]**. `dapi&s=post&tags=pool:123` therefore gets the posts. Two caveats:
  - Pool **order** is not guaranteed; you get the search's sort.
  - The pool **name** still needs the HTML page.
  - An HTML parse breaks easily, so isolate it behind one function with a fixture test, or skip names.
- **How people do comics on Gelbooru.** Mostly with tags:
  - Format tags: `comic`, `4koma`, `multiple_views`, `translated`, `english_text`, `sequence`.
  - Artist plus series tags.
  - Some pools, fewer and less maintained than on Danbooru.
  - Occasional parent chains.

  Practical design: a "sequence" view keyed on (artist ∩ `comic`|`4koma`), ordered by id. Use the
  `pool:` metatag when a pool id is known.

### A3. Notes / translations

- No `s=note` endpoint is documented on the official page **[verified]**. Older Gelbooru 0.2 forks have
  `dapi&s=note&q=index&post_id=N` (XML), but it is untested on Gelbooru because of the 401.
- gallery-dl parses notes out of the **post HTML** (`id="note-container"`, `class="note-box"`,
  `data-x/y/width/height`, `note-body-<id>`)
  (<https://github.com/mikf/gallery-dl/blob/master/gallery_dl/extractor/gelbooru_v02.py>) **[secondary]**.
- Recommendation: fetch notes only when `has_notes` is true and the viewer is open on that post.
  Try `s=note` with the key first and fall back to nothing; do not scrape HTML in v1.

### A4. Total count (`@attributes`)

- JSON responses carry `{"@attributes": {"limit", "offset", "count"}, "post": [...]}`. In XML these are
  attributes on the root `<posts>` element. The code already reads it
  (`src/backend/source/gelboorunormalize.cpp`). The `Attributes{limit, offset, count}` struct in
  `gelbooru-api` confirms the shape **[secondary]**.
- **Semantics.** `count` is the total number of posts matching the whole tag query, independent of
  `limit`/`pid`. gallery-dl uses `limit=2` just to read `count`. With `limit=0` some clients get count
  plus an empty `post`; `limit=1` is the safe minimal call.
- **Is it exact for complex queries?** Gelbooru runs the search in SQL and reports the full match count, so
  it is exact for normal queries **[secondary/inferred]**. The cheatsheet's caveats bound what is
  *searchable*:
  - `fav:` sees about 25k posts, `pool:` about 50k.
  - `{a ~ b}` OR-groups do not work with metatags or aliases.
  - Combining two copies of the same metatag does not work.
  - `score:` updates daily.
  - Deep paging is capped: clients report an error when `limit*pid > 20000`
    (<https://docs.rs/booru-dl/0.1.0/src/booru_dl/api.rs.html>) **[secondary]**. So "count" can exceed
    what is reachable by paging; a UI that shows "N results" should not promise it can scroll to N.
- **Rate limits.** The documentation says only that Gelbooru "will occasionally require authentication …
  and throttle access", and that Patreon contributors are not limited **[verified]**. No numbers are
  published, and no client I found handles a documented header. Authentication is now always
  required.
- **Count-as-you-type.** This is a full SQL search per call, so it is reasonable only if **debounced
  (≥ 400–600 ms after the last keystroke), single-flight (cancel/ignore stale), and cached per normalized
  query** (LRU, a few minutes TTL). Never fire it for partial tokens the autocomplete has not completed.
  Prefer showing the autocomplete `post_count` (A5) for single-tag queries; that costs nothing extra.
  Keep a global per-host token bucket in `SafeFetcher` (e.g. ≤ 1 req/s sustained, small burst). On
  429/503, back off exponentially and hide the count instead of erroring.

### A5. Autocomplete (`page=autocomplete2`)

- `GET https://gelbooru.com/index.php?page=autocomplete2&term=<prefix>&type=tag_query&limit=10`
  works **without a key** **[verified]**. The response is a JSON array of
  `{"type":"tag","label":"blue eyes","value":"blue_eyes","post_count":"2905943","category":"tag"}`.
  - `post_count` is a **string**.
  - `category` is one of `tag` (general), `artist`, `character`, `copyright`, `metadata`.
  - `label` uses spaces and `value` uses the tag form.
  - The `limit` param was not honored in the test, which returned 10 rows.
- It is unauthenticated, so it may be throttled separately. Debounce it (~150 ms) and cache it.

### A6. Sample / preview / sizes (resolution tiers)

- Provided per post: `preview_url` + `preview_width/height` (thumbnail), `sample_url` +
  `sample_width/height` + `sample` flag (0/1: whether a sample exists, typically ~850px wide JPEG),
  and `file_url` + `width/height` (original) **[secondary]**. `sample_url` is empty or equal to
  `file_url` when there is no sample.
- **File size.** Gelbooru's post JSON has no `file_size` in the third-party schemas above. The
  `file_size` column in the deepghs `gelbooru_full` dataset
  (<https://huggingface.co/datasets/deepghs/gelbooru_full>) was probably measured by the crawler.
  The normalizer already reads `file_size` if present, which is harmless. To estimate:
  - use a HEAD request (Content-Length) through `SafeFetcher`, or
  - use pixels × typical bpp for the extension (JPEG ~0.25–0.5 B/px, PNG ~1.5–3 B/px).
- Tier policy: thumbnail → sample (if `sample==1`) → original on demand, or when the sample is
  smaller than the viewport × DPR. Videos and GIFs have no meaningful sample.

---

## B. Reverse image search

### B1. SauceNAO

- **Endpoint:** `GET/POST https://saucenao.com/search.php`. Parameters:
  - `output_type=2` (JSON), `api_key=…`, `numres=N`
  - `db=999` (all) **or** `dbmask=<bitmask>` / `dbmaski=<excluded mask>`
  - `testmode=1` (one result per index), `hide=0..3` (explicit-content filter level), `dedupe=0..2`
  - `url=<image url>` or a multipart `file=` upload

  Parameter names come from client wrappers (<https://pypi.org/project/saucenao-api/>,
  <https://huggingface.co/spaces/Misaka20001/HibiAPI/blob/main/hibiapi/api/sauce/api.py>) **[secondary]**.
  The official API page `user.php?page=search-api` is behind a Cloudflare challenge and could not be
  read.
- **Index ids** (<https://saucenao.com/status.html>) **[verified]**:
  - **9 = Danbooru** ("Fairly Complete – added every few minutes")
  - **25 = Gelbooru** (same note)
  - 5 pixiv, 12 Yande.re, 26 Konachan, 29 e621, 34 deviantArt, 39 ArtStation, 44 Skeb

  The `dbmask` for Gelbooru is **16777216** (`1<<24`, not `1<<25`, which is Konachan) **[verified, 25
  December 2026]**. What else the real service answered is in the [Find on Gelbooru
  design](../../superpowers/specs/2026-12-22-find-on-gelbooru-design.md#checked-against-the-real-service).
- **Response (output_type=2)** **[secondary]**:
  - `header`: `user_id, account_type, short_limit, long_limit, short_remaining, long_remaining, status`
    (0 ok, >0 server-side, <0 client-side error), `results_requested, minimum_similarity`, …
  - `results[]` items have a `header` (`similarity` as a string percentage, `thumbnail, index_id,
    index_name, dupes, hidden`) and `data`. `data` holds `ext_urls[]` plus per-index ids such as
    **`gelbooru_id`**, `danbooru_id`, `pixiv_id`, and `creator, material, characters, source`.
  - When `gelbooru_id` is missing but an `ext_urls` entry is on gelbooru.com, parse `id=` from that URL.
- **Limits.** Clients describe a **30-second short window and a 24-hour long window**. Example
  responses show `short_remaining` 4 and `long_remaining` 99, which suggests a free account gets about
  4–6 per 30 s and about 100 per day; paid tiers are higher **[secondary]**. Unregistered use is by
  IP, and an API key is required for sane use. **Do not hard-code numbers:** read
  `short_limit/long_limit/*_remaining` from every response and stop on HTTP 429 or `status<0`.
- **Thumbnail upload.** SauceNAO matches on downscaled fingerprints, and its own result thumbnails are
  small, so a **~512–1000 px JPEG (q≈85)** matches about as well as the original **[estimate]**. Sending
  one also cuts upload size and privacy exposure. No official file-size cap was readable. Web
  uploads are commonly reported at around 15–20 MB; stay well under it by resizing.
- **Privacy.** The uploaded image goes to a third party. No retention statement was readable (the
  pages were behind Cloudflare). Run SauceNAO only on explicit user action, per image, never as a
  background job over the library. Store the key in `SecretStore` and never log it.
- **Cheaper first step.** For a local file, first try an **MD5 lookup on Gelbooru** (`tags=md5:<hex>`,
  cheatsheet **[verified]**). It is exact, free, and sends no image. Use SauceNAO only when MD5 misses,
  for example on re-encoded files.

### B2. Alternatives

- **IQDB** (iqdb.org, gelbooru.iqdb.org, danbooru.iqdb.org): an HTML form only, with no official
  API. iqdb.org now does a **cookie bot check**: a cookieless request redirects through `?ckatt=1..3` to
  `index.php?botcheck=failed` **[verified]**. Scraping it is brittle. Danbooru runs its own IQDB with a
  JSON API (`/iqdb_queries.json`, needs a Danbooru account). It is useful only if Danbooru is ever
  added as a source.
- **ascii2d.net**: HTML only, behind Cloudflare **[verified]**. Not automatable without a
  browser. Skip it.

---

## C. Local tagger models

### C1. Comparison

| Model | Arch / input | Tags (categories) | ONNX size | License | Notes |
|---|---|---|---|---|---|
| **wd-vit-tagger-v3** | ViT-B/16, **448²** | **10,861** = 8,106 general + 2,751 character + 4 rating | 379 MB | Apache-2.0 | Danbooru ≤ 2024-02-28 (id 7,220,105), tags with ≥600 images |
| wd-swinv2-tagger-v3 | SwinV2-B, 448² | same 10,861 | 467 MB | Apache-2.0 | slightly better than ViT, slower |
| wd-convnext-tagger-v3 | ConvNeXt-B, 448² | same | 395 MB | Apache-2.0 | CNN, tends to run well on CoreML |
| **wd-eva02-large-tagger-v3** | EVA02-L (0.3B), 448² | same | 1.26 GB | Apache-2.0 | best WD; ~5× ViT compute |
| wd-v1-4-moat-tagger-v2 | MOAT, 448² | ~9k (v2 list) | 326 MB | Apache-2.0 | older, data to 2022 |
| **pixai-tagger-v0.9** | EVA02-L (head retrained from WD EVA02), 448² | ~13,461 general + character + **copyright** | 1.27 GB (ONNX by deepghs) | Apache-2.0 (HF repo gated "auto") | Danbooru to 2025-01; character micro-F1 ≈0.865 vs WD ≈0.61 by its own protocol; recall-leaning |
| Camie tagger v2 | ViT (143M), **512²** | **70,527**: general, character, **artist, copyright**, meta, rating, year | 789 MB | **GPL-3.0** | micro-F1 67.3%; huge vocab |
| JoyTag | ViT-B/16, 448² | 5,000+ (Danbooru schema, general only) | 366 MB | Apache-2.0 | F1 0.578 @0.4; includes photos; different preprocessing (CLIP mean/std, RGB) |
| DeepDanbooru | ResNet, 512² | ~9–11k | ~170 MB (TF; ONNX community exports) | MIT | old (2021); fastest on CPU in the deeptagger benchmark |

Sources:
- File sizes and licenses come from the HF API **[verified]**: <https://huggingface.co/SmilingWolf/wd-vit-tagger-v3>,
  <https://huggingface.co/SmilingWolf/wd-eva02-large-tagger-v3> (cutoff, onnxruntime ≥ 1.17, dynamic batch),
  <https://huggingface.co/pixai-labs/pixai-tagger-v0.9>, <https://huggingface.co/deepghs/pixai-tagger-v0.9-onnx>,
  <https://huggingface.co/Camais03/camie-tagger-v2>, <https://github.com/fpgaminer/joytag>,
  <https://github.com/KichangKim/DeepDanbooru>.
- The tag counts per category come from `selected_tags.csv` **[verified]**.
- The ViT config (`img_size 448`, mean/std 0.5) is from the timm `config.json` **[verified]**.

### C2. Vocabulary and outputs

- **Output.** One sigmoid score per tag, with a category per tag. In WD `selected_tags.csv` the
  categories are 0 = general, 4 = character, 9 = rating, with ratings `general, sensitive, questionable,
  explicit`.
  - WD v3 has **no artist and no copyright** heads.
  - PixAI adds copyright.
  - Camie adds artist, copyright and year.
  - Common thresholds: general 0.35 (WD) or 0.30 (PixAI); character 0.75–0.85. WD also supports MCut.
- **Danbooru → Gelbooru.** Gelbooru's tag vocabulary is largely Danbooru's: the same snake_case names,
  since much content and many tags were imported. For the WD top ~11k tags, most map 1:1. Differences:
  - Gelbooru keeps some legacy and alias forms.
  - It has its own aliases.
  - Ratings differ: Gelbooru uses `general/sensitive/questionable/explicit` since its 2022 switch
    (Danbooru's names), so they map 1:1.

  Validate the mapping by running the WD tag list through Gelbooru `s=tag&names=` in batches once,
  offline (a dev tool), and shipping a small alias table for the misses. Map tagger ratings to the
  Gelbooru rating field rather than to a tag.
- **WD ONNX preprocessing** (v2-compatible, carried into v3): pad to a square with **white**, resize to
  448 (bicubic/area), channel order **BGR**, layout **NHWC**, float32 in **0–255**, no normalization.
  This is the ONNX graph's convention, which differs from the timm config. Verify the input name and shape
  from the session (`[N,448,448,3]`). JoyTag differs: RGB, NCHW, CLIP mean/std.

### C3. Speed

- Measured: deeptagger, a C++/ONNX Runtime tagger (<https://cgit.janouch.name/gallery/tree/deeptagger/README.adoc>)
  **[secondary]**.
  - On an **M1 Pro CPU** (ORT 1.16) over 179 images including model load: DeepDanbooru batch 8 took
    54 s (~0.3 s/img), and the slowest WD v1.4 ConvNeXtV2 took 157 s (~0.9 s/img).
  - The author found the **CoreML EP "often makes things worse" and uses much more memory**. One
    configuration (MOAT, batch 4, GPU) caused a repeatable kernel panic.
  - That was ORT 1.16 with the old NeuralNetwork format. Recent ORT with `ModelFormat=MLProgram` is
    much better, but **benchmark before enabling it by default**.
- Estimates **[estimate]**:
  - ViT-B/16 @448 is ~80 GFLOPs: about **150–400 ms/img** on Apple-silicon CPU via ORT and
    **20–60 ms** on GPU/ANE via CoreML.
  - EVA02-L @448 is ~4–5× that: about **1–2 s/img on CPU**.
  - Linux CPU (8–16 cores) is similar to the CPU numbers.
  - Backfill rate: 10k images with ViT on CPU at 0.3 s is about 50 min. Run it as a low-priority job
    with 1–2 intra-op threads so the UI stays responsive.

### C4. Running in C++

- **ONNX Runtime C/C++ API** (one dependency on both OSes): prebuilt `onnxruntime-osx-universal2` and
  `onnxruntime-linux-{x64,aarch64}` tarballs from GitHub releases.
  - CoreML EP: `so.AppendExecutionProvider("CoreML", {{"ModelFormat","MLProgram"},
    {"MLComputeUnits","ALL"|"CPUAndGPU"|"CPUAndNeuralEngine"}, {"ModelCacheDirectory", <dataDir>/cache/coreml},
    {"RequireStaticInputShapes","1"}})`. The old `OrtSessionOptionsAppendExecutionProvider_CoreML` is
    deprecated since 1.20. MLProgram needs macOS 12+. The cache is not invalidated on model change,
    so key the directory by model hash (<https://onnxruntime.ai/docs/execution-providers/CoreML-ExecutionProvider.html>)
    **[verified]**.
  - Use a fixed batch size (1 or 4) and static shapes so the CoreML EP takes the whole graph and does
    not partition it.
  - Run on a dedicated `QThread` or job worker, never the GUI thread, with one `Ort::Env` per process.
- **Convert to Core ML directly** (coremltools from PyTorch/timm → `.mlpackage`, optionally fp16 or
  palettized). This gives better ANE use but is macOS-only, so Linux would still need ORT: two code
  paths. Worth it only if ORT+CoreML benchmarks poorly.
- **Model delivery.** Models are 0.4–1.3 GB, so do not bundle them. Download on opt-in **through
  `SafeFetcher`** from a pinned HF revision (a tagged release, as SmilingWolf advises), verify the SHA-256,
  and store under the data dir. Note the network policy: huggingface.co plus its CDN host needs an
  allowlist entry. fp16 or int8 quantized ONNX halves or quarters the size, with a small accuracy loss.

---

## D. Image embeddings for visual search

### D1. Candidates

| Model | Embed dim | Size (fp32) | Text encoder | License | Notes |
|---|---|---|---|---|---|
| OpenCLIP ViT-B/32 laion2b_s34b_b79k | 512 | 605 MB (img ~350 + txt ~250) | yes (English) | **MIT** | baseline; 224²; ~4.4 GFLOPs image |
| SigLIP base-patch16-224 | 768 | 813 MB; ONNX by Xenova: vision 372 MB / fp16 ~190 MB, text 441 MB / int8 111 MB | yes | **Apache-2.0** | better retrieval than CLIP-B |
| SigLIP2 base-patch16-224 / naflex | 768 | 1.5 GB (256k-token Gemma vocab bloats the text tower) | yes, multilingual | Apache-2.0 | best open base model; naflex keeps aspect ratio |
| MobileCLIP / MobileCLIP2 (S0…L) | 512 (S-series) | S0 216 MB, S2 398 MB (.pt) | yes | code MIT, **weights: Apple ML Research Model license = non-commercial research only** | fastest (S2 image 3.6 ms on iPhone 12 ANE); no official ONNX/CoreML; license is a blocker |
| jina-clip-v1 | 768 | vision ONNX 344 MB (fp16 172, int8 88) + text 548 MB | yes (strong long text) | Apache-2.0 | ready-made ONNX |
| jina-clip-v2 | 1024 (Matryoshka, truncatable) | 0.9B params, ONNX fp16 1.7 GB | multilingual | **CC-BY-NC-4.0** | non-commercial |
| **WD tagger penultimate layer** (deepghs `wd14_tagger_with_embeddings`) | 768 (ViT/Swin/ConvNeXt B), 1024 (EVA02-L) | same ONNX as the tagger | no | Apache-2.0 | free when already tagging; strong anime image-to-image similarity |
| **deepghs siglip_beta** (text encoder trained against a frozen wd-swinv2-v3 image tower) | ≈ tagger embedding | image 418 MB + text 394 MB ONNX | **yes, tag-style text** | Apache-2.0 | anime text→image search compatible with WD embeddings; "not production ready" |
| CCIP (deepghs) | character-identity feature | 150 MB ONNX | no | openrail | "same character?" similarity |
| DanbooruCLIP (OysterQAQ, ViT-L/14 tuned on danbooru2021) | 768 | ~1.7 GB | yes | check card | old, large |

Sources **[verified]**:
- HF API listings for size and license: <https://huggingface.co/laion/CLIP-ViT-B-32-laion2B-s34B-b79K>,
  <https://huggingface.co/google/siglip-base-patch16-224>, <https://huggingface.co/Xenova/siglip-base-patch16-224>,
  <https://huggingface.co/google/siglip2-base-patch16-224>, <https://huggingface.co/apple/MobileCLIP2-S2>,
  <https://github.com/apple/ml-mobileclip> (LICENSE_MODELS = Apple ML Research Model TOU),
  <https://huggingface.co/jinaai/jina-clip-v1>, <https://huggingface.co/jinaai/jina-clip-v2>,
  <https://huggingface.co/deepghs/wd14_tagger_with_embeddings>, <https://huggingface.co/deepghs/siglip_beta>,
  <https://huggingface.co/deepghs/ccip_onnx>, <https://huggingface.co/OysterQAQ/DanbooruCLIP>.
- The AMLR terms exclude "use in any commercial product or service"
  (<https://huggingface.co/apple/AIM/blob/main/LICENSE>).

Speed on Apple silicon **[estimate]**:
- B/32 or SigLIP-B/16 @224 image encode: ~30–80 ms on CPU (ORT) and ~5–15 ms on CoreML GPU/ANE.
- Text encode: ~5–20 ms on CPU, done once per query.
- 10k-image backfill: minutes, not hours.
- On a tagged library the WD-embedding route has zero extra inference cost.

### D2. Weakness on anime and NSFW, and mitigations

- General CLIP/SigLIP models learn from web alt-text. Anime art is a small slice of that data, and
  **explicit content was filtered out** of WebLI (SigLIP), DataComp/DFN and most LAION subsets used
  for training. As a result:
  - character and franchise names are weak or unknown;
  - fine anime attributes (hair or eye colour combinations, specific clothing) are blurry;
  - NSFW images collapse into a few generic regions of embedding space, so "find similar" among
    explicit images returns poor neighbours.
- Mitigations:
  1. **Use the tagger as the semantic layer.** Plain-language query → tag expansion (via autocomplete plus
     a small synonym table) → tag search on local tags. This is exact, explainable, and the tagger
     handles NSFW well because Danbooru is NSFW-heavy.
  2. **Image→image similarity from WD embeddings.** Same ONNX run, Apache-2.0, trained on Danbooru.
  3. **Free-text→image:** `siglip_beta` (text tower aligned to WD-Swin embeddings) if an anime-native
     text search is wanted. Otherwise use SigLIP2-B as a general "vibes" search and label it so.
  4. Hybrid ranking: score = α·cosine + β·tag-overlap. Filter by rating first, from the tagger or Gelbooru.

### D3. Storage and search cost

- **Bytes per vector:** 512-d → fp32 2 KB, **fp16 1 KB**, int8 512 B, binary 64 B. 768-d → fp16 1.5 KB,
  int8 768 B, binary 96 B. 1024-d → fp16 2 KB.
  - At 100k images × 768-d: fp16 is about 150 MB and int8 about 75 MB. Store vectors as a BLOB in
    SQLite (one table, `post_id → model_id, vec`).
  - Load them into one contiguous, L2-normalized array on the worker thread at startup. Load lazily,
    on first visual query.
- **Brute-force cosine** (dot product on normalized vectors) **[estimate]**:
  - 10k × 768 = 7.7 MFLOP: well under 1 ms with NEON or `cblas_sgemv` (Accelerate on macOS, OpenBLAS
    or plain auto-vectorized loops on Linux).
  - 100k × 768 = 77 MFLOP, about 150 MB fp16 streamed from memory: about **2–15 ms** single-threaded,
    which is memory-bound.
  - Top-k uses `std::partial_sort` or `nth_element` on 100k scores, which is negligible.
- **When an ANN index is needed:** above about 1M vectors, or when searches run on every keystroke,
  or on many parallel queries. For a personal library (≤ a few 100k) brute force is simpler and exact,
  and has no index-rebuild cost. Optional speed-up: a binary-quantized prefilter (popcount over 96 B
  per vector), then fp16 rescoring of the top ~1k.
- ANN options if ever needed:
  - **usearch**: Apache-2.0, header-only C++11, HNSW, f16/i8/b1, mmap-able
    (<https://github.com/unum-cloud/usearch>).
  - **hnswlib**: Apache-2.0, header-only, f32 only (<https://github.com/nmslib/hnswlib>).
  - **sqlite-vec**: MIT/Apache, `vec0` is brute-force; ANN (DiskANN, IVF) is only in alpha releases
    (<https://github.com/asg017/sqlite-vec/releases>).
  - **SQLite's own vec1**: v0.8, IVFADC+OPQ ANN, f32 only, single C file; its roadmap lists f16/int8
    and dot product (<https://sqlite.org/vec1/doc/trunk/doc/vec1intro.md>, updated 2026-10-01).
  - Any SQLite extension must run inside `DbThread`. Keeping vectors in our own array avoids loading
    extensions at all.

---

## E. Perceptual hashing (near-duplicates)

- **Algorithms** (all give 64 bits, compared by Hamming distance):
  - **aHash**: 8×8 grey mean threshold. Fast, weak against gamma or contrast changes.
  - **dHash**: 9×8 grey, sign of the horizontal gradient. Very fast and robust to brightness;
    good for resizes and re-encodes.
  - **pHash**: 32×32 grey → 2-D DCT → top-left 8×8 low frequencies (skip DC) → threshold at the
    median. The most robust to compression, scaling and small edits; still cheap.
  - None of these handle crops, mirroring or heavy edits well. For those, use embeddings (D).
- **Thresholds (64-bit):** ≤ 4 means near-identical (re-encode or resize); **≤ 8–10 is the usual
  "near-duplicate" cut** for pHash and dHash; 10–16 brings false positives on flat-colour anime art,
  which has large uniform areas. Anime-specific advice:
  - store **both pHash and dHash** and require both under a threshold (e.g. ≤ 8 and ≤ 10);
  - confirm with the aspect ratio (±2%);
  - optionally confirm with embedding cosine (> 0.95).
- **Search structures:**
  - **Brute force:** XOR+popcount over 100k `uint64` takes about **0.1 ms**. Library sizes need nothing
    else.
  - **BK-tree:** fine for small radii (≤ 6–8). It degrades toward a linear scan as the radius grows,
    and is pointer-heavy.
  - **Multi-index hashing** (Norouzi et al.): split 64 bits into m substrings, for example 4×16 or 8×8.
    By pigeonhole, any match within r differs by at most ⌊r/m⌋ in some substring. Exact lookup on
    substring tables is O(1) per table. It can even be done in SQLite with indexed columns
    `h0..h3`. Use it for millions of hashes or SQL-side dedupe.
  - Choose brute force in memory; add MIH columns only if needed.
- **C++ options:**
  - Implement it in-house: about 80 lines on `QImage` (convert to grey, scale with `Qt::SmoothTransformation`,
    a 32×32 DCT-II by matrix multiply, median) plus `std::popcount` (C++20). No dependency, and a
    vector test can pin the output. This is the recommended route.
  - OpenCV `img_hash` (contrib: PHash, AverageHash, BlockMeanHash, MarrHildreth, RadialVariance,
    ColorMoment; Apache-2.0) is too heavy a dependency for this.
  - pHash.org library (GPLv3).
  - Blockhash (MIT).
  - Hash decoded thumbnails, not originals: 64 bits do not need full resolution. This makes hashing
    the whole library a few-minute background job.

---

## Recommendations for Panbooru (C++/Qt)

1. **Gelbooru metadata.** Parse `parent_id`, `has_children`, `has_notes`, `has_comments`, `sample`, `sample_*`,
   `preview_*`, `md5`, `status`, `change`, tolerating strings, numbers and missing fields.
   - Capture a keyed fixture first, since dapi returns 401 without a key.
   - Children: `parent:<id>`, checked against `has_children`.
   - Pools: `pool:<id>` search only, with no HTML scraping in v1.
   - Notes: fetch lazily in the viewer, only when `has_notes`.
2. **Counts.** Use autocomplete `post_count` for single tags. For full queries call `limit=1` + `@attributes.count`,
   debounced at ≥ 500 ms, single-flight, LRU-cached, and behind a per-host token bucket in `SafeFetcher`.
   Show it as "about N" and note the 20k paging ceiling.
3. **Resolution tiers.** preview → sample (`sample==1`) → original; estimate the size by HEAD only when needed.
4. **Source lookup.** Gelbooru `md5:` first. Then SauceNAO (`output_type=2`, `dbmask = 1<<25 | 1<<9`,
   `numres=5`) on explicit user action, with a ≤ 1000 px JPEG upload, the key in `SecretStore`, and
   limits read from the response header. Skip IQDB and ascii2d (bot walls).
5. **Tagger.** Default to **wd-vit-tagger-v3** (379 MB, Apache-2.0, 448², 10.8k tags). Offer
   **wd-eva02-large-tagger-v3** (1.26 GB) as the "quality" option, and **pixai-tagger-v0.9** (Apache-2.0,
   1.27 GB; adds copyright and has much better character recall) as an alternative quality option.
   Avoid Camie (GPL-3.0) unless the app's license allows it. Thresholds: general 0.35, character 0.85
   (WD) / 0.75 (PixAI).
6. **Runtime.** ONNX Runtime C++ (≥ 1.20) on both OSes. On macOS, use the CoreML EP with `MLProgram`, a static batch,
   and `ModelCacheDirectory` keyed by model hash, behind a setting that **defaults to CPU until
   benchmarked** on M-series. Run it on a job worker with low priority and capped intra-op threads.
   Models are downloaded on opt-in via `SafeFetcher` from pinned HF revisions with SHA-256 checks.
7. **Visual search.** Phase 1: **WD-tagger embeddings** (768-d, fp16, BLOB in SQLite) for "more like
   this", at no extra inference cost. Phase 2: plain-language search through **tag expansion** over tagger
   tags; optionally **siglip_beta** text tower for anime free text, or **SigLIP2-B / SigLIP-B (Apache-2.0)**
   for general concepts. **Do not ship MobileCLIP weights** (research-only license) or jina-clip-v2
   (NC). Use in-memory brute-force cosine (Accelerate/NEON); no ANN index below ~1M vectors.
8. **Dedupe.** pHash plus dHash (64-bit each) computed from thumbnails in-house. Near-duplicate
   means both ≤ ~8–10, with an aspect-ratio check. Brute-force popcount; MIH columns only if ever needed.

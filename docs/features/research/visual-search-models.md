# Research: models for visual search, measured on this library

Status: measurements from 2 December 2026, on an Apple M5 Pro (15 cores, 24 GB, macOS 27.2) with ONNX
Runtime 1.32, coremltools 9.0, PyTorch 2.15 and timm 1.0.31. This adds measurements to
[gelbooru-and-models.md](gelbooru-and-models.md) section D and to the open questions of
[visual-search.md](../visual-search.md) (risks 1, 3 and 4). Scripts: `tools/vision-bench/`.

## Short answer

- **Use the WD tagger embedding for anime similarity: `wd-vit-tagger-v3`, 768-d, Apache-2.0.** On this
  library it finds the same character about 4× as often as chance. It keeps explicit seeds with explicit
  neighbours 93% of the time, against 71–89% for general models. It also separates near-duplicates best
  among the small models. Bigger WD-style models (EVA02-L, SwinV2, PixAI) gain at most 5 points on
  "same character" for 2–5× the compute, and they run badly through Core ML.
- **The general models are much better on photos, and a little better on drawing style.** SigLIP2-B/16
  and PE-Core-B/16 (both Apache-2.0) are about equal. Neither is good enough at anime character identity
  or NSFW coherence to be the only index here.
- **Best balance: store both and fuse.** WD-ViT plus SigLIP2-B (mean of the two cosines) loses 2 points
  of character precision. In return it gains on artist and style, has the best NSFW coherence (0.94), and
  triples photo quality (0.13 → 0.40). The cost is about 12 ms per image on this Mac and 3 KB per image.
- **Runtime on macOS: use native Core ML (fp16), not ONNX Runtime's CoreML EP.** WD-ViT needs 8.8 ms per
  image in native Core ML. The CoreML EP needs 32 ms and 16 s per session load, and plain CPU needs 178 ms
  on 2 threads. Linux stays on ONNX Runtime CPU.
- **Search cost is a non-issue.** A 100k × 768 fp16 brute-force scan takes 3 ms on one thread.
- **Change the threshold guesses.** The design's absolute floor of 0.80 for SigLIP excludes nothing: on
  this library the median 10th neighbour of every image already scores 0.86. Use rank plus a
  relative margin, calibrated per model (section 5).

## 1. Candidates

| Model | Trained on | Input | Dim | ONNX MB | License | Tested |
|---|---|---|---|---|---|---|
| wd-vit-tagger-v3 (SmilingWolf, embedding output by deepghs) | Danbooru ≤ 2024-02, NSFW included | 448 | 768 | 379 | Apache-2.0 | yes |
| wd-swinv2 / wd-convnext / wd-eva02-large -tagger-v3 | same | 448 | 1024 | 467 / 395 / 1,260 | Apache-2.0 | yes |
| pixai-tagger-v0.9 (deepghs ONNX) | Danbooru ≤ 2025-01 | 448 | 1024 | 1,271 | Apache-2.0 | yes |
| CCIP caformer (deepghs) | anime character identity | 384 | 768 | 150 | OpenRAIL | yes |
| SigLIP2-B/16 224 and 384, SigLIP2-so400m/16 256 (Google) | WebLI, filtered | 224–384 | 768 / 1152 | 372 / 1,712 | Apache-2.0 | yes |
| PE-Core-B/16 224, PE-Core-S/16 384 (Meta, 2025) | MetaCLIP data | 224 / 384 | 768 / 384 | 374 / 102 | Apache-2.0 | yes |
| DINOv2-S/B reg4 (Meta), self-supervised | LVD-142M, curated | 224 | 384 / 768 | 87 / 343 | Apache-2.0 | yes |
| DINOv3-S+/B (Meta, 2025), self-supervised | LVD-1689M | 224 | 384 / 768 | 115 / 343 | **DINOv3 License** (custom; commercial use allowed with restrictions) | yes |
| CLIP ViT-B/32 (OpenAI) | WIT-400M | 224 | 768 | 350 | MIT | yes |
| animetimm `*.dbv4-full` (deepghs, 2025–26): caformer, swinv2, MobileNetV4, EVA02… | Danbooru, newer | 256–448 | varies | 190–1,270 | **GPL-3.0**, HF-gated | no (gated) |
| SSCD (Meta), copy detection | DISC21 | 288 | 512 | — | **CC-BY-NC** | no (license) |
| MobileCLIP, jina-clip-v2 | — | — | — | — | non-commercial | no (license) |

General web-trained models drop explicit content in training, and Danbooru-trained taggers do not; the
NSFW numbers below show what this costs. No public benchmark compares these models on anime
retrieval. A 2026 anime character dataset paper still uses CLIP-B/32 as its baseline, so measuring on
this library was the only way to choose.

## 2. Method

- **Library set:** 1,204 images from the Panbooru library. Videos are excluded (34), and so are 56 posts
  whose tags mark them as depicting minors; nobody looked at the images, everything is scored on
  numbers.
  - Content is 2D anime, heavily one franchise (Hibike! Euphonium: 1,017 posts), 400 characters,
    315 artists.
  - Ratings: 1,022 general, 150 explicit, 32 questionable or sensitive. There are only 2 3D posts and
    2 photos, so **3D is effectively untested**.
- **Ground truth:** the post's Gelbooru tags. Metrics, for the 10 nearest neighbours (excluding the seed):
  - **char P@10:** share of neighbours with a character in common with the seed.
  - **artist P@10:** the same, over seeds whose artist has at least 2 posts. This is the **least biased
    anime metric**: WD v3 has no artist head.
  - **tag Jaccard@10:** mean general-tag overlap.
  - **NSFW P@10:** for explicit or questionable seeds, the share of neighbours that are explicit or
    questionable as well.
  - **Bias:** character and general tags are what the taggers were trained to predict, so those two
    columns favour the WD, PixAI and CCIP models.
- **Near-duplicates:** 200 library images × 6 edits each. The edits are an 84% crop, a mirror, half size at
  JPEG q30, a 200 px thumbnail, a letterbox with a watermark text, and a colour shift. Each edit has to find
  its original among all 1,204 images.
  - **dup R@1:** share of edits that find their original first.
  - **dup sep.:** balanced accuracy of the best single global cosine threshold between "the original"
    and "the closest other image". It tells whether a fixed near-duplicate threshold can work.
- **Photo control:** Oxford-IIIT Pet, test split, 10 photos for each of 37 breeds (CC BY-SA 4.0).
  P@10 is the share of neighbours of the same breed.
- **Preprocessing:** pad to a square with white, then resize; CCIP squashes instead. All ONNX exports were
  checked against PyTorch (cosine 1.00000).

## 3. Quality

| model | dim | char P@10 | artist P@10 | tag Jaccard | NSFW P@10 | dup R@1 | dup sep. | pets P@10 |
|---|---|---|---|---|---|---|---|---|
| *random* | | 0.152 | 0.025 | | 0.139 | | | 0.024 |
| **wd-vit-v3** | 768 | 0.581 | 0.337 | 0.260 | 0.934 | 0.984 | 0.934 | 0.130 |
| wd-swinv2-v3 | 1024 | 0.606 | 0.338 | 0.260 | 0.898 | 0.985 | 0.915 | 0.123 |
| wd-convnext-v3 | 1024 | 0.597 | 0.340 | 0.256 | 0.796 | 0.988 | 0.913 | 0.130 |
| wd-eva02-l-v3 | 1024 | **0.631** | 0.336 | 0.259 | 0.896 | 0.983 | 0.941 | 0.132 |
| pixai-v0.9 | 1024 | 0.590 | 0.344 | 0.257 | 0.894 | 0.984 | 0.938 | 0.131 |
| ccip-caformer | 768 | *0.703* | 0.243 | 0.181 | 0.515 | 0.965 | 0.869 | 0.177 |
| **siglip2-b16-224** | 768 | 0.427 | 0.350 | 0.233 | 0.884 | 0.981 | 0.851 | 0.520 |
| siglip2-b16-384 | 768 | 0.442 | 0.364 | 0.238 | 0.912 | 0.985 | 0.831 | 0.530 |
| siglip2-so400m-256 | 1152 | 0.430 | **0.380** | 0.234 | 0.896 | 0.974 | 0.797 | 0.532 |
| **pe-core-b16** | 768 | 0.422 | 0.339 | 0.233 | 0.890 | 0.986 | 0.917 | 0.514 |
| pe-core-s16-384 | 384 | 0.415 | 0.339 | 0.224 | 0.853 | 0.986 | 0.877 | 0.438 |
| clip-b32-openai | 768 | 0.448 | 0.343 | 0.220 | 0.818 | 0.970 | 0.912 | 0.337 |
| dinov2-b14-reg-224 | 768 | 0.283 | 0.252 | 0.202 | 0.707 | 0.984 | 0.908 | **0.713** |
| dinov2-s14-reg-224 | 384 | 0.292 | 0.265 | 0.192 | 0.619 | 0.984 | 0.928 | 0.648 |
| dinov3-b16-224 | 768 | 0.295 | 0.276 | 0.209 | 0.741 | 0.980 | 0.892 | 0.322 |
| dinov3-s16plus-224 | 384 | 0.284 | 0.265 | 0.202 | 0.746 | 0.975 | 0.877 | 0.283 |
| *Fusions (mean of the two cosines)* | | | | | | | | |
| **wd-vit-v3 + siglip2-b16-224** | 1536 | 0.565 | 0.359 | **0.261** | 0.939 | 0.988 | 0.930 | 0.402 |
| wd-vit-v3 + pe-core-b16 | 1536 | 0.556 | 0.358 | 0.260 | **0.949** | 0.988 | 0.943 | 0.408 |
| wd-eva02-l-v3 + pe-core-b16 | 1792 | 0.601 | 0.355 | 0.261 | 0.940 | 0.988 | 0.946 | 0.360 |
| wd-vit-v3 + dinov2-b14-reg-224 | 1536 | 0.481 | 0.320 | 0.247 | 0.898 | 0.986 | **0.953** | 0.693 |
| wd-vit-v3 + ccip-caformer | 1536 | *0.723* | 0.306 | 0.229 | 0.807 | 0.984 | 0.938 | 0.204 |

What the table shows:

- **Anime character and content.** The Danbooru-trained taggers lead clearly (0.58–0.63 against
  0.42–0.45 for SigLIP2, PE and CLIP). Part of that lead is the bias noted above.
  - Between WD models the differences are small. EVA02-L is the best at +5 points over ViT, for about
    5× the compute.
- **Drawing style (artist).** The models are close (0.34–0.38). The SigLIP2 family is slightly ahead,
  and the WD models are not better than general models here.
- **NSFW coherence.** This is where the training data shows: WD-ViT reaches 0.93. The general models
  reach 0.82–0.91, and the self-supervised DINO models only 0.62–0.75. Their curated data has little
  explicit art, so explicit and safe images mix in their neighbourhoods.
- **Near-duplicates.** Every model finds the original for about 98% of the edits. The remaining 1–2% are
  probably real duplicates in the library, where another copy scores as high as the original.
  - A fixed embedding threshold works best for WD and DINO (balanced accuracy ≥ 0.93), and worst for
    SigLIP2 (0.80–0.85), whose neighbours all score high.
  - Keep pHash and dHash as the primary near-identical test, as the design says. Use the embedding to
    confirm.
- **Photos.** DINOv2 is clearly best (0.71). SigLIP2 and PE-Core reach 0.51–0.53, CLIP 0.34, and the WD
  family 0.13 (5× chance, but poor).
  - DINOv3 is far behind DINOv2 here with plain pooled features. It might need its patch features or a
    different pooling, which was not tried.
- **CCIP** is a character-identity specialist. It is the best on "same character", but poor on overall look
  and NSFW. That makes it a candidate for a later "same character" mode, not for More like this.
- **3D renders** are untested: the library has 2. Expect them to behave between anime and photos.
  Gelbooru 3D is mostly NSFW, which favours WD.

## 4. Speed on this Mac

Milliseconds per image; one subprocess per configuration, median of warm runs. "b8" is a static batch of 8
(per-image time shown). ORT = ONNX Runtime 1.32; the CoreML EP ran with `ModelFormat=MLProgram`
and a model cache directory.

| model | ORT CPU 1 thr | ORT CPU 2 thr | ORT CPU 8 thr b8 | ORT CoreML EP b1 | EP b8 (GPU) | EP Neural Engine b8 | **native Core ML fp16** |
|---|---|---|---|---|---|---|---|
| wd-vit-v3 | 221 | 178 | 115 | 32 | 33 | 112 | **8.8** (GPU), 27 (ANE) |
| siglip2-b16-224 | 46 | 39 | 21 | 10 | 8 | 23 | **3.3** (GPU), 3.8 (ANE) |
| pe-core-b16 | 60 | 50 | 32 | 19 | 11 | 28 | **3.9** (GPU), 4.4 (ANE) |
| dinov2-b14-reg-224 | 63 | 51 | 32 | 11 | 10 | 31 | 16 at 518 px (GPU); **ANE output wrong** |
| clip-b32-openai | 12 | 11 | 7 | 4 | 2 | 6 | |
| ccip-caformer | 163 | 128 | 66 | 14 | 12 | 73 | |
| pe-core-s16-384 | 78 | 62 | 43 | 27 | 13 | 32 | |
| dinov2-s14-reg-224 | 25 | 22 | 11 | 4 | 3 | 14 | |
| dinov3-s16plus-224 | 21 | 20 | 9 | 10 | 6 | 11 | |
| dinov3-b16-224 | 50 | 40 | 24 | 18 | 10 | 27 | |
| siglip2-b16-384 | 153 | 120 | 79 | 23 | 24 | 75 | |
| wd-swinv2-v3 | 312 | 241 | 138 | 118 | 168 | 248 | |
| wd-convnext-v3 | 367 | 251 | 122 | 33 | 31 | 137 | |
| siglip2-so400m-256 | 238 | 188 | 135 | 46 | 43 | 144 | |
| pixai-v0.9 | 951 | 799 | 530 | 214 | **8,104** | 681 | |
| wd-eva02-l-v3 | 1,188 | 930 | 557 | 205 | **8,800** | 785 | |

**ONNX Runtime CoreML EP:**
- **Session load is slow.** A cold load (first compile) takes 60–90 s for B-size models and 445 s for
  so400m. A load from the cache still takes **15–17 s** for every B-size model.
- **Memory peaks at 7–8 GB** for B-size models during that compile, and at 12–17 GB for EVA02-L and PixAI.
- **Large models degrade badly in batch 8.** EVA02-L and PixAI take 8 s per image, probably because the
  graph is split between CoreML and CPU.
- **Outputs match CPU to 5 decimals,** so the EP computes in fp32. That leaves most of the GPU's speed
  unused.

**Native Core ML (coremltools 9, `mlprogram`, fp16, static batch 1):**
- **Conversion is quick:** 2–6 s per model, offline. The `.mlpackage` is 173–185 MB, half the ONNX size.
- **Loading takes 0.4–0.8 s on the GPU** and 2–3 s on the Neural Engine, every time.
- **It is 3–4× faster than the CoreML EP:** WD-ViT 8.8 ms, SigLIP2-B 3.3 ms, PE-Core-B 3.9 ms.
- **Accuracy:** cosine to PyTorch fp32 is ≥ 0.9999 on the GPU and the Neural Engine, except DINOv2 on the
  Neural Engine at **0.589**. That output is garbage, probably from fp16 overflow. **Validate every model
  on every compute unit before shipping** (a vector test with a reference embedding).
- **Conversion paths:** PE-Core needs the `torch.export` path; the TorchScript path fails on its rotary
  embedding. WD-ViT loads in timm from `SmilingWolf/wd-vit-tagger-v3` with `reset_classifier(0)`.

Backfill time for 13,000 images (encoder only, not counting decode):

| model | native Core ML (Mac) | ORT CPU 2 thr (Linux-like) |
|---|---|---|
| wd-vit-v3 | ~2 min | ~39 min |
| siglip2-b16-224 | < 1 min | ~8.5 min |
| both (fusion) | ~3 min | ~47 min |

**One remote post embedded on the fly**, as in visual-search.md section 3: about 10 ms with native Core ML.
ORT CPU on 2 threads takes 180 ms for WD-ViT. The design's estimate of "10–80 ms" holds only on the Mac
path.

### Vector scan (C++, `tools/vision-bench/scan_bench.cpp`)

Single thread, scores for all N vectors, then the top 100:

| N × dim | fp16 loop | fp32 `cblas_sgemv` (Accelerate) | top-100 | fp16 RAM |
|---|---|---|---|---|
| 10k × 768 | 0.27 ms | 0.18 ms | 0.01 ms | 15 MB |
| 100k × 768 | 3.1 ms | 1.4 ms | 0.05 ms | 154 MB |
| 1M × 768 | 30 ms | 14 ms | 0.4 ms | 1.5 GB |
| 100k × 1536 (fusion) | ~6 ms | ~3 ms | 0.05 ms | 307 MB |

The fp16 loop must be compiled so that it vectorizes: `-ffast-math` on that one file, or explicit NEON
with several accumulators. Strict FP ordering made it 10× slower (31 ms at 100k × 768). This confirms the
design: brute force, no ANN index.

## 5. Score distributions (for thresholds)

Median cosine over the library: the best neighbour, the 10th neighbour, an edited copy against its
original, and an edited copy against the closest other image:

| model | top-1 | top-10 | dup vs original | dup vs best other |
|---|---|---|---|---|
| wd-vit-v3 | 0.771 | 0.679 | 0.971 | 0.764 |
| siglip2-b16-224 | 0.896 | 0.856 | 0.975 | 0.888 |
| pe-core-b16 | 0.861 | 0.813 | 0.975 | 0.859 |
| dinov2-b14-reg-224 | 0.795 | 0.721 | 0.968 | 0.793 |
| wd-vit-v3 + siglip2-b16-224 | 0.820 | 0.748 | 0.971 | 0.814 |

- **The ranges differ a lot per model.** The design's "floor 0.80 (SigLIP)" would mark nearly every
  image in this library as a strong match. An absolute floor only works per model and per library.
- **Suggested rule:** strong = rank ≤ 48 *and* score ≥ best − margin. Start with a margin of 0.08 for
  WD-ViT and 0.04 for SigLIP2. Tune both on the 20-query labelled set the design already plans.
- **Embedding confirmation for near-duplicates:** ≥ 0.93 for WD-ViT (a duplicate scores 0.97, the closest
  other image 0.76). SigLIP2 is too compressed for that job.

## 6. Recommendation for the design

1. **The default model is WD-ViT v3** (embedding output of the tagger ONNX, 768-d). This settles
   risk 1 of visual-search.md: SigLIP should not be the default for this kind of library.
   - If the autotagging feature ships, its tagger run produces the same embedding at no extra cost.
2. **Add SigLIP2-B/16 as a second vector and fuse the scores,** as the recommended setting (the Settings
   "Model" combo becomes "Anime (WD) / Anime + general (WD + SigLIP2)").
   - It helps photos (3×), drawing style and NSFW coherence, and costs 2 points of character precision.
   - It also keeps the text tower option open for a later search by description.
   - PE-Core-B/16 is an equal alternative.
   - Store both vectors in `media_embeddings` under separate `model_id`s, and fuse at query time:
     `score = (cos_wd + cos_siglip) / 2`.
3. **Leave out** the EVA02-L, SwinV2, ConvNeXt and PixAI encoders (little gain, slow or broken on Core
   ML), DINOv3 (worse, custom license), DINOv2 as the main index (bad on anime and NSFW, although best on
   photos), and the GPL or non-commercial weights.
4. **Runtime:** this settles risk 4 and changes the plan.
   - **macOS: native Core ML** (`.mlpackage` fp16, converted by us, SHA-pinned, downloaded like the
     ONNX file).
     - Run it on `CPUAndNeuralEngine` for background indexing where the model passes validation there
       (SigLIP2, PE-Core and WD-ViT do). That keeps the GPU free for Qt Quick's Metal rendering while you
       scroll.
     - Otherwise use `CPUAndGPU`, throttled.
   - **Linux: ONNX Runtime CPU,** 2 threads.
   - This is the "two code paths" that research C4 warned about. The measured gap (20–25× over ORT CPU,
     3–4× over the CoreML EP, and no 16 s load) pays for it. If one path is a hard requirement, use ORT
     CPU everywhere and accept ~40 minutes per 13k images in the background. Don't use the CoreML EP.
5. **Thresholds:** replace the absolute floor with the rule in section 5, calibrated per model.
6. **Still open:** a blind check of the neighbours by the owner, the 3D renders, and the animetimm
   dbv4 taggers (GPL-3.0, HF-gated; newer Danbooru data).

## Reproduce

See `tools/vision-bench/README.md`. Model files and embeddings are written outside the repository.

Sources:
- <https://huggingface.co/deepghs/wd14_tagger_with_embeddings>,
  <https://huggingface.co/deepghs/pixai-tagger-v0.9-onnx>, <https://huggingface.co/deepghs/ccip_onnx>
- <https://huggingface.co/google/siglip2-base-patch16-224>, <https://huggingface.co/facebook/PE-Core-B16-224>
  (Apache-2.0), <https://arxiv.org/abs/2504.13181>
- <https://ai.meta.com/resources/models-and-libraries/dinov3-license>,
  <https://github.com/facebookresearch/dinov3/issues/31>
- <https://huggingface.co/animetimm/caformer_b36.dbv4-full> (GPL-3.0),
  <https://github.com/facebookresearch/sscd-copy-detection> (CC-BY-NC)
- <https://huggingface.co/datasets/timm/oxford-iiit-pet>,
  <https://dl.acm.org/doi/10.1145/3805622.3810619> (Anime-2026, CLIP-B/32 baseline)

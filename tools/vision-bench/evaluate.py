"""Score embeddings from embed.py. Prints a markdown table and writes results.json.

Library metrics are over the Panbooru set (Gelbooru tags as ground truth); P@10 excludes the query.
Near-duplicate metrics: each of 200 originals gets 6 edits; the edit must find its original among
all library images. Photos: Oxford-IIIT Pet, P@10 same breed.
"""
import argparse, json, os, itertools
import numpy as np

def p_at_k(S, rel, k=10):
    S = S.copy(); np.fill_diagonal(S, -np.inf)
    top = np.argsort(-S, axis=1)[:, :k]
    return np.array([rel(i, top[i]) for i in range(len(S))], dtype=object)

def main():
    ap = argparse.ArgumentParser(); ap.add_argument("--emb", required=True); ap.add_argument("--data", required=True)
    ap.add_argument("--fuse", nargs="*", default=[]); a = ap.parse_args()
    lib = json.load(open(f"{a.data}/set/items.json")); pets = json.load(open(f"{a.data}/pets/items.json"))
    names = sorted(f[:-4] for f in os.listdir(a.emb) if f.endswith(".npz"))
    D = {n: dict(np.load(f"{a.emb}/{n}.npz")) for n in names}
    for f in a.fuse:  # "a+b": mean of the two cosine scores, by concatenating scaled vectors
        x, y = f.split("+")
        if x in D and y in D:
            D[f] = {k: (np.concatenate([D[x][k], D[y][k]], 1) / np.sqrt(2) if k in ("lib", "aug", "pets") else D[x][k]) for k in D[x]}
    tagsets = {c: [set(it["tags"].get(c, [])) for it in lib] for c in ("character", "artist", "general", "copyright")}
    explicit = np.array([it["rating"] in ("explicit", "questionable") for it in lib])
    from collections import Counter
    acount = Counter(t for s in tagsets["artist"] for t in s)
    n = len(lib); res = {}
    # random baselines
    def base(c, cond):
        q = [i for i in range(n) if cond(i)]
        return np.mean([sum(1 for j in range(n) if j != i and tagsets[c][i] & tagsets[c][j]) / (n - 1) for i in q])
    baseline = {"char": base("character", lambda i: tagsets["character"][i]),
                "artist": base("artist", lambda i: any(acount[t] > 1 for t in tagsets["artist"][i])),
                "nsfw": explicit.mean(), "pets": 9 / 369}
    for name, E in D.items():
        S = E["lib"] @ E["lib"].T; np.fill_diagonal(S, -np.inf); top = np.argsort(-S, axis=1)[:, :10]
        ch = [np.mean([bool(tagsets["character"][i] & tagsets["character"][j]) for j in top[i]]) for i in range(n) if tagsets["character"][i]]
        ar = [np.mean([bool(tagsets["artist"][i] & tagsets["artist"][j]) for j in top[i]]) for i in range(n) if any(acount[t] > 1 for t in tagsets["artist"][i])]
        ja = [np.mean([len(tagsets["general"][i] & tagsets["general"][j]) / max(1, len(tagsets["general"][i] | tagsets["general"][j])) for j in top[i]]) for i in range(n)]
        nsfw = [np.mean(explicit[top[i]]) for i in range(n) if explicit[i]]
        # near-duplicates
        A = E["aug"] @ E["lib"].T; src = E["aug_src"]; kinds = E["aug_kind"]
        pos = A[np.arange(len(A)), src]; A2 = A.copy(); A2[np.arange(len(A)), src] = -np.inf; neg = A2.max(1)
        r1 = pos > neg
        thr = np.unique(np.concatenate([pos, neg])); best = max(((pos >= t).mean() + (neg < t).mean()) / 2 for t in thr[::max(1, len(thr) // 400)])
        perk = {k: float(r1[kinds == k].mean()) for k in sorted(set(kinds))}
        # photos
        P = E["pets"] @ E["pets"].T; np.fill_diagonal(P, -np.inf); tp = np.argsort(-P, axis=1)[:, :10]
        lab = np.array([p["label"] for p in pets]); pet = (lab[tp] == lab[:, None]).mean()
        # score spread for thresholds: best and 10th neighbour cosine
        res[name] = {"char_p10": float(np.mean(ch)), "artist_p10": float(np.mean(ar)), "gen_jacc10": float(np.mean(ja)),
                     "nsfw_p10": float(np.mean(nsfw)), "dup_r1": float(r1.mean()), "dup_sep": float(best), "dup_by_kind": perk,
                     "pets_p10": float(pet), "cos_top1_median": float(np.median(S.max(1))), "cos_top10_median": float(np.median(np.sort(S, 1)[:, -10])),
                     "dup_pos_median": float(np.median(pos)), "dup_neg_median": float(np.median(neg)), "dim": int(E["lib"].shape[1])}
    json.dump({"baseline": baseline, "models": res}, open(f"{a.emb}/results.json", "w"), indent=1)
    print("| model | dim | char P@10 | artist P@10 | tag Jaccard@10 | NSFW→NSFW P@10 | dup R@1 | dup sep. | pets P@10 |")
    print("|---|---|---|---|---|---|---|---|---|")
    print(f"| random | | {baseline['char']:.3f} | {baseline['artist']:.3f} | | {baseline['nsfw']:.3f} | | | {baseline['pets']:.3f} |")
    for nme, r in sorted(res.items(), key=lambda kv: -kv[1]["char_p10"]):
        print(f"| {nme} | {r['dim']} | {r['char_p10']:.3f} | {r['artist_p10']:.3f} | {r['gen_jacc10']:.3f} | {r['nsfw_p10']:.3f} | {r['dup_r1']:.3f} | {r['dup_sep']:.3f} | {r['pets_p10']:.3f} |")
    print("\nnear-duplicate R@1 by edit:")
    for nme, r in res.items(): print(f"  {nme:28s}", " ".join(f"{k}={v:.2f}" for k, v in r["dup_by_kind"].items()))
    print("\ncosine medians (top1 / top10 / dup pos / best non-dup):")
    for nme, r in res.items(): print(f"  {nme:28s} {r['cos_top1_median']:.3f} {r['cos_top10_median']:.3f} {r['dup_pos_median']:.3f} {r['dup_neg_median']:.3f}")

main()

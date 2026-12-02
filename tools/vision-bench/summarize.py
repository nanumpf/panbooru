"""Merge results.json (quality) and speed.jsonl (speed) into one markdown table."""
import json, sys
emb, speed = sys.argv[1], sys.argv[2]
q = json.load(open(f"{emb}/results.json"))["models"]
sp = {}
for line in open(speed):
    r = json.loads(line); sp.setdefault(r["model"], {})[r["config"]] = r
print("| model | MB | dim | cpu 1 thr | cpu 2 thr | cpu 8 thr b8 | CoreML ALL b1 | CoreML ALL b8 | CoreML GPU b8 | CoreML ANE b8 | CoreML cold / warm load s | peak RSS MB (best CoreML) | max cos dev |")
print("|---|---|---|---|---|---|---|---|---|---|---|---|---|")
meta = lambda m: json.load(open(f"{sys.argv[3]}/{m}/meta.json"))
for m, c in sp.items():
    g = lambda k: (f"{c[k]['ms_per_img']:.0f}" if k in c and "ms_per_img" in c[k] else "err")
    co = [c[k] for k in ("coreml_all_b8", "coreml_gpu_b8", "coreml_ane_b8", "coreml_all_b1") if k in c and "ms_per_img" in c[k]]
    best = min(co, key=lambda r: r["ms_per_img"]) if co else {}
    dev = max((1 - r.get("cos_vs_cpu", 1)) for r in c.values())
    print(f"| {m} | {meta(m)['bytes']/1e6:.0f} | {q.get(m, {}).get('dim', '')} | {g('cpu1_b1')} | {g('cpu2_b1')} | {g('cpu8_b8')} | {g('coreml_all_b1')} | {g('coreml_all_b8')} | {g('coreml_gpu_b8')} | {g('coreml_ane_b8')} | "
          f"{best.get('load_s', '')} / {best.get('warm_load_s', '')} | {best.get('peak_rss_mb', '')} | {dev:.0e} |")

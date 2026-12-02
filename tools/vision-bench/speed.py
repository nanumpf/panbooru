"""Encoder speed on this machine: ONNX Runtime CPU and CoreML EP configurations, one subprocess each.

Prints JSON lines: model, config, load_s (session creation incl. CoreML compile), ms_per_img (median of
timed runs after warm-up), peak_rss_mb, cos_vs_cpu (CoreML output vs CPU output on the same input).
"""
import json, os, resource, statistics, subprocess, sys, time
import numpy as np

CONFIGS = {
    "cpu1_b1": ("cpu", 1, 1, None), "cpu2_b1": ("cpu", 2, 1, None), "cpu8_b8": ("cpu", 8, 8, None),
    "coreml_all_b1": ("coreml", 2, 1, "ALL"), "coreml_all_b8": ("coreml", 2, 8, "ALL"),
    "coreml_gpu_b8": ("coreml", 2, 8, "CPUAndGPU"), "coreml_ane_b8": ("coreml", 2, 8, "CPUAndNeuralEngine"),
}

def child(mdir, cfg, cache):
    import onnxruntime as ort
    kind, threads, batch, units = CONFIGS[cfg]
    os.makedirs(os.path.dirname(cache), exist_ok=True)
    meta = json.load(open(f"{mdir}/meta.json")); S = meta["size"]
    so = ort.SessionOptions(); so.intra_op_num_threads = threads; so.inter_op_num_threads = 1
    so.log_severity_level = 3
    prov = ["CPUExecutionProvider"]
    if kind == "coreml":
        os.makedirs(cache, exist_ok=True)
        prov = [("CoreMLExecutionProvider", {"ModelFormat": "MLProgram", "MLComputeUnits": units,
                 "RequireStaticInputShapes": "1", "ModelCacheDirectory": cache}), "CPUExecutionProvider"]
    t0 = time.perf_counter(); sess = ort.InferenceSession(f"{mdir}/b{batch}.onnx", so, providers=prov); load = time.perf_counter() - t0
    warm = None
    if kind == "coreml":  # second session reuses the compiled model from ModelCacheDirectory
        del sess; t0 = time.perf_counter(); sess = ort.InferenceSession(f"{mdir}/b{batch}.onnx", so, providers=prov); warm = time.perf_counter() - t0
    inp = sess.get_inputs()[0]
    shape = [batch, S, S, 3] if meta["layout"] == "wd" else [batch, 3, S, S]
    x = np.random.RandomState(1).rand(*shape).astype(np.float32) * (255 if meta["layout"] == "wd" else 1)
    outs = [o.name for o in sess.get_outputs()]
    oname = {"wd": outs[-1], "nchw_half": "embedding"}.get(meta["layout"], outs[0])
    for _ in range(2): y = sess.run([oname], {inp.name: x})[0]
    n = 3 if batch == 8 else 8; ts = []
    for _ in range(n):
        t = time.perf_counter(); sess.run([oname], {inp.name: x}); ts.append(time.perf_counter() - t)
    rss = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss / 1e6  # bytes on macOS
    np.save(f"{cache}.{cfg}.npy", y.reshape(batch, -1)[0])
    print(json.dumps({"load_s": round(load, 2), "warm_load_s": warm and round(warm, 2), "ms_per_img": round(statistics.median(ts) * 1000 / batch, 1), "peak_rss_mb": round(rss)}))

def main():
    models, out = sys.argv[1], sys.argv[2]; names = sys.argv[3:] or sorted(os.listdir(models))
    with open(out, "a") as f:
        for n in names:
            cpu_ref = None
            for cfg in CONFIGS:
                cache = f"{os.path.dirname(os.path.abspath(out))}/coreml-cache/{n}-{cfg}"
                if cfg.startswith("coreml"):
                    import shutil; shutil.rmtree(cache, ignore_errors=True)  # measure a cold compile
                try:
                    r = subprocess.run([sys.executable, "-I", __file__, "--child", f"{models}/{n}", cfg, cache],
                                       capture_output=True, text=True, timeout=1800)
                    res = json.loads(r.stdout.strip().splitlines()[-1])
                    y = np.load(f"{cache}.{cfg}.npy")
                    if cfg == "cpu1_b1": cpu_ref = y
                    if cpu_ref is not None: res["cos_vs_cpu"] = round(float(y @ cpu_ref / np.linalg.norm(y) / np.linalg.norm(cpu_ref)), 5)
                except Exception as e:
                    res = {"error": (r.stderr.strip().splitlines() or [str(e)])[-1][:200]}
                res.update(model=n, config=cfg); print(json.dumps(res), flush=True); f.write(json.dumps(res) + "\n"); f.flush()

if __name__ == "__main__":
    if sys.argv[1] == "--child": child(*sys.argv[2:])
    else: main()

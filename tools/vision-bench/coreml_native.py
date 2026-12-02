"""Native Core ML path: timm model -> .mlpackage (fp16, static batch 1), then load and predict timings
per compute unit. Compares embedding with PyTorch fp32 (cosine)."""
import json, sys, time, statistics, os, shutil
import numpy as np, torch, timm, coremltools as ct
timm.layers.set_fused_attn(False)
tid, size, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
m = timm.create_model(tid, pretrained=True).eval(); m.reset_classifier(0)
x = torch.from_numpy(np.random.RandomState(1).rand(1, 3, size, size).astype(np.float32))
with torch.no_grad(): ref = m(x).numpy()[0]; tr = torch.jit.trace(m, x)
t0 = time.perf_counter()
kw = dict(convert_to="mlprogram", compute_precision=ct.precision.FLOAT16, minimum_deployment_target=ct.target.macOS15)
try:
    ml = ct.convert(tr, inputs=[ct.TensorType(name="x", shape=x.shape)], **kw); path = "torchscript"
except Exception:  # e.g. PE-Core's RoPE: fall back to torch.export
    ep = torch.export.export(m, (x,)).run_decompositions({})
    ml = ct.convert(ep, **kw); path = "torch.export"
shutil.rmtree(out, ignore_errors=True); ml.save(out); conv = time.perf_counter() - t0
iname = ml.get_spec().description.input[0].name
res = {"model": tid, "path": path, "convert_s": round(conv, 1), "mlpackage_mb": round(sum(os.path.getsize(os.path.join(d, f)) for d, _, fs in os.walk(out) for f in fs) / 1e6)}
for cu in ("ALL", "CPU_AND_GPU", "CPU_AND_NE", "CPU_ONLY"):
    loads = []
    for _ in range(2):
        t0 = time.perf_counter(); mm = ct.models.MLModel(out, compute_units=getattr(ct.ComputeUnit, cu)); loads.append(time.perf_counter() - t0)
    for _ in range(3): y = list(mm.predict({iname: x.numpy()}).values())[0]
    ts = []
    for _ in range(10):
        t0 = time.perf_counter(); mm.predict({iname: x.numpy()}); ts.append(time.perf_counter() - t0)
    y = np.asarray(y).reshape(-1)
    res[cu] = {"load_first_s": round(loads[0], 2), "load_again_s": round(loads[1], 2), "ms": round(statistics.median(ts) * 1000, 1),
               "cos_vs_torch": round(float(y @ ref / np.linalg.norm(y) / np.linalg.norm(ref)), 5)}
print(json.dumps(res))

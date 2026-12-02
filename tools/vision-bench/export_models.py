"""Download candidate models and produce image-encoder ONNX files with static batch 1 and 8.

<models>/<name>/b1.onnx, b8.onnx, meta.json  (meta: input size, layout, norm, output index)
"""
import argparse, json, os, shutil, sys
import onnx, torch, timm
from huggingface_hub import hf_hub_download

TIMM = {  # name: timm id
    "clip-b32-openai": "vit_base_patch32_clip_224.openai",
    "siglip2-b16-224": "vit_base_patch16_siglip_224.v2_webli",
    "siglip2-b16-384": "vit_base_patch16_siglip_384.v2_webli",
    "siglip2-so400m-256": "vit_so400m_patch16_siglip_256.v2_webli",
    "dinov2-s14-reg-224": ("vit_small_patch14_reg4_dinov2.lvd142m", {"img_size": 224}),
    "dinov2-b14-reg-224": ("vit_base_patch14_reg4_dinov2.lvd142m", {"img_size": 224}),
    "dinov3-s16plus-224": ("vit_small_plus_patch16_dinov3.lvd1689m", {"img_size": 224}),
    "dinov3-b16-224": ("vit_base_patch16_dinov3.lvd1689m", {"img_size": 224}),
    "pe-core-b16": "vit_pe_core_base_patch16_224.fb",
    "pe-core-s16-384": "vit_pe_core_small_patch16_384.fb",
}
ONNX = {  # name: (repo, file, layout, size, norm, embedding-output index or name)
    "wd-vit-v3": ("deepghs/wd14_tagger_with_embeddings", "SmilingWolf/wd-vit-tagger-v3/model.onnx", "wd", 448),
    "wd-swinv2-v3": ("deepghs/wd14_tagger_with_embeddings", "SmilingWolf/wd-swinv2-tagger-v3/model.onnx", "wd", 448),
    "wd-convnext-v3": ("deepghs/wd14_tagger_with_embeddings", "SmilingWolf/wd-convnext-tagger-v3/model.onnx", "wd", 448),
    "wd-eva02-l-v3": ("deepghs/wd14_tagger_with_embeddings", "SmilingWolf/wd-eva02-large-tagger-v3/model.onnx", "wd", 448),
    "pixai-v0.9": ("deepghs/pixai-tagger-v0.9-onnx", "model.onnx", "nchw_half", 448),
    "ccip-caformer": ("deepghs/ccip_onnx", "ccip-caformer-24-randaug-pruned/model_feat.onnx", "nchw_ccip", 384),
}

def fix_batch(src, dst, b):
    m = onnx.load(src, load_external_data=True)
    for v in list(m.graph.input) + list(m.graph.output):
        d = v.type.tensor_type.shape.dim
        if d and (d[0].dim_param or d[0].dim_value <= 0):
            d[0].Clear(); d[0].dim_value = b
    onnx.save(m, dst, save_as_external_data=os.path.getsize(src) > 1.9e9)

def export_timm(name, tid, out):
    tid, kw = tid if isinstance(tid, tuple) else (tid, {})
    timm.layers.set_fused_attn(False)  # plain attention exports cleanly (fused SDPA trips the tracer on DINOv3)
    m = timm.create_model(tid, pretrained=True, num_classes=0, **kw).eval()
    cfg = timm.data.resolve_model_data_config(m)
    size = kw.get("img_size", cfg["input_size"][1])
    for b in (1, 8):
        x = torch.randn(b, 3, size, size)
        torch.onnx.export(m, x, f"{out}/b{b}.onnx", input_names=["pixel_values"], output_names=["embedding"],
                          opset_version=18, dynamo=False)
    return {"layout": "nchw", "size": size, "kwargs": kw, "mean": list(cfg["mean"]), "std": list(cfg["std"]), "output": "embedding",
            "dim": m.num_features, "source": tid}

def main():
    ap = argparse.ArgumentParser(); ap.add_argument("--out", required=True); ap.add_argument("names", nargs="*")
    a = ap.parse_args()
    for name in (a.names or list(TIMM) + list(ONNX)):
        out = f"{a.out}/{name}"
        if os.path.exists(f"{out}/meta.json"): print("have", name); continue
        os.makedirs(out, exist_ok=True); print("export", name, flush=True)
        if name in TIMM:
            meta = export_timm(name, TIMM[name], out)
        else:
            repo, f, layout, size = ONNX[name]
            p = hf_hub_download(repo, f)
            for b in (1, 8): fix_batch(p, f"{out}/b{b}.onnx", b)
            g = onnx.load(f"{out}/b1.onnx", load_external_data=False).graph
            meta = {"layout": layout, "size": size, "source": f"{repo}/{f}",
                    "inputs": [i.name for i in g.input], "outputs": [(o.name, [d.dim_value for d in o.type.tensor_type.shape.dim]) for o in g.output]}
        meta["bytes"] = os.path.getsize(f"{out}/b1.onnx") + sum(os.path.getsize(f"{out}/{x}") for x in os.listdir(out) if x.endswith(".data") and x.startswith("b1"))
        json.dump(meta, open(f"{out}/meta.json", "w"), indent=1); print(" ", meta, flush=True)

main()

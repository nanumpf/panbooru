"""Embed the library set, augmented near-duplicate queries and the photo set with one model (ONNX Runtime, CPU).

Writes <out>/<model>.npz with L2-normalized fp32 arrays: lib, aug, aug_src, aug_kind, pets.
"""
import argparse, json, os, random, io
import numpy as np, onnxruntime as ort
from PIL import Image, ImageDraw, ImageEnhance, ImageOps

def pad_square(im, fill=(255, 255, 255)):
    w, h = im.size; s = max(w, h); bg = Image.new("RGB", (s, s), fill); bg.paste(im, ((s - w) // 2, (s - h) // 2)); return bg

def prep(im, meta):
    L, S = meta["layout"], meta["size"]
    if L == "nchw_ccip":
        x = np.asarray(im.resize((S, S), Image.Resampling.BILINEAR), np.float32) / 255.0
        return ((x - 0.5) / 0.5).transpose(2, 0, 1)
    im = pad_square(im).resize((S, S), Image.Resampling.BICUBIC)
    x = np.asarray(im, np.float32)
    if L == "wd": return x[:, :, ::-1].copy()  # NHWC BGR 0..255
    x /= 255.0
    mean, std = (meta.get("mean", [0.5] * 3), meta.get("std", [0.5] * 3))
    return ((x - np.array(mean, np.float32)) / np.array(std, np.float32)).transpose(2, 0, 1)

AUG = ["crop70", "mirror", "jpeg_small", "thumb200", "letterbox_mark", "color"]
def augment(im, kind, rng):
    w, h = im.size
    if kind == "crop70":
        cw, ch = int(w * 0.84), int(h * 0.84); x0, y0 = rng.randint(0, w - cw), rng.randint(0, h - ch)
        return im.crop((x0, y0, x0 + cw, y0 + ch))
    if kind == "mirror": return ImageOps.mirror(im)
    if kind == "jpeg_small":
        b = io.BytesIO(); im.resize((w // 2, h // 2)).save(b, "JPEG", quality=30); return Image.open(b).convert("RGB")
    if kind == "thumb200": t = im.copy(); t.thumbnail((200, 200)); return t
    if kind == "letterbox_mark":
        t = ImageOps.expand(im, border=(0, int(h * 0.12)), fill="black"); d = ImageDraw.Draw(t)
        d.text((10, t.size[1] - int(h * 0.08)), "@some_artist  patreon.com/xyz", fill="white"); return t
    if kind == "color": return ImageEnhance.Brightness(ImageEnhance.Color(im).enhance(0.6)).enhance(1.15)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--models", required=True); ap.add_argument("--data", required=True); ap.add_argument("--out", required=True)
    ap.add_argument("names", nargs="+")
    a = ap.parse_args(); os.makedirs(a.out, exist_ok=True)
    lib = json.load(open(f"{a.data}/set/items.json")); pets = json.load(open(f"{a.data}/pets/items.json"))
    rng = random.Random(7); qidx = sorted(rng.sample(range(len(lib)), 200))
    for name in a.names:
        if os.path.exists(f"{a.out}/{name}.npz"): print("have", name); continue
        meta = json.load(open(f"{a.models}/{name}/meta.json"))
        so = ort.SessionOptions(); so.intra_op_num_threads = 8
        sess = ort.InferenceSession(f"{a.models}/{name}/b8.onnx", so, providers=["CPUExecutionProvider"])
        outs = [o.name for o in sess.get_outputs()]
        oname = {"wd": outs[-1], "nchw_half": "embedding"}.get(meta["layout"], outs[0])
        iname = sess.get_inputs()[0].name
        def run(imgs):
            res = []
            for i in range(0, len(imgs), 8):
                chunk = [prep(im, meta) for im in imgs[i:i + 8]]; n = len(chunk)
                chunk += [chunk[0]] * (8 - n)
                res.append(sess.run([oname], {iname: np.stack(chunk)})[0][:n])
            e = np.concatenate(res).astype(np.float32).reshape(len(imgs), -1)
            return e / np.linalg.norm(e, axis=1, keepdims=True)
        load = lambda p: Image.open(p).convert("RGB")
        E_lib = run([load(f"{a.data}/set/img/{it['id']}.png") for it in lib])
        r2 = random.Random(11); augs, src, kinds = [], [], []
        for qi in qidx:
            im = load(f"{a.data}/set/img/{lib[qi]['id']}.png")
            for k in AUG: augs.append(augment(im, k, r2)); src.append(qi); kinds.append(k)
        E_aug = run(augs)
        E_pet = run([load(f"{a.data}/pets/img/{it['id']}.png") for it in pets])
        np.savez(f"{a.out}/{name}.npz", lib=E_lib, aug=E_aug, aug_src=np.array(src), aug_kind=np.array(kinds), pets=E_pet)
        print("embedded", name, E_lib.shape, flush=True)

main()

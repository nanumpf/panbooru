"""Real-photo control set: 10 images per breed from Oxford-IIIT Pet (test split, CC BY-SA 4.0)."""
import io, json, os, sys, collections
import pyarrow.parquet as pq
from huggingface_hub import hf_hub_download
from PIL import Image
out = sys.argv[1]; os.makedirs(f"{out}/img", exist_ok=True)
t = pq.read_table(hf_hub_download("timm/oxford-iiit-pet", "data/test-00000-of-00001.parquet", repo_type="dataset"))
print(t.schema)
cols = t.to_pydict(); n = collections.Counter(); items = []
for k, (img, lab) in enumerate(zip(cols["image"], cols["label"])):
    if n[lab] >= 10: continue
    n[lab] += 1
    im = Image.open(io.BytesIO(img["bytes"])).convert("RGB"); im.thumbnail((768, 768))
    iid = f"pet{k}"; im.save(f"{out}/img/{iid}.png"); items.append({"id": iid, "label": lab})
json.dump(items, open(f"{out}/items.json", "w")); print(len(items), "photos,", len(n), "classes")

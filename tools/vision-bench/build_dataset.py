"""Build the evaluation set from a Panbooru library (read-only copy of library.sqlite).

Writes <out>/items.json and <out>/img/<item>.png (long edge 768, RGB, white-flattened).
Posts tagged as depicting minors are excluded.
"""
import argparse, json, os, sqlite3
from PIL import Image, ImageSequence

EXCLUDE = {"loli", "shota", "child", "toddler", "aged_down", "young", "underage", "kindergarten",
           "elementary_school", "younger", "lolidom", "oppai_loli", "flat_chest_loli", "baby"}

ap = argparse.ArgumentParser()
ap.add_argument("--db", required=True); ap.add_argument("--root", required=True); ap.add_argument("--out", required=True)
a = ap.parse_args()
os.makedirs(f"{a.out}/img", exist_ok=True)
con = sqlite3.connect(f"file:{a.db}?mode=ro", uri=True)
cats = {n: c for n, c in con.execute("select name, category from source_tags")}
excluded_albums = {r[0] for r in con.execute("select id from albums where lower(name) like '%loli%'")}
rows = con.execute("""
  select s.id, m.relative_path, m.mime,
    (select snapshot from post_snapshots p where p.item_id = s.id order by fetched_at desc limit 1),
    (select group_concat(album_id) from album_items ai where ai.item_id = s.id),
    exists(select 1 from favorites f where f.item_id = s.id)
  from saved_items s join media_objects m on m.id = s.media_id""").fetchall()
items, skipped = [], {"minor": 0, "video": 0, "decode": 0}
for sid, rel, mime, snap, albums, fav in rows:
    snap = json.loads(snap or "{}"); tags = snap.get("tags", [])
    albums = albums.split(",") if albums else []
    if EXCLUDE & set(tags) or excluded_albums & set(albums):
        skipped["minor"] += 1; continue
    if not mime or not mime.startswith("image/"):
        skipped["video"] += 1; continue
    try:
        im = Image.open(os.path.join(a.root, rel)); im = next(ImageSequence.Iterator(im))
        im = im.convert("RGBA"); bg = Image.new("RGBA", im.size, "white"); bg.alpha_composite(im); im = bg.convert("RGB")
        im.thumbnail((768, 768), Image.Resampling.LANCZOS); im.save(f"{a.out}/img/{sid}.png")
    except Exception:
        skipped["decode"] += 1; continue
    by = {}
    for t in tags: by.setdefault(cats.get(t, "unknown"), []).append(t)
    items.append({"id": sid, "tags": by, "rating": snap.get("rating"), "albums": albums, "fav": bool(fav)})
json.dump(items, open(f"{a.out}/items.json", "w"))
print(len(items), "items;", "skipped", skipped)

# vision-bench

Offline benchmark for visual-search models. Results and conclusions:
`docs/features/research/visual-search-models.md`. Not part of the build; needs Python 3.12 and network
access to Hugging Face. Reads the library database read-only (use a copy) and never writes to the data
directory.

```bash
W=/some/scratch/dir
python3.12 -m venv $W/venv
$W/venv/bin/pip install torch torchvision timm transformers onnx onnxruntime onnxscript huggingface_hub \
  pillow numpy pyarrow coremltools
sqlite3 -readonly "<data dir>/library.sqlite" ".backup $W/data/library.sqlite"
$W/venv/bin/python -I build_dataset.py --db $W/data/library.sqlite --root "<data dir>" --out $W/data/set
$W/venv/bin/python -I build_photos.py $W/data/pets
$W/venv/bin/python -I export_models.py --out $W/models            # all models, or name some
$W/venv/bin/python -I embed.py --models $W/models --data $W/data --out $W/emb $(ls $W/models)
$W/venv/bin/python -I evaluate.py --emb $W/emb --data $W/data --fuse wd-vit-v3+siglip2-b16-224
$W/venv/bin/python -I speed.py $W/models $W/speed.jsonl            # ONNX Runtime CPU and CoreML EP
python3 summarize.py $W/emb $W/speed.jsonl $W/models
$W/venv/bin/python -I coreml_native.py vit_base_patch16_siglip_224.v2_webli 224 $W/native/siglip2.mlpackage
clang++ -O3 -ffast-math -std=c++20 -mcpu=native scan_bench.cpp -framework Accelerate -o $W/scan_bench && $W/scan_bench
```

- `build_dataset.py` writes 768 px PNGs of library images plus their Gelbooru tags. Posts tagged as
  depicting minors are excluded.
- `embed.py` also embeds 6 synthetic edits of 200 images (the near-duplicate test).
- `speed.py` runs each configuration in its own process and measures a cold CoreML compile.

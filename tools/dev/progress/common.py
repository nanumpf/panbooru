"""What the runner and the page's server share: where run records live and how to read them."""
from __future__ import annotations

import json
import os
import subprocess
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
# A run writes its record every second; one that has been silent this long was killed.
SILENT_AFTER = 10
# Marks the server's replies, so another program on the port is not mistaken for it.
SERVER_HEADER = "X-Panbooru-Progress"


def port() -> int:
    return int(os.environ.get("PANBOORU_PROGRESS_PORT", "8766"))


def git(*args: str) -> str:
    result = subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True, text=True)
    return result.stdout.strip() if result.returncode == 0 else ""


def main_checkout() -> Path:
    """The checkout every worktree belongs to; this one when git can't tell."""
    common = git("rev-parse", "--path-format=absolute", "--git-common-dir")
    return Path(common).parent if common else ROOT


def records_dir() -> Path:
    override = os.environ.get("PANBOORU_PROGRESS_DIR")
    return Path(override) if override else main_checkout() / "build" / "progress"


def write_record(path: Path, record: dict) -> None:
    """Replaces the file in one step: a reader never sees half a record."""
    partial = path.with_suffix(".tmp")
    partial.write_text(json.dumps(record), encoding="utf-8")
    os.replace(partial, path)


def read_records(folder: Path, now: float | None = None) -> list[tuple[Path, dict]]:
    """Every readable record. One that says it is running but went silent is shown as stopped."""
    now = time.time() if now is None else now
    records = []
    for path in folder.glob("*.json"):
        try:
            record = json.loads(path.read_text(encoding="utf-8"))
            if record["status"] == "running" and now - record["updated"] > SILENT_AFTER:
                record["status"] = "stopped"
                record["finished"] = record["updated"]
        except (OSError, ValueError, KeyError, TypeError):
            continue  # removed meanwhile, or not a record
        records.append((path, record))
    return records


def slot(record: dict) -> tuple[str, str]:
    """Runs of the same kind in the same checkout replace each other on the page."""
    return record["path"], record["label"]


def visible_runs(folder: Path, now: float | None = None) -> list[dict]:
    """What the page shows: all running ones, then the latest finished one of each slot."""
    running, finished = [], {}
    for _, record in read_records(folder, now):
        if not Path(record["path"]).is_dir():
            continue  # a deleted worktree
        if record["status"] == "running":
            running.append(record)
        elif record["started"] > finished.get(slot(record), {"started": 0})["started"]:
            finished[slot(record)] = record
    busy = {slot(record) for record in running}
    running.sort(key=lambda r: r["started"], reverse=True)
    rest = [record for key, record in finished.items() if key not in busy]
    rest.sort(key=lambda r: r["finished"], reverse=True)
    return running + rest


def prune(folder: Path, new: dict) -> None:
    """Drops the finished records the run `new` replaces."""
    for path, record in read_records(folder):
        if record["status"] != "running" and slot(record) == slot(new):
            path.unlink(missing_ok=True)

# Shared by tools/docs/serve and tools/docs/build. Sourced, not run.
#
# Sets up a Python venv with Zensical in build/docs-venv (once, or when requirements.txt
# changes), then links every doc into build/docs-src under its repository path. Zensical
# cannot use the repository root as docs_dir and does not follow symlinked directories,
# so each file is linked on its own.

set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
VENV="$REPO/build/docs-venv"
SRC="$REPO/build/docs-src"
REQS="$REPO/tools/docs/requirements.txt"

cd "$REPO"

if [[ ! -x "$VENV/bin/zensical" || "$REQS" -nt "$VENV/.installed" ]]; then
	echo "Installing Zensical into build/docs-venv"
	python3 -m venv "$VENV"
	"$VENV/bin/pip" install --quiet --disable-pip-version-check -r "$REQS"
	touch "$VENV/.installed"
fi

rm -rf "$SRC"
mkdir -p "$SRC"
{
	git ls-files --cached --others --exclude-standard docs
	git ls-files --cached --others --exclude-standard '*.md' | grep -v -e '^docs/' -e '^tests/vectors/' -e '^tools/docs/stubs/'
} | sort -u | while IFS= read -r f; do
	[[ -f "$f" ]] || continue
	mkdir -p "$SRC/$(dirname "$f")"
	ln -s "$REPO/$f" "$SRC/$f"
done

# Placeholders for files the docs link to that are not in this repository (see tools/docs/stubs).
# A real file of the same name always wins.
(cd tools/docs/stubs && find . -type f) | while IFS= read -r f; do
	f="${f#./}"
	[[ -e "$SRC/$f" ]] && continue
	mkdir -p "$SRC/$(dirname "$f")"
	ln -s "$REPO/tools/docs/stubs/$f" "$SRC/$f"
done

ZENSICAL="$VENV/bin/zensical"

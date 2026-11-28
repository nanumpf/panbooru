#!/usr/bin/env bash
# Start the Panbooru Node server from a checkout, with a throwaway data directory.
#
#   PANBOORU_DIR=/path/to/panbooru tools/server/run.sh
#
# Environment:
#   PANBOORU_DIR   server repository root (contains panbooru/). Required.
#   PORT           listen port (default 3000)
#   DATA_DIR       data directory (default .panbooru-dev/data under this repo, git-ignored)
#
# UNVERIFIED: written from the server's .env.example and package.json scripts without running it.
# Check the build output path and the bootstrap token location on first use, then remove this note.
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
: "${PANBOORU_DIR:?set PANBOORU_DIR to the server repository root}"
app="$PANBOORU_DIR/panbooru"
port="${PORT:-3000}"
data="${DATA_DIR:-$here/.panbooru-dev/data}"

mkdir -p "$data/secrets"

if [ -f "$here/tools/server/PINNED_COMMIT" ]; then
	want="$(tr -d '[:space:]' <"$here/tools/server/PINNED_COMMIT")"
	have="$(git -C "$PANBOORU_DIR" rev-parse HEAD 2>/dev/null || echo unknown)"
	if [ -n "$want" ] && [ "$want" != "$have" ]; then
		echo "warning: server checkout is at $have, pinned commit is $want" >&2
	fi
fi

cd "$app"
[ -d node_modules ] || npm ci
[ -d build ] || npm run build

export PANBOORU_DATA_DIR="$data"
export PANBOORU_SECRET_PATH="$data/secrets/master.key"
export PORT="$port"
export HOST=127.0.0.1

echo "starting server on http://127.0.0.1:$port (data: $data)"
exec node build

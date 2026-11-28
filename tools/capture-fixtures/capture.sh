#!/usr/bin/env bash
# Captures redacted request/response fixtures from a running Panbooru server into docs/api/.
#
#   BASE=http://127.0.0.1:3917 PANBOORU_PASSWORD=... tools/capture-fixtures/capture.sh
#
# Safe against a throwaway dev server: it creates, renames, pins and deletes its own albums,
# favorites, saved searches and workspaces, and reads everything else. It never runs bulk imports,
# Gelbooru favorite imports, password changes, Gelbooru credential validation, or pause-all.
# Needs: bash, curl, jq. Secrets (password, session cookie, Gelbooru user id and key, media refs)
# are redacted before anything is written; the script aborts if a known secret slips through.
set -euo pipefail

BASE="${BASE:-http://127.0.0.1:3917}"
BASE="${BASE%/}"
: "${PANBOORU_PASSWORD:?set PANBOORU_PASSWORD}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${OUT:-$ROOT/docs/api}"
SEARCH_QUERY="${SEARCH_QUERY:-video rating:general}"
INSTANCE="capturefixture$(date +%s)aaaa"

WORK="$(mktemp -d)"
JAR="$WORK/jar"
trap 'rm -rf "$WORK"' EXIT
command -v jq >/dev/null || { echo "jq is required" >&2; exit 1; }

# jq filter: redact secrets and truncate long post arrays.
REDACT_DEFS='
def scrubstr:
  if type == "string" then
    (if (length >= 80 and test("^[A-Za-z0-9_-]+$")) then "<mediaRef>" else . end)
  elif type == "array" then map(scrubstr)
  elif type == "object" then map_values(scrubstr)
  else . end;
def scrub:
  if type == "string" then
    (if (length >= 80 and test("^[A-Za-z0-9_-]+$")) then "<mediaRef>" else . end)
  elif type == "array" then map(scrub)
  elif type == "object" then
    with_entries(
      if (.key | test("^(userId|user_id|apiKey|api_key|bootstrapToken|token|password|newPassword|currentPassword)$"))
      then .value = "<redacted>"
      elif .key == "requestId" then .value = "<requestId>"
      else .value |= scrub end)
  else . end;
def trunc:
  if type == "object" then
    with_entries(.value |= trunc)
    | if (.posts? | type) == "array" then .posts |= .[0:2] else . end
  elif type == "array" then map(trunc)
  else . end;
'
REDACT="$REDACT_DEFS scrub"

LAST_STATUS=""
LAST_BODY="$WORK/body"
LAST_HEADERS="$WORK/headers"

# save AREA NAME METHOD PATH REQUEST_BODY_FILE_OR_EMPTY KIND
# KIND: json (default) | page (SvelteKit devalue JSON, kept verbatim, no truncation) | binary
save() {
	local area="$1" name="$2" method="$3" path="$4" reqfile="$5" kind="${6:-json}"
	mkdir -p "$OUT/$area"
	local reqjson="null" resp
	if [[ -n "$reqfile" ]]; then reqjson="$(jq -c . "$reqfile" 2>/dev/null || jq -R -s . "$reqfile")"; fi
	local hdrs
	hdrs="$(tr -d '\r' <"$LAST_HEADERS" | awk -F': ' 'tolower($1) ~ /^(content-type|cache-control|content-range|content-length|content-disposition|accept-ranges|x-panbooru-[a-z-]+|location|x-sveltekit-version)$/ {print tolower($1) "\t" substr($0, length($1)+3)}' | jq -R -s 'split("\n") | map(select(length>0) | split("\t") | {(.[0]): .[1]}) | add // {}')"
	case "$kind" in
	binary)
		resp="$(jq -n --arg n "$(wc -c <"$LAST_BODY" | tr -d ' ')" '"<binary body, \($n) bytes>"')"
		;;
	page)
		# devalue stores values in a flat array that objects reference by index: overwrite the
		# referenced slot for secret-looking keys, then run the generic scrub.
		resp="$(jq -c '
			.nodes |= (. // [] | map(if (.data? | type) == "array" then
				(.data as $d | .data = (reduce ($d[] | objects | to_entries[]
					| select(.key | test("^(userId|user_id|apiKey|api_key|token|password)$")) | .value) as $i ($d; .[$i] = "<redacted>")))
				else . end))
			| '"$REDACT_DEFS"'
			.nodes |= map(if .data then .data |= scrubstr else . end)' "$LAST_BODY" 2>/dev/null || jq -R -s . "$LAST_BODY")"
		;;
	*)
		if [[ -s "$LAST_BODY" ]] && jq -e . "$LAST_BODY" >/dev/null 2>&1; then
			resp="$(jq -c "$REDACT | trunc" "$LAST_BODY")"
		elif [[ -s "$LAST_BODY" ]]; then
			resp="$(head -c 600 "$LAST_BODY" | jq -R -s .)"
		else
			resp="null"
		fi
		;;
	esac
	local safe_path
	safe_path="$(printf '%s' "$path" | sed -E 's#(/api/media/)[A-Za-z0-9_-]{16,}#\1<mediaRef>#')"
	jq -n --tab --arg method "$method" --arg path "$safe_path" --argjson body "$reqjson" \
		--argjson status "$LAST_STATUS" --argjson headers "$hdrs" --argjson response "$resp" \
		'{request: {method: $method, path: $path, body: $body}, status: $status, headers: $headers, response: $response}' \
		| jq --tab "$REDACT_DEFS .request.body |= scrub" \
		>"$OUT/$area/$name.json"
	printf '  %-34s %s %s -> %s\n' "$area/$name" "$method" "$safe_path" "$LAST_STATUS"
}

# call AREA NAME METHOD PATH [JSON_BODY] [extra curl args...]; fills LAST_STATUS/LAST_BODY.
call() {
	local area="$1" name="$2" method="$3" path="$4" body="${5:-}" kind="json"
	shift $(($# < 5 ? $# : 5))
	local reqfile="" args=()
	# SvelteKit's CSRF check answers 403 "Cross-site <METHOD> form submissions are forbidden" to any
	# mutation without an Origin header unless it declares a non-form content type. Every
	# mutating request therefore sends `content-type: application/json`, body or not.
	if [[ "$method" != GET && "$method" != HEAD ]]; then
		args+=(-H 'content-type: application/json')
	fi
	if [[ -n "$body" ]]; then
		printf '%s' "$body" >"$WORK/req"
		reqfile="$WORK/req"
		args+=(--data-binary @"$WORK/req")
	fi
	LAST_STATUS="$(curl -sS -b "$JAR" -c "$JAR" -X "$method" "${args[@]}" "$@" \
		-D "$LAST_HEADERS" -o "$LAST_BODY" -w '%{http_code}' "$BASE$path")"
	case "$path" in *__data.json*) kind=page ;; esac
	save "$area" "$name" "$method" "$path" "$reqfile" "$kind"
}

# head AREA NAME PATH [extra curl args]: metadata only, response body discarded.
meta() {
	local area="$1" name="$2" method="$3" path="$4"
	shift 4
	local verb=(-X "$method")
	[[ "$method" == HEAD ]] && verb=()
	LAST_STATUS="$(curl -sS -b "$JAR" "${verb[@]}" "$@" -D "$LAST_HEADERS" -o "$LAST_BODY" -w '%{http_code}' "$BASE$path")"
	local kind=binary
	if [[ "$LAST_STATUS" -ge 400 ]]; then kind=json; fi
	save "$area" "$name" "$method" "$path" "${META_BODY:-}" "$kind"
}

field() { jq -r "$1" "$LAST_BODY"; }

echo "Capturing from $BASE into $OUT"

# ---- Unauthenticated -------------------------------------------------------------------------
: >"$JAR"
call health get GET /health
call auth session-unauthenticated GET /api/auth/session
call auth ready-unauthenticated GET /api/ready
call pagedata redirect-unauthenticated GET /favorites/__data.json
if [[ -z "${SKIP_AUTH_PROBES:-}" ]]; then
	call auth login-wrong-password POST /api/auth/login '{"password":"definitely-not-the-password"}'
	call auth setup-owner-already-claimed POST /api/setup/owner '{"token":"x","password":"not-a-real-password-1"}'
fi

# ---- Session ---------------------------------------------------------------------------------
call auth login POST /api/auth/login "$(jq -n --arg p "$PANBOORU_PASSWORD" '{password: $p}')"
[[ "$LAST_STATUS" == 200 ]] || { echo "login failed ($LAST_STATUS)" >&2; exit 1; }
SESSION_VALUE="$(awk '$6=="panbooru_session"{print $7}' "$JAR" | head -1)"
call auth session GET /api/auth/session
call auth ready GET /api/ready
call settings gelbooru GET /api/settings/gelbooru
GELBOORU_USER="$(jq -r '.data.userId // empty | tostring' "$LAST_BODY")"
call errors not-found GET /api/nope
call errors invalid-json POST /api/library/albums '{"bad":'
meta errors csrf-form-post POST /api/library/albums
call errors origin-rejected-mutation POST /api/library/albums '{"name":"zz-origin"}' -H 'Origin: http://evil.example'

# ---- Source (Gelbooru through the server) ----------------------------------------------------
call source search POST /api/source/gelbooru/search "$(jq -nc --arg q "$SEARCH_QUERY" '{query:$q,page:0}')"
cp "$LAST_BODY" "$WORK/search.json"
POST_ID="$(jq -r '[.data.posts[] | select(.kind=="video")][0].id // .data.posts[0].id' "$WORK/search.json")"
MEDIA_REF="$(jq -r --arg id "$POST_ID" '.data.posts[] | select(.id==$id) | .mediaRef' "$WORK/search.json")"
# Body the web client sends when saving a post (postBody in routes/+page.svelte).
POST_BODY="$(jq -c --arg id "$POST_ID" '.data.posts[] | select(.id==$id) | {remoteId:.id,tags,width,height,mediaRef,score,postedAt,rating}' "$WORK/search.json")"
call source search-filtered POST /api/source/gelbooru/search '{"query":"1girl","page":0,"ratings":["general"]}'
call source search-bad-body POST /api/source/gelbooru/search '{"page":"x"}'
call source date-bounds POST /api/source/gelbooru/date-bounds '{"from":"2026-11-20"}'
call source date-bounds-unresolved POST /api/source/gelbooru/date-bounds '{"from":"2026-11-20","to":"2026-11-21"}'
call source tags POST /api/source/gelbooru/tags '{"names":["1girl","video"]}'
call source autocomplete POST /api/source/gelbooru/autocomplete '{"pattern":"hat"}'
call source post-by-id GET "/api/source/gelbooru/posts/$POST_ID"

# ---- Media -----------------------------------------------------------------------------------
meta media head-original HEAD "/api/media/$MEDIA_REF" -I
meta media head-thumb HEAD "/api/media/$MEDIA_REF?recipe=thumb" -I
meta media get-thumb GET "/api/media/$MEDIA_REF?recipe=thumb"
meta media range-206 GET "/api/media/$MEDIA_REF" -H 'Range: bytes=0-99'
meta media range-416 GET "/api/media/$MEDIA_REF" -H 'Range: bytes=999999999999-'
meta media download GET "/api/media/$MEDIA_REF?download=1" -H 'Range: bytes=0-9'
meta media origin-rejected GET "/api/media/$MEDIA_REF?recipe=thumb" -H 'Origin: http://evil.example'
meta media not-found GET "/api/media/not-a-real-reference"

# ---- Albums and favorites --------------------------------------------------------------------
call albums create POST /api/library/albums '{"name":"zz-net-capture"}'
ALBUM="$(field .data.id)"
call albums list GET /api/library/albums
call albums get GET "/api/library/albums/$ALBUM"
call albums rename POST "/api/library/albums/$ALBUM/name" '{"name":"zz-net-renamed"}'
call albums pin POST "/api/library/albums/$ALBUM/pin" '{"pinned":true}'
call albums unpin-keep-open POST "/api/library/albums/$ALBUM/pin" '{"pinned":false,"keepOpen":true}'
call albums open POST "/api/library/albums/$ALBUM/open"
call albums close DELETE "/api/library/albums/$ALBUM/open"
call albums add-item-invalid POST "/api/library/albums/$ALBUM/items" '{"remoteId":"1"}'
call albums add-item POST "/api/library/albums/$ALBUM/items" "$POST_BODY"
ITEM="$(field .data.itemId)"
call albums membership GET "/api/library/albums/membership?remoteId=$POST_ID"
call albums lookup GET "/api/library/album-lookup?albumId=$ALBUM&remoteId=$POST_ID"
call albums suggestions GET "/api/library/albums/$ALBUM/suggestions?pattern=an"
call albums cover-invalid PUT "/api/library/albums/$ALBUM/cover" '{"slots":[null,null,null,null]}'
call albums cover PUT "/api/library/albums/$ALBUM/cover" "$(jq -nc --arg i "$ITEM" '{slots:[$i,null,null,null]}')"

call favorites add POST /api/library/favorites "$POST_BODY"
call favorites lookup GET "/api/library/favorites/lookup?remoteId=$POST_ID"
call favorites suggestions GET "/api/library/favorites/suggestions?pattern=an"

# Originals are stored locally once the job finishes; poll for it (jobs are quick for videos < 1 MB).
call jobs list-active GET /api/library/jobs
for _ in $(seq 1 20); do
	call jobs list GET /api/library/jobs
	[[ "$(field '.data.jobs | length')" == 0 ]] && break
	sleep 1
done
call imports not-found GET /api/library/imports/does-not-exist
call jobs cancel-not-found POST /api/library/jobs/does-not-exist/cancel
call imports pause-not-found POST /api/library/imports/does-not-exist/pause
meta originals head HEAD "/api/library/originals/$ITEM" -I
meta originals range-206 GET "/api/library/originals/$ITEM?download=1" -H 'Range: bytes=0-9'
meta originals not-found GET /api/library/originals/does-not-exist

# Export is a synchronous ZIP stream (no job). Capture headers only.
jq -nc --arg i "$ITEM" '{itemIds:[$i]}' >"$WORK/export-req"
META_BODY="$WORK/export-req" meta exports zip POST /api/library/exports -H 'content-type: application/json' --data-binary @"$WORK/export-req"
call exports invalid POST /api/library/exports '{"itemIds":[]}'

# Page data
call pagedata setup GET /setup/__data.json
call pagedata favorites GET "/favorites/__data.json?q=&sort=newest"
call pagedata albums GET /albums/__data.json
call pagedata album GET "/albums/$ALBUM/__data.json"
call pagedata album-not-found GET /albums/does-not-exist/__data.json
call pagedata saved GET /saved/__data.json
call pagedata settings GET /settings/__data.json

# ---- Teardown of albums/favorites -----------------------------------------------------------
call favorites remove DELETE "/api/library/favorites/$ITEM"
call favorites remove-missing DELETE "/api/library/favorites/$ITEM"
call albums remove-item DELETE "/api/library/albums/$ALBUM/items/$ITEM"
call albums delete DELETE "/api/library/albums/$ALBUM"
call albums delete-missing DELETE "/api/library/albums/$ALBUM"
# Deleting an album records an undoable removal; the page-data layout exposes its id (removalId).
call albums create-for-undo POST /api/library/albums '{"name":"zz-net-undo"}'
UNDO_ALBUM="$(field .data.id)"
call albums delete-for-undo DELETE "/api/library/albums/$UNDO_ALBUM"
call pagedata albums-after-delete GET /albums/__data.json
REMOVAL="$(jq -r '.nodes[0].data as $d | $d[$d[0].removalId] // empty' "$LAST_BODY")"
if [[ -n "$REMOVAL" && "$REMOVAL" != null ]]; then
	call removals undo POST "/api/library/removals/$REMOVAL/undo"
	call albums delete-after-undo DELETE "/api/library/albums/$UNDO_ALBUM"
fi
call removals undo-unknown POST /api/library/removals/does-not-exist/undo

# ---- Saved searches --------------------------------------------------------------------------
SAVED_BODY='{"query":"zz_net_capture_tag","type":"search","name":"zz-net-capture"}'
call saved create POST /api/library/saved-searches "$SAVED_BODY"
SAVED="$(field .data.id)"
call saved create-conflict POST /api/library/saved-searches "$SAVED_BODY"
call saved list GET /api/library/saved-searches
call saved match POST /api/library/saved-searches/match '{"query":"zz_net_capture_tag"}'
call saved match-none POST /api/library/saved-searches/match '{"query":"zz_net_capture_no_match"}'
call saved open POST "/api/library/saved-searches/$SAVED/open"
call saved cover PUT "/api/library/saved-searches/$SAVED/cover" '{"slots":[null,null,null,null]}'
call saved delete DELETE "/api/library/saved-searches/$SAVED"

# ---- Workspaces ------------------------------------------------------------------------------
CKPT='{"version":1,"views":[],"activeId":"","temporaryAlbums":[],"closed":[]}'
call workspaces list-bad-instance GET /api/workspaces
call workspaces create POST /api/workspaces "$(jq -nc --arg i "$INSTANCE" '{name:"zz-net-capture",instanceId:$i}')"
WS="$(field .data.id)"
call workspaces list GET "/api/workspaces?instanceId=$INSTANCE"
call workspaces get GET "/api/workspaces/$WS?instanceId=$INSTANCE"
call workspaces heartbeat POST "/api/workspaces/$WS/heartbeat" "$(jq -nc --arg i "$INSTANCE" '{instanceId:$i}')"
call workspaces checkpoint PUT "/api/workspaces/$WS/checkpoint" "$(jq -nc --arg i "$INSTANCE" --argjson c "$CKPT" '{instanceId:$i,updatedAt:1,checkpoint:$c}')"
call workspaces claim-held-by-other POST "/api/workspaces/$WS/claim" '{"instanceId":"otherinstance0123456789","takeover":false}'
call workspaces release POST "/api/workspaces/$WS/release" "$(jq -nc --arg i "$INSTANCE" '{instanceId:$i}')"
call workspaces claim POST "/api/workspaces/$WS/claim" "$(jq -nc --arg i "$INSTANCE" '{instanceId:$i,takeover:false}')"
call workspaces rename PATCH "/api/workspaces/$WS" '{"name":"zz-net-renamed"}'
call workspaces delete DELETE "/api/workspaces/$WS?instanceId=$INSTANCE"
call workspaces not-found GET "/api/workspaces/$WS?instanceId=$INSTANCE"

# ---- Logout ----------------------------------------------------------------------------------
call auth logout POST /api/auth/logout
call auth session-after-logout GET /api/auth/session

# ---- Secret scan -----------------------------------------------------------------------------
fail=0
for secret in "$PANBOORU_PASSWORD" "$SESSION_VALUE" "$MEDIA_REF" "${GELBOORU_USER:-}"; do
	[[ -n "$secret" ]] || continue
	if grep -rqF -- "$secret" "$OUT"; then
		echo "SECRET FOUND in fixtures" >&2
		fail=1
	fi
done
if grep -rIlE 'panbooru_session=[A-Za-z0-9]|"(userId|apiKey)": ?"[^<]' "$OUT" >/dev/null 2>&1; then
	echo "possible credential in fixtures" >&2
	fail=1
fi
[[ $fail == 0 ]] || exit 2
echo "done."

#!/usr/bin/env bash
# Feel numbers for one Panbooru build on a connected device (ANDROID_SERIAL picks it):
# cold start (5 runs of `am start -W`), APK size, and frame stats over ten scripted flings.
#
#   compose/tools/measure.sh org.panbooru.compose org.panbooru.app.MainActivity [app.apk]
#   compose/tools/measure.sh org.panbooru.app org.qtproject.qt.android.bindings.QtActivity
#
# Frame stats come from SurfaceFlinger's global timestats, which see every app's frames (the Qt build
# renders outside HWUI, so `dumpsys gfxinfo` only covers the Compose build; it is printed too).
# The gallery must already show results (credentials entered, a search loaded).
set -euo pipefail
pkg=${1:?package}
activity=${2:?activity}
apk=${3:-}

[ -n "$apk" ] && adb install -r "$apk" >/dev/null

echo "== $pkg"
starts=()
for i in 1 2 3 4 5; do
	adb shell am force-stop "$pkg"
	sleep 1
	t=$(adb shell am start -W -n "$pkg/$activity" | awk -F': ' '/TotalTime/ {print $2}' | tr -d '\r')
	starts+=("$t")
	sleep 2
done
median=$(printf '%s\n' "${starts[@]}" | sort -n | sed -n 3p)
echo "cold start ms: ${starts[*]} (median $median)"

path=$(adb shell pm path "$pkg" | head -1 | sed 's/^package://' | tr -d '\r')
echo "apk bytes: $(adb shell stat -c %s "$path" | tr -d '\r')"

# Let the first page and its thumbnails arrive.
sleep 6
read -r w h < <(adb shell wm size | awk -F'[ x]' '/Physical/ {print $3, $4}')
x=$((w / 2)); y1=$((h * 80 / 100)); y2=$((h * 40 / 100))

adb shell dumpsys gfxinfo "$pkg" reset >/dev/null
adb shell dumpsys SurfaceFlinger --timestats -disable -clear >/dev/null
adb shell dumpsys SurfaceFlinger --timestats -enable >/dev/null
for i in $(seq 10); do
	adb shell input swipe "$x" "$y1" "$x" "$y2" 70
	sleep 1.2
done
adb shell dumpsys SurfaceFlinger --timestats -disable >/dev/null

echo "-- SurfaceFlinger timestats (whole display; only $pkg is moving)"
adb shell dumpsys SurfaceFlinger --timestats -dump |
	awk '/^layerName/ {exit} /^(totalFrames|missedFrames|clientCompositionFrames|jankyFrames|sfLongCpuJankyFrames|sfLongGpuJankyFrames|sfUnattributedJankyFrames|appUnattributedJankyFrames|displayDeadlineDeltaJankyFrames|predictionErrorJankyFrames|appBufferStuffingJankyFrames|averageFPS|displayRefreshRate)/' |
	sed 's/^/  /'
echo "-- gfxinfo"
adb shell dumpsys gfxinfo "$pkg" | grep -E 'Total frames rendered|Janky frames|percentile' | sed 's/^/  /'

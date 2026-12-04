#!/bin/zsh
# Reproducible GTA SA test run on d9mt.
#   tools/autotest.sh <scenario> [--trace] [--fps] [--shot N] [--exit N] [--timeout S] [VAR=value ...]
# Scenarios live in tools/autotest/scenarios/<name>.ini (read by d9mt_autotest.asi, installed in
# modloader/zz d9mt autotest/). Frame numbers count presents after the mod marks the scene ready.
# Results: bench/auto/<scenario>-<YYYYmmdd-HHMMSS>/ (shot.png, fps.txt, autotest.log, x87run.log, trace.txt).
# Extra VAR=value arguments are exported to the game (e.g. D9MT_NO_GAMMA=1, D9MT_BB_X8=0).
set -u
REPO="${0:A:h:h}"
SCEN="${1:?usage: autotest.sh <scenario> [--trace] [--fps] [--shot N] [--exit N] [--timeout S] [VAR=value ...]}"; shift
SCEN_FILE="$REPO/tools/autotest/scenarios/$SCEN.ini"
[[ -f "$SCEN_FILE" ]] || { echo "no scenario $SCEN_FILE"; exit 2; }
SHOT=60 EXIT=90 FPS_FROM=0 TRACE=0 TIMEOUT=240 QUIT=0 WINED3D=0
while (( $# )); do
  case "$1" in
    --trace) TRACE=1 ;;
    --wined3d) WINED3D=1 ;;                     # Wine's OpenGL renderer; the scenario mod times frames and exits
    --quit) QUIT=1; EXIT=0 ;;                    # scenario quits the game itself (quit_after=N); check clean exit
    --fps) FPS_FROM=30; EXIT=1830 ;;            # ~30 s of frames after settling
    --shot) SHOT="$2"; shift ;;
    --exit) EXIT="$2"; shift ;;
    --timeout) TIMEOUT="$2"; shift ;;
    *=*) export "$1" ;;
    *) echo "unknown argument $1"; exit 2 ;;
  esac
  shift
done

WRAP="$HOME/Applications/Sikarugir/GtaSA.app/Contents"
GAME="$WRAP/SharedSupport/prefix/drive_c/Program Files/GTA_SA_1.0"
LOGS="$WRAP/SharedSupport/Logs"
LAUNCHER="$HOME/Applications/Sikarugir/GTA SA (fast x87 + Metal).command"
kill_game() {
  DYLD_FALLBACK_LIBRARY_PATH="$WRAP/Frameworks" WINEPREFIX="$WRAP/SharedSupport/prefix" WINEMSYNC=1 WINEESYNC=1 \
    "$WRAP/SharedSupport/wine/bin/wineserver" -k 2>/dev/null
}

# Wine only starts rendering/processing once its window is activated (normally by a click). Activate the game's
# macOS process programmatically (NSRunningApplication; no Accessibility permission needed).
activate_game() {
  local pids=($(pgrep -x gta_sa.exe))
  (( ${#pids} )) || return
  osascript -l JavaScript "$REPO/tools/autotest/activate.js" $pids >/dev/null 2>&1  # best effort; the mod forces ForegroundApp
}

if pgrep -q -x gta_sa.exe; then echo "game is running — quit it first"; exit 3; fi
[[ -f "$GAME/modloader/zz d9mt autotest/d9mt_autotest.asi" ]] || { echo "d9mt_autotest.asi not installed"; exit 3; }

OUT="$REPO/bench/auto/$SCEN-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$OUT"
rm -rf "$GAME/d9mt_auto"
rm -f "$WRAP"/SharedSupport/prefix/drive_c/users/*/AppData/Local/Temp/d9mt_samples.bin(N) "$WRAP"/SharedSupport/prefix/drive_c/users/*/Temp/d9mt_samples.bin(N)
cp "$SCEN_FILE" "$GAME/d9mt_autotest_scenario.ini"

export D9MT_AUTOTEST='d9mt_autotest_scenario.ini' D9MT_AUTO_WAIT_MARK=1 D9MT_NO_FOCUS_HOOK=1
export D9MT_AUTO_SHOT_AT="$SHOT"
(( EXIT )) && export D9MT_AUTO_EXIT_AT="$EXIT"
(( FPS_FROM )) && export D9MT_AUTO_FPS_FROM="$FPS_FROM"
if (( TRACE )); then export D9MT_TRACE_RT=2 D9MT_AUTO_TRACE_AT="$SHOT"; fi

(( WINED3D )) && LAUNCHER="$HOME/Applications/Sikarugir/GTA SA (fast x87).command"
echo "autotest: $SCEN renderer=$( (( WINED3D )) && echo wined3d || echo d9mt)  shot@$SHOT exit@$EXIT fps_from=$FPS_FROM trace=$TRACE  -> $OUT"
zsh "$LAUNCHER" >/dev/null 2>&1 &
start=$SECONDS
quit_seen=0
while (( SECONDS - start < TIMEOUT )); do
  [[ -f "$GAME/d9mt_auto/done.txt" ]] && break
  if (( QUIT )); then
    if (( ! quit_seen )) && grep -q "requesting normal game quit" "$GAME/d9mt_auto/autotest.log" 2>/dev/null; then
      quit_seen=$SECONDS
    fi
    if (( quit_seen )); then
      pgrep -q -x gta_sa.exe || { echo "game exited cleanly $(( SECONDS - quit_seen ))s after the quit request" > "$GAME/d9mt_auto/done.txt"; break; }
      (( SECONDS - quit_seen > 30 )) && { echo "HANG: still running 30s after the quit request" > "$GAME/d9mt_auto/quit_hang.txt"; break; }
    fi
  fi
  activate_game
  sleep 2
done
result=ok
[[ -f "$GAME/d9mt_auto/done.txt" ]] || result=timeout
if [[ -f "$GAME/d9mt_auto/quit_hang.txt" ]]; then
  result=hang
  hp=$(pgrep -x gta_sa.exe | head -1)
  [[ -n "$hp" ]] && xcrun python3 "$REPO/tools/sampler.py" "$hp" 0 6 "$OUT/hang.json" > "$OUT/hang_sampler.log" 2>&1
fi
sleep 3
kill_game
sleep 2
pgrep -q -x gta_sa.exe && { kill_game; sleep 2; }

cp -R "$GAME/d9mt_auto/." "$OUT/" 2>/dev/null
# sampler output (D9MT_AUTO_SAMPLE) goes to the Windows temp folder: a mod blocks new files in the game folder
for f in "$WRAP"/SharedSupport/prefix/drive_c/users/*/AppData/Local/Temp/d9mt_samples.bin(N) "$WRAP"/SharedSupport/prefix/drive_c/users/*/Temp/d9mt_samples.bin(N); do
  mv "$f" "$OUT/samples.bin"
done
cp "$LOGS/x87run.log" "$OUT/x87run.log" 2>/dev/null
grep -a "d9mt RT trace" "$OUT/x87run.log" > "$OUT/trace.txt" 2>/dev/null
[[ -s "$OUT/trace.txt" ]] || rm -f "$OUT/trace.txt"
[[ -f "$OUT/shot.bmp" ]] && sips -s format png "$OUT/shot.bmp" --out "$OUT/shot.png" >/dev/null 2>&1 && rm -f "$OUT/shot.bmp"
rm -f "$GAME/d9mt_autotest_scenario.ini"

echo "result: $result ($(( SECONDS - start ))s)"
[[ -f "$OUT/fps.txt" ]] && echo "fps: $(cat "$OUT/fps.txt")"
[[ -f "$OUT/mod_fps.txt" ]] && echo "mod fps: $(cat "$OUT/mod_fps.txt")"
(( QUIT )) && cat "$OUT/done.txt" "$OUT/quit_hang.txt" 2>/dev/null
[[ -f "$OUT/autotest.log" ]] && tail -4 "$OUT/autotest.log"
grep -a -m1 "Unhandled page fault" "$OUT/x87run.log" 2>/dev/null
echo "$OUT"

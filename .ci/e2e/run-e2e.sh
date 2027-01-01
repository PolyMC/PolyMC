#!/usr/bin/env bash
# Headless smoke test: fresh data dir -> launch a vanilla instance with an offline
# account -> pass when the game builds its texture atlases (rendering works).
# Usage: xvfb-run -a -s '-screen 0 1280x720x24' run-e2e.sh [mc_version] [timeout_secs]
# Env: LAUNCHER     launcher binary (default: polymc on PATH)
#      JAVA         java binary (default: java on PATH)
#      CACHE        game files shared between runs (default: ./mc-cache)
#      WORK         where each run's folder goes (default: ./runs)
#      AUTO_JAVA    mojang|adoptium|azul: let the launcher download Java itself
#      EXPECT_JAVA  with AUTO_JAVA, the Java version the game must run on
set -euo pipefail

MC_VERSION=${1:-1.21.1}
TIMEOUT=${2:-300}
LAUNCHER=${LAUNCHER:-polymc}
AUTO_JAVA=${AUTO_JAVA:-}
EXPECT_JAVA=${EXPECT_JAVA:-}
JAVA=${JAVA:-}
if [ -z "$AUTO_JAVA" ] && [ -z "$JAVA" ]; then
  JAVA=$(command -v java || true)
fi
CACHE=${CACHE:-$PWD/mc-cache}
WORK=${WORK:-$PWD/runs}
USER_NAME=E2ETester

if [ -z "${DISPLAY:-}" ]; then
  echo "No DISPLAY: run this under xvfb-run (see the usage line)." >&2
  exit 2
fi
if [ -z "$AUTO_JAVA" ] && [ -z "$JAVA" ]; then
  echo "No java binary found (set JAVA or install java on PATH)." >&2
  exit 2
fi

mkdir -p "$WORK" "$CACHE"/{assets,libraries,meta,versions,cache}
WORK=$(realpath "$WORK")
CACHE=$(realpath "$CACHE")
RUN=$(mktemp -d "$WORK/run.XXXX")
DATA=$RUN/data
mkdir -p "$DATA/instances/e2e"
for d in assets libraries meta versions cache; do ln -s "$CACHE/$d" "$DATA/$d"; done

cat > "$DATA/polymc.cfg" <<EOF
Language=en_US
IgnoreJavaWizard=true
MaxMemAlloc=2048
MinMemAlloc=512
EOF
if [ -n "$AUTO_JAVA" ]; then
  # no JavaPath, so a failed download has nothing to fall back to
  printf 'AutomaticJava=true\nAutomaticJavaProvider=%s\n' "$AUTO_JAVA" >> "$DATA/polymc.cfg"
else
  printf 'AutomaticJava=false\nJavaPath=%s\n' "$JAVA" >> "$DATA/polymc.cfg"
fi

# offline account, same shape MinecraftAccount::createOffline() saves (random ids)
cat > "$DATA/accounts.json" <<EOF
{"formatVersion":3,"accounts":[{"type":"Offline","active":true,
 "ygg":{"token":"offline","iat":$(date +%s),"extra":{"userName":"$USER_NAME","clientToken":"$(tr -d - < /proc/sys/kernel/random/uuid)"}},
 "profile":{"id":"$(tr -d - < /proc/sys/kernel/random/uuid)","name":"$USER_NAME","skin":{"id":"","url":"","variant":""},"capes":[]},
 "entitlement":{"ownsMinecraft":true,"canPlayMinecraft":true}}]}
EOF

printf 'InstanceType=OneSix\nname=e2e\n' > "$DATA/instances/e2e/instance.cfg"
cat > "$DATA/instances/e2e/mmc-pack.json" <<EOF
{"formatVersion":1,"components":[{"uid":"net.minecraft","version":"$MC_VERSION","important":true}]}
EOF

export LIBGL_ALWAYS_SOFTWARE=1 QT_QPA_PLATFORM=xcb
T0=$(date +%s.%N)
setsid "$LAUNCHER" --dir "$DATA" --launch e2e >"$RUN/launcher.out" 2>&1 &
LPID=$!

# the launcher and the game share one process group
cleanup() {
  kill -- -"$LPID" 2>/dev/null || true
  sleep 1
  kill -9 -- -"$LPID" 2>/dev/null || true
}
trap cleanup EXIT

GAMELOG=$DATA/instances/e2e/.minecraft/logs/latest.log
# stage name | file | pattern (first match wins, stages recorded in any order)
STAGES=()
if [ -n "$AUTO_JAVA" ]; then
  STAGES+=("Java downloaded|$RUN/launcher.out|JavaRuntime::InstallTask.*succeeded")
fi
STAGES+=(
  "files ready (meta+libs+assets)|$RUN/launcher.out|ScanModFolders.*succeeded"
  "game JVM up (Setting user)|$GAMELOG|Setting user:"
  "rendering (texture atlas built)|$GAMELOG|Created: .*(minecraft:textures/atlas|textures-atlas)"
)
declare -A T
elapsed() { awk -v a="$T0" -v b="$(date +%s.%N)" 'BEGIN{printf "%.1f", b-a}'; }

RESULT=FAIL; REASON="timeout after ${TIMEOUT}s"
END=$(( $(date +%s) + TIMEOUT ))
while (( $(date +%s) < END )); do
  for s in "${STAGES[@]}"; do
    IFS='|' read -r name file pat <<<"$s"
    if [ -z "${T[$name]:-}" ] && [ -f "$file" ] && grep -qE "$pat" "$file"; then
      T[$name]=$(elapsed)
    fi
  done
  # while the game runs, note which java binary it runs on
  if [ -z "${GAME_JAVA:-}" ] && { [ -n "${T["game JVM up (Setting user)"]:-}" ] || [ -n "${T["rendering (texture atlas built)"]:-}" ]; }; then
    for pid in $(pgrep -g "$LPID" || true); do
      exe=$(readlink "/proc/$pid/exe" 2>/dev/null) || continue
      if [ "${exe##*/}" = java ]; then
        GAME_JAVA=$exe
        break
      fi
    done
  fi
  if [ -n "${T["rendering (texture atlas built)"]:-}" ]; then RESULT=PASS; REASON="game rendered"; break; fi
  if ! kill -0 "$LPID" 2>/dev/null; then REASON="launcher exited early"; break; fi
  # on a failed launch the launcher shows an error and stays open, so don't wait it out
  FAILED=$(grep -m1 -E 'Task "LaunchController\([^)]*\)" failed:' "$RUN/launcher.out" 2>/dev/null | sed -E 's/.*failed: *"?//; s/"$//' || true)
  if [ -n "$FAILED" ]; then REASON="launch failed: $FAILED"; break; fi
  sleep 0.2
done

JAVA_LINE=
# only once the game ran, so a failed launch keeps its own reason
if [ -n "$AUTO_JAVA" ] && [ "$RESULT" = PASS ]; then
  PICKED=
  # "1.8.0_x" -> 8, "21.0.5" -> 21
  if [ -n "${GAME_JAVA:-}" ]; then
    PICKED=$("$GAME_JAVA" -version 2>&1 | grep -m1 -oE 'version "[0-9.]+' |
      sed -E 's/version "(1\.)?([0-9]+).*/\2/' || true)
  fi
  JAVA_LINE="Java from $AUTO_JAVA: game ran on Java ${PICKED:-?} (${GAME_JAVA:-not seen}), expected ${EXPECT_JAVA:-any}"
  # downloaded runtimes live in <dir>/java/<provider>-…
  if [[ "${GAME_JAVA:-}" != "$(realpath "$DATA")/java/$AUTO_JAVA-"* ]]; then
    RESULT=FAIL; REASON="game did not run on a Java downloaded from $AUTO_JAVA"
  elif [ -n "$EXPECT_JAVA" ] && [ "$PICKED" != "$EXPECT_JAVA" ]; then
    RESULT=FAIL; REASON="game ran on Java ${PICKED:-?}, expected $EXPECT_JAVA"
  fi
fi

{
  echo "### PolyMC → Minecraft $MC_VERSION: $RESULT ($REASON)"
  if [ -n "$JAVA_LINE" ]; then
    echo
    echo "$JAVA_LINE"
  fi
  echo
  echo "| stage | seconds since launcher start |"
  echo "|---|---|"
  for s in "${STAGES[@]}"; do IFS='|' read -r name _ _ <<<"$s"; echo "| $name | ${T[$name]:--} |"; done
} | tee -a "${GITHUB_STEP_SUMMARY:-/dev/null}"
echo "run dir: $RUN"
[ "$RESULT" = PASS ]

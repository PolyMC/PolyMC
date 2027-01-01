#!/usr/bin/env bash
# Headless smoke test: fresh data dir -> launch a vanilla instance with an offline
# account -> pass when the game builds its texture atlases (rendering works).
# Usage: xvfb-run -a -s '-screen 0 1280x720x24' run-e2e.sh [mc_version] [timeout_secs]
# Env: LAUNCHER  launcher binary (default: polymc on PATH)
#      JAVA      java binary (default: java on PATH)
#      CACHE     game files shared between runs (default: ./mc-cache)
#      WORK      where each run's folder goes (default: ./runs)
set -euo pipefail

MC_VERSION=${1:-1.21.1}
TIMEOUT=${2:-300}
LAUNCHER=${LAUNCHER:-polymc}
JAVA=${JAVA:-$(command -v java || true)}
CACHE=${CACHE:-$PWD/mc-cache}
WORK=${WORK:-$PWD/runs}
USER_NAME=E2ETester

if [ -z "${DISPLAY:-}" ]; then
  echo "No DISPLAY: run this under xvfb-run (see the usage line)." >&2
  exit 2
fi
if [ -z "$JAVA" ]; then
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
AutomaticJava=false
JavaPath=$JAVA
MaxMemAlloc=2048
MinMemAlloc=512
EOF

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
STAGES=(
  "files ready (meta+libs+assets)|$RUN/launcher.out|ScanModFolders.*succeeded"
  "game JVM up (Setting user)|$GAMELOG|Setting user:"
  "rendering (texture atlas built)|$GAMELOG|Created: .*minecraft:textures/atlas"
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
  if [ -n "${T["rendering (texture atlas built)"]:-}" ]; then RESULT=PASS; REASON="game rendered"; break; fi
  if ! kill -0 "$LPID" 2>/dev/null; then REASON="launcher exited early"; break; fi
  # on a failed launch the launcher shows an error and stays open, so don't wait it out
  FAILED=$(grep -m1 -E 'Task "LaunchController\([^)]*\)" failed:' "$RUN/launcher.out" 2>/dev/null | sed -E 's/.*failed: *"?//; s/"$//' || true)
  if [ -n "$FAILED" ]; then REASON="launch failed: $FAILED"; break; fi
  sleep 0.2
done

{
  echo "### PolyMC → Minecraft $MC_VERSION: $RESULT ($REASON)"
  echo
  echo "| stage | seconds since launcher start |"
  echo "|---|---|"
  for s in "${STAGES[@]}"; do IFS='|' read -r name _ _ <<<"$s"; echo "| $name | ${T[$name]:--} |"; done
} | tee -a "${GITHUB_STEP_SUMMARY:-/dev/null}"
echo "run dir: $RUN"
[ "$RESULT" = PASS ]

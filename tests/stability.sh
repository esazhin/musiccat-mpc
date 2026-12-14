#!/bin/sh
# Stability gate: load and close the built plugin in the SDK's host simulator many times; any crash fails.
# Catches start/stop races (threads, sockets) that show up only some of the time: the effClose abort fixed in
# 839905d crashed 3 runs in 15. Run after build.py and before package.py.  Usage: sh tests/stability.sh [runs]
set -e
cd "$(dirname "$0")/.."
runs="${1:-100}"
sim=external/mpc-sdk/.sdk-tools/host_sim
# the newest native build: its file name follows the plugin name, so a rename must not leave us testing an old one
lib="$(ls -t build/native/*.so 2>/dev/null | head -n 1)"
[ -x "$sim" ] && [ -n "$lib" ] && [ -f "$lib" ] || { echo "build first: python3 external/mpc-sdk/tools/build.py ."; exit 1; }
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
# own state + an empty drive root: never touches a real sign-in or real projects
export MUSICCAT_MPC_STATE="$tmp/state" MUSICCAT_MPC_ROOTS="$tmp/none"
fails=0
i=1
while [ "$i" -le "$runs" ]; do
  if ! "$sim" "$lib" dump >/dev/null 2>"$tmp/err"; then
    fails=$((fails + 1))
    echo "run $i crashed:"; tail -4 "$tmp/err"
  fi
  i=$((i + 1))
done
echo "stability: $((runs - fails))/$runs clean load+close cycles ($lib)"
[ "$fails" -eq 0 ]

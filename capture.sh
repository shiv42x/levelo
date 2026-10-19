#!/data/data/com.termux/files/usr/bin/sh
# capture.sh - setres/read capture sequence for the Studio Bike 1000.
#
# Usage:  ./capture.sh [usb-path] [tag]
#   usb-path  optional, default = first device from `termux-usb -l`
#   tag       optional label appended to the output folder (e.g. "rest")
#
# Before running: force-stop iFit, then start pedalling at a steady cadence
# you can count (~60 rpm). Note your real cadence and what the console shows.
# Each termux-usb call may show the USB permission dialog - tap Allow.
#
# Output: ~/captures/<timestamp>[_tag]/  one .txt per step + _log.txt with
# start/end times, so the real gaps between steps can be worked out.

MAX=22
U="${1:-$(termux-usb -l | grep -o '/dev/bus/usb/[0-9]*/[0-9]*' | head -1)}"
[ -n "$U" ] || { echo "no USB device found (termux-usb -l)"; exit 1; }

OUT="$HOME/captures/$(date +%Y%m%d_%H%M%S)${2:+_$2}"
mkdir -p "$OUT" || exit 1
LOG="$OUT/_log.txt"

log() { echo "$(date +%T.%N | cut -c1-12)  $*" | tee -a "$LOG"; }

# run NAME STAGE_ARGS...   -> runs one stage, saves output to NAME.txt
run() {
  name=$1; shift
  log "START $name  ($*)"
  STAGE_ARGS="$*" termux-usb -r -e "$HOME/run.sh" "$U" 2>&1 | tee "$OUT/$name.txt"
  log "END   $name"
}

wait_s() { log "sleep $1"; sleep "$1"; }

log "device=$U  max=$MAX  out=$OUT"
echo "Start pedalling now. Beginning in 5 s..."
sleep 5

# 1. host-set 16, then read it back at ~5 s and ~15 s
run s16       --max $MAX setres 16
wait_s 5
run r16_5s    read
wait_s 10
run r16_15s   read

# 2. host-set 22, then read it back the same way
run s22       --max $MAX setres 22
wait_s 5
run r22_5s    read
wait_s 10
run r22_15s   read

log "done - files in $OUT"
echo "Copy off with:  ls $OUT"

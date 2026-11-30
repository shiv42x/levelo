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


set -e

TAG="${SNAP_TAG:-targets}"
BITS="${SNAP_BITS:-2,3,4,5,11,12,13,16,42}"
LOG_DIR="$HOME/snaps"
mkdir -p "$LOG_DIR"

# Pass USB node as $1, or auto-detect first entry from termux-usb -l
USB_DEV="${1:-}"
if [ -z "$USB_DEV" ]; then
    USB_DEV="$(termux-usb -l | tr -d '[]\" ,' | awk 'NF{print $1; exit}')"
fi

if [ -z "$USB_DEV" ]; then
    echo "No USB device path found. Pass /dev/bus/usb/001/00X as argument." >&2
    exit 1
fi

LOG_FILE="$LOG_DIR/${TAG}_$(date +%Y%m%d_%H%M%S).log"
echo "Using USB device: $USB_DEV"
echo "Target bits: $BITS"
echo "Logging to: $LOG_FILE"

SNAP_TAG="$TAG" SNAP_BITS="$BITS" termux-usb -r -e "$HOME/snap.py" "$USB_DEV" 2>&1 | tee "$LOG_FILE"
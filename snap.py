#!/data/data/com.termux/files/usr/bin/python3
"""
snap.py - one-shot, READ-ONLY snapshot of BrainBoard fields.

Reuses Board / frame / rw_content from fitpro_test.py (same folder), so it
inherits your pylibs path and USB handling. Sends only ReadWriteData requests
with an EMPTY write section. It cannot write, unlock, or send any other command.

What it does, in ONE connection (no info commands, no unlock):
  1. reads each field on its own  -> the reply length gives that field's true size
  2. re-reads them in chunks of <= 48 payload bytes (a reply is capped at 64 bytes
     including 5 bytes of header + checksum) and checks that the chunk slices
     equal the single reads  -> confirms ordering and sizes
  3. saves everything to ~/snaps/<tag>_<time>.json and prints a summary

Run (the fd is appended by termux-usb; options go in environment variables):
    chmod +x ~/ifit/snap.py
    SNAP_TAG=paused1 termux-usb -r -e ~/ifit/snap.py /dev/bus/usb/001/015 2>&1 | tee paused1.txt

Optional environment variables:
    SNAP_TAG=name        label used in the output file name (default: snap)
    SNAP_BITS=2,3,5,18   read only these bit numbers (default: the list below)

Paused-state procedure: pause in iFit, screenshot it
(adb shell screencap -p /sdcard/paused.png), force-stop iFit, then run this at once.
"""
import sys, os, time, json
from fitpro_test import Board, frame, rw_content, checksum, BF_NAMES, CMD_RW

DEV = 0x07          # FitnessBike, as reported by DeviceInfo
CHUNK_MAX = 48      # payload bytes per combined request (frame limit 64 = payload + 5)

# expected byte sizes from the app's converter table (IL). Reads measure the real size.
EXPECT = {42: 1, 2: 2, 3: 2, 4: 4, 5: 2, 10: 4, 11: 4, 12: 1, 13: 4, 18: 2, 19: 4, 20: 4,
          21: 4, 34: 2, 35: 2, 69: 4, 70: 4, 71: 2, 95: 1, 96: 1, 98: 1, 103: 4, 108: 1}

MODES = {0: "Unknown", 1: "Idle", 2: "Running", 3: "Pause", 4: "Results", 5: "Debug", 6: "Log",
         7: "Maintenance", 8: "Dmk", 9: "Demo", 10: "WarmUp", 11: "CoolDown", 12: "Sleep",
         13: "Resume", 14: "Locked", 20: "PauseOverride"}
FANS = {0: "Off", 1: "Low", 2: "Medium", 3: "High", 4: "Auto", 5: "Unknown"}


def parse(r):
    """Validate one reply. Returns (status, payload, error)."""
    if len(r) < 5:
        return None, b"", "short or no reply"
    if not (4 <= r[1] <= 64) or r[1] > len(r):
        return None, b"", "bad length byte"
    r = r[:r[1]]
    if checksum(r[:-1]) != r[-1]:
        return None, b"", "bad checksum"
    if r[2] != CMD_RW:
        return None, b"", "wrong command in reply"
    if r[3] != 2:
        return r[3], b"", f"status {r[3]}"
    return 2, r[4:-1], None


def read_bits(b, bits):
    pkt = frame(DEV, CMD_RW, rw_content(list(bits)))
    assert pkt[3] == 0, "write section must be empty: this tool is read-only"
    return parse(b.xfer(pkt, delay=0.03))


def decode(bit, data, max_level):
    raw = int.from_bytes(data, "little")
    if bit in (2, 18) and len(data) == 2 and max_level:
        lv = raw / (10000 / max_level)
        return f"raw {raw} -> level {lv:.2f} (rounds to {round(lv)})"
    if bit == 12:
        return MODES.get(raw, f"?{raw}")
    if bit == 98:
        return FANS.get(raw, f"?{raw}")
    if bit in (13, 21) and len(data) == 4:
        return f"raw {raw} -> {raw * 1024 / 1e8:.4f} kcal (IL formula, unverified)"
    if bit == 10:
        return "bytes " + data.hex(" ")
    return str(raw)


def run(b, bits, tag, outdir):
    bits = sorted(set(bits))
    if 42 in bits:                       # read max level first so resistance can be decoded
        bits.remove(42)
        bits.insert(0, 42)
    t0 = time.monotonic()
    started = time.strftime("%Y-%m-%d %H:%M:%S")
    res, max_level = {}, None

    print("\n=== singles ===")
    for bit in bits:
        t = round(time.monotonic() - t0, 3)
        status, data, err = read_bits(b, [bit])
        e = dict(bit=bit, name=BF_NAMES.get(bit, "?"), expected=EXPECT.get(bit), status=status,
                 t=t, size=len(data), hex=data.hex(), error=err)
        if status == 2:
            if bit == 42 and len(data) == 1:
                max_level = data[0]
            e["value"] = decode(bit, data, max_level)
            e["size_matches_expected"] = (EXPECT.get(bit) is None) or (len(data) == EXPECT[bit])
        res[bit] = e

    ok_bits = sorted(x for x in bits if res[x]["status"] == 2)
    chunks, cur, cur_sz = [], [], 0
    for x in ok_bits:
        sz = res[x]["size"]
        if cur and cur_sz + sz > CHUNK_MAX:
            chunks.append(cur)
            cur, cur_sz = [], 0
        cur.append(x)
        cur_sz += sz
    if cur:
        chunks.append(cur)

    print("\n=== chunked cross-check ===")
    cross = []
    for ch in chunks:
        status, data, err = read_bits(b, ch)
        total = sum(res[x]["size"] for x in ch)
        item = dict(bits=ch, status=status, error=err, expected_len=total,
                    payload_len=len(data), fields={})
        if status == 2 and len(data) == total:
            off = 0
            for x in ch:
                sz = res[x]["size"]
                sl = data[off:off + sz]
                off += sz
                item["fields"][x] = dict(hex=sl.hex(), same_as_single=(sl.hex() == res[x]["hex"]))
        cross.append(item)

    elapsed = round(time.monotonic() - t0, 3)
    print(f"\n=== summary ({elapsed} s, max level {max_level}) ===")
    print(f"{'bit':>3}  {'name':<20} {'size':>4} {'exp':>4}  value")
    for bit in bits:
        e = res[bit]
        if e["status"] == 2:
            flag = "" if e["size_matches_expected"] else "   <-- SIZE DIFFERS FROM CODE"
            print(f"{bit:>3}  {e['name']:<20} {e['size']:>4} {str(e['expected'] or '-'):>4}  {e['value']}{flag}")
        else:
            print(f"{bit:>3}  {e['name']:<20}  FAILED: {e['error']}")
    for item in cross:
        same = [v["same_as_single"] for v in item["fields"].values()]
        if item["fields"]:
            print(f"chunk {item['bits']}: length ok, {sum(same)}/{len(same)} slices equal their single read")
        else:
            print(f"chunk {item['bits']}: FAILED (status {item['status']}, got {item['payload_len']} bytes, expected {item['expected_len']}): {item['error']}")

    os.makedirs(outdir, exist_ok=True)
    path = os.path.join(outdir, f"{tag}_{time.strftime('%Y%m%d_%H%M%S')}.json")
    with open(path, "w") as f:
        json.dump(dict(tag=tag, started=started, elapsed_s=elapsed, max_level=max_level,
                       singles=res, chunks=cross), f, indent=1)
    print("\nsaved", path)


def main():
    try:
        fd = int(sys.argv[-1])
    except (ValueError, IndexError):
        sys.exit("no USB fd - run through termux-usb -r -e (see header)")
    tag = os.environ.get("SNAP_TAG", "snap")
    bits = [int(x) for x in os.environ["SNAP_BITS"].split(",")] if os.environ.get("SNAP_BITS") else list(EXPECT)
    b = Board(fd)
    run(b, bits, tag, os.path.expanduser("~/snaps"))


if __name__ == "__main__":
    code = 0
    try:
        main()
    except SystemExit as e:
        if isinstance(e.code, str):
            print(e.code)
            code = 1
        else:
            code = e.code or 0
    except Exception:
        import traceback
        traceback.print_exc()
        code = 1
    sys.stdout.flush()
    sys.stderr.flush()
    os._exit(code)

#!/usr/bin/env python3
"""
fitpro_test.py - staged FitPro (iFit BrainBoard) test for Termux.

Everything here is reconstructed from the IL of com.ifit.standalone 2.6.71
(Shire.Core / Shire.Android). It has been run against a real bike, so each
stage parses raw hex and maps supported bitfields.

Frame (host -> board):   [device][len][cmd][content...][checksum]
    len        = len(content) + 4
    checksum = sum(all previous bytes) & 0xFF

Run via termux-usb so the script receives a USB file descriptor:
    termux-usb -r -e "python3 fitpro_test.py info" /dev/bus/usb/001/00X

Stages (run in order, stop if anything looks wrong):
    selftest    offline, no USB needed
    info        READ-ONLY   DeviceInfo + SystemInfo + VersionInfo
    unlock      sends VerifySecurity (what the app does at connect)
    read        READ-ONLY   Rpm, Watts, Resistance, ActualResistance, MaxResistanceLevel
    setres N    WRITES     target resistance (needs --max MAXLEVEL), start low

Deliberately NOT implemented: Update, EnterBootloader, Calibrate, Reset.

ssh:  ssh u0_a60@192.168.68.102 -p 8022 

Bit order:
=========BYTE 1=========|=========BYTE 2=========
07 06 05 04 03 02 01 00 | 15 14 13 12 11 10 9 8 | ...
^
Distance                        ^ Calories
"""
import sys, os, time, argparse

sys.path.insert(0, os.path.expanduser('~/pylibs'))

VID, PID_BRAIN, PID_BOOT = 0x213C, 0x0002, 0x0099

# Command ids (Shire.Core.FitPro.Equipment.Commands.Command)
CMD_RW, CMD_CONNECT, CMD_DEVINFO, CMD_SYSINFO, CMD_VERINFO, CMD_VERIFY = 0x02, 0x04, 0x81, 0x82, 0x84, 0x90
# Device ids (DataObjects.Device)
DEV_MAIN = 0x02
# BitField ids (Bits.BitField)
BF_RESISTANCE, BF_WATTS, BF_RPM, BF_ACT_RES, BF_MAXRES = 2, 3, 5, 18, 42

BF_NAMES = {
    0: 'Kph', 1: 'Grade', 2: 'Resistance', 3: 'Watts', 4: 'CurrentDistance',
    5: 'Rpm', 6: 'Distance', 7: 'KeyObject', 8: '?8', 9: 'Volume',
    10: 'Pulse', 11: 'RunningTime', 12: 'WorkoutMode', 13: 'Calories', 14: 'AudioSource',
    15: 'LapTime', 16: 'ActualKph', 17: 'ActualIncline', 18: 'ActualResistance', 19: 'ActualDistance',
    20: 'CurrentTime', 21: 'CurrentCalories', 22: 'GoalTime', 23: 'IntervalKph', 24: 'Age',
    25: 'Weight', 26: 'Gear', 27: 'MaxGrade', 28: 'MinGrade', 29: 'TransMax',
    30: 'MaxKph', 31: 'MinKph', 34: 'IdleTimeout', 35: 'PauseTimeout', 36: 'SystemUnits',
    37: 'Gender', 38: 'FirstName', 39: 'LastName', 40: 'UserName',
    41: 'Height', 42: 'MaxResistanceLevel', 43: 'MaxWeight', 44: 'WarmupDistance', 45: 'WarmupTime',
    46: 'WarmupTimeout', 47: 'WarmupCalories', 48: 'IntervalGrade', 49: 'MaxPulse', 51: 'WtMaxKph',
    52: 'AverageGrade', 53: 'WtMaxGrade', 54: 'AverageWatts', 55: 'MaxWatts', 56: 'AverageRpm',
    57: 'MaxRpm', 58: 'KphGoal', 59: 'GradeGoal', 60: 'ResistanceGoal',
    61: 'WattGoal', 63: 'RpmGoal', 64: 'DistanceGoal', 65: 'PulseGoal', 66: 'StartUpTime',
    67: 'BeltTotalTime', 68: 'BeltTotalMeters', 69: 'MotorTotalDistance', 70: 'TotalTime',
    71: 'CoolDownTimeout', 72: 'CoolDownTime', 73: 'CoolDownDistance', 74: 'CoolDownCalories',
    75: 'VerticalMeterNet', 76: 'VerticalMeterGain', 77: 'Reps', 78: 'LeftReps', 79: 'RightReps',
    80: 'RepLength', 81: 'RepLeftLength', 82: 'RepRightLength', 83: 'BurnRate', 84: 'AvgBurnRate',
    85: 'MaxBurnRate', 86: 'IntervalRpm', 87: 'IntervalResistance', 94: 'GoalCalories', 95: 'IdleModeLockout',
    96: 'StartRequested', 98: 'FanState', 100: 'ActivationLock', 102: '?102', 103: 'PausedTime',
    107: 'SleepTimerState', 108: 'RequireStartRequested', 109: 'Strokes', 110: 'StrokesPerMin', 111: 'FiveHundredSplit',
    112: 'AvgFiveHundredSplit', 115: 'IsClubUnit', 116: 'IsReadyToDisconnect', 119: 'IsConstantWattsMode'
}


# ---------------------------------------------------------------- protocol
def checksum(b):            # EquipmentUtil.GetCheckSum
    return sum(b) & 0xFF

def frame(dev, cmd, content=b""):   # CommandBase.GetRequestBytes
    n = len(content) + 4
    b = bytes([dev, n, cmd]) + bytes(content)
    return b + bytes([checksum(b)])

def s32(x):
    x &= 0xFFFFFFFF
    return x - (1 << 32) if x & 0x80000000 else x

def security_hash(serial, part, model):   # EquipmentUtil.CalculateSecurityHash
    serial, part, model = s32(serial), s32(part), s32(model)
    h = bytearray(32)
    for i in range(32):
        h[i] = (i + 1) & 0xFF
        sh = i & 31
        if (serial >> sh) & 1 == 1:
            if i < 16:
                v = s32(part << 16) | (part >> 16)
                h[i] ^= (v >> sh) & 0xFF
            else:
                h[i] ^= (part >> sh) & 0xFF
        else:
            h[i] ^= (h[i] * (i + model)) & 0xFF
    return bytes(h)

def verify_security_content(serial, part, model, master_lib_version):
    key = (8 * master_lib_version) & 0xFFFFFFFF   # VerifySecurityCmd ctor: 8 * arg
    return security_hash(serial, part, model) + key.to_bytes(4, "little")

def bitmap(bitfields):      # EquipmentUtil.GetHeaderDataBitBytesForSection
    if not bitfields:
        return bytes([0])
    n = max(bitfields) // 8 + 1
    bm = bytearray(n)
    for bf in bitfields:
        bm[bf // 8] |= 1 << (bf % 8)
    return bytes([n]) + bytes(bm)

def rw_content(reads, writes=()):
    """writes: list of (bitfield, value_bytes). Write section first, then read."""
    wsec = bitmap([w[0] for w in writes]) + b"".join(w[1] for w in writes) if writes else bytes([0])
    rsec = bitmap(list(reads)) if reads else bytes([0])
    return wsec + rsec

def resistance_bytes(level, max_level):   # ResistanceConverter.Convert
    step = 10000.0 / max_level
    a = int(level * step)
    b = int(max(0.0, a - step * 0.1))
    return b.to_bytes(4, "little", signed=True)[:2]


# ---------------------------------------------------------------- USB layer
class Board:
    def __init__(self, fd):
        import usb1
        self.usb1 = usb1
        self.ctx = usb1.USBContext()
        try:
            self.ctx.setOption(usb1.OPTION_NO_DEVICE_DISCOVERY)
        except Exception:
            pass
        self.h = self.ctx.wrapSysDevice(fd)
        dev = self.h.getDevice()
        print(f"[usb] vid={dev.getVendorID():#06x} pid={dev.getProductID():#06x}")
        if dev.getVendorID() != VID or dev.getProductID() != PID_BRAIN:
            sys.exit("Not the BrainBoard (expected 213c:0002). If pid is 0x0099 the board is in "
                     "BOOTLOADER mode - do not send anything, power-cycle the bike.")
        eps = []
        for cfg in dev.iterConfigurations():
            for intf in cfg:
                for st in intf:
                    if st.getNumber() == 0:
                        eps = [(e.getAddress(), e.getAttributes() & 3) for e in st.iterEndpoints()]
                    break
                break
            break
        print("[usb] interface-0 endpoints (addr, xfer-type):", [(hex(a), t) for a, t in eps])
        if len(eps) < 2:
            sys.exit("expected 2 endpoints on interface 0")
        # app: GetEndpoint(0) = read, GetEndpoint(1) = write
        self.ep_in, self.ep_out = eps[0][0], eps[1][0]
        print(f"[usb] using read={self.ep_in:#04x} write={self.ep_out:#04x}")
        self.h.claimInterface(0)
        self.drain()

    def drain(self):
        for _ in range(10):
            try:
                self.h.bulkRead(self.ep_in, 64, 50)
            except Exception:
                break

    def xfer(self, pkt, delay=0.08, tries=5):
        print("  >>", pkt.hex(" "))
        self.h.bulkWrite(self.ep_out, pkt, 50)
        time.sleep(delay)
        for _ in range(tries):
            try:
                r = bytes(self.h.bulkRead(self.ep_in, 64, 50))
                if r:
                    ln = r[1] if len(r) > 1 and 4 <= r[1] <= 64 else len(r)
                    r = r[:ln]
                    ok = checksum(r[:-1]) == r[-1] if len(r) > 1 else False
                    print("  <<", r.hex(" "), "(checksum ok)" if ok else "(CHECKSUM MISMATCH / unframed)")
                    return r
            except Exception:
                time.sleep(0.05)
        print("  << (no response)")
        return b""


# ---------------------------------------------------------------- parsing
def u(b, o, n): return int.from_bytes(b[o:o + n], "little")

def parse_devinfo(r):  # DeviceInfoCmd.SetResponseBytes (layout confirmed on a real bike)
    d = r[4:]
    sec = d[8]
    bm = d[9:9 + sec]
    sup = [8 * i + b for i, x in enumerate(bm) for b in range(8) if x >> b & 1]
    return dict(device=r[0], status=r[3], sw=d[0], hw=d[1], serial=u(d, 2, 4),
                manufacturer=u(d, 6, 2), sections=sec, supported=sup)

def parse_sysinfo(r):  # SystemInfoCmd.SetResponseBytes
    d = r[4:]
    return dict(config_size=u(d, 0, 2), configuration=d[2], model=u(d, 3, 4), part=u(d, 7, 4))

def parse_verinfo(r):  # VersionInfoCmd.SetResponseBytes
    d = r[4:]
    return dict(master_lib_version=d[0], build=u(d, 1, 2))


def gather(b):
    di = b.xfer(frame(DEV_MAIN, CMD_DEVINFO))
    si = b.xfer(frame(DEV_MAIN, CMD_SYSINFO, bytes([0, 0])))
    vi = b.xfer(frame(DEV_MAIN, CMD_VERINFO))
    out = {}
    for name, fn, r in (("devinfo", parse_devinfo, di), ("sysinfo", parse_sysinfo, si), ("verinfo", parse_verinfo, vi)):
        try:
            out[name] = fn(r)
            show = {k: v for k, v in out[name].items() if k != "supported"}
            print(f"[{name}]", show)
            if name == "devinfo":
                print("[supported bitfields]", ", ".join(f"{BF_NAMES.get(b, '?')}={b}" for b in out[name]["supported"]))
        except Exception as e:
            print(f"[{name}] parse failed ({e}); paste the raw hex above back")
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("stage", choices=["selftest", "info", "unlock", "read", "setres"])
    ap.add_argument("arg", nargs="?", help="setres: target level")
    ap.add_argument("fd", nargs="?", type=int, help="(passed by termux-usb)")
    ap.add_argument("--max", type=int, help="setres: MaxResistanceLevel of your bike")
    ap.add_argument("--dev", type=lambda x: int(x, 0), default=None,
                    help="device byte for read/write (default: responder id from DeviceInfo)")
    ap.add_argument("--nounlock", action="store_true", help="skip VerifySecurity (test only)")
    a = ap.parse_args()

    if a.stage == "selftest":
        assert frame(2, 0x81) == bytes([2, 4, 0x81, 0x87]), frame(2, 0x81).hex()
        assert rw_content([BF_RESISTANCE, BF_RPM]) == bytes([0, 1, 0x24]), rw_content([2, 5]).hex()
        assert rw_content([BF_ACT_RES]) == bytes([0, 3, 0, 0, 0x04]), rw_content([18]).hex()
        assert len(security_hash(123456789, 4242, 77)) == 32
        assert len(verify_security_content(1, 2, 3, 4)) == 36
        print("resistance 1..5 of 24 ->", [resistance_bytes(l, 24).hex() for l in range(1, 6)])

        real = bytes.fromhex("07 1d 81 02 53 01 03 00 00 00 00 ff 0f bc ff fd c3 fc ff ca b4 e7 07 c0 c0 d5 10 98 eb")
        assert checksum(real[:-1]) == real[-1]
        di = parse_devinfo(real)
        assert di["device"] == 7 and di["sections"] == 15 and len(di["supported"]) == 68, di
        for bf in (BF_RESISTANCE, BF_WATTS, BF_RPM, BF_ACT_RES, BF_MAXRES, 60, 96, 119):
            assert bf in di["supported"], bf
        si = parse_sysinfo(bytes.fromhex("07 21 82 02 64 00 01 8e 63 01 00 28 a2 06 00 1a 00 25 7d 00 00 6c dc 02 64 00 00 00 01 02 00 00 40"))
        assert (si["model"], si["part"]) == (91022, 434728), si
        vi = parse_verinfo(bytes.fromhex("07 1c 84 02 53 a2 02") + b"0.1.23456789.0123" + bytes.fromhex("01 2a 03 2b"))
        assert (vi["master_lib_version"], vi["build"]) == (83, 674), vi
        print("selftest ok (incl. real-capture fixtures)")
        return

    # termux-usb passes the fd as the LAST argument; handle either position
    fd = a.fd if a.fd is not None else (int(a.arg) if a.arg and a.arg.isdigit() and a.stage != "setres" else None)
    if a.stage == "setres":
        fd = a.fd
    if fd is None:
        sys.exit("no USB fd - run through termux-usb -r -e (see header)")

    b = Board(fd)
    info = gather(b)
    dev = a.dev if a.dev is not None else info.get("devinfo", {}).get("device", DEV_MAIN)
    print(f"[i] using device byte {dev:#04x} for read/write/unlock")

    if a.stage == "info":
        return

    def unlock():
        if a.nounlock:
            print("[unlock] SKIPPED (--nounlock)"); return  
        di, si, vi = info["devinfo"], info["sysinfo"], info["verinfo"]
        c = verify_security_content(di["serial"], si["part"], si["model"], vi["master_lib_version"])
        r = b.xfer(frame(dev, CMD_VERIFY, c))
        print("[unlock] status byte =", r[3] if len(r) > 3 else None, "(2 = Done, 8 = SecurityBlock)")

    if a.stage == "unlock":
        unlock()
        return

    if a.stage == "read":
        unlock()
        b.xfer(frame(dev, CMD_RW, rw_content([BF_RESISTANCE, BF_WATTS, BF_RPM, BF_ACT_RES, BF_MAXRES])))
        return

    if a.stage == "setres":
        if a.max is None or a.arg is None:
            sys.exit("usage: setres LEVEL --max MAXLEVEL   (MaxResistanceLevel: run 'read' first)")
        lvl = float(a.arg)
        if not (1 <= lvl <= a.max):
            sys.exit("refusing: first test limited to levels 1..8")
        unlock()
        val = resistance_bytes(lvl, a.max)
        print(f"[setres] level {lvl} -> raw {val.hex()}")
        b.xfer(frame(dev, CMD_RW, rw_content([BF_ACT_RES, BF_RESISTANCE], [(BF_RESISTANCE, val)])))
        time.sleep(1.0)
        print("[setres] read-back:")
        b.xfer(frame(dev, CMD_RW, rw_content([BF_RESISTANCE, BF_ACT_RES])))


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
    os._exit(code)   # avoids noisy usb1 finalizer assertion at interpreter shutdown

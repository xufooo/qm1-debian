#!/usr/bin/python3 -I
"""Optional one-shot check for the QM1 Debian-Installer wlan0 profile.

Install in a private root-owned directory, remember the verified good association once,
then call --apply after a weak reconnect. No options = observe only. Nothing
is installed at boot, no credentials are read, and no profile is written.
"""
import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import time

STATE = Path("/run/qm1-wifi-recheck")
NET = Path("/sys/class/net/wlan0")
REF = STATE / "reference"
PENDING = STATE / "pending"
STAMP = STATE / "attempt"
FLAGS = {"[WPA2-PSK-CCMP][ESS]", "[WPA-PSK-CCMP][WPA2-PSK-CCMP][ESS]"}
WPA_PID = Path("/run/wpa_supplicant.wlan0.pid")


class Skip(Exception):
    pass


class Stale(Skip):
    pass


def require(ok, reason):
    if not ok:
        raise Skip(reason)


def run(*args):
    result = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                            text=True, timeout=5, check=True)
    return result.stdout.rstrip("\n")


def w(*args):
    return run("/usr/sbin/wpa_cli", "-i", "wlan0", *args)


def fields(text):
    return dict(line.split("=", 1) for line in text.splitlines() if "=" in line)


def policy(connected=True):
    rows = w("list_networks").splitlines()[1:]
    flags = ["[CURRENT]"] if connected else ["[CURRENT]", ""]
    require(len(rows) == 1 and len(rows[0].split("\t")) == 4
            and rows[0].split("\t")[2] == "any" and rows[0].split("\t")[3] in flags,
            "not an unrestricted single active profile")
    profile = rows[0].split("\t")[0]
    require(profile.isdecimal() and not w("bssid_ignore"), "profile is restricted")
    for key in ("bgscan", "bssid", "bssid_hint", "bssid_accept", "bssid_ignore",
                "bssid_whitelist", "bssid_blacklist", "freq_list", "scan_freq"):
        require(w("get_network", profile, key) == "FAIL", "explicit roaming policy")
    return profile


def link():
    s = fields(w("status"))
    require(s.get("wpa_state") == "COMPLETED" and s.get("mode") == "station"
            and s.get("key_mgmt") == "WPA2-PSK"
            and s.get("pairwise_cipher") == s.get("group_cipher") == "CCMP"
            and s.get("ssid") and 2412 <= int(s["freq"]) <= 2472
            and re.fullmatch(r"(?:[0-9a-f]{2}:){5}[0-9a-f]{2}", s["bssid"]),
            "not a supported authenticated 2.4 GHz profile")
    return s


def identity(s, bss):
    require(s["ssid"] == bss["ssid"] and s["freq"] == bss["freq"]
            and bss["flags"] in FLAGS, "network, channel or security changed")
    key = [s["id"], s["ssid"], s["freq"], s["key_mgmt"], bss["flags"]]
    return hashlib.sha256(json.dumps(key).encode()).hexdigest()


def bss(addr):
    out = fields(w("bss", addr))
    require(out.get("bssid") == addr, "candidate absent from scan")
    return out


def signal():
    p = fields(w("signal_poll"))
    value = int(p["AVG_RSSI"])
    require(-105 <= value <= -1, "invalid signal")
    return value


def routes():
    for family in ("-4", "-6"):
        line = run("/usr/sbin/ip", family, "route", "show", "default", "dev", "wlan0")
        if not line.startswith("default via "):
            return False
        try:
            run("/usr/bin/ping", family, "-n", "-q", "-I", "wlan0", "-c", "3",
                "-W", "1", "-i", ".2", line.split()[2] + ("%wlan0" if family == "-6" and
                                   line.split()[2].startswith("fe80:") else ""))
        except subprocess.CalledProcessError:
            return False
    return True


def idle():
    def volume():
        return sum(int((NET / "statistics" / (d + "_bytes")).read_text())
                   for d in ("rx", "tx"))
    before = volume()
    time.sleep(1)
    require(0 <= volume() - before < 65536, "link is busy or counters reset")


def eligible(now, other, avg, profile):
    require(identity(now, other) == profile, "different profile")
    require(-105 <= avg <= -58, "current signal is not weak")
    if not 0 <= int(other["age"]) <= 2:
        raise Stale("stale scan")
    level = int(other["level"])
    require(-55 <= level <= -1 and level - avg >= 15, "no decisive signal gain")


def sample(old, ref):
    require(link() == old and signal() <= -58, "association or signal changed")
    idle()
    require(w("scan", "freq=" + old["freq"]) == "OK", "scan unavailable")
    time.sleep(1.8)
    require(link() == old, "association changed")
    here, target = bss(old["bssid"]), bss(ref["ap"])
    require(identity(old, here) == ref["profile"], "inconsistent current scan")
    if not 0 <= int(here["age"]) <= 2:
        raise Stale("stale current scan")
    eligible(old, target, signal(), ref["profile"])
    require(int(target["level"]) - int(here["level"]) >= 12, "inconsistent scan")


def verified(ap, profile):
    try:
        current = link()
        return (current["bssid"] == ap and identity(current, bss(ap)) == profile
                and routes())
    except (Skip, KeyError, ValueError, OSError, subprocess.SubprocessError):
        return False


def put(file, data):
    tmp = file.with_suffix(".tmp")
    tmp.write_text(json.dumps(data))
    tmp.replace(file)


def rollback():
    if not PENDING.exists():
        return
    txn = json.loads(PENDING.read_text())
    require(WPA_PID.read_text() == txn["pid"], "supplicant restarted")
    if verified(txn["target"], txn["profile"]) or verified(txn["old"], txn["profile"]):
        PENDING.unlink()
        return
    now = fields(w("status"))
    old = bss(txn["old"])
    if now.get("wpa_state") == "COMPLETED":
        now = link()
        require(now["bssid"] == txn["target"] and now["id"] == policy(),
                "refusing to override a changed network")
    else:
        # Do not re-enable disabled networks or force an arbitrary reassociation.
        row = w("list_networks").splitlines()[1].split("\t")
        require(now.get("wpa_state") in {"ASSOCIATING", "SCANNING", "4WAY_HANDSHAKE"}
                and row[0] == policy(connected=False) and row[1] == old["ssid"],
                "no eligible active profile; check locally")
        now = dict(id=row[0], ssid=row[1], freq=old["freq"], key_mgmt="WPA2-PSK")
    require(identity(now, old) == txn["profile"], "recovery profile changed")
    require(w("roam", txn["old"]) == "OK", "rollback refused")
    time.sleep(16)
    require(verified(txn["old"], txn["profile"]), "check recovery locally")
    PENDING.unlink()
    print("restored prior AP")


def decide(old, ref, pid):
    fresh = 0
    for i in range(4):
        if i:
            time.sleep(1.3)  # the first scan must be stale by the next check
        try:
            sample(old, ref)
        except Stale:
            fresh = 0
            continue
        fresh += 1
        if fresh == 2:
            break
    require(fresh == 2, "missing consecutive fresh measurements")
    idle()
    require(pid == WPA_PID.read_text() and old["id"] == policy() and link() == old
            and signal() <= -58, "profile changed or no longer weak")
    require(w("roam", ref["ap"]) == "OK", "handoff refused; guard active")


def apply(old, ref):
    require(not PENDING.exists(), "recovery pending")
    stamp = time.monotonic()
    require(not STAMP.exists() or stamp - float(STAMP.read_text()) >= 300, "cooldown")
    require(signal() <= -58 and routes(), "link not weak or not dual-stack ready")
    pid = WPA_PID.read_text()
    require(identity(old, bss(old["bssid"])) == ref["profile"], "changed profile")
    idle()
    put(STAMP, stamp)
    # Even a scan can cause supplicant to move on its own. Arm before
    # the first scan, not just before an explicit ROAM request.
    unit = "qm1-wifi-return-" + str(os.getpid())
    put(PENDING, dict(old=old["bssid"], target=ref["ap"], profile=ref["profile"], pid=pid))
    try:
        run("/usr/bin/systemd-run", "--quiet", "--collect", "--unit=" + unit,
            "--on-active=65s", "--timer-property=AccuracySec=1s",
            "/usr/bin/python3", "-I", str(Path(__file__).resolve()), "--rollback")
        run("/usr/bin/systemctl", "is-active", "--quiet", unit + ".timer")
    except Exception:
        PENDING.unlink()
        raise

    def disarm():
        PENDING.unlink()
        run("/usr/bin/systemctl", "stop", unit + ".timer")

    outcome = "explicit"
    try:
        decide(old, ref, pid)
    except Skip:
        state = fields(w("status"))
        if state.get("wpa_state") == "COMPLETED" and state.get("bssid") != ref["ap"]:
            if verified(old["bssid"], ref["profile"]):
                disarm()
            raise
        outcome = "supplicant"
    deadline = time.monotonic() + 25
    while time.monotonic() < deadline:
        time.sleep(2)
        if verified(ref["ap"], ref["profile"]):
            time.sleep(2)
            if verified(ref["ap"], ref["profile"]):
                disarm()
                print(outcome + " handoff; remembered AP and dual-stack gateways verified")
                return
    raise Skip("handoff unverified; independent recovery pending")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_mutually_exclusive_group()
    for name in ("remember", "apply", "rollback"):
        actions.add_argument("--" + name, action="store_true")
    args = parser.parse_args()
    require(os.geteuid() == 0 and (NET / "device/driver").resolve().name == "rtw88_qm1",
            "requires root on QM1 wlan0")
    if args.apply or args.rollback:
        script = Path(__file__).resolve()
        for part in (script, *script.parents):
            info = part.stat()
            sticky_parent = part != script and part != script.parent and info.st_mode & 0o1000
            require(info.st_uid == 0 and (sticky_parent or not info.st_mode & 0o022),
                    "install root-owned in a protected directory")
    os.umask(0o077)
    if args.remember:
        STATE.mkdir(mode=0o700, exist_ok=True)
    require(STATE.is_dir() and not STATE.is_symlink() and STATE.stat().st_uid == 0
            and not STATE.stat().st_mode & 0o077, "no trusted reference directory")
    lock = os.open(STATE, os.O_RDONLY | os.O_DIRECTORY)
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | (0 if args.rollback else fcntl.LOCK_NB))
        if args.rollback:
            rollback()
            return
        require(not PENDING.exists(), "recovery pending")
        now = link()
        require(now["id"] == policy(), "profile changed")
        if args.remember:
            require(signal() >= -55 and routes(), "no healthy strong reference")
            put(REF, dict(ap=now["bssid"], profile=identity(now, bss(now["bssid"]))))
            print("remembered authenticated strong link for this boot")
            return
        ref = json.loads(REF.read_text())
        if now["bssid"] == ref["ap"]:
            print("already on remembered AP")
            return
        if args.apply:
            apply(now, ref)
        else:
            eligible(now, bss(ref["ap"]), signal(), ref["profile"])
            print("possible improvement; observation only")
    finally:
        os.close(lock)


if __name__ == "__main__":
    try:
        main()
    except Skip as err:
        print(err)
        sys.exit(2)
    except (ValueError, IndexError, KeyError, OSError, subprocess.SubprocessError):
        sys.exit("unable to verify prerequisites or recovery")

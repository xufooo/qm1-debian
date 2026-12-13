#!/usr/bin/env python3
"""Offline only: no root, radios or system services used."""
import importlib.util
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock, patch

spec = importlib.util.spec_from_file_location("roam", Path(__file__).with_name("qm1-wifi-recheck.py"))
r = importlib.util.module_from_spec(spec)
spec.loader.exec_module(r)
A, B = (bytes([2, 0, 0, 0, 0, n]).hex(":") for n in (1, 2))


class Recheck(unittest.TestCase):
    def setUp(self):
        self.status = dict(ssid="test", key_mgmt="WPA2-PSK", freq="2462", id="0",
                           bssid=A, wpa_state="COMPLETED", mode="station",
                           pairwise_cipher="CCMP", group_cipher="CCMP")
        self.bss = dict(ssid="test", freq="2462", age="1", level="-40", bssid=B,
                        flags="[WPA2-PSK-CCMP][ESS]")
        self.key = r.identity(self.status, self.bss)
        self.ref = dict(ap=B, profile=self.key)
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        paths = {k: root / k for k in ("STAMP", "PENDING", "WPA_PID")}
        ctx = patch.multiple(r, **paths)
        ctx.start()
        self.addCleanup(ctx.stop)
        r.WPA_PID.write_text("123\n")
        self.calls = []
        self.avg = -63
        self.target = self.bss.copy()
        self.health = True
        self.guard = True
        self.pinned = False
        self.waits = 0

        def run(*args):
            self.calls.append(args)
            if args[0].endswith("/systemctl") and args[1] == "is-active" and not self.guard:
                raise OSError("guard failed")
            if args[0].endswith("/systemd-run") or args[0].endswith("/systemctl"):
                return ""
            raise AssertionError(args)

        def w(op, *args):
            self.calls.append((op, *args))
            if op == "list_networks":
                return "network\n0\ttest\t" + (A if self.pinned else "any") + "\t[CURRENT]"
            if op == "bssid_ignore":
                return ""
            if op == "get_network":
                return "FAIL"
            if op == "signal_poll":
                return f"AVG_RSSI={self.avg}"
            if op == "roam":
                self.status["bssid"] = args[0]
                return "OK"
            if op == "scan":
                return "OK"
            if op == "status":
                data = self.status
            elif op == "bss":
                data = self.target if args[0] == B else dict(self.bss, bssid=A, level="-65")
            else:
                raise AssertionError(op)
            return "\n".join(f"{k}={v}" for k, v in data.items())

        def sleep(_):
            self.waits += 1

        mocks = patch.multiple(r, w=w, run=run, idle=Mock(), routes=lambda: self.health,
                               time=Mock(monotonic=lambda: self.waits * 3, sleep=sleep))
        mocks.start()
        self.addCleanup(mocks.stop)

    def attempts(self):
        return [x for x in self.calls if x[0] == "roam"]

    def test_eligible_only(self):
        r.eligible(self.status, self.bss, -63, self.key)
        for key, value in [("age", "3"), ("age", "-1"), ("freq", "2412"),
                           ("flags", "[ESS]"), ("flags", "[WPA2-SAE-CCMP][ESS]"),
                           ("ssid", "other"), ("level", "-53"), ("level", "0")]:
            with self.subTest(field=key, value=value), self.assertRaises(r.Skip):
                r.eligible(self.status, dict(self.bss, **{key: value}), -63, self.key)
        for value in (-57, 0, -127):
            with self.assertRaises(r.Skip):
                r.eligible(self.status, self.bss, value, self.key)

    def test_fixed_or_other_security(self):
        self.pinned = True
        with self.assertRaises(r.Skip):
            r.policy()
        self.status["key_mgmt"] = "SAE"
        with self.assertRaises(r.Skip):
            r.link()
        self.assertFalse(self.attempts())

    def test_does_not_roam_on_stale_scan(self):
        self.target["age"] = "19"
        with self.assertRaises(r.Skip):
            r.apply(self.status.copy(), self.ref)
        self.assertFalse(self.attempts())

    def test_no_guard_no_roam(self):
        self.guard = False
        with self.assertRaises(OSError):
            r.apply(self.status.copy(), self.ref)
        self.assertFalse(self.attempts())
        self.assertFalse(r.PENDING.exists())

    def test_busy_or_no_gateway(self):
        r.idle.side_effect = r.Skip("busy")
        with self.assertRaises(r.Skip):
            r.apply(self.status.copy(), self.ref)
        self.assertFalse(self.attempts())
        self.assertFalse(r.STAMP.exists())
        self.health = False
        with self.assertRaises(r.Skip):
            r.apply(self.status.copy(), self.ref)
        self.assertFalse(self.attempts())

    def test_only_once_after_two_fresh_scans(self):
        r.apply(self.status.copy(), self.ref)
        self.assertEqual(self.attempts(), [("roam", B)])
        self.assertEqual(self.calls.count(("scan", "freq=2462")), 2)
        self.assertFalse(r.PENDING.exists())
        with self.assertRaisesRegex(r.Skip, "cooldown"):
            r.apply(self.status.copy(), self.ref)

    def test_signal_recovers_during_check(self):
        with patch.object(r, "signal", side_effect=[-63, -63, -41]):
            with self.assertRaises(r.Skip):
                r.apply(self.status.copy(), self.ref)
        self.assertFalse(self.attempts())

    def test_stale_window_resets_pair(self):
        with patch.object(r, "sample", side_effect=[None, r.Stale(), None, None]) as sample:
            r.apply(self.status.copy(), self.ref)
            self.assertEqual(sample.call_count, 4)
        self.assertEqual(self.attempts(), [("roam", B)])

    def test_profile_or_address_change(self):
        with patch.object(r, "sample", return_value=None):
            self.status["id"] = "1"
            with self.assertRaises(r.Skip):
                r.apply(self.status.copy(), self.ref)
        self.assertFalse(self.attempts())

    def test_disconnect_is_not_overridden(self):
        r.put(r.PENDING, dict(old=A, target=B, profile=self.key, pid="123\n"))
        self.status["wpa_state"] = "DISCONNECTED"
        with self.assertRaises(r.Skip):
            r.rollback()
        self.assertFalse(self.attempts())

    def test_scan_can_reassociate_without_explicit_roam(self):
        def switch(*args):
            self.assertTrue(r.PENDING.exists())
            self.assertTrue(any(c[0].endswith("/systemd-run") for c in self.calls))
            self.status["bssid"] = B
            raise r.Skip("association changed")
        with patch.object(r, "sample", side_effect=switch):
            r.apply(self.status.copy(), self.ref)
        self.assertFalse(self.attempts())
        self.assertFalse(r.PENDING.exists())

    def test_rollback_lost_gateway(self):
        self.status["bssid"] = B
        r.put(r.PENDING, dict(old=A, target=B, profile=self.key, pid="123\n"))
        r.routes = lambda: self.status["bssid"] == A
        r.rollback()
        self.assertEqual(self.attempts(), [("roam", A)])
        self.assertFalse(r.PENDING.exists())

    def test_do_not_undo_new_user_choice(self):
        r.put(r.PENDING, dict(old=A, target=B, profile=self.key, pid="999\n"))
        with self.assertRaises(r.Skip):
            r.rollback()
        self.assertFalse(self.attempts())


if __name__ == "__main__":
    unittest.main()

#!/usr/bin/env python3
"""Pure host orchestration regression tests: never access a real service."""
import importlib.machinery
import importlib.util
import pathlib
import unittest
from unittest.mock import patch, Mock

ROOT = pathlib.Path(__file__).resolve().parents[1]
loader = importlib.machinery.SourceFileLoader("presentation_host", str(ROOT / "tools/auto-apps-presentation"))
spec = importlib.util.spec_from_loader(loader.name, loader)
host = importlib.util.module_from_spec(spec)
loader.exec_module(host)


class PresentationHostTests(unittest.TestCase):
    def test_bundled_scripts_same_commands(self):
        md = (ROOT / "docs/presentation/presentation.md").read_text()
        demo = (ROOT / "docs/presentation/presentation.demo").read_text()
        fences = md.split("```auto-apps-demo\n")[1:]
        embedded = [line for fence in fences for line in fence.split("```", 1)[0].splitlines() if line.startswith("at ")]
        plain = [line for line in demo.splitlines() if line.startswith("at ")]
        self.assertEqual(embedded, plain)
        dump = "\n".join(f"{round(float(t)*1000)} {action}" for _, t, action in map(str.split, plain))
        cues, tail = host.parse_dump("# auto-apps-controls: 4\n"+dump)
        self.assertEqual(len(cues), 122)
        self.assertIn("# auto-apps-controls: 4", demo)
        self.assertNotIn("VOLUME:", demo)
        self.assertNotIn("WAIT:VOLUME_", demo)
        self.assertEqual([k for _, k in cues if k.startswith("MEASURE:")], ["MEASURE:A", "MEASURE:B", "MEASURE:C"])
        self.assertEqual(tuple(k for _, k in tail), host.HOST_ACTIONS)
        self.assertEqual(len(tail), 5)

    def test_reject_bad_host_tail(self):
        for bad in ("0 WAIT:PARK\n1 HOST:STOP_QM", "0 HOST:ROOT", "0 WAIT:PARK\n0 HOST:SH",
                    "0 WAIT:PARK\n1 HOST:ROOT\n2 WAIT:PARK", "1 WAIT:PARK\n0 HOST:ROOT"):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                host.parse_dump(bad)

    def test_motion_latest_fresh_and_after_launch(self):
        old = [(10, "ENGINE: motion Slow 20 km/h, position=5 m")]
        self.assertIsNone(host.current_motion(old, 11, 12))
        self.assertIsNone(host.current_motion(old, 0, 14))
        self.assertEqual(host.current_motion(old, 9, 12), ("Slow", 20))
        self.assertEqual(host.current_motion(old + [(12, "ENGINE: motion Parking 0 km/h, position=5 m")], 9, 12.5), ("Parking", 0))

    def exercise(self, moving=True, exited=False):
        clock = [100.0]
        calls = []
        child = Mock()
        child.poll.return_value = None
        def sleep(s): clock[0] += s
        def command(args, **kw):
            calls.append(tuple(args))
            if args == ["systemctl", "stop", "qm.service"]:
                child.poll.return_value = 0
        def journal(limit=200):
            if ("systemctl", "stop", "qm.service") in calls:
                return [(clock[0], "ENGINE: drive lease expired; emergency braking"),
                        (clock[0], "ENGINE: motion Parking 0 km/h, position=12 m")]
            return [(clock[0], f"ENGINE: motion {'Slow 20' if moving else 'Parking 0'} km/h, position=5 m")]
        def launched(*a, **k):
            if exited:
                child.poll.return_value = 1
            return child
        def active(unit):
            return not (unit == "qm.service" and ("systemctl", "stop", "qm.service") in calls)
        tail = [(0, key) for key in host.HOST_ACTIONS]
        with patch.object(host.time, "monotonic", side_effect=lambda: clock[0]), patch.object(host.time, "sleep", side_effect=sleep), \
             patch.object(host, "command", side_effect=command), patch.object(host, "journal", side_effect=journal), \
             patch.object(host, "active", side_effect=active), patch.object(host.subprocess, "Popen", side_effect=launched), \
             patch.object(host.sys.stdin, "isatty", return_value=False):
            if moving and not exited:
                host.run_tail(tail)
                self.assertEqual(calls, [("podman", "ps"), ("qmc", "exec", "podman", "ps"), ("systemctl", "stop", "qm.service")])
            else:
                with self.assertRaises(RuntimeError):
                    host.run_tail(tail)
                self.assertNotIn(("systemctl", "stop", "qm.service"), calls)

    def test_fixed_host_actions(self):
        self.exercise()

    def test_no_stop_without_motion_or_live_client(self):
        self.exercise(moving=False)
        self.exercise(exited=True)


if __name__ == "__main__":
    unittest.main()

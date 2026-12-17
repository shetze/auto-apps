#!/usr/bin/env python3
"""Pure host orchestration regression tests: never access a real service."""
import json
import importlib.machinery
import importlib.util
import pathlib
import unittest
import tempfile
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
        self.assertEqual(len(cues), len(plain))
        self.assertEqual([k for _, k in cues if k.startswith("SYNC:")], ["SYNC:CONTROLLER_PIN", "SYNC:TUNING_PIN", "SYNC:CPU", "SYNC:MUTEX", "SYNC:PROFILES", "SYNC:DEPLOYMENT", "SYNC:ROOT_HANDOFF"])
        self.assertIn("# auto-apps-controls: 4", demo)
        self.assertNotIn("VOLUME:", demo)
        self.assertNotIn("WAIT:VOLUME_", demo)
        self.assertEqual([k for _, k in cues if k.startswith("MEASURE:")], ["MEASURE:0:30:A_Idle", "MEASURE:1:30:B_Weight31", "MEASURE:2:30:C_Isolated"])
        measurements = [i for i, (_, key) in enumerate(cues) if key.startswith("MEASURE:")]
        for i in measurements:
            self.assertEqual(cues[i-1], (cues[i][0]-350, "RESET"))
        self.assertEqual(tuple(k for _, k in tail), host.HOST_ACTIONS)
        self.assertEqual(len(tail), 5)

    def test_calibrated_chapters_and_evidence_tail(self):
        data = json.loads((ROOT / "docs/presentation/audio-chapters/cue-sheet.json").read_text())
        plain = (ROOT / "docs/presentation/presentation.demo").read_text().splitlines()
        cues = [(float(t), k) for _, t, k in map(str.split, (l for l in plain if l.startswith("at ")))]
        by_key = {k: t for t, k in cues}
        chapters = [c for c in data["chapters"] if c["nominal_start_seconds_from_D"] is not None]
        for left, right in zip(chapters, chapters[1:]):
            self.assertAlmostEqual(left["nominal_start_seconds_from_D"] + left["nominal_slot_seconds"], right["nominal_start_seconds_from_D"])
        for c in chapters:
            if c["chapter"] == "DRIVE":
                self.assertLessEqual(c["prepared_audio_duration_seconds"], c["nominal_slot_seconds"])
            else:
                self.assertEqual(c["prepared_audio_duration_seconds"], c["nominal_slot_seconds"])
            if c["chapter"] != "CLIENT_START":
                prefix = "HOST:" if c["chapter"] in ("ROOT", "QM", "DRIVE") else "SYNC:"
                self.assertEqual(c["nominal_start_seconds_from_D"], by_key[prefix + c["chapter"]])
        for action, sync in (("VIEW:CPU", "SYNC:CONTROLLER_PIN"), ("TUNE", "SYNC:TUNING_PIN")):
            i = next(i for i, (_, k) in enumerate(cues) if k == sync)
            self.assertEqual(cues[i-1][1], action)
            # The 2 s prompt and verification fit inside the preceding explanation.
            self.assertAlmostEqual(cues[i][0] - cues[i-1][0], 2.7)
        self.assertAlmostEqual(by_key["HOST:STOP_QM"], by_key["HOST:DRIVE"] + host.DRIVE_SECONDS)
        self.assertEqual(by_key["HOST:JOURNAL"], by_key["HOST:STOP_QM"] + 1)
        for t, action in cues:
            if action.startswith("MEASURE:"):
                _, cell, duration, _ = action.split(":")
                self.assertGreaterEqual(by_key["WAIT:MEASURE:"+cell] - t, int(duration))
        evidence = next(c for c in data["chapters"] if c["chapter"] == "EVIDENCE")
        self.assertIsNone(evidence["nominal_start_seconds_from_D"])

    def test_natural_speech_measurement_timing(self):
        directory = ROOT / "docs/presentation"
        cues = [(float(t), k) for _, t, k in map(str.split, (
            line for line in (directory / "presentation.demo").read_text().splitlines()
            if line.startswith("at ")))]
        for (start, action), (end, _) in zip(cues, cues[1:]):
            if action.startswith("HOLD:"):
                self.assertGreater(end - start, int(action.split(":")[1]))
        cpu = next(c for c in json.loads((directory / "audio-chapters/cue-sheet.json").read_text())["chapters"]
                   if c["chapter"] == "CPU")
        for i, words in enumerate(("Here’s our baseline", "Compare CPU share", "Compare all three")):
            start = next(t for t, key in cues if key.startswith(f"MEASURE:{i}:"))
            table = next(t for t, key in cues if key == "SLIDE:cpu-comparison:" +
                         ",".join(str(k) for k in range(i+1)))
            voice = cpu["nominal_start_seconds_from_D"] + next(
                p["offset_seconds_in_chapter"] for p in cpu["paragraphs"] if p["text"].startswith(words))
            self.assertGreaterEqual(table - start, 34)
            self.assertTrue(0 <= voice - table < 1)

    def test_automatic_audio_manifest_and_event_order(self):
        clips = host.audio_manifest()
        self.assertEqual(len(clips), 13)
        cues = [(round(float(t)*1000), k) for _, t, k in map(str.split,
                (l for l in (ROOT / "docs/presentation/presentation.demo").read_text().splitlines() if l.startswith("at ")))]
        host.check_audio_timeline(cues, clips)
        with self.assertRaises(ValueError):
            host.check_audio_timeline([(t+1000 if k=="SYNC:CPU" else t,k) for t,k in cues],clips)
        expected = list(host.CLIENT_CHAPTERS)
        emitted = []
        host.consume_chapter_events(expected[:], expected, emitted.append)
        self.assertEqual(emitted, list(host.CLIENT_CHAPTERS[:-1]))
        self.assertFalse(expected)
        with self.assertRaises(RuntimeError):
            host.consume_chapter_events(["CPU"], ["CLIENT_START"], emitted.append)
        with self.assertRaises(ValueError):
            host.event_path("../unsafe")
        self.assertEqual(host.event_path("a"*32,qm=True),"/tmp/auto-apps-presentation-"+"a"*32+".events")

    def test_main_automatic_is_default(self):
        with patch.object(host.subprocess,"run",return_value=Mock(returncode=42)) as run:
            self.assertEqual(host.run_main("presentation.md", [(895000,"HOST:ROOT")]),42)
            self.assertIn("--presentation-main-automatic",run.call_args.args[0])
            self.assertEqual(host.run_main("presentation.md", [(895000,"HOST:ROOT")],guided=True),42)
            self.assertIn("--presentation-main",run.call_args.args[0])

    def test_main_forwards_ordered_chapters_without_operator(self):
        child = Mock();child.poll.return_value=42
        follower = Mock();follower.read.return_value=list(host.CLIENT_CHAPTERS)
        audio = Mock()
        with patch.object(host,"EventReader",return_value=follower), patch.object(host.subprocess,"Popen",return_value=child) as run:
            self.assertEqual(host.run_main("presentation.md", [(895000,"HOST:ROOT")], audio=audio,run_id="a"*32),42)
            self.assertIn("--presentation-main-automatic",run.call_args.args[0])
            self.assertEqual([c.args[0] for c in audio.emit.call_args_list],list(host.CLIENT_CHAPTERS[:-1]))
            follower.close.assert_called_once()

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

    def test_recorded_shutdown_sequence(self):
        def entry(t, msg):
            return json.dumps({"__MONOTONIC_TIMESTAMP": str(t), "MESSAGE": msg})
        expiry = entry(1582097967, list((host.LEASE_EXPIRED + "\r\n").encode()))
        halt = entry(1582360931, "ENGINE: motion Halt 15 km/h, position=8263.88 m emergency")
        park = entry(1583376456, "ENGINE: motion Parking 0 km/h, position=8265.55 m emergency")
        with patch.object(host, "command", side_effect=[expiry+"\n"+halt, park]), \
             patch.object(host.time, "monotonic", return_value=1584), \
             patch.object(host.time, "sleep") as sleep:
            _, evidence = host.wait_for_fallback(1566, Mock(), 0)
            sleep.assert_called_once()
            self.assertEqual(evidence[0][1], host.LEASE_EXPIRED)
            self.assertIn("Parking 0", evidence[1][1])
        self.assertAlmostEqual(host.DRIVE_SECONDS-host.PREVIEW_SECONDS, 18)
        self.assertGreaterEqual(host.MIN_PREVIEW_SECONDS, 3)

    def test_ordered_fallback_evidence(self):
        expiry = host.LEASE_EXPIRED
        park = "ENGINE: motion Parking 0 km/h, position=5 m"
        slow = "ENGINE: motion Slow 20 km/h, position=5 m"
        self.assertIsNotNone(host.fallback_evidence([(11, expiry), (12, park)], 10, 13))
        for records in ([(9, expiry), (12, park)], [(11, park), (12, expiry)],
                        [(11, expiry), (12, park), (13, slow)], [(12, park)]):
            self.assertIsNone(host.fallback_evidence(records, 10, 13))
        self.assertIsNone(host.fallback_evidence([(11, expiry), (12, park)], 10, 16))

    def exercise(self, moving=True, exited=False, clean_stop=True, lease=True, guided=False, engine_restarted=False, standalone=False):
        clock = [100.0]
        calls = []
        child = Mock()
        child.poll.return_value = None
        launched_flag = [False]
        stop_time = [None]
        gates = []
        def sleep(s): clock[0] += s
        def command(args, **kw):
            calls.append(tuple(args))
            if args == ["systemctl", "stop", "qm.service"]:
                child.poll.return_value = 0
                stop_time[0] = clock[0]
        def journal(limit=200):
            if ("systemctl", "stop", "qm.service") in calls:
                records = [(clock[0], "ENGINE: motion Parking 0 km/h, position=12 m")]
                if lease:
                    records.insert(0, (stop_time[0], host.LEASE_EXPIRED))
                return records
            return [(clock[0], f"ENGINE: motion {'Slow 20' if moving and launched_flag[0] else 'Parking 0'} km/h, position=5 m")]
        def launched(*a, **k):
            launched_flag[0] = True
            if exited:
                child.poll.return_value = 1
            return child
        def disconnected():
            child.poll.return_value = None
            return 0
        child.start.side_effect = launched
        child.disconnected.side_effect = disconnected
        def active(unit):
            return not (unit == "qm.service" and ("systemctl", "stop", "qm.service") in calls)
        def gate(name, instructions):
            gates.append(name)
            clock[0] += 25  # operator/audio delays must not consume later slots
        tail = host.host_plan("fault" if standalone else "both")
        with patch.object(host.time, "monotonic", side_effect=lambda: clock[0]), patch.object(host.time, "sleep", side_effect=sleep), \
             patch.object(host, "qm_panes") as panes, \
             patch.object(host, "command", side_effect=command), patch.object(host, "journal", side_effect=journal), \
             patch.object(host, "active", side_effect=active), patch.object(host, "qm_cleanly_stopped", return_value=clean_stop), \
             patch.object(host, "engine_identity", side_effect=lambda: "b"*32 if engine_restarted and stop_time[0] is not None else "a"*32), \
             patch.object(host, "operator_gate", side_effect=gate), patch.object(host, "DrivePanes", return_value=child), \
             patch.object(host.sys.stdin, "isatty", return_value=False):
            if moving and not exited and clean_stop and lease and not engine_restarted:
                host.run_tail(tail, guided=guided)
                self.assertEqual(panes.call_count, 0 if standalone else 1)
                expected = [] if standalone else [("podman", "ps"), ("qmc", "exec", "podman", "ps")]
                self.assertEqual(calls, expected + [("systemctl", "stop", "qm.service")])
                self.assertEqual(child.close.call_count, 1)
                self.assertIn("FALLBACK VERIFIED",child.show.call_args.args[0])
                self.assertGreaterEqual(clock[0]-stop_time[0],host.RESULT_SECONDS)
                self.assertIn("systemctl stop qm.service",child.show.call_args_list[0].args[0])
                self.assertEqual(gates, ["ROOT", "QM", "DRIVE"] if guided else [])
                self.assertGreaterEqual(stop_time[0], 100 + host.MIN_MOVING_SECONDS)
            else:
                with self.assertRaises(RuntimeError):
                    host.run_tail(tail, guided=guided)
                if not moving or exited:
                    self.assertNotIn(("systemctl", "stop", "qm.service"), calls)
                self.assertNotIn("EVIDENCE", gates)
                child.close.assert_called_once()
                self.assertFalse(any("FALLBACK VERIFIED" in c.args[0] for c in child.show.call_args_list))

    def test_probe_identity_and_pid_reuse(self):
        with tempfile.TemporaryDirectory() as tmp:
            proc = pathlib.Path(tmp) / "123"
            proc.mkdir()
            (proc / "cmdline").write_bytes(b"/usr/bin/sleep\x0045\x00")
            (proc / "cgroup").write_text("0::/qm.slice/probe.service\n")
            self.assertTrue(host.proc_matches(proc, "probe.service"))
            self.assertFalse(host.proc_matches(proc, "other.service"))
            with patch.object(host.Path, "glob", return_value=[proc]), \
                 patch.object(host.os, "pidfd_open", create=True, return_value=42) as acquire, \
                 patch.object(host.os, "close") as close, \
                 patch.object(host.signal, "pidfd_send_signal", create=True) as send, \
                 patch.object(host.select, "select", return_value=([42], [], [])):
                host.signal_probe("probe.service", Mock())
                acquire.assert_called_once_with(123)
                send.assert_called_once_with(42, host.signal.SIGTERM)
                close.assert_called_once_with(42)
                send.reset_mock()
                acquire.side_effect = lambda pid: (proc / "cmdline").write_bytes(b"other")
                with self.assertRaises(RuntimeError):
                    host.signal_probe("probe.service", Mock())
                send.assert_not_called()

    def test_private_tmux_cleanup_and_early_detach(self):
        for early in (True, False):
            with tempfile.TemporaryDirectory() as tmp:
                viewer = Mock()
                if not early:
                    viewer.wait.side_effect = [host.subprocess.TimeoutExpired("tmux", 1)]*4 + [0]
                with patch.object(host.shutil, "get_terminal_size", return_value=(120, 36)), \
                     patch.object(host.tempfile, "TemporaryDirectory") as directory, \
                     patch.object(host.Path, "glob", return_value=[]), \
                     patch.object(host.subprocess, "Popen", return_value=viewer), \
                     patch.object(host.subprocess, "run") as run, \
                     patch.object(host, "command") as command, \
                     patch.object(host, "signal_probe") as terminate:
                    directory.return_value.__enter__.return_value = tmp
                    if early:
                        with self.assertRaises(RuntimeError):
                            host.qm_panes(host.time.monotonic()+52)
                        command.assert_not_called()
                        terminate.assert_not_called()
                    else:
                        host.qm_panes(host.time.monotonic()+52)
                        args = command.call_args.args[0]
                        self.assertEqual(args[:3], ["qmc", "exec", "systemd-run"])
                        self.assertEqual(args[-2:], ["/usr/bin/sleep", "45"])
                        self.assertIn("--unit="+terminate.call_args.args[0], args)
                    split = run.call_args_list[1].args[0]
                    self.assertNotIn("-p", split)
                    start = split.index("split-window")
                    self.assertEqual(split[start:start+5], ["split-window", "-d", "-v", "-l", "18"])
                    self.assertEqual(run.call_args.args[0][-1], "kill-server")
                    self.assertIn(tmp+"/socket", run.call_args.args[0])

    def test_standalone(self):
        self.exercise(standalone=True)
        self.exercise(standalone=True, exited=True)
        lines = (ROOT / "docs/presentation/presentation.demo").read_text().splitlines()
        cues = [(round(float(t)*1000), k) for _, t, k in
                (l.split() for l in lines if " HOST:" in l)]
        self.assertEqual(host.host_plan("both"), [(at-cues[0][0],key) for at,key in cues])
        self.assertEqual(host.host_plan("inspect"), host.host_plan("both")[:2])
        with patch.object(host, "qm_panes") as panes, patch.object(host,"wait_until"), \
             patch.object(host, "command") as command, patch.object(host, "DrivePanes") as drive:
            host.run_tail(host.host_plan("inspect"))
            panes.assert_called_once()
            drive.assert_not_called()
            self.assertEqual([c.args[0][-2:] for c in command.call_args_list], [["podman","ps"]]*2)

    def test_host_cli(self):
        import io
        for args in (["--fault"], [], ["--inspect","--fault"], ["--inspect","--allow-qm-stop"],
                     ["--fault","--allow-qm-stop","stray.demo"]):
            with patch.object(host.sys, "argv", ["tool","--host-only", *args]), \
                 patch.object(host.sys,"stderr",io.StringIO()), self.assertRaises(SystemExit) as exc:
                host.main()
            self.assertEqual(exc.exception.code, 2)
        for option in ([],["--inspect"],["--fault"]):
            with patch.object(host.sys,"argv",["tool","--host-only","--check",*option]), \
                 patch.object(host,"run_main") as client, patch.object(host,"run_tail") as tail:
                self.assertEqual(host.main(),0)
                client.assert_not_called()
                tail.assert_not_called()

    def test_drive_setup_and_cleanup(self):
        with tempfile.TemporaryDirectory() as d, patch.object(host, "DRIVE_TMP", d), \
             patch.object(host.shutil, "get_terminal_size", return_value=(120,36)), \
             patch.object(host,"active",return_value=True), patch.object(host,"journal",return_value=[]), \
             patch.object(host,"current_motion",return_value=("Parking",0)), \
             patch.object(host.subprocess,"Popen") as attach, patch.object(host.subprocess,"run") as run:
            panes = host.DrivePanes()
            panes.mux = Mock()
            try:
                panes.start()
                commands = [c.args for c in panes.mux.call_args_list]
                splits = [cmd for cmd in commands if cmd[0] == "split-window"]
                self.assertEqual(len(splits), 2)
                for split in splits:
                    self.assertNotIn("-p", split)
                    self.assertGreater(int(split[split.index("-l")+1]), 0)
                self.assertTrue(any("journalctl" in c and "engine.service" in c and "-f" in c for c in commands))
                self.assertEqual(commands[-1][-len(host.drive_command()):], tuple(host.drive_command()))
                self.assertFalse(any("systemctl" in c for c in commands))
                attach.assert_called_once()
                self.assertIn("active",panes.log.read_text())
            finally:
                panes.close()
            self.assertEqual(run.call_args.args[0][-1],"kill-server")
            self.assertFalse(panes.log.exists())

    def test_drive_pane_monitor(self):
        p = host.DrivePanes()
        p.viewer = Mock()
        p.viewer.poll.return_value = None
        p.mux = Mock(return_value="0 0 \n1 0 \n2 0")
        self.assertIsNone(p.poll())
        p.mux.return_value = "0 1 7\n1 0\n2 0"
        self.assertEqual(p.poll(),7)
        for data in ("0 0\n1 1 1\n2 0", "0 0\n2 0", "0 0\n1 0\n2 1 0"):
            p.mux.return_value = data
            with self.assertRaises(RuntimeError):
                p.poll()
        p.viewer.poll.return_value = 0
        with self.assertRaises(RuntimeError):
            p.poll()
        self.assertIn("TERM=tmux-256color",host.drive_command())

    def test_fixed_host_actions(self):
        self.exercise()

    def test_guided_root_gates(self):
        self.exercise(guided=True)

    def test_failed_stop_or_missing_expiry_is_not_success(self):
        self.exercise(clean_stop=False, guided=True)
        self.exercise(lease=False, guided=True)
        self.exercise(engine_restarted=True, guided=True)

    def test_no_stop_without_motion_or_live_client(self):
        self.exercise(moving=False)
        self.exercise(exited=True)


if __name__ == "__main__":
    unittest.main()

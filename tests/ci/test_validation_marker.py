#!/usr/bin/env python3
"""Verify the outer task's success-marker gate (without Jumpstarter)."""
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest
import yaml

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / 'scripts/ci/check-validation-marker.py'
spec = importlib.util.spec_from_file_location('marker', SCRIPT)
marker = importlib.util.module_from_spec(spec)
spec.loader.exec_module(marker)


class MarkerTest(unittest.TestCase):
    def test_exact_and_bracketed_paste_lines(self):
        for line in (b'AUTO_APPS_CI_VALIDATION_PASSED\n',
                     b'\x1b[?2004hAUTO_APPS_CI_VALIDATION_PASSED\r\n',
                     b'\x1b[?2004l\x1b[?2004hAUTO_APPS_CI_VALIDATION_PASSED\x1b[?2004l\r\n'):
            with self.subTest(line=line):
                self.assertTrue(marker.has_marker(b'guest output\n'+line, 'validation'))
    def test_echo_substrings_and_other_controls_rejected(self):
        for line in (b'echo AUTO_APPS_CI_VALIDATION_PASSED',
                     b'[root@auto-apps ~]# AUTO_APPS_CI_VALIDATION_PASSED',
                     b'AUTO_APPS_CI_VALIDATION_PASSED=1',
                     b'\x1b[31mAUTO_APPS_CI_VALIDATION_PASSED',
                     b'AUTO_APPS_CI_VALIDATION_PASSED failed',
                     b'AUTO_APPS_CI_RESULT_abcd=0', b'AUTO_APPS_CI_FLASHED'):
            with self.subTest(line=line):
                self.assertFalse(marker.has_marker(line+b'\n', 'validation'))
    def test_cli_exit_status(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)/'log'
            p.write_bytes(b'\x1b[?2004hAUTO_APPS_CI_FLASHED\r\n')
            self.assertEqual(subprocess.run(['python3',str(SCRIPT),'flash',str(p)],capture_output=True).returncode,0)
            self.assertNotEqual(subprocess.run(['python3',str(SCRIPT),'validation',str(p)],capture_output=True).returncode,0)
            p.unlink()
            self.assertNotEqual(subprocess.run(['python3',str(SCRIPT),'validation',str(p)],capture_output=True).returncode,0)
    def test_task_gate_preserves_transport_failure(self):
        task=yaml.safe_load((ROOT/'.tekton/tasks/auto-apps-validate.yaml').read_text())
        script=task['spec']['steps'][0]['script']
        # Execute the actual validation tail with a fake timeout/jmp transport.
        start=script.index('if timeout --kill-after=15 1100')
        tail=script[start:].replace('$(results.validated-revision.path)', 'result')
        with tempfile.TemporaryDirectory() as tmp:
            d=Path(tmp); (d/'.ci-artifacts').mkdir(); (d/'scripts/ci').mkdir(parents=True)
            (d/'scripts/ci/check-validation-marker.py').symlink_to(SCRIPT)
            env='REVISION=abc; CONSOLE_DRIVER=console; JMP_CLIENT_CONFIG=test; lease=test; set -euo pipefail\n'
            for rc, text, expect in [(0,'\\033[?2004hAUTO_APPS_CI_VALIDATION_PASSED',True),
                                      (1,'AUTO_APPS_CI_VALIDATION_PASSED',False),
                                      (0,'echo AUTO_APPS_CI_VALIDATION_PASSED',False)]:
                with self.subTest(rc=rc,text=text):
                    result=d/'result'; result.unlink(missing_ok=True)
                    mock=f"timeout() {{ cat >/dev/null; printf '{text}\\n'; return {rc}; }}\n"
                    p=subprocess.run(['bash','-c',env+mock+tail],cwd=d,capture_output=True,text=True)
                    self.assertEqual(p.returncode==0,expect,p.stderr)
                    self.assertEqual(result.exists(),expect)
                    if expect: self.assertEqual(result.read_text(),'abc')
                    if rc: self.assertIn('jmp/timeout=1, tee=0',p.stderr)


if __name__ == '__main__':
    unittest.main()

#!/usr/bin/env python3
"""Offline serial preflight and provenance regression tests.

Execute the generated shell commands in a temporary directory with a fake date
command. No real clock, guest, OpenShift cluster or Jumpstarter is modified.
Only the real serial adapter requires pexpect; these tests use the stdlib.
"""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('boot_test', ROOT / 'tests/ci/boot_test.py')
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)
REV = 'a' * 40
NOW = 1796831507
OLD = NOW - 12 * 86400
DATE = '''#!/bin/bash
set -eu
if [[ "$*" == '-u +%s' ]]; then
    [[ ${DATE_FAIL_READ:-0} == 0 ]] || exit 3
    cat "$CLOCK"
elif [[ $1 == -u && $2 == -s && $3 == @* ]]; then
    [[ ${DATE_FAIL_SET:-0} == 0 ]] || exit 4
    if [[ ${DATE_STALE:-0} == 0 ]]; then echo "${3#@}" > "$CLOCK"; fi
else
    exit 97
fi
'''


class ShellConsole:
    """Model command echo plus actual stdout, stderr and CRLF serial output."""
    def __init__(self, env):
        self.env = env
        self.commands = []
        self.output = ''
        self.echo_only = False

    def sendline(self, command):
        self.commands.append(command)
        self.output = command + '\r\n'
        if not self.echo_only:
            result = subprocess.run(['bash', '-c', command], env=self.env,
                                    capture_output=True, text=True, timeout=5)
            self.output += (result.stdout + result.stderr).replace('\n', '\r\n')

    def expect(self, pattern, timeout):
        self.match = re.search(pattern, self.output)
        if self.match is None:
            raise TimeoutError('no matching serial line')


class SerialPreflightTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        self.clock = self.base / 'clock'
        self.clock.write_text(str(OLD) + '\n')
        self.script = self.base / 'validate-target.sh'
        self.meta = self.base / 'metadata.json'
        self.script.write_text('#!/bin/bash\nname=$1\nprintf "%s\\n" "$name" > "$EXECUTED"\nexit "${VALIDATOR_RC:-0}"\n')
        self.meta.write_text(json.dumps({'revision': REV}, indent=2) + '\n')
        self.executed = self.base / 'executed'
        date = self.base / 'date'
        date.write_text(DATE)
        date.chmod(0o755)
        self.console = ShellConsole(dict(os.environ, PATH=f'{self.base}:{os.environ["PATH"]}',
                                         CLOCK=str(self.clock), EXECUTED=str(self.executed)))
        # The guest fixture paths stand in for the two installed files; the
        # expected hashes are derived independently from the workspace copy.
        patcher = patch.multiple(mod, VALIDATOR=str(self.script), METADATA=str(self.meta))
        patcher.start()
        self.addCleanup(patcher.stop)
        patcher = patch.object(mod.time, 'time', return_value=NOW)
        patcher.start()
        self.addCleanup(patcher.stop)
        self.workspace_script = self.base / 'workspace-script'
        self.workspace_metadata = self.base / 'workspace-metadata'
        self.workspace_script.write_bytes(self.script.read_bytes())
        self.workspace_metadata.write_bytes(self.meta.read_bytes())
        self.hashes = mod.expected_hashes(REV, self.workspace_script, self.workspace_metadata)

    def validate(self):
        with contextlib.redirect_stdout(io.StringIO()) as out:
            mod.validate_guest(self.console, REV, self.hashes, 660)
        return out.getvalue()

    def assert_not_executed(self):
        self.assertFalse(self.executed.exists())
        self.assertFalse(any(c.startswith('bash ') for c in self.console.commands))

    def test_stale_clock_corrected_and_both_hashes_verified_before_execution(self):
        log = self.validate()
        self.assertEqual(int(self.clock.read_text()), NOW)
        self.assertIn('offset=-1036800s', log)
        self.assertIn('offset=+0s', log)
        self.assertIn('guest validation script and build metadata hashes verified', log)
        self.assertEqual(self.executed.read_text().strip(), REV)
        commands = self.console.commands
        self.assertEqual(len(commands), 5)
        self.assertTrue(commands[0].startswith('ci_epoch=$(date'))
        self.assertTrue(commands[1].startswith("date -u -s '@"))
        self.assertTrue(commands[2].startswith('ci_epoch=$(date'))
        self.assertIn('sha256sum --check --strict', commands[3])
        self.assertTrue(commands[4].startswith('bash '))

    def test_future_clock_is_also_corrected(self):
        self.clock.write_text(str(NOW + 3600))
        self.validate()
        self.assertEqual(int(self.clock.read_text()), NOW)

    def test_clock_within_tolerance_is_not_stepped(self):
        self.clock.write_text(str(NOW - 2))
        self.validate()
        self.assertFalse(any(c.startswith('date -u -s') for c in self.console.commands))
        self.assertEqual(len(self.console.commands), 4)

    def test_clock_read_failure_blocks_validation(self):
        self.console.env['DATE_FAIL_READ'] = '1'
        with self.assertRaisesRegex(RuntimeError, 'clock read failed'):
            self.validate()
        self.assert_not_executed()

    def test_clock_set_failure_blocks_validation(self):
        self.console.env['DATE_FAIL_SET'] = '1'
        with self.assertRaisesRegex(RuntimeError, 'clock synchronization failed: 4'):
            self.validate()
        self.assert_not_executed()

    def test_successful_date_command_without_corrected_clock_is_rejected(self):
        self.console.env['DATE_STALE'] = '1'
        with self.assertRaisesRegex(RuntimeError, 'synchronization verification failed'):
            self.validate()
        self.assert_not_executed()

    def test_script_substitution_blocks_validation(self):
        self.script.write_bytes(self.script.read_bytes().replace(b'$name', b'auto-apps'))
        with self.assertRaisesRegex(RuntimeError, 'file integrity failed'):
            self.validate()
        self.assert_not_executed()

    def test_metadata_tampering_blocks_validation(self):
        self.meta.write_text(json.dumps({'revision': REV, 'unexpected': True}))
        with self.assertRaisesRegex(RuntimeError, 'file integrity failed'):
            self.validate()
        self.assert_not_executed()

    def test_missing_installed_file_blocks_validation(self):
        self.script.unlink()
        with self.assertRaisesRegex(RuntimeError, 'file integrity failed'):
            self.validate()
        self.assert_not_executed()

    def test_echo_alone_is_not_a_valid_result(self):
        self.console.echo_only = True
        with self.assertRaisesRegex(RuntimeError, 'no serial result received'):
            mod.remote_result(self.console, 'true', 'test phase', 1)
        with self.assertRaisesRegex(RuntimeError, 'clock read: no serial result received'):
            mod.guest_epoch(self.console)
        self.assert_not_executed()

    def test_guest_validation_failure_propagates(self):
        self.console.env['VALIDATOR_RC'] = '7'
        with self.assertRaisesRegex(RuntimeError, 'AutoSD target validation failed: 7'):
            self.validate()
        self.assertTrue(self.executed.exists())

    def test_expected_hashes_are_exact_workspace_bytes(self):
        self.assertEqual(self.hashes[str(self.script)], hashlib.sha256(self.workspace_script.read_bytes()).hexdigest())
        self.assertEqual(self.hashes[str(self.meta)], hashlib.sha256(self.workspace_metadata.read_bytes()).hexdigest())
        with self.assertRaisesRegex(ValueError, 'metadata revision mismatch'):
            mod.expected_hashes('b'*40, self.workspace_script, self.workspace_metadata)


class MetadataDiagnosticTests(unittest.TestCase):
    def test_missing_and_invalid_hashes_report_context_and_fail_closed(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            meta = base / 'metadata.json'
            target = base / 'file'
            target.write_bytes(b'payload')
            validator = ROOT / 'scripts/ci/validate-target.sh'
            for files, expected_rc, diagnostic in (
                ({}, 1, 'key files / ' + str(target)),
                ({str(target): 'not-a-digest'}, 1, 'invalid expected SHA256'),
                ({str(target): '0'*64}, 1, 'SHA256 mismatch'),
                ({str(target): hashlib.sha256(b'payload').hexdigest()}, 0, 'CI: verified'),
            ):
                with self.subTest(files=files):
                    meta.write_text(json.dumps({'files': files}))
                    result = subprocess.run(['bash', '-c', 'source "$1"; metadata=$2; check_hash "$3"',
                                             'test', str(validator), str(meta), str(target)],
                                            capture_output=True, text=True, timeout=5)
                    self.assertEqual(result.returncode, expected_rc, result.stderr)
                    self.assertIn(diagnostic, result.stdout + result.stderr)
                    self.assertNotIn('Traceback', result.stderr)

    def test_task_uses_workspace_expectations(self):
        task = (ROOT / '.tekton/tasks/auto-apps-validate.yaml').read_text()
        self.assertIn('--validation-script scripts/ci/validate-target.sh --metadata .ci-artifacts/metadata.json', task)
        self.assertIn('python3 tests/ci/test_boot_test.py', (ROOT / 'scripts/ci/build-rpm.sh').read_text())


if __name__ == '__main__':
    unittest.main()

#!/usr/bin/env python3
"""Exercise the actual SPEC shell bodies and guest checks with fake SELinux/RPM tools.

These tests do not require root, modify policy, or prove that AIB/RPM itself
runs the scriptlets correctly; the guest validation is the integration gate.
"""
import os
from pathlib import Path
import re
import subprocess
import shutil
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SPEC = (ROOT / 'auto-apps.spec.in').read_text()
VALIDATOR = (ROOT / 'scripts/ci/validate-target.sh').read_text()
MOCK = r'''#!/bin/sh
name=${0##*/}
printf '%s' "$name" >> "$COMMAND_LOG"
printf ' %s' "$@" >> "$COMMAND_LOG"
printf '\n' >> "$COMMAND_LOG"
case "$name" in
    semodule)
        case " $* " in
            *" -i "*)
                if [ "$CASE" = install-error ]; then echo 'unresolved vsomeip_t' >&2; exit 1; fi ;;
            *" -R "*) [ "$CASE" != reload-error ] || exit 1 ;;
            *" -r "*) [ "$CASE" != remove-error ] || exit 1 ;;
            *" -lfull "*)
                echo '200 vsomeip pp'
                case "$CASE" in
                    missing) : ;;
                    disabled) echo '200 auto-apps pp disabled' ;;
                    override) printf '200 auto-apps pp\n400 auto-apps pp\n' ;;
                    *) echo '200 auto-apps pp' ;;
                esac ;;
            *" -l "*)
                echo 'vsomeip'
                case "$CASE" in missing|disabled|inactive) : ;; *) echo 'auto-apps' ;; esac ;;
            *" -E "*)
                if [ "$CASE" = stale ]; then echo 'old rules' > auto-apps.cil; else echo 'current rules' > auto-apps.cil; fi ;;
        esac ;;
    pp) echo 'current rules' ;;
    selinuxenabled) [ "$LIVE" = 1 ] || exit 1 ;;
    restorecon) [ "$CASE" != relabel-error ] || exit 1 ;;
    rpm)
        case " $* " in
            *" --nosignature "*|*" --nodigest "*) echo 'unexpected signature bypass' >&2; exit 4 ;;
            *" -qa "*)
                echo 'bash-5.2.26-7.el10.aarch64'
                if [ "$CASE" = bad-header ]; then
                    printf 'error: rpmdbNextIterator: skipping h# 26\nHeader V4 RSA/SHA256 Signature: BAD\n' >&2
                fi
                [ "$CASE" != query-error ] || exit 1 ;;
            *" --whatprovides "*)
                [ "$CASE" != no-shell-provider ] || exit 1
                echo 'bash-5.2.26-7.el10.aarch64' ;;
            *" -V "*)
                if [ "$CASE" = dependency-error ]; then echo 'Unsatisfied dependencies: /bin/sh is needed'; fi
                [ "$CASE" != verify-error ] || exit 1 ;;
            *" -q "*) printf 'bash-5.2.26-7.el10.aarch64\nvsomeip3-selinux-3.5.11-6.el10_2.noarch\n' ;;
        esac ;;
esac
exit 0
'''


def scriptlet(name):
    # The SPEC uses only these two path macros in scriptlet bodies. Expand
    # them as on EL10 and replace absolute tools with isolated PATH mocks.
    body = re.search(r'^%' + name + r' selinux\n(.*?)(?=^%[a-z])', SPEC,
                     re.M | re.S).group(1)
    return (body.replace('%{_datadir}', '/usr/share')
                .replace('%{_bindir}', '/usr/bin')
                .replace('/usr/sbin/', ''))


class MockTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.log = self.root / 'commands.log'
        self.bin = self.root / 'bin'
        self.bin.mkdir()
        for command in ('semodule', 'selinuxenabled', 'restorecon', 'rpm', 'pp'):
            path = self.bin / command
            path.write_text(MOCK)
            path.chmod(0o755)
        # Only the absolute converter path is substituted for the guest test.
        self.validator = self.root / 'validate.sh'
        self.validator.write_text(VALIDATOR.replace('/usr/libexec/selinux/hll/pp', 'pp'))
        self.env = dict(os.environ, PATH=str(self.bin) + ':' + os.environ['PATH'], COMMAND_LOG=str(self.log))

    def run_script(self, code, *args, case='', live=False, shell='/bin/sh'):
        self.log.write_text('')
        result = subprocess.run([shell, '-c', code, 'script', *args],
                                cwd=self.root, env=dict(self.env, CASE=case, LIVE='1' if live else '0'),
                                text=True, capture_output=True)
        return result, self.log.read_text()

    def install(self, **kw):
        return self.run_script(scriptlet('posttrans'), '1', **kw)

    def remove(self, count='0', **kw):
        return self.run_script(scriptlet('preun'), count, **kw)

    def check(self, function, case=''):
        return self.run_script('source "$1"; ' + function, str(self.validator),
                               case=case, shell='/bin/bash')

    def test_requires_and_scriptlet_phase(self):
        self.assertRegex(SPEC, r'(?m)^Requires:\s+vsomeip3-selinux$')
        self.assertRegex(SPEC, r'(?m)^Requires:\s+selinux-policy-automotive$')
        self.assertIn('%posttrans selinux', SPEC)
        self.assertNotIn('%post selinux\n', SPEC)
        self.assertNotIn('|| :', scriptlet('posttrans'))
        self.assertNotIn('|| :', scriptlet('preun'))

    def test_demo_pin_packaging_preserves_local_overrides(self):
        # Execute the real install lines against a disposable installroot.
        lines = [line for line in SPEC.splitlines()
                 if line.startswith('install -m 0600 config/controller-password.hash ')
                 or line.startswith('install -d -m 0700 %{buildroot}%{_sysconfdir}/auto-apps')]
        self.assertEqual(len(lines), 2)
        body = '\n'.join(lines).replace('%{buildroot}', str(self.root / 'installroot')).replace('%{_sysconfdir}', '/etc')
        result = subprocess.run(['bash', '-ec', body], cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        target = self.root / 'installroot/etc/auto-apps/controller-password.hash'
        self.assertEqual(target.read_bytes(), (ROOT / 'config/controller-password.hash').read_bytes())
        self.assertEqual(target.stat().st_mode & 0o777, 0o600)
        self.assertEqual(target.parent.stat().st_mode & 0o777, 0o700)
        self.assertIn('%config(noreplace) %attr(0600,root,root) %{_sysconfdir}/auto-apps/controller-password.hash', SPEC)

    def test_offline_install_does_not_reload(self):
        result, calls = self.install()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('semodule -n -s automotive -X 200 -i /usr/share/selinux/packages/automotive/auto-apps.pp', calls)
        self.assertNotIn('semodule -s automotive -R', calls)
        self.assertNotIn('restorecon', calls)

    def test_live_install_reloads_after_store_commit(self):
        result, calls = self.install(live=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertLess(calls.index('semodule -n -s automotive -X 200 -i'), calls.index('semodule -s automotive -R'))
        self.assertIn('restorecon /usr/bin/engine-service', calls)

    def test_install_failure_is_not_swallowed(self):
        result, calls = self.install(case='install-error', live=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('failed to install module', result.stderr)
        self.assertNotIn('selinuxenabled', calls)

    def test_install_detects_missing_or_disabled_module(self):
        for case in ('missing', 'disabled', 'inactive'):
            with self.subTest(case=case):
                result, calls = self.install(case=case, live=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertNotIn('semodule -s automotive -R', calls)

    def test_reload_failure_is_not_swallowed(self):
        result, calls = self.install(case='reload-error', live=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('policy reload failed', result.stderr)
        self.assertNotIn('restorecon', calls)

    def test_relabel_failure_is_not_swallowed(self):
        result, _ = self.install(case='relabel-error', live=True)
        self.assertNotEqual(result.returncode, 0)

    def test_legacy_override_preserved(self):
        result, calls = self.install(case='override', live=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('higher-priority', result.stderr)
        self.assertNotIn(' -r ', calls)

    def test_upgrade_does_not_remove_module(self):
        result, calls = self.remove('1', live=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(calls, '')

    def test_final_erase_removes_only_packaged_priority(self):
        result, calls = self.remove(case='override', live=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('semodule -n -s automotive -X 200 -r auto-apps', calls)
        self.assertIn('semodule -s automotive -R', calls)
        self.assertNotIn('-X 400', calls)

    def test_final_erase_when_module_missing(self):
        result, calls = self.remove(case='missing')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn(' -r ', calls)

    def test_remove_error_is_not_swallowed(self):
        result, calls = self.remove(case='remove-error', live=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertNotIn('semodule -s automotive -R', calls)

    def test_valid_rpm_database(self):
        result, calls = self.check('verify_rpm_database')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('rpm -q --whatprovides /bin/sh', calls)
        self.assertIn('rpm -V --nofiles --noscripts bash auto-apps auto-apps-selinux vsomeip3-selinux', calls)

    def test_bad_rpm_header_with_success_exit(self):
        result, calls = self.check('verify_rpm_database', 'bad-header')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('Signature: BAD', result.stderr)
        self.assertNotIn('--nosignature', calls)
        self.assertNotIn('rpm -V', calls)

    def test_missing_dependency_or_query_failure(self):
        for case in ('no-shell-provider', 'dependency-error', 'query-error', 'verify-error'):
            with self.subTest(case=case):
                result, _ = self.check('verify_rpm_database', case)
                self.assertNotEqual(result.returncode, 0)

    def test_exact_stored_policy(self):
        result, calls = self.check('verify_selinux_module')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('semodule -s automotive -X 200 --cil -E auto-apps', calls)
        self.assertNotIn(' -i ', calls)

    def test_missing_disabled_overridden_or_stale_policy(self):
        for case in ('missing', 'disabled', 'inactive', 'override', 'stale'):
            with self.subTest(case=case):
                result, _ = self.check('verify_selinux_module', case)
                self.assertNotEqual(result.returncode, 0, case)


class MakefileTests(unittest.TestCase):
    def test_regenerates_source_and_spec_after_commit(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name in ('Makefile.rpm', 'auto-apps.spec.in'):
                shutil.copy2(ROOT / name, root / name)
            env = dict(os.environ, GIT_AUTHOR_NAME='CI', GIT_AUTHOR_EMAIL='ci@example.org',
                       GIT_COMMITTER_NAME='CI', GIT_COMMITTER_EMAIL='ci@example.org')
            def run(*cmd):
                return subprocess.run(cmd, cwd=root, env=env, check=True,
                                      text=True, capture_output=True)
            run('git', 'init', '-q')
            run('git', 'add', '.')
            run('git', 'commit', '-qm', 'initial')
            # No tag -> release = Git commit count. The second commit only
            # changes the payload, not the SPEC or Makefile timestamps.
            run('make', '-f', 'Makefile.rpm', 'auto-apps-0.9.tar.gz', 'auto-apps.spec')
            self.assertIn('Version:        0.9', (root / 'auto-apps.spec').read_text())
            self.assertIn('Release:        1%{?dist}', (root / 'auto-apps.spec').read_text())
            (root / 'payload.txt').write_text('new revision')
            run('git', 'add', 'payload.txt')
            run('git', 'commit', '-qm', 'update payload')
            run('make', '-f', 'Makefile.rpm', 'auto-apps-0.9.tar.gz', 'auto-apps.spec')
            self.assertIn('Release:        2%{?dist}', (root / 'auto-apps.spec').read_text())
            with tarfile.open(root / 'auto-apps-0.9.tar.gz') as archive:
                self.assertEqual(archive.extractfile('auto-apps-0.9/payload.txt').read(), b'new revision')


if __name__ == '__main__':
    unittest.main()

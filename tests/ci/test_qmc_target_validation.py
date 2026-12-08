#!/usr/bin/env python3
"""Exercise the guest qmc validation with local command fixtures (no QM needed)."""
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
VALIDATOR = ROOT / 'scripts/ci/validate-target.sh'
MOUNTS = [
    {'type': 'tmpfs', 'source': 'tmpfs', 'destination': '/run', 'options': ['rw']},
    {'type': 'bind', 'source': '/etc/qm', 'destination': '/etc', 'options': ['rbind', 'rprivate']},
] + [
    {'type': 'bind', 'source': path, 'destination': path,
     'options': ['rbind', 'rprivate', 'rw']}
    for path in ('/run/ipc', '/run/vsomeip', '/run/dlt')
]

QMC = r'''#!/bin/bash
set -eu
if [[ "$*" == 'inspect --oci --field /mounts' ]]; then
    cat "$QM_MOUNTS"
    exit "${QM_INSPECT_RC:-0}"
elif [[ "$*" == 'inspect --oci --field /linux/resources' ]]; then
    printf '%s\n' "$QM_RESOURCES"
elif [[ $1 == exec ]]; then
    shift
    if [[ ${QM_SOCKET_CASE:-} == wrong-inode && $1 == stat ]]; then
        echo '123:456'
    elif [[ ${QM_SOCKET_CASE:-} == missing ]]; then
        exit 1
    else
        exec "$@"
    fi
else
    echo "unexpected qmc invocation: $*" >&2
    exit 2
fi
'''

SYSTEMCTL = r'''#!/bin/bash
set -eu
[[ $1 == show && $2 == qm.service ]]
if [[ "$*" == *'--value' ]]; then
    case "$4" in
        MemoryMax) printf '%s\n' "$QM_LIMIT" ;;
        CPUWeight) printf '%s\n' "$QM_WEIGHT" ;;
        ControlGroup) printf '%s\n' "$QM_GROUP" ;;
        *) exit 2 ;;
    esac
else
    printf 'Slice=-.slice\nControlGroup=/qm.service\n'
fi
'''


class QmcTargetTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.bin = self.root / 'bin'
        self.bin.mkdir()
        for name, body in [('qmc', QMC), ('systemctl', SYSTEMCTL)]:
            file = self.bin / name
            file.write_text(body)
            file.chmod(0o755)
        # Feed deterministic memory/cgroup values to the real validation function.
        self.validator = self.root / 'validate.sh'
        self.validator.write_text(VALIDATOR.read_text()
                                  .replace('/proc/meminfo', str(self.root / 'meminfo'))
                                  .replace('/sys/fs/cgroup', str(self.root / 'cgroup')))
        (self.root / 'meminfo').write_text('MemTotal:       1000000 kB\n')
        cg = self.root / 'cgroup/qm.service'
        cg.mkdir(parents=True)
        self.memory_max = cg / 'memory.max'
        self.memory_max.write_text('409600000\n')
        self.mounts = self.root / 'mounts.json'
        self.mounts.write_text(json.dumps(MOUNTS))
        self.env = dict(os.environ, PATH=f'{self.bin}:{os.environ["PATH"]}',
                        QM_MOUNTS=str(self.mounts), QM_RESOURCES='{}',
                        QM_LIMIT='409600000', QM_WEIGHT='idle', QM_GROUP='/qm.service')

    def run_check(self, function, *args, **overrides):
        return subprocess.run(['bash', '-c', 'source "$1"; shift; "$@"', 'test',
                               str(self.validator), function, *map(str, args)],
                              env=dict(self.env, **overrides), text=True,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=10)

    def test_launcher_accepts_empty_legacy_directory(self):
        (self.root / 'etc/containers/systemd/qm.container.d').mkdir(parents=True)
        result = self.run_check('verify_qm_launcher', self.root)
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_launcher_rejects_legacy_files_in_all_layers(self):
        for prefix in ('etc', 'run', 'usr/lib', 'usr/share'):
            with self.subTest(prefix=prefix):
                file = self.root / prefix / 'containers/systemd/qm.container.d/10-old.conf'
                file.parent.mkdir(parents=True, exist_ok=True)
                file.symlink_to('/nonexistent/legacy.conf')
                result = self.run_check('verify_qm_launcher', self.root)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(str(file), result.stderr)
                file.unlink()
        file = self.root / 'etc/containers/systemd/qm.container'
        file.touch()
        self.assertNotEqual(self.run_check('verify_qm_launcher', self.root).returncode, 0)

    def test_oci_ipc_mounts(self):
        result = self.run_check('verify_qm_mounts')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotEqual(self.run_check('verify_qm_mounts', QM_INSPECT_RC='1').returncode, 0)

    def test_oci_mount_regressions(self):
        for name, mounts in (
            ('missing', MOUNTS[:-1]),
            ('duplicate', MOUNTS + [MOUNTS[-1]]),
            ('read-only', MOUNTS[:-1] + [dict(MOUNTS[-1], options=['ro', 'rbind'])]),
            ('wrong-source', MOUNTS[:-1] + [dict(MOUNTS[-1], source='/other')]),
            ('wrong-type', MOUNTS[:-1] + [dict(MOUNTS[-1], type='tmpfs')]),
            ('nonrecursive', MOUNTS[:-1] + [dict(MOUNTS[-1], options=['rw', 'bind'])]),
            ('private-qm', MOUNTS + [dict(MOUNTS[-1], source='/run/auto-apps-qm-agent', destination='/other')]),
            ('private-root', MOUNTS + [dict(MOUNTS[-1], destination='/run/ipc/auto-apps-controller')]),
            ('broad-run', MOUNTS + [dict(MOUNTS[-1], source='/run', destination='/other')]),
        ):
            with self.subTest(name=name):
                self.mounts.write_text(json.dumps(mounts))
                self.assertNotEqual(self.run_check('verify_qm_mounts').returncode, 0)

    def test_service_resource_contract(self):
        for weight in ('idle', '0'):
            result = self.run_check('verify_qm_resources', QM_WEIGHT=weight)
            self.assertEqual(result.returncode, 0, result.stderr)
        for changes in ({'QM_LIMIT': 'infinity'}, {'QM_LIMIT': '100000000'},
                        {'QM_WEIGHT': '100'}, {'QM_GROUP': '/'},
                        {'QM_RESOURCES': '{"memory":{"limit":1234}}'}):
            with self.subTest(changes=changes):
                self.assertNotEqual(self.run_check('verify_qm_resources', **changes).returncode, 0)
        self.memory_max.write_text('max\n')
        self.assertNotEqual(self.run_check('verify_qm_resources').returncode, 0)

    def test_shared_socket_identity(self):
        path = self.root / 'test.sock'
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as listener:
            listener.bind(str(path))
            self.assertEqual(self.run_check('verify_shared_qm_socket', path).returncode, 0)
            for case in ('wrong-inode', 'missing'):
                self.assertNotEqual(self.run_check('verify_shared_qm_socket', path,
                                                   QM_SOCKET_CASE=case).returncode, 0)
        path.unlink()
        self.assertNotEqual(self.run_check('verify_shared_qm_socket', path).returncode, 0)

    def test_target_uses_qmc_only_for_outer_qm(self):
        source = VALIDATOR.read_text()
        self.assertNotRegex(source, r'podman\s+(?:exec|inspect)\s+(?:-\S+\s+)*qm(?:\s|$)')
        self.assertIn('qmc exec systemctl is-active --quiet', source)
        self.assertIn('qmc exec podman exec "systemd-$name" rpm', source)
        self.assertIn('podman exec "systemd-$name" rpm', source)
        self.assertIn('qmc exec journalctl', source)
        self.assertIn('check_hash /usr/bin/controller-host-agent qmc exec', source)
        self.assertIn('python3 tests/ci/test_qmc_target_validation.py',
                      (ROOT / 'scripts/ci/build-rpm.sh').read_text())


if __name__ == '__main__':
    unittest.main()

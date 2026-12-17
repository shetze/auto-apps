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
    for path in ('/run/ipc', '/run/vsomeip', '/run/dlt', '/run/auto-apps-shared')
] + [{'type':'bind','source':'/run/auto-apps-config','destination':'/run/auto-apps-config',
      'options':['rbind','rprivate','ro']}]

QMC = r'''#!/bin/bash
set -eu
if [[ "$*" == 'inspect --oci --field /mounts' ]]; then
    cat "$QM_MOUNTS"
    exit "${QM_INSPECT_RC:-0}"
elif [[ "$*" == 'inspect --oci --field /linux/resources' ]]; then
    printf '%s\n' "$QM_RESOURCES"
elif [[ $1 == exec ]]; then
    shift
    if [[ $1 == /usr/bin/rpm ]]; then
        [[ $2 == -q && $3 == --qf && $5 == auto-apps ]] || exit 2
        case ${QM_RPM_CASE:-ok} in
            missing) echo 'executable file `/usr/bin/rpm` not found: No such file or directory' >&2; exit 127 ;;
            wrong) echo auto-apps-0.4-41.el10.aarch64 ;;
            warning) echo 'rpmdbNextIterator: skipping header' >&2; echo auto-apps-0.4-42.el10.aarch64 ;;
            ok) echo auto-apps-0.4-42.el10.aarch64 ;;
            *) exit 2 ;;
        esac
    elif [[ ${QM_SOCKET_CASE:-} == wrong-inode && $1 == stat ]]; then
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
            ('missing-shared-mutex', MOUNTS[:-2]+[MOUNTS[-1]]),
            ('duplicate', MOUNTS + [MOUNTS[-1]]),
            ('profile-writable', MOUNTS[:-1] + [dict(MOUNTS[-1], options=['rw', 'rbind'])]),
            ('ipc-read-only', MOUNTS[:-2] + [dict(MOUNTS[-2], options=['ro', 'rbind']), MOUNTS[-1]]),
            ('wrong-source', MOUNTS[:-1] + [dict(MOUNTS[-1], source='/other')]),
            ('wrong-type', MOUNTS[:-1] + [dict(MOUNTS[-1], type='tmpfs')]),
            ('nonrecursive', MOUNTS[:-1] + [dict(MOUNTS[-1], options=['rw', 'bind'])]),
            ('private-qm', MOUNTS + [dict(MOUNTS[-1], source='/run/auto-apps-qm-agent', destination='/other')]),
            ('private-root', MOUNTS + [dict(MOUNTS[-1], destination='/run/ipc/auto-apps-controller')]),
            ('broad-run', MOUNTS + [dict(MOUNTS[-1], source='/run', destination='/other')]),
            ('private-profile-store', MOUNTS + [dict(MOUNTS[-1], source='/etc/auto-apps', destination='/other')]),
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
        self.memory_max.write_text('358400000\n')
        result = self.run_check('verify_qm_resources', 35, 100, QM_LIMIT='358400000', QM_WEIGHT='100')
        self.assertEqual(result.returncode, 0, result.stderr)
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

    def test_native_qm_rpm_identity_required(self):
        args = ('verify_package_version', 'auto-apps-0.4-42.el10.aarch64', 'auto-apps', 'qmc', 'exec')
        result = self.run_check(*args)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('verified RPM auto-apps-0.4-42.el10.aarch64 (qmc exec)', result.stdout)
        for case in ('missing', 'wrong', 'warning'):
            with self.subTest(case=case):
                result = self.run_check(*args, QM_RPM_CASE=case)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('(qmc exec)', result.stderr)
                self.assertIn('RPM', result.stderr)

    def test_target_uses_qmc_only_for_outer_qm(self):
        source = VALIDATOR.read_text()
        self.assertNotRegex(source, r'podman\s+(?:exec|inspect)\s+(?:-\S+\s+)*qm(?:\s|$)')
        self.assertIn('qmc exec systemctl is-active --quiet', source)
        self.assertIn('verify_package_version "$app" auto-apps qmc exec podman exec "systemd-$name"', source)
        self.assertIn('verify_package_version "$app" auto-apps podman exec "systemd-$name"', source)
        self.assertIn('verify_package_version "$app" auto-apps qmc exec\n', source)
        self.assertIn('qmc exec journalctl', source)
        self.assertIn('check_hash /usr/bin/controller-host-agent qmc exec', source)
        self.assertIn('python3 tests/ci/test_qmc_target_validation.py',
                      (ROOT / 'scripts/ci/build-rpm.sh').read_text())


# Simulate the disposable-guest outage sequence and router listener checks.
# Test failures explicitly, not only the successful orchestration.
ROUTER_SYSTEMCTL = r'''#!/bin/bash
set -eu
case "$1" in
    is-enabled) printf '%s\n' "${MASK_STATE:-masked}"; exit 1 ;;
    is-active) [[ $2 == --quiet ]] ;;
    set-property)
        [[ $2 == --runtime && $3 == qm.service ]]
        printf '%s\n' "$*" >> "$ACTIONS"
        if [[ $4 == CPUWeight=idle && ${QM_RESTORE_FAIL:-0} == 1 ]]; then exit 1; fi
        printf '%s\n' "${4#CPUWeight=}" > "$WEIGHT_FILE" ;;
    stop|start)
        printf '%s\n' "$*" >> "$ACTIONS"
        if [[ $2 == qm.service ]]; then
            if [[ $1 == stop ]]; then
                echo "${QM_STOP_STATE:-inactive}" > "$QM_STATE"
                exit "${QM_STOP_RC:-0}"
            else
                [[ ${QM_START_FAIL:-0} != 1 ]] || exit 1
                echo active > "$QM_STATE"
            fi
        elif [[ $1 == start && ${CLIENT_CASE:-} == starts-qm ]]; then
            echo active > "$QM_STATE"
        elif [[ $1 == start && ${CLIENT_CASE:-} == start-failure ]]; then
            exit 1
        fi ;;
    show)
        case "$*" in
            *ActiveState*)
                if [[ $2 == qm.service && "$*" != *--value* ]]; then
                    state=$(cat "$QM_STATE")
                    printf 'ActiveState=%s\nControlGroup=/qm.service\n' "$state"
                    if [[ $state == failed ]]; then
                        printf 'Result=exit-code\nExecMainStatus=1\n'
                    else
                        printf 'Result=success\nExecMainStatus=0\n'
                    fi
                elif [[ $2 == qm.service ]]; then cat "$QM_STATE"; else echo "${ROUTER_STATE:-inactive}"; fi ;;
            *CPUWeight*) cat "$WEIGHT_FILE" ;;
            *NRestarts*) echo "${QM_RESTARTS:-0}" ;;
            *Result*) echo "${QM_RESULT:-success}" ;;
            *InvocationID*)
                case $2 in
                    engine.service) echo 11111111111111111111111111111111 ;;
                    sensors.service) echo 22222222222222222222222222222222 ;;
                    controller.service) echo 33333333333333333333333333333333 ;;
                    qm.service) echo 44444444444444444444444444444444 ;;
                    *) exit 2 ;;
                esac ;;
            *Requires*) echo "${CLIENT_DEPS:-systemd-tmpfiles-setup.service}" ;;
            *) exit 2 ;;
        esac ;;
    *) exit 2 ;;
esac
'''
ROUTER_PODMAN = r'''#!/bin/bash
set -eu
case "$1" in
    inspect)
        case "${@: -1}" in
            systemd-engine) pid=101 ;;
            systemd-sensors) pid=102 ;;
            systemd-controller) pid=103 ;;
            *) exit 2 ;;
        esac
        if [[ $3 == '{{.Id}}' ]]; then
            [[ ${CLIENT_CASE:-} != invalid-id ]] || { echo invalid; exit 0; }
            printf '%064d\n' "$pid"
        elif [[ ${CLIENT_CASE:-} == journal-restart && -f $AFTER_SLEEP.journal ]]; then
            echo 'true 300'
        elif [[ ${CLIENT_CASE:-} == restart && -f $AFTER_SLEEP ]]; then
            echo 'true 200'
        elif [[ ${CLIENT_CASE:-} == stopped ]]; then
            echo 'false 0'
        else
            echo "true $pid"
        fi ;;
    logs)
        case ${CLIENT_CASE:-} in
            missing-workload|empty-log|journal-error|invalid-id|journal-restart) exit 0 ;;
            partial-log) echo 'ENGINE: fixed CPU period=100'; exit 0 ;;
            partial-drive) echo 'ENGINE: Slow...'; exit 0 ;;
        esac
        [[ ${CLIENT_CASE:-} != log-read-failure ]] || exit 1
        # Model truncation by the old --tail=500 command exactly.
        {
            case "${@: -1}" in
                systemd-engine)
                    echo 'ENGINE: fixed CPU period=100'
                    if [[ ${CLIENT_CASE:-} != not-parked ]]; then
                        echo 'ENGINE: Parking (holding)...'
                    fi
                    if [[ ${CLIENT_CASE:-} == not-parked || ${CLIENT_CASE:-} == leaves-parking ]]; then
                        echo 'ENGINE: Reverse...'
                    fi ;;
                systemd-sensors) echo 'SENSORS: Simulated camera' ;;
                systemd-controller) echo 'CONTROLLER: local resource observation started' ;;
                *) exit 2 ;;
            esac
            for ((i=0;i<700;i++)); do echo 'local_client_endpoint: router absent, retrying'; done
        } | if [[ $2 == --tail=500 ]]; then tail -500; else cat; fi ;;
    *) exit 2 ;;
esac
'''
ROUTER_QMC = r'''#!/bin/bash
set -eu
[[ $1 == exec ]]
shift
if [[ $1 == podman ]]; then
    [[ $2 == exec && $3 == systemd-routingmanagerd ]]
    shift 3
    case "$*" in
        'cat /proc/1/cmdline') printf '%s\0' "${ROUTER_ARGV0:-/usr/bin/routingmanagerd}" ;;
        'cat /proc/net/unix')
            printf '%s\n' "0000: 00000002 00000000 ${LISTENER_FLAGS:-00010000} 0001 01 12345 /run/vsomeip/vsomeip-0" ;;
        'ls -l /proc/1/fd') echo "3 -> socket:[${ROUTER_FD:-12345}]" ;;
        stat*)
            # Reproduce the target SELinux AVC. The host must inspect procfs
            # instead of executing stat in the application's SELinux domain.
            echo 'stat: cannot statx: Permission denied' >&2
            exit 1 ;;
        *) exit 2 ;;
    esac
else
    if [[ $1 == /bin/true && ${QM_EXEC_FAIL:-0} == 1 ]]; then exit 1; fi
    exec "$@"
fi
'''


class QmRouterTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.bin = self.root / 'bin'
        self.bin.mkdir()
        self.actions = self.root / 'actions'
        self.actions.touch()
        self.qm_state = self.root / 'qm-state'
        self.qm_state.write_text('active\n')
        self.weight_file = self.root / 'weight'
        self.weight_file.write_text('idle\n')
        self.after_sleep = self.root / 'after-sleep'
        self.socket = self.root / 'vsomeip-0'
        self.validator = self.root / 'validate.sh'
        self.router_socket = self.root / 'proc/123/root' / str(self.socket).lstrip('/')
        self.router_socket.parent.mkdir(parents=True)
        self.cgroup = self.root / 'cgroup/qm.service'
        self.cgroup.mkdir(parents=True)
        (self.cgroup / 'memory.events').write_text('oom 1\noom_kill 1\n')
        self.validator.write_text(VALIDATOR.read_text()
                                  .replace('/sys/fs/cgroup', str(self.root / 'cgroup'))
                                  .replace('/run/vsomeip/vsomeip-0', str(self.socket))
                                  .replace('/proc/$pids/root', str(self.root / 'proc') + '/$pids/root'))
        commands = {
            'systemctl': ROUTER_SYSTEMCTL,
            'podman': ROUTER_PODMAN,
            'qmc': ROUTER_QMC.replace('/run/vsomeip/vsomeip-0', str(self.socket)),
            'sleep': '#!/bin/sh\ntouch "$AFTER_SLEEP"\n',
            'journalctl': r'''#!/bin/bash
set -eu
if [[ "$*" != *'_SYSTEMD_INVOCATION_ID='* ]]; then
    printf "journalctl %s\n" "$*"
    exit 0
fi
[[ "$1 $2 $3 $4 $5" == '-b --no-pager -q -o cat' ]]
[[ $8 == + ]]
case $6 in
    _SYSTEMD_UNIT=engine.service) pid=101 ;;
    _SYSTEMD_UNIT=sensors.service) pid=102 ;;
    _SYSTEMD_UNIT=controller.service) pid=103 ;;
    *) exit 2 ;;
esac
# A matching container ID also returns records when the invocation is wrong.
# Record both selectors so the test can check them independently.
[[ $9 == CONTAINER_ID_FULL=$(printf '%064d' "$pid") ]]
printf '%s %s\n' "$6" "$7" >> "$AFTER_SLEEP.selectors"
touch "$AFTER_SLEEP.journal"
case ${CLIENT_CASE:-} in
    journal-error) exit 1 ;;
    missing-workload) echo 'router absent, retrying'; exit 0 ;;
    empty-log|partial-log|partial-drive|journal-restart|invalid-id) ;;
    *) exit 0 ;;
esac
case $6 in
    _SYSTEMD_UNIT=engine.service)
        [[ $CLIENT_CASE == partial-log ]] || echo 'ENGINE: fixed CPU period=100'
        echo 'ENGINE: Parking (holding)...' ;;
    _SYSTEMD_UNIT=sensors.service) echo 'SENSORS: Simulated camera' ;;
    _SYSTEMD_UNIT=controller.service) echo 'CONTROLLER: local resource observation started' ;;
    *) exit 2 ;;
esac
''',
            'stat': '''#!/bin/bash
if [[ ${ROUTER_CASE:-} == host-stat-denied && ${@: -1} == */proc/123/root/* ]]; then
    echo 'stat: Permission denied' >&2
    exit 1
fi
exec /usr/bin/stat "$@"
''',
            'pgrep': '#!/bin/sh\n[ "$1" = -f ] || exit 2\n[ "$2" = \"^([^[:space:]]*/)?routingmanagerd([[:space:]]|$)\" ] || exit 2\nif [ -n "${ROUTER_PIDS:-}" ]; then printf "%s\\n" "$ROUTER_PIDS"; else exit 1; fi\n',
        }
        for name, body in commands.items():
            path = self.bin / name
            path.write_text(body)
            path.chmod(0o755)
        self.env = dict(os.environ, PATH=f'{self.bin}:{os.environ["PATH"]}',
                        ACTIONS=str(self.actions), QM_STATE=str(self.qm_state),
                        AFTER_SLEEP=str(self.after_sleep), WEIGHT_FILE=str(self.weight_file))

    def run_check(self, function, **overrides):
        return subprocess.run(['bash', '-c', 'source "$1"; declare -A ROOT_CLIENT_IDENTITIES=(); "$2"',
                               'test', str(self.validator), function],
                              env=dict(self.env, **overrides), capture_output=True,
                              text=True, timeout=10)

    def test_root_cold_start_before_qm(self):
        result = self.run_check('verify_root_startup_without_qm')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.actions.read_text().splitlines(), [
            'stop qm.service', 'stop engine.service sensors.service controller.service',
            'start engine.service sensors.service controller.service',
            'set-property --runtime qm.service CPUWeight=100', 'start qm.service',
            'set-property --runtime qm.service CPUWeight=idle'])
        self.assertEqual(self.weight_file.read_text().strip(), 'idle')
        self.assertEqual(result.stdout.count('started and remained running without QM'), 3)
        self.assertIn('Engine started held in Parking without QM', result.stdout)

    def test_empty_or_partial_podman_log_uses_current_journal(self):
        for case in ('empty-log', 'partial-log'):
            with self.subTest(case=case):
                self.qm_state.write_text("active\n")
                selectors = Path(str(self.after_sleep) + '.selectors')
                selectors.unlink(missing_ok=True)
                result = self.run_check('verify_root_startup_without_qm', CLIENT_CASE=case)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(selectors.read_text().splitlines(), [
                    f'_SYSTEMD_UNIT={name}.service _SYSTEMD_INVOCATION_ID={str(i)*32}'
                    for i, name in enumerate(('engine', 'sensors', 'controller'), 1)
                ])
                self.assertEqual(result.stdout.count('checking journal for invocation'), 3)
                self.assertIn('Engine started held in Parking without QM', result.stdout)

    def test_initial_boot_requires_first_successful_invocation(self):
        result = self.run_check('require_initial_qm')
        self.assertEqual(result.returncode, 0, result.stderr)
        for overrides in ({'QM_RESTARTS': '1'}, {'QM_RESULT': 'timeout'}):
            result = self.run_check('require_initial_qm', **overrides)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('initial boot failed', result.stderr)
        self.qm_state.write_text('deactivating\n')
        self.assertNotEqual(self.run_check('require_initial_qm').returncode, 0)
        self.assertEqual(self.actions.read_text(), '')

    def test_failed_qm_restart_restores_profile_and_fails(self):
        result = self.run_check('verify_root_startup_without_qm', QM_START_FAIL='1')
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(self.weight_file.read_text().strip(), 'idle')
        self.assertIn('QM restart failed', result.stdout)

    def test_failed_weight_restore_is_not_accepted(self):
        result = self.run_check('verify_root_startup_without_qm', QM_RESTORE_FAIL='1')
        self.assertNotEqual(result.returncode, 0)

    def test_qm_startup_failure_is_not_erased_by_stop(self):
        for state in ('failed', 'inactive', 'activating'):
            with self.subTest(state=state):
                self.qm_state.write_text(state + '\n')
                result = self.run_check('verify_root_startup_without_qm')
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(f'QM already {state} before controlled stop', result.stderr)
                self.assertIn('ActiveState=' + state, result.stdout)
                self.assertEqual(self.actions.read_text(), '')

    def test_qm_active_but_inaccessible_is_not_stopped(self):
        result = self.run_check('verify_root_startup_without_qm', QM_EXEC_FAIL='1')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('QM container inaccessible', result.stderr)
        self.assertEqual(self.actions.read_text(), '')

    def test_successful_stop_job_with_failed_unit_is_rejected(self):
        result = self.run_check('verify_root_startup_without_qm', QM_STOP_STATE='failed')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('immediately after controlled stop', result.stderr)
        self.assertIn('systemctl stop qm.service returned 0', result.stdout)
        self.assertIn('Result=exit-code', result.stdout)
        self.assertIn('ExecMainStatus=1', result.stdout)
        self.assertEqual(self.actions.read_text().splitlines(), ['stop qm.service'])
        self.assertIn('memory.events (before controlled stop)', result.stdout)
        self.assertIn('oom_kill 1', result.stdout)

    def test_stop_command_failure_is_logged_and_rejected(self):
        result = self.run_check('verify_root_startup_without_qm', QM_STOP_RC='42', QM_STOP_STATE='failed')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('controlled QM stop command failed', result.stderr)
        self.assertIn('systemctl stop qm.service returned 42', result.stdout)
        self.assertIn('QM state snapshot (after controlled stop)', result.stdout)
        self.assertEqual(self.actions.read_text().splitlines(), ['stop qm.service'])

    def test_qm_failure_journals_are_separate_from_root_reconnects(self):
        self.qm_state.write_text('failed\n')
        result = self.run_check('qm_failure_diagnostics')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('Result=exit-code', result.stdout)
        self.assertIn('journalctl -b --no-pager -o short-monotonic -n 120 -u qm.service', result.stdout)
        self.assertIn('journalctl -b -k --no-pager -o short-monotonic -n 80', result.stdout)
        self.assertNotIn('engine.service', result.stdout)

    def test_root_cold_start_rejects_lifecycle_regressions(self):
        for case in ('starts-qm', 'start-failure', 'restart', 'stopped', 'missing-workload', 'log-read-failure',
                     'not-parked', 'leaves-parking', 'journal-error', 'partial-drive', 'invalid-id',
                     'journal-restart'):
            with self.subTest(case=case):
                self.after_sleep.unlink(missing_ok=True)
                Path(str(self.after_sleep) + '.journal').unlink(missing_ok=True)
                self.actions.write_text('')
                self.qm_state.write_text('active\n')
                result = self.run_check('verify_root_startup_without_qm', CLIENT_CASE=case)
                self.assertNotEqual(result.returncode, 0)
                self.assertNotIn('start qm.service', self.actions.read_text())

    def test_root_masks_and_dependencies_required(self):
        for opts in ({'MASK_STATE': 'disabled'}, {'ROUTER_STATE': 'active'},
                     {'CLIENT_DEPS': 'qm.service'}, {'CLIENT_DEPS': 'routingmanagerd.socket'},
                     {'CLIENT_DEPS': 'routingmanagerd.service'}):
            with self.subTest(opts=opts):
                result = self.run_check('verify_root_startup_without_qm', **opts)
                self.assertNotEqual(result.returncode, 0)
                self.assertEqual(self.actions.read_text(), '')

    def test_absence_of_router_required(self):
        self.assertNotEqual(self.run_check('verify_root_startup_without_qm', ROUTER_PIDS='12').returncode, 0)
        self.qm_state.write_text('active\n')
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as listener:
            listener.bind(str(self.socket))
            result = self.run_check('verify_root_startup_without_qm')
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('stale routing socket', result.stderr)
            self.assertTrue(self.socket.is_socket())  # do not delete foreign paths

    def test_qm_listener_ownership_and_shared_inode(self):
        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as listener:
            listener.bind(str(self.socket))
            listener.listen()
            os.link(self.socket, self.router_socket)
            result = self.run_check('verify_qm_router_listener', ROUTER_PIDS='123')
            self.assertEqual(result.returncode, 0, result.stderr)
            for opts in ({'ROUTER_PIDS': '123\n124'}, {'ROUTER_ARGV0': 'other'},
                         {'LISTENER_FLAGS': '00000000'}, {'ROUTER_FD': '678'},
                         {'ROUTER_CASE': 'host-stat-denied'}):
                with self.subTest(opts=opts):
                    result = self.run_check('verify_qm_router_listener', **dict({'ROUTER_PIDS': '123'}, **opts))
                    self.assertNotEqual(result.returncode, 0)
            self.router_socket.unlink()
            result = self.run_check('verify_qm_router_listener', ROUTER_PIDS='123')
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('missing or inaccessible socket', result.stderr)
            self.router_socket.touch()
            result = self.run_check('verify_qm_router_listener', ROUTER_PIDS='123')
            self.assertNotEqual(result.returncode, 0)
            self.router_socket.unlink()
            # A different real socket is not sufficient even when the
            # listening FD check and Root/outer-QM inode comparison pass.
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as other:
                other.bind(str(self.router_socket))
                result = self.run_check('verify_qm_router_listener', ROUTER_PIDS='123')
                self.assertNotEqual(result.returncode, 0)
                self.assertIn('nested router socket differs', result.stderr)

if __name__ == '__main__':
    unittest.main()

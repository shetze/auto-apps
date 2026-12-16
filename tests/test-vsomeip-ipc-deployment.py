#!/usr/bin/env python3
"""Cross-check application IDs and AIB container/agent config deployment."""
import json
from pathlib import Path
import re
import unittest

try:
    import yaml
except ImportError:
    yaml = None

ROOT = Path(__file__).resolve().parents[1]
EXPECTED = {
    'routingmanagerd': 0x0101,
    'Multimedia': 0x1000,
    'Engine': 0x1001,
    'Multimedia client': 0x1002,
    'Sensors': 0x1003,
    'Controller': 0x1004,
    'Controller QM Agent': 0x1005,
}
PATH = '/usr/share/auto-apps/vsomeip-ipc.json'


class VsomeipIpcTests(unittest.TestCase):
    def test_static_ipc_configuration_has_all_unique_client_ids(self):
        cfg = json.loads((ROOT/'config/vsomeip-ipc.json').read_text())
        self.assertEqual(cfg['routing'], 'routingmanagerd')
        self.assertNotIn('unicast', cfg)
        self.assertNotIn('services', cfg)
        self.assertEqual(cfg['service-discovery'], {'enable': 'false'})
        self.assertEqual(len(cfg['applications']), len(EXPECTED))
        by_name = {entry['name']: int(entry['id'], 0)
                   for entry in cfg['applications']}
        self.assertEqual(by_name, EXPECTED)
        self.assertEqual(len(set(by_name.values())), len(EXPECTED))
        sources = {
            'engine-service.cpp': 'Engine',
            'mm-service.cpp': 'Multimedia',
            'mm-client.cpp': 'Multimedia client',
            'sensors-service.cpp': 'Sensors',
            'controller-service.cpp': 'Controller',
            'controller-qm-agent.cpp': 'Controller QM Agent',
        }
        for src, name in sources.items():
            self.assertIn(f'create_application("{name}")', (ROOT/src).read_text())

    @unittest.skipUnless(yaml, 'PyYAML unavailable; JSON/identity checks still run')
    def test_manifest_isolated_ipc_files_and_shared_socket(self):
        manifest = yaml.safe_load((ROOT/'auto-apps.aib.yml').read_text())
        root_files = {x['path']:x['text'] for x in manifest['content']['add_files']
                      if 'text' in x}
        qm_files = {x['path']:x['text'] for x in manifest['qm']['content']['add_files']
                    if 'text' in x}
        for path in ('/etc/containers/systemd/engine.container',
                     '/etc/containers/systemd/controller.container',
                     '/etc/containers/systemd/sensors.container'):
            self.assertIn('Environment=VSOMEIP_CONFIGURATION='+PATH,root_files[path])
            self.assertIn('Environment=SOCKET_PATH=/run/vsomeip/vsomeip-0',root_files[path])
            self.assertIn('Volume=/run/vsomeip/',root_files[path])
        multimedia = qm_files['/etc/containers/systemd/multimedia.container']
        client = qm_files["/etc/containers/systemd/multimedia-client.container"]
        self.assertEqual(client, (ROOT/"multimedia-client.container").read_text())
        self.assertIn("ContainerName=systemd-multimedia-client", client)
        self.assertIn("SecurityLabelType=qm_container_ipc_t", client)
        self.assertNotIn("auto-apps-shared", client)
        self.assertIn('Environment=VSOMEIP_CONFIGURATION='+PATH,multimedia)
        self.assertIn('Environment=SOCKET_PATH=/run/vsomeip/vsomeip-0',multimedia)
        self.assertIn('Volume=/run/vsomeip/',multimedia)
        # The SOME/IP endpoint MUST be a qm_container_ipc_t container;
        # only the narrow, non-SOME/IP helper may run native QM systemd.
        self.assertNotIn('/etc/systemd/system/auto-apps-qm-agent.service', qm_files)
        agent = qm_files['/etc/containers/systemd/controller-qm-agent.container']
        self.assertIn('SecurityLabelType=qm_container_ipc_t', agent)
        self.assertIn('Environment=VSOMEIP_CONFIGURATION='+PATH, agent)
        self.assertIn('Environment=SOCKET_PATH=/run/vsomeip/vsomeip-0',agent)
        self.assertIn('Volume=/run/auto-apps-qm-agent:/run/auto-apps-qm-agent:ro', agent)
        helper = qm_files['/etc/systemd/system/auto-apps-qm-resource-agent.service']
        self.assertIn('ExecStart=/usr/bin/controller-host-agent --qm', helper)
        self.assertIn('ExecStart=/usr/bin/controller-host-agent', helper)
        self.assertIn('Type=notify', helper)
        self.assertIn('NotifyAccess=main', helper)
        self.assertIn('Requires=auto-apps-qm-resource-agent.socket', helper)
        self.assertIn('After=auto-apps-qm-resource-agent.socket', helper)
        self.assertNotIn('RuntimeDirectory=', helper)
        self.assertNotIn('SecurityLabelType=qm_container_ipc_t', helper)
        self.assertNotIn('ReadWritePaths=/run/ipc/', helper)
        self.assertIn('Requires=routingmanagerd.service auto-apps-qm-resource-agent.service', agent)
        self.assertIn('After=routingmanagerd.service auto-apps-qm-resource-agent.service', agent)
        self.assertNotIn('Wants=auto-apps-qm-resource-agent.service', agent)
        self.assertNotIn('Volume=/run/ipc/auto-apps-qm-agent', agent)
        self.assertNotIn('/usr/lib/tmpfiles.d/auto-apps-qm-agent.conf', qm_files)
        # The helper and QM proxy share one fixed QM-local path.  Neither
        # component should recreate the old Root-shared ipc_var_run_t channel.
        ipc_header = (ROOT/'controller-host-ipc.hpp').read_text()
        helper_src = (ROOT/'controller-host-agent.cpp').read_text()
        self.assertIn('kQmSocket = "/run/auto-apps-qm-agent/qm.sock"', ipc_header)
        self.assertIn('kQmDirectory = "/run/auto-apps-qm-agent"', ipc_header)
        self.assertIn('controller_systemd_socket::acquire(', helper_src)
        self.assertIn('controller_systemd_notify::ready()', helper_src)
        self.assertNotIn('refusing to replace foreign path', helper_src)
        self.assertNotIn('"/run/ipc/auto-apps-qm-agent"', ipc_header)
        engine = root_files['/etc/containers/systemd/engine.container']
        controller = root_files['/etc/containers/systemd/controller.container']
        sensors = root_files['/etc/containers/systemd/sensors.container']
        for config in (engine, controller, sensors, multimedia, client):
            self.assertIn('Volume=/run/auto-apps-config:/run/auto-apps-config:ro', config)
            self.assertNotRegex(config, r'(?m)^Environment=(?:AUTO_APPS_|ENGINE_DEMO_|RADIO_DEMO_|SENSORS_)')
            self.assertNotIn('AllowedCPUs=', config)
        for config in (engine, multimedia):
            self.assertIn('Volume=/run/auto-apps-shared/mutex:/run/auto-apps-shared/mutex:rw', config)
        for config in (controller, sensors, agent):
            self.assertNotIn('Volume=/run/auto-apps-shared', config)
        self.assertNotIn('Environment=AUTO_APPS_', helper)
        # No Root-side IPC mount should be created for the QM-internal helper.
        self.assertNotIn('/usr/lib/tmpfiles.d/auto-apps-qm-agent.conf', root_files)
        self.assertNotIn('RuntimeDirectory=auto-apps-qm-agent',
                         root_files['/etc/systemd/system/auto-apps-controller-host-agent.service'])
        # Existing root/partition /etc/vsomeip.json must not be overwritten by
        # an IPC-only agent config. The agent preflight outputs to /run.
        self.assertIn('/etc/vsomeip.json',root_files)
        self.assertIn('/etc/vsomeip.json',qm_files)
        # Outer QM uses JSON mount operations; inner application Quadlets above
        # still use Volume=. Preserve the complete shared IPC mount contract.
        qm_config = json.loads(root_files['/etc/qmc.conf.d/50-volumes.conf'])
        mounts = qm_config['mounts']
        shared_paths = ('/run/ipc', '/run/vsomeip', '/run/dlt', '/run/auto-apps-shared')
        self.assertEqual(len(mounts), len(shared_paths) + 1)
        self.assertEqual([mount['destination'] for mount in mounts], list(shared_paths) + ['/run/auto-apps-config'])
        for path, mount in zip(shared_paths, mounts):
            with self.subTest(path=path):
                self.assertEqual(mount['source'], path)
                self.assertIn('rw', mount['options'])
                self.assertNotIn('ro', mount['options'])
                self.assertFalse(mount.get('remove', False))
                self.assertFalse(mount.get('optional', False))

        profile_mount = mounts[-1]
        self.assertEqual(profile_mount['source'], '/run/auto-apps-config')
        self.assertIn('ro', profile_mount['options'])
        self.assertNotIn('rw', profile_mount['options'])

    def test_default_demo_affinity(self):
        defaults = dict(line.split('=', 1) for line in (ROOT/'config/profiles/defaults').read_text().splitlines())
        self.assertEqual(defaults['engine.affinity'], defaults['multimedia.affinity'])
        self.assertEqual(defaults['engine.affinity'], '2')
        self.assertEqual(defaults['qm.affinity'], '0')
        self.assertEqual(defaults['version'], '3')
        self.assertEqual(defaults['controller.auto_load_enabled'], '0')
        self.assertEqual(defaults['engine.cpu_ms'], '80')
        self.assertEqual(defaults['engine.shared_mutex'], '0')
        self.assertEqual(defaults['multimedia.shared_mutex'], '0')
        for name in ('engine', 'multimedia'):
            self.assertTrue(0 <= int(defaults[name+'.cpu_ms']) <= int(defaults[name+'.period_ms']))
            self.assertTrue(1 <= int(defaults[name+'.deadline_ms']) <= int(defaults[name+'.period_ms']))

    def test_profile_packaging_and_ui_contract(self):
        cmake = (ROOT/'CMakeLists.txt').read_text()
        spec = (ROOT/'auto-apps.spec.in').read_text()
        self.assertIn('install(PROGRAMS radio', cmake)
        self.assertIn('%{_bindir}/radio', spec)
        self.assertIn('for profile in config/profiles/*', spec)
        self.assertIn('%files -f %{_builddir}/auto-apps-profile-files.list', spec)
        self.assertIn('qmc exec -i -t podman exec -i -t systemd-multimedia-client multimedia-client', (ROOT/'radio').read_text())
        self.assertTrue((ROOT/'radio').stat().st_mode & 0o111)
        ui = (ROOT/'mm-client.cpp').read_text()
        self.assertIn('if (controller_indicator_ != Indicator::Hidden)', ui)
        self.assertIn('Indicator::Unsaved ? PairError', ui)
        self.assertIn('Indicator::Tuning ? PairControllerTuning : PairGood', ui)
        self.assertIn('init_pair(PairControllerTuning, COLORS >= 16 ? 11 : COLOR_YELLOW', ui)
        self.assertIn('controller_gate.submit(auth_now, tuning_available)', ui)
        self.assertIn('s.reset_monitor_overruns(input_now)', ui)
        self.assertIn('line(15, "Overrun events"', ui)
        self.assertIn('draw_status(0, cols, s, video_window_)', ui)
        self.assertIn('s.emergency_reset_overruns()', ui)
        self.assertIn('input_status.label(journey)', ui)
        self.assertIn('input_status.observe(next_key,text_entry)', ui)
        self.assertIn('input_key_name(result,key),text_entry)', ui)
        self.assertIn('runner.status_label()', ui)
        # Normal radio startup must leave the runner empty. Named scripts
        # are loaded only after explicit CLI selection; --presentation-drive
        # may construct its own steps without loading a file. The runner's
        # empty/loaded behavior is exercised by drive-runner-test.
        startup = ui.split('int main(int argc, char **argv)', 1)[1].split(
            'if (!setup_vsomeip())', 1)[0]
        self.assertRegex(startup, r'std::string\s+demo_name\s*;')
        self.assertRegex(startup, r'demo_name\s*=\s*argv\[2\]')
        self.assertRegex(startup, r'std::vector<demo_runner::Step>\s+demo_steps\s*;')
        self.assertRegex(startup, r'else\s+if\s*\(\s*!demo_name\.empty\(\)\s*&&\s*!load_demo\(')
        self.assertRegex(startup, r'const bool demo_loaded\s*=\s*!demo_steps\.empty\(\)\s*;')
        self.assertIn('token(drive_label_, PairMuted, true)', ui)
        self.assertNotIn('DRIVE:WAIT', ui)
        self.assertNotIn('KEY_F(', ui)
        self.assertIn('key==KEY_LEFT||key==KEY_RIGHT', ui)
        self.assertIn("key==L'?'", ui)
        self.assertIn('profiles.begin_save()', ui)
        self.assertIn('profiles.begin_load(', ui)

    @unittest.skipUnless(yaml, 'PyYAML required for manifest validation')
    def test_outer_qm_configuration_and_startup_contract(self):
        manifest = yaml.safe_load((ROOT/'auto-apps.aib.yml').read_text())
        content = manifest['content']
        root_files = {item['path']: item for item in content['add_files']}
        dirs = {item['path'].rstrip('/') for item in content.get('make_dirs', [])}
        self.assertIn('/etc/qmc.conf.d', dirs)
        self.assertIn('/etc/systemd/system/qm.service.d', dirs)
        paths = set(root_files) | dirs | {item['link'] for item in content.get('add_symlinks', [])}
        for path in paths:
            with self.subTest(path=path):
                self.assertNotRegex(path, r'^/(etc|run|usr/lib|usr/share)/containers/systemd/qm\.container(?:$|\.d(?:/|$))')
        # Do not allow a second project-owned drop-in to override the mounts
        # or set an independent payload memory cap.
        qmc_paths = [path for path in root_files if re.fullmatch(
            r'/(?:etc|usr/share/qm)/qmc\.conf(?:\.d/[^/]+\.conf)?', path)]
        self.assertEqual(qmc_paths, ['/etc/qmc.conf.d/50-volumes.conf'])
        self.assertNotIn('memory-max', json.loads(root_files[qmc_paths[0]]['text']))
        ordering = root_files['/etc/systemd/system/qm.service.d/50-auto-apps-ipc.conf']['text']
        dependencies = {'systemd-tmpfiles-setup.service', 'dlt.socket', 'auto-apps-config.service'}
        self.assertIn('[Unit]', ordering)
        for key in ('Requires', 'After'):
            matches = re.findall(r'^' + key + r'=(.*)$', ordering, re.M)
            self.assertEqual(len(matches), 1)
            self.assertEqual(set(matches[0].split()), dependencies)
        self.assertNotIn('/etc/systemd/system/qm.service.d/60-auto-apps-resources.conf', root_files)
        self.assertIn('ExecStart=/usr/bin/auto-apps-profile-config stage', (ROOT/'config/auto-apps-config.service').read_text())
        self.assertIn('ExecStart=/usr/bin/auto-apps-profile-config init-shared-mutex', (ROOT/'config/auto-apps-config.service').read_text())
        self.assertIn('/run/auto-apps-shared', (ROOT/'auto-apps.fc').read_text())
        self.assertIn('auto_apps_mutex_t:file { getattr open read write map }', (ROOT/'auto-apps.te').read_text())
        self.assertNotIn('memory_limit', manifest['qm'])

    @unittest.skipUnless(yaml, 'PyYAML required for manifest validation')
    def test_single_qm_router_and_independent_root_clients(self):
        manifest = yaml.safe_load((ROOT/'auto-apps.aib.yml').read_text())
        root, qm = manifest['content'], manifest['qm']['content']
        root_files = {f['path']: f['text'] for f in root['add_files'] if 'text' in f}
        qm_files = {f['path']: f['text'] for f in qm['add_files'] if 'text' in f}
        masked = {'routingmanagerd.service', 'routingmanagerd.socket'}
        self.assertTrue(masked.issubset(root['systemd']['masked_services']))
        self.assertTrue(masked.isdisjoint(root['systemd']['enabled_services']))
        self.assertTrue(masked.isdisjoint(qm['systemd'].get('masked_services', [])))
        for path in root_files:
            self.assertNotRegex(path, r'/routingmanagerd\.(service|socket|container)(?:$|\.d/)')
        for symlink in root.get('add_symlinks', []):
            self.assertNotIn('routingmanagerd.', symlink['link'])
            self.assertNotIn('routingmanagerd.', symlink['target'])
        routers = [path for path, body in qm_files.items()
                   if re.search(r'^Exec=/usr/bin/routingmanagerd(?:\s|$)', body, re.M)]
        self.assertEqual(routers, ['/etc/containers/systemd/routingmanagerd.container'])
        router = qm_files[routers[0]]
        for required in ('Environment=VSOMEIP_CONFIGURATION='+PATH,
                         'Environment=SOCKET_PATH=/run/vsomeip/vsomeip-0',
                         'SecurityLabelType=qm_container_ipc_t', 'Network=none',
                         'Volume=/run/vsomeip/:/run/vsomeip/',
                         'Notify=false', 'WantedBy=multi-user.target', 'Restart=always'):
            self.assertIn(required, router.splitlines())
        for name in ('engine', 'sensors', 'controller'):
            with self.subTest(root_client=name):
                unit = root_files[f'/etc/containers/systemd/{name}.container']
                for line in unit.splitlines():
                    if line.startswith(('After=', 'Before=', 'Requires=', 'Wants=', 'Requisite=',
                                        'BindsTo=', 'PartOf=', 'Upholds=', 'ExecStartPre=',
                                        'ExecCondition=', 'ConditionPath', 'AssertPath')):
                        self.assertNotRegex(line, r'qm\.service|routingmanagerd\.(socket|service)|vsomeip-0')
                self.assertIn('Notify=false', unit.splitlines())
                self.assertIn('Restart=always', unit.splitlines())
                self.assertIn('RestartSec=3', unit.splitlines())
                self.assertIn('systemd-tmpfiles-setup.service', unit)
                self.assertNotRegex(unit, r'(?m)^Exec=/usr/bin/routingmanagerd')
        controller = root_files['/etc/containers/systemd/controller.container']
        self.assertIn('Requires=auto-apps-controller-host-agent.service systemd-tmpfiles-setup.service', controller)
        for name in ('sensors.container', 'multimedia.container'):
            standalone = (ROOT/name).read_text()
            self.assertNotRegex(standalone, r'(?m)^(?:Requires|Wants|After|BindsTo|PartOf)=.*(?:routingmanagerd\.(socket|service)|qm\.service)')

    def test_local_client_identity_guard(self):
        identity = (ROOT/'vsomeip-identity.hpp').read_text()
        self.assertIn('app->is_routing()', identity)
        self.assertIn('refusing to start a second routing manager', identity)

    def test_router_policy_does_not_expand_private_socket_access(self):
        policy = (ROOT/'auto-apps.te').read_text()
        for src, dst in (('ipc_t', 'qm_container_ipc_t'), ('qm_container_ipc_t', 'ipc_t')):
            self.assertIn(f'allow {src} {dst}:unix_stream_socket connectto;', policy)
        for parent in ('ipc_var_run_t', 'qm_file_t'):
            self.assertIn(f'type_transition qm_container_ipc_t {parent}:file vsomeip_var_run_t "vsomeip.lck";', policy)
        for match in re.findall(r'allow qm_container_ipc_t qm_file_t:file (.*?);', policy):
            self.assertNotIn('unlink', match.split())
        self.assertNotRegex(policy, r'allow qm_container_ipc_t ipc_var_run_t:file')
        self.assertNotRegex(policy, r'allow vsomeip_t ')

    def test_rpm_and_install_consistent(self):
        cmake = (ROOT/'CMakeLists.txt').read_text()
        rpm = (ROOT/'auto-apps.spec.in').read_text()
        self.assertIn('config/vsomeip-ipc.json',cmake)
        self.assertIn('%{_datadir}/auto-apps/vsomeip-ipc.json',rpm)
        self.assertIn('tests/test-vsomeip-ipc-deployment.py',cmake)
        self.assertIn('controller-host-agent', rpm)


if __name__ == '__main__':
    unittest.main()

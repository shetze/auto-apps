#!/usr/bin/env python3
"""Controller resource sockets must have exactly one owner: partition-local systemd.

This also prevents the legacy erroneous controller.socket and
Root auto-apps-controller-host-agent.socket pair from racing on wrong inodes.
"""
import json
from pathlib import Path, PurePosixPath
import unittest

try:
    import yaml
except ImportError:
    yaml = None

ROOT = Path(__file__).resolve().parents[1]
ROOT_SOCKET = '/run/ipc/auto-apps-controller/host.sock'
QM_SOCKET = '/run/auto-apps-qm-agent/qm.sock'


@unittest.skipUnless(yaml, 'PyYAML required for manifest validation')
class SocketDeploymentTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        manifest = yaml.safe_load((ROOT / 'auto-apps.aib.yml').read_text())
        cls.manifest = manifest
        cls.root = {item['path']: item['text'] for item in manifest['content']['add_files']
                    if 'text' in item}
        cls.qm = {item['path']: item['text'] for item in manifest['qm']['content']['add_files']
                  if 'text' in item}

    def check_socket(self, contents, socket_path, unit_name, fd_name):
        self.assertIn('ListenSequentialPacket=' + socket_path, contents)
        self.assertIn('Service=' + unit_name + '.service', contents)
        self.assertIn('Accept=no', contents)
        self.assertIn('SocketMode=0600', contents)
        self.assertIn('DirectoryMode=0700', contents)
        self.assertIn('SocketUser=root', contents)
        self.assertIn('SocketGroup=root', contents)
        self.assertIn('FileDescriptorName=' + fd_name, contents)
        self.assertIn('WantedBy=sockets.target', contents)
        self.assertNotIn('ListenStream=', contents)

    def test_root_socket_owns_only_root_path(self):
        self.assertNotIn('/usr/lib/systemd/system/controller.socket', self.root)
        self.assertNotIn('/etc/systemd/system/sockets.target.wants/controller.socket',
                         {item['link'] for item in self.manifest['content'].get('add_symlinks', [])})
        self.check_socket(self.root['/usr/lib/systemd/system/auto-apps-controller-host-agent.socket'],
                          ROOT_SOCKET, 'auto-apps-controller-host-agent', 'auto-apps-root-controller')
        helper = self.root['/etc/systemd/system/auto-apps-controller-host-agent.service']
        self.assertIn('Type=notify', helper)
        self.assertIn('Requires=auto-apps-controller-host-agent.socket', helper)
        self.assertIn('After=auto-apps-controller-host-agent.socket', helper)
        self.assertEqual([x for x in helper.splitlines() if x.startswith('ReadWritePaths=')], ['ReadWritePaths=/etc/auto-apps'])
        controller = self.root['/etc/containers/systemd/controller.container']
        self.assertIn('Requires=auto-apps-controller-host-agent.service', controller)
        self.assertIn('Volume=/run/ipc/auto-apps-controller:/run/ipc/auto-apps-controller:ro', controller)
        self.assertNotIn('Requires=controller.socket', controller)

    def test_qm_socket_is_qm_local(self):
        self.check_socket(self.qm['/usr/lib/systemd/system/auto-apps-qm-resource-agent.socket'],
                          QM_SOCKET, 'auto-apps-qm-resource-agent', 'auto-apps-qm-resource')
        helper = self.qm['/etc/systemd/system/auto-apps-qm-resource-agent.service']
        self.assertIn('Requires=auto-apps-qm-resource-agent.socket', helper)
        self.assertIn('After=auto-apps-qm-resource-agent.socket', helper)
        self.assertIn('Type=notify', helper)
        self.assertNotIn('RuntimeDirectory=', helper)
        self.assertNotIn('SecurityLabelType=', helper)
        self.assertIn('auto-apps-qm-resource-agent.socket',
                      self.manifest['qm']['content']['systemd']['enabled_services'])
        qm_controller = self.qm['/etc/containers/systemd/controller-qm-agent.container']
        self.assertIn('Volume=/run/auto-apps-qm-agent:/run/auto-apps-qm-agent:ro', qm_controller)
        self.assertIn('Requires=routingmanagerd.service auto-apps-qm-resource-agent.service',
                      qm_controller)
        root_tmpfiles = self.root['/usr/lib/tmpfiles.d/auto-apps-controller.conf']
        root_mounts = json.loads(self.root['/etc/qmc.conf.d/50-volumes.conf'])['mounts']
        self.assertNotIn('auto-apps-qm-agent', root_tmpfiles)
        # No explicit private resource-socket mount in either direction. The
        # broad shared /run/ipc mount still exposes the Root socket's pathname;
        # access to that socket is governed by DAC/SELinux, not invisibility.
        for mount in root_mounts:
            for key in ('source', 'destination'):
                with self.subTest(mount=mount, key=key):
                    parts = PurePosixPath(mount[key]).parts
                    self.assertNotIn('auto-apps-qm-agent', parts)
                    self.assertNotIn('auto-apps-controller', parts)
                    self.assertNotIn(mount[key].rstrip('/'), ('', '/run'))
        self.assertNotIn('/usr/lib/systemd/system/auto-apps-qm-resource-agent.socket', self.root)

    def test_helper_accepts_only_inherited_socket_and_does_not_unlink(self):
        source = (ROOT / 'controller-host-agent.cpp').read_text()
        helper = (ROOT / 'controller-systemd-socket.hpp').read_text()
        self.assertIn('controller_systemd_socket::acquire(', source)
        self.assertNotIn('unlink(socket_path)', source)
        self.assertNotIn('bind(fd,', source)
        self.assertIn('LISTEN_FDS', helper)
        self.assertIn('LISTEN_PID', helper)
        self.assertIn('SOCK_SEQPACKET', helper)
        self.assertIn('SO_ACCEPTCONN', helper)
        self.assertIn('getsockname(', helper)


if __name__ == '__main__':
    unittest.main()

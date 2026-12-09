#!/usr/bin/env python3
"""Local tests for the CI-only manifest transformation."""
import copy
import importlib.util
from pathlib import Path
import unittest
import yaml
ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('render_manifest', ROOT / 'scripts/ci/render-manifest.py')
mod = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mod)

class ManifestTests(unittest.TestCase):
    def setUp(self):
        self.source = yaml.safe_load((ROOT / 'auto-apps.aib.yml').read_text())
        self.meta = {'revision': 'a'*40, 'packages': {'auto-apps':'auto-apps-0.4-13.el10.aarch64','auto-apps-selinux':'auto-apps-selinux-0.4-13.el10.noarch'}}
    def test_isolated_artifacts(self):
        out = mod.render(copy.deepcopy(self.source), self.meta, 'registry.example/ci/app:run-123', 'echo test\n')
        for content in [out['content'], out['qm']['content']]:
            self.assertEqual(content['rpms'].count(self.meta['packages']['auto-apps']),1)
            self.assertNotIn('auto-apps', content['rpms'])
            self.assertEqual([r for r in content['repos'] if r['id']=='local'], [{'id':'local','baseurl':'file:///workspace/export/','priority':5}])
            self.assertEqual([i for i in content['container_images'] if i['name']=='localhost/auto-apps'], [{'source':'registry.example/ci/app','tag':'run-123','name':'localhost/auto-apps'}])
        self.assertIn(self.meta['packages']['auto-apps-selinux'],out['content']['rpms'])
        self.assertEqual(out['image']['selinux_mode'],'enforcing')
        self.assertIn('auto-apps',self.source['content']['rpms'])
    def test_qmc_configuration_survives_rendering(self):
        out = mod.render(copy.deepcopy(self.source), self.meta, 'registry.example/ci/app:run-123', 'echo test\n')
        for path in ('/etc/qmc.conf.d/50-volumes.conf',
                     '/etc/systemd/system/qm.service.d/50-auto-apps-ipc.conf',
                     '/etc/systemd/system/qm.service.d/60-auto-apps-resources.conf'):
            with self.subTest(path=path):
                original = [f for f in self.source['content']['add_files'] if f['path'] == path]
                self.assertEqual(len(original), 1)
                self.assertEqual([f for f in out['content']['add_files'] if f['path'] == path], original)
        self.assertNotIn('memory_limit', out['qm'])
        self.assertEqual(set(out['content']['systemd']['masked_services']),
                         {'routingmanagerd.service', 'routingmanagerd.socket'})
        self.assertNotIn('masked_services', out['qm']['content']['systemd'])
        self.assertEqual(out['qm']['content']['add_files'], self.source['qm']['content']['add_files'])

    def test_latest_rejected(self):
        with self.assertRaises(ValueError):
            mod.render(copy.deepcopy(self.source),self.meta,'registry.example/app:latest','')
    def test_permissive_rejected(self):
        self.source['image']['selinux_mode']='permissive'
        with self.assertRaises(ValueError):
            mod.render(self.source,self.meta,'registry.example/app:run-123','')
    def test_digest(self):
        out=mod.render(copy.deepcopy(self.source),self.meta,'registry.example/app:tag@sha256:'+'1'*64,'')
        image=next(i for i in out['content']['container_images'] if i['name']=='localhost/auto-apps')
        self.assertEqual(image['digest'],'sha256:'+'1'*64)

if __name__ == '__main__': unittest.main()

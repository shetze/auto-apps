#!/usr/bin/env python3
"""Local tests for the CI-only manifest transformation."""
import copy
import importlib.util
import json
import tempfile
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
        out = mod.render(copy.deepcopy(self.source), self.meta, 'registry.example/ci/app:run-123')
        for content in [out['content'], out['qm']['content']]:
            self.assertEqual(content['rpms'].count(self.meta['packages']['auto-apps']),1)
            self.assertNotIn('auto-apps', content['rpms'])
            self.assertEqual([r for r in content['repos'] if r['id']=='local'], [{'id':'local','baseurl':'file:///workspace/export/','priority':5}])
            self.assertEqual([i for i in content['container_images'] if i['name']=='localhost/auto-apps'], [{'source':'registry.example/ci/app','tag':'run-123','name':'localhost/auto-apps'}])
        self.assertIn(self.meta['packages']['auto-apps-selinux'],out['content']['rpms'])
        self.assertEqual(out['image']['selinux_mode'],'enforcing')
        self.assertIn('auto-apps',self.source['content']['rpms'])
    def test_native_qm_rpm_query_tool_is_installed(self):
        # qmc exec rpm queries the outer QM rootfs, not the Podman image.
        self.assertIn('rpm', self.source['qm']['content']['rpms'])
        out = mod.render(copy.deepcopy(self.source), self.meta, 'registry.example/ci/app:run-123')
        self.assertEqual(out['qm']['content']['rpms'].count('rpm'), 1)

    def test_qmc_configuration_survives_rendering(self):
        out = mod.render(copy.deepcopy(self.source), self.meta, 'registry.example/ci/app:run-123')
        for path in ('/etc/qmc.conf.d/50-volumes.conf',
                     '/etc/systemd/system/qm.service.d/50-auto-apps-ipc.conf'):
            with self.subTest(path=path):
                original = [f for f in self.source['content']['add_files'] if f['path'] == path]
                self.assertEqual(len(original), 1)
                self.assertEqual([f for f in out['content']['add_files'] if f['path'] == path], original)
        self.assertNotIn('memory_limit', out['qm'])
        self.assertEqual(set(out['content']['systemd']['masked_services']),
                         {'routingmanagerd.service', 'routingmanagerd.socket'})
        self.assertNotIn('masked_services', out['qm']['content']['systemd'])
        self.assertEqual(out['qm']['content']['add_files'], self.source['qm']['content']['add_files'])

    def test_qm_lifecycle_budget_does_not_replace_runtime_profile(self):
        cfg = next(f['text'] for f in self.source['content']['add_files']
                   if f['path'] == '/etc/systemd/system/qm.service.d/50-auto-apps-ipc.conf')
        self.assertIn('StartupCPUWeight=100', cfg)
        self.assertIn('TimeoutStartSec=180s', cfg)
        self.assertIn('TimeoutStopSec=60s', cfg)
        self.assertNotRegex(cfg, r'(?m)^CPUWeight=')
        self.assertIn('qm.cpu_weight=0', (ROOT / 'config/profiles/defaults').read_text())

    def test_ci_files_are_opaque_relative_references(self):
        # Reproduce the exact AIB variable collision, plus other shell syntax
        # and CRLF bytes that must never be transformed by the renderer.
        script_bytes = b'#!/bin/bash\r\nfor name in engine; do echo "$name ${name} $$"; done\r\n'
        metadata_bytes = json.dumps(self.meta, indent=4).encode() + b'\n'
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            script = base / 'original.sh'
            metadata = base / 'original.json'
            output = base / 'artifacts' / 'auto-apps-ci.aib.yml'
            script.write_bytes(script_bytes)
            metadata.write_bytes(metadata_bytes)
            mod.write_bundle(ROOT / 'auto-apps.aib.yml', metadata,
                             'registry.example/ci/app:run-123', output, script)
            files = yaml.safe_load(output.read_text())['content']['add_files']
            for path, ref, expected in (
                ('/etc/auto-apps-ci-build.json', './metadata.json', metadata_bytes),
                ('/usr/libexec/auto-apps-ci-validate.sh', './validate-target.sh', script_bytes),
            ):
                self.assertEqual([f for f in files if f['path'] == path],
                                 [{'path': path, 'source_path': ref}])
                self.assertEqual((output.parent / ref).read_bytes(), expected)
            self.assertNotIn('for name in engine', output.read_text())
            self.assertEqual(script.read_bytes(), script_bytes)
            self.assertEqual(metadata.read_bytes(), metadata_bytes)

    def test_real_pipeline_bundle_preserves_original_metadata_and_script(self):
        with tempfile.TemporaryDirectory() as tmp:
            artifacts = Path(tmp)
            metadata = artifacts / 'metadata.json'
            original = json.dumps(self.meta, indent=2).encode() + b'\n'
            metadata.write_bytes(original)
            script = ROOT / 'scripts/ci/validate-target.sh'
            mod.write_bundle(ROOT / 'auto-apps.aib.yml', metadata,
                             'registry.example/ci/app:run-123',
                             artifacts / 'auto-apps-ci.aib.yml', script)
            self.assertEqual(metadata.read_bytes(), original)
            self.assertEqual((artifacts / 'validate-target.sh').read_bytes(), script.read_bytes())

    def test_duplicate_ci_file_destination_rejected(self):
        self.source['content']['add_files'].append(
            {'path': '/usr/libexec/auto-apps-ci-validate.sh', 'text': 'stale'})
        with self.assertRaisesRegex(ValueError, 'Duplicate CI file destination'):
            mod.render(self.source, self.meta, 'registry.example/ci/app:run-123')

    def test_latest_rejected(self):
        with self.assertRaises(ValueError):
            mod.render(copy.deepcopy(self.source),self.meta,'registry.example/app:latest')
    def test_permissive_rejected(self):
        self.source['image']['selinux_mode']='permissive'
        with self.assertRaises(ValueError):
            mod.render(self.source,self.meta,'registry.example/app:run-123')
    def test_digest(self):
        out=mod.render(copy.deepcopy(self.source),self.meta,'registry.example/app:tag@sha256:'+'1'*64)
        image=next(i for i in out['content']['container_images'] if i['name']=='localhost/auto-apps')
        self.assertEqual(image['digest'],'sha256:'+'1'*64)

if __name__ == '__main__': unittest.main()

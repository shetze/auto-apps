#!/usr/bin/env python3
"""Offline regression tests for direct Buildah task wiring and artifact handoff.

The tests exercise the actual shell scripts with simulated Buildah/CAIB and
kernel identity, not a container runtime or OpenShift admission controller.
"""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
import yaml

ROOT = Path(__file__).resolve().parents[2]
REGISTRY = 'image-registry.openshift-image-registry.svc:5000'
NS = 'buildspace-example-auto-apps'
DIGEST = 'sha256:' + 'a' * 64
REPO = f'{REGISTRY}/{NS}/auto-apps'


def load(name):
    return yaml.safe_load((ROOT / name).read_text())


class PipelineContract(unittest.TestCase):
    def setUp(self):
        self.pipeline = load('.tekton/pr-build-validate.yaml')
        self.spec = self.pipeline['spec']
        self.tasks = {t['name']: t for t in self.spec['pipelineSpec']['tasks']}
        self.builder = load('.tekton/tasks/auto-apps-build-container.yaml')
        self.aib = load('.tekton/tasks/auto-apps-build-images.yaml')

    def test_all_local_task_contracts(self):
        annotations = self.pipeline['metadata']['annotations']
        paths = [v for k, v in annotations.items() if k == 'pipelinesascode.tekton.dev/task' or k.startswith('pipelinesascode.tekton.dev/task-')]
        local = {}
        for path in paths:
            self.assertTrue(path.startswith('.tekton/tasks/'))
            definition = load(path)
            self.assertEqual(definition['kind'], 'Task')
            local[definition['metadata']['name']] = definition['spec']
        tasks = list(self.tasks.values()) + self.spec['pipelineSpec']['finally']
        self.assertEqual(len(local), 7)
        self.assertEqual(set(local), {t['taskRef']['name'] for t in tasks})
        for task in tasks:
            spec = local[task['taskRef']['name']]
            self.assertEqual({p['name'] for p in task.get('params', [])}, {p['name'] for p in spec.get('params', [])}, task['name'])
            self.assertEqual({w['name'] for w in task.get('workspaces', [])}, {w['name'] for w in spec.get('workspaces', [])}, task['name'])

    def test_dedicated_nonprivileged_builder(self):
        self.assertEqual(self.spec['taskRunTemplate']['serviceAccountName'], 'pipeline')
        override, = self.spec['taskRunSpecs']
        self.assertEqual(override['pipelineTaskName'], 'build-container')
        self.assertEqual(override['serviceAccountName'], 'auto-apps-container-builder')
        self.assertIs(override['podTemplate']['hostUsers'], False)
        self.assertEqual(
            override['podTemplate']['nodeSelector']['kubernetes.io/arch'],
            'arm64',
        )
        for annotations in (
            override.get('metadata', {}).get('annotations', {}),
            self.builder['metadata'].get('annotations', {}),
        ):
            self.assertNotIn('io.kubernetes.cri-o.userns-mode', annotations)
            self.assertNotIn('io.openshift.builder', annotations)
        step, = self.builder['spec']['steps']
        self.assertNotEqual(step['securityContext'].get('privileged'), True)
        self.assertEqual(step['securityContext']['runAsUser'], 0)
        self.assertEqual(step['securityContext']['capabilities']['add'], ['SETFCAP'])
        self.assertEqual(self.spec['taskRunTemplate']['podTemplate']['nodeSelector']['kubernetes.io/arch'], 'arm64')
        self.assertEqual(next(v for v in self.builder['spec']['volumes'] if v['name'] == 'container-storage'), {'name': 'container-storage', 'emptyDir': {}})
        self.assertEqual(next(v for v in self.builder['spec']['volumes'] if v['name'] == 'registry-ca')['configMap']['name'], 'auto-apps-registry-ca')

    def test_pipeline_uses_digest_and_default_workspace(self):
        self.assertEqual(self.tasks['build-container']['runAfter'], ['build-rpm'])
        self.assertEqual(self.tasks['setup-jmp']['runAfter'], ['build-container'])
        self.assertEqual(self.tasks['build-images']['runAfter'], ['setup-jmp'])
        self.assertEqual(self.tasks['flash-validate']['runAfter'], ['build-images'])
        self.assertIn({'name': 'app-image', 'value': '$(tasks.build-container.results.image-ref)'}, self.tasks['build-images']['params'])
        self.assertEqual({x['name'] for x in self.builder['spec']['results']}, {'image-url', 'image-digest', 'image-ref'})
        script = self.aib['spec']['steps'][0]['script']
        self.assertNotIn('caib container build', script)
        self.assertNotIn('BUILD_IMAGE', script)
        self.assertIn('caib workspace create "$CLIENT_NAME" --arch arm64 --client', script)
        self.assertIn('caib image build-dev', script)
        self.assertNotIn('build-image', {x['name'] for x in self.aib['spec']['params']})
        # The known-good RPM/clone toolchain is not changed by this migration.
        for name in ('clone-repo', 'build-rpm'):
            self.assertIn({'name': 'build-image', 'value': '$(params.build-image)'}, self.tasks[name]['params'])

    def test_manifest_digest_in_root_and_qm(self):
        spec = importlib.util.spec_from_file_location('render_manifest', ROOT / 'scripts/ci/render-manifest.py')
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        source = load('auto-apps.aib.yml')
        metadata = {'revision': 'b' * 40, 'packages': {'auto-apps': 'auto-apps-0.4-13.el10.aarch64', 'auto-apps-selinux': 'auto-apps-selinux-0.4-13.el10.noarch'}}
        result = mod.render(source, metadata, REPO + '@' + DIGEST, 'echo test\n')
        for content in [result['content'], result['qm']['content']]:
            image, = [i for i in content['container_images'] if i['name'] == 'localhost/auto-apps']
            self.assertEqual(image, {'source': REPO, 'digest': DIGEST, 'name': 'localhost/auto-apps'})
            self.assertIn(metadata['packages']['auto-apps'], content['rpms'])


BUILDAH = r'''#!/usr/bin/env python3
import json, os, sys
from pathlib import Path
args = sys.argv[1:]
with open(os.environ['TEST_LOG'], 'a') as f:
    f.write(json.dumps(args)+'\n')
for cmd in ['version', 'login', 'bud', 'push']:
    if cmd in args: break
if cmd == 'login':
    assert sys.stdin.read() == 'fake-token'
    assert '--password-stdin' in args
    Path(args[args.index('--authfile')+1]).write_text('fake-credentials')
if os.environ.get('FAIL_COMMAND') == cmd:
    print('mock failure: '+cmd, file=sys.stderr); sys.exit(1)
if cmd == 'push':
    Path(args[args.index('--digestfile')+1]).write_text(os.environ.get('MOCK_DIGEST', 'sha256:'+'a'*64)+'\n')
'''


class BuildahScript(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        bin_dir = self.base / 'bin'
        bin_dir.mkdir()
        for name, script in {
            'buildah': BUILDAH,
            'id': '#!/bin/sh\necho 0\n',
            'uname': '#!/bin/sh\necho aarch64\n',
        }.items():
            p = bin_dir / name
            p.write_text(script)
            p.chmod(0o755)
        self.sa = self.base / 'sa'
        self.sa.mkdir()
        (self.sa / 'namespace').write_text(NS)
        (self.sa / 'token').write_text('fake-token')
        self.cert = self.base / 'cert'
        self.cert.mkdir()
        (self.cert / 'service-ca.crt').write_text('fake-ca')
        self.uid_map = self.base / 'uid_map'
        self.uid_map.write_text('0 100000 65536\n')
        self.context = self.base / 'source/.ci-artifacts/app-context'
        self.context.mkdir(parents=True)
        for name in ('Containerfile', 'auto-apps.rpm', 'controller-probe'):
            (self.context / name).write_text('test')
        (self.context.parent / 'metadata.json').write_text('{}')
        # Replace only runtime paths in the test copy; no bypass of the actual
        # UID map/architecture/certificate validation exists in production.
        script = (ROOT / 'scripts/ci/build-container.sh').read_text()
        script = script.replace('/var/run/secrets/kubernetes.io/serviceaccount', str(self.sa))
        script = script.replace('/var/run/auto-apps/registry-ca', str(self.cert))
        script = script.replace('/proc/self/uid_map', str(self.uid_map))
        self.script = self.base / 'build-container.sh'
        self.script.write_text(script)
        self.log = self.base / 'commands'
        self.env = dict(os.environ, PATH=f'{bin_dir}:{os.environ["PATH"]}', RUN_NAME='ci-run', SOURCE_DIR=str(self.base/'source'), TEST_LOG=str(self.log), IMAGE_URL_RESULT=str(self.base/'url'), IMAGE_DIGEST_RESULT=str(self.base/'digest'), IMAGE_REF_RESULT=str(self.base/'ref'))
        for name in ['FAIL_COMMAND', 'MOCK_DIGEST']:
            self.env.pop(name, None)

    def run_script(self, **env):
        result = subprocess.run(['bash', str(self.script)], env=dict(self.env, **env), text=True, capture_output=True, timeout=30)
        self.assertNotIn('fake-token', result.stdout + result.stderr)
        calls = [json.loads(x) for x in self.log.read_text().splitlines()] if self.log.exists() else []
        self.assertNotIn('fake-token', str(calls))
        return result, calls

    def test_successful_push_and_digest_handoff(self):
        result, calls = self.run_script()
        self.assertEqual(result.returncode, 0, result.stderr)
        tag = hashlib.sha256(f'{NS}/ci-run'.encode()).hexdigest()[:24]
        self.assertEqual((self.base/'url').read_text(), f'{REPO}:run-{tag}')
        self.assertEqual((self.base/'digest').read_text(), DIGEST)
        self.assertEqual((self.base/'ref').read_text(), REPO+'@'+DIGEST)
        self.assertEqual(len(calls), 4)
        login, bud, push = calls[1:]
        self.assertIn('--password-stdin', login)
        self.assertIn('--tls-verify=true', push)
        self.assertIn('--tls-verify=true', bud)
        self.assertIn('--storage-driver=vfs', bud)
        self.assertIn('--isolation=chroot', bud)
        self.assertIn(str(self.context/'Containerfile'), bud)
        self.assertIn(str(self.context), bud)
        self.assertIn('docker://'+(self.base/'url').read_text(), push)
        self.assertFalse(Path(login[login.index('--authfile')+1]).exists())

    def test_failed_build_does_not_push(self):
        result, calls = self.run_script(FAIL_COMMAND='bud')
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse(any('push' in c for c in calls))
        self.assertFalse((self.base/'ref').exists())

    def test_failed_push_or_invalid_digest_never_publishes_results(self):
        for options in ({'FAIL_COMMAND': 'push'}, {'MOCK_DIGEST': 'invalid'}):
            with self.subTest(options=options):
                result, _ = self.run_script(**options)
                self.assertNotEqual(result.returncode, 0)
                self.assertFalse((self.base/'ref').exists())
                self.assertFalse((self.base/'url').exists())
                self.assertFalse((self.base/'digest').exists())

    def test_refuses_unmapped_root(self):
        self.uid_map.write_text('0 0 4294967295\n')
        result, calls = self.run_script()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('nonzero host UID', result.stderr)
        self.assertEqual(calls, [])

    def test_missing_ca_or_artifact_fails_before_buildah(self):
        (self.cert / 'service-ca.crt').unlink()
        result, calls = self.run_script()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('injected registry service CA', result.stderr)
        self.assertEqual(calls, [])
        (self.cert / 'service-ca.crt').write_text('fake-ca')
        (self.context / 'auto-apps.rpm').unlink()
        result, calls = self.run_script()
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('Missing build artifact', result.stderr)
        self.assertEqual(calls, [])


if __name__ == '__main__':
    unittest.main()

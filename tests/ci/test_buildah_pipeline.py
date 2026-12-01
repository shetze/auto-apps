#!/usr/bin/env python3
"""Offline contract tests for the installed OpenShift Buildah Task integration.

The platform Task itself is managed by the operator. These tests deliberately
check wiring and artifact identity, not live pod admission or registry I/O.
"""
import importlib.util
from pathlib import Path
import unittest
import yaml

ROOT = Path(__file__).resolve().parents[2]
REGISTRY = 'image-registry.openshift-image-registry.svc:5000'
NS = 'buildspace-example-auto-apps'
DIGEST = 'sha256:' + 'a' * 64
REPO = f'{REGISTRY}/{NS}/auto-apps'
CONTEXT = '.ci-artifacts/app-context'
REPO_EXPRESSION = REGISTRY + '/$(context.pipelineRun.namespace)/auto-apps'


def load(name):
    return yaml.safe_load((ROOT / name).read_text())


def params(items):
    return {p['name']: p['value'] for p in items}


class PipelineContract(unittest.TestCase):
    def setUp(self):
        self.pipeline = load('.tekton/pr-build-validate.yaml')
        self.spec = self.pipeline['spec']
        self.tasks = {t['name']: t for t in self.spec['pipelineSpec']['tasks']}
        self.builder = self.tasks['build-container']
        self.aib = load('.tekton/tasks/auto-apps-build-images.yaml')

    def test_project_task_contracts_and_only_one_cluster_resolver(self):
        annotations = self.pipeline['metadata']['annotations']
        paths = [v for k, v in annotations.items() if k == 'pipelinesascode.tekton.dev/task' or k.startswith('pipelinesascode.tekton.dev/task-')]
        local = {}
        for path in paths:
            self.assertTrue(path.startswith('.tekton/tasks/'))
            definition = load(path)
            self.assertEqual(definition['kind'], 'Task')
            local[definition['metadata']['name']] = definition['spec']
        tasks = list(self.tasks.values()) + self.spec['pipelineSpec']['finally']
        external = [t for t in tasks if 'resolver' in t['taskRef']]
        self.assertEqual([t['name'] for t in external], ['build-container'])
        self.assertEqual(len(local), 7)
        project_tasks = [t for t in tasks if 'resolver' not in t['taskRef']]
        self.assertEqual(set(local), {t['taskRef']['name'] for t in project_tasks})
        for task in project_tasks:
            spec = local[task['taskRef']['name']]
            self.assertEqual({p['name'] for p in task.get('params', [])}, {p['name'] for p in spec.get('params', [])}, task['name'])
            self.assertEqual({w['name'] for w in task.get('workspaces', [])}, {w['name'] for w in spec.get('workspaces', [])}, task['name'])

    def test_resolves_installed_buildah_and_uses_its_interface(self):
        ref = self.builder['taskRef']
        self.assertEqual(ref['resolver'], 'cluster')
        self.assertNotIn('name', ref)
        self.assertEqual(params(ref['params']), {'kind': 'task', 'name': 'buildah', 'namespace': 'openshift-pipelines'})
        self.assertEqual(params(self.builder['params']), {
            'IMAGE': REPO_EXPRESSION + ':run-$(context.pipelineRun.uid)',
            'CONTEXT': CONTEXT,
            'DOCKERFILE': CONTEXT + '/Containerfile',
            'BUILD_EXTRA_ARGS': '--platform=linux/arm64',
            'TLS_VERIFY': 'true',
            'SKIP_PUSH': 'false',
        })
        self.assertEqual(self.builder['workspaces'], [{'name': 'source', 'workspace': 'shared-workspace'}])

    def test_dedicated_service_account_without_user_namespace_override(self):
        self.assertEqual(self.spec['taskRunTemplate']['serviceAccountName'], 'pipeline')
        overrides = {item['pipelineTaskName']: item for item in self.spec['taskRunSpecs']}
        self.assertEqual(overrides, {
            'build-container': {'pipelineTaskName': 'build-container', 'serviceAccountName': 'auto-apps-container-builder'},
            'publish-release': {'pipelineTaskName': 'publish-release', 'serviceAccountName': 'auto-apps-release-publisher'},
        })
        pod = self.spec['taskRunTemplate']['podTemplate']
        self.assertEqual(pod['nodeSelector'], {'kubernetes.io/arch': 'arm64', 'auto.node-role/builder': 'true'})
        self.assertNotIn('hostUsers', pod)
        self.assertNotIn('securityContext', pod)
        for metadata in (self.pipeline['metadata'], self.builder.get('metadata', {})):
            for key in ('io.kubernetes.cri-o.userns-mode', 'io.openshift.builder', 'openshift.io/required-scc'):
                self.assertNotIn(key, metadata.get('annotations', {}))

    def test_obsolete_local_implementation_removed(self):
        self.assertFalse((ROOT / '.tekton/tasks/auto-apps-build-container.yaml').exists())
        self.assertFalse((ROOT / 'scripts/ci/build-container.sh').exists())
        self.assertNotIn('buildah-image', {p['name'] for p in self.spec['pipelineSpec']['params']})

    def test_pipeline_uses_pushed_digest_and_default_workspace(self):
        self.assertEqual(self.builder['runAfter'], ['build-rpm'])
        self.assertEqual(self.tasks['setup-jmp']['runAfter'], ['build-container'])
        self.assertEqual(self.tasks['build-images']['runAfter'], ['setup-jmp'])
        self.assertEqual(self.tasks['flash-validate']['runAfter'], ['build-images'])
        self.assertEqual(params(self.tasks['build-images']['params'])['app-image'], REPO_EXPRESSION + '@$(tasks.build-container.results.IMAGE_DIGEST)')
        script = self.aib['spec']['steps'][0]['script']
        self.assertNotIn('caib container build', script)
        self.assertNotIn('BUILD_IMAGE', script)
        self.assertIn('caib workspace create "$CLIENT_NAME" --arch arm64 --client', script)
        self.assertIn('caib image build-dev', script)
        self.assertNotIn('build-image', {x['name'] for x in self.aib['spec']['params']})
        self.assertIn('Expected immutable Buildah result from this buildspace registry repository', script)
        self.assertIn('^sha256:[a-f0-9]{64}$', script)
        for name in ('clone-repo', 'build-rpm'):
            self.assertEqual(params(self.tasks[name]['params'])['build-image'], '$(params.build-image)')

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


if __name__ == '__main__':
    unittest.main()

#!/usr/bin/env python3
"""Offline regression tests for Jumpstarter configuration and release promotion.

No real OpenShift cluster, registry or Jumpstarter server is contacted.
"""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
import yaml

ROOT = Path(__file__).resolve().parents[2]
NS = 'buildspace-example-auto-apps'
REL_NS = 'auto-apps-release'
UID = '12345678-1234-1234-1234-123456789abc'
REV = 'a' * 40
DIGEST = 'sha256:' + 'b' * 64
REGISTRY = 'image-registry.openshift-image-registry.svc:5000'
REF = f'{REGISTRY}/{NS}/auto-apps@{DIGEST}'
TAG = 'release-0.4-24.el10-' + DIGEST[7:23]


def load(name):
    return yaml.safe_load((ROOT / name).read_text())


class PipelineContract(unittest.TestCase):
    def test_release_is_gated_by_successful_main_validation(self):
        pipeline = load('.tekton/pr-build-validate.yaml')['spec']
        task = next(t for t in pipeline['pipelineSpec']['tasks'] if t['name'] == 'publish-release')
        self.assertEqual(task['runAfter'], ['flash-validate'])
        self.assertEqual(task['when'], [
            {'input': '$(params.event-type)', 'operator': 'in', 'values': ['push']},
            {'input': '$(params.target-branch)', 'operator': 'in', 'values': ['main', 'refs/heads/main']},
        ])
        params = {p['name']: p['value'] for p in task['params']}
        self.assertEqual(params['validated-revision'], '$(tasks.flash-validate.results.validated-revision)')
        self.assertEqual(params['app-image'], '$(tasks.build-images.results.app-image)')
        self.assertEqual(params['disk-image'], '$(tasks.build-images.results.disk-image)')
        self.assertEqual(pipeline['pipelineSpec']['finally'][0]['name'], 'cleanup')
        self.assertNotIn('publish-release', [t['name'] for t in pipeline['pipelineSpec']['finally']])

    def test_validation_and_cleanup_pass_explicit_client_path(self):
        validate = load('.tekton/tasks/auto-apps-validate.yaml')['spec']
        script = validate['steps'][0]['script']
        self.assertIn('jmp create lease --client-config "$JMP_CLIENT_CONFIG"', script)
        self.assertEqual(script.count('jmp shell --client-config "$JMP_CLIENT_CONFIG" --lease "$lease"'), 2)
        self.assertIn('export HOME=$(mktemp -d)', script)
        self.assertIn('test -s "$JMP_CLIENT_CONFIG"', script)
        self.assertIn('validated-revision', [r['name'] for r in validate['results']])
        self.assertLess(script.index("check-validation-marker.py validation .ci-artifacts/validation.log"), script.index('$(results.validated-revision.path)'))
        cleanup = load('.tekton/tasks/auto-apps-cleanup.yaml')['spec']['steps'][0]['script']
        self.assertIn('jmp delete leases --client-config "$JMP_CLIENT_CONFIG" "$lease"', cleanup)


OC = r'''#!/usr/bin/env python3
import json, os, sys
from pathlib import Path
args = sys.argv[1:]
state = Path(os.environ['MOCK_STATE'])
log = Path(os.environ['MOCK_LOG'])
with log.open('a') as f: f.write(json.dumps(args)+'\n')
data = json.loads(state.read_text())
if args[:2] == ['-n', os.environ['BUILDSPACE']] and args[2:] == ['get','imagestream','auto-apps','-o','json']:
    print(json.dumps(data['source']))
elif args[:2] == ['-n', 'auto-apps-release'] and args[2:] == ['get','imagestream','auto-apps','-o','json']:
    print(json.dumps(data['release']))
elif args == ['-n','auto-apps-release','replace','-f','-']:
    updated = json.load(sys.stdin)
    if updated['metadata']['resourceVersion'] != data['release']['metadata']['resourceVersion']:
        print('Conflict',file=sys.stderr); sys.exit(1)
    if os.environ.get('FAIL_UPDATE'):
        print('Forbidden',file=sys.stderr); sys.exit(1)
    if os.environ.get('CONFLICT_ONCE') and not data.get('conflicted'):
        data['conflicted'] = True
        data['release']['metadata']['resourceVersion'] = '8'
        state.write_text(json.dumps(data)); print('Conflict',file=sys.stderr); sys.exit(1)
    # Model successful reconciliation, not the real OpenShift controller.
    updated['metadata']['resourceVersion'] = '9'
    updated['status'] = {'tags': [{'tag':t['name'],'items':[{'image':t['from']['name'].split('@')[-1]}]} for t in updated['spec']['tags']]}
    data['release'] = updated
    state.write_text(json.dumps(data)); print('imagestream.image.openshift.io/auto-apps replaced')
else:
    print('Unexpected mock oc: '+repr(args),file=sys.stderr); sys.exit(97)
'''


class PromotionScript(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        bin_dir = self.base / 'bin'
        bin_dir.mkdir()
        for name, script in [('oc', OC), ('sleep', '#!/bin/sh\nexit 0\n')]:
            p = bin_dir / name
            p.write_text(script)
            p.chmod(0o755)
        self.source = self.base / 'source'
        (self.source / '.ci-artifacts').mkdir(parents=True)
        self.metadata = self.source / '.ci-artifacts/metadata.json'
        self.metadata.write_text(json.dumps({'revision':REV, 'version_release':'0.4-24.el10', 'packages':{'auto-apps':'auto-apps-0.4-24.el10.aarch64','auto-apps-selinux':'auto-apps-selinux-0.4-24.el10.noarch'}}))
        self.state = self.base / 'state.json'
        self.log = self.base / 'commands'
        self.data = {
            'source':{'status':{'tags':[{'tag':f'run-{UID}','items':[{'image':DIGEST}]}]}},
            'release':{'apiVersion':'image.openshift.io/v1','kind':'ImageStream','metadata':{'name':'auto-apps','namespace':REL_NS,'resourceVersion':'7','annotations':{'auto-apps.dev/buildspace':NS}},'spec':{'tags':[{'name':'release-previous','from':{'kind':'ImageStreamImage','name':'auto-apps@sha256:'+'c'*64}}]},'status':{'tags':[]}},
        }
        self.env = dict(os.environ, PATH=f'{bin_dir}:{os.environ["PATH"]}', MOCK_STATE=str(self.state), MOCK_LOG=str(self.log), SOURCE_DIR=str(self.source), BUILDSPACE=NS, RUN_NAME='ci-run', RUN_UID=UID, REVISION=REV, VALIDATED_REVISION=REV, APP_IMAGE=REF, DISK_IMAGE='registry.example/os@sha256:'+'d'*64, EVENT_TYPE='push', TARGET_BRANCH='refs/heads/main', RELEASE_IMAGE_RESULT=str(self.base/'ref'), RELEASE_TAG_RESULT=str(self.base/'tag'))
        for name in ('FAIL_UPDATE','CONFLICT_ONCE'):
            self.env.pop(name, None)

    def run_script(self, **env):
        self.state.write_text(json.dumps(self.data))
        return subprocess.run(['bash', str(ROOT/'scripts/ci/promote-release.sh')], env=dict(self.env, **env), text=True, capture_output=True, timeout=15)

    def check_no_results(self, result):
        self.assertNotEqual(result.returncode, 0, result.stdout)
        self.assertFalse((self.base/'ref').exists())
        self.assertFalse((self.base/'tag').exists())

    def test_promotes_exact_digest_and_keeps_history(self):
        result = self.run_script()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual((self.base/'ref').read_text(), f'{REGISTRY}/{REL_NS}/auto-apps@{DIGEST}')
        self.assertEqual((self.base/'tag').read_text(), TAG)
        tags = {t['name']:t for t in json.loads(self.state.read_text())['release']['spec']['tags']}
        self.assertEqual(set(tags), {'release-previous',TAG,'release','stable'})
        for name in (TAG,'release','stable'):
            self.assertEqual(tags[name]['from'], {'kind':'ImageStreamImage','namespace':NS,'name':'auto-apps@'+DIGEST})
            self.assertEqual(tags[name]['referencePolicy'], {'type':'Local'})
            self.assertEqual(tags[name]['annotations']['auto-apps.dev/revision'], REV)

    def test_pr_or_wrong_branch_or_unvalidated_revision_is_rejected(self):
        for env in ({'EVENT_TYPE':'pull_request'}, {'TARGET_BRANCH':'feature'}, {'VALIDATED_REVISION':'e'*40}, {'APP_IMAGE':f'{REGISTRY}/{NS}/auto-apps:latest'}):
            with self.subTest(env=env):
                self.check_no_results(self.run_script(**env))
        self.assertFalse(self.log.exists())

    def test_source_tag_must_match(self):
        self.data['source']['status']['tags'][0]['items'][0]['image'] = 'sha256:'+'e'*64
        result = self.run_script()
        self.check_no_results(result)
        self.assertIn('no longer matches', result.stderr)
        self.assertNotIn('replace', self.log.read_text())

    def test_never_adopts_another_release_stream(self):
        self.data['release']['metadata']['annotations']['auto-apps.dev/buildspace']='other'
        result = self.run_script()
        self.check_no_results(result)
        self.assertIn('not bound', result.stderr)
        self.assertNotIn('replace', self.log.read_text())

    def test_existing_version_tag_collision_fails_closed(self):
        self.data['release']['spec']['tags'].append({'name':TAG,'from':{'kind':'ImageStreamImage','name':'auto-apps@sha256:'+'e'*64}})
        result = self.run_script()
        self.check_no_results(result)
        self.assertIn('collision', result.stderr)
        self.assertNotIn('replace', self.log.read_text())

    def test_forbidden_update_returns_failure_without_results(self):
        self.check_no_results(self.run_script(FAIL_UPDATE='1'))

    def test_retry_optimistic_conflict(self):
        result = self.run_script(CONFLICT_ONCE='1')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.log.read_text().count('"replace"'), 2)


if __name__ == '__main__':
    unittest.main()

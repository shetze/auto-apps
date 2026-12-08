"""Offline regression tests for the delegated setup (no real cluster or PAT)."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
NS = 'buildspace-example-auto-apps'
REPO = NS + '-pac'
OC = r'''#!/usr/bin/env python3
import json, os, sys
args=sys.argv[1:]
with open(os.environ['MOCK_LOG'], 'a') as f: f.write(json.dumps(['oc', *args])+'\n')
if args[:1]==['whoami']:
    if '--show-server' in args: print('https://api.example.test:6443')
    elif '--show-console' in args:
        if os.environ.get('NO_CONSOLE'): print('error: Forbidden', file=sys.stderr); sys.exit(1)
        print('https://console-openshift-console.apps.example.test/')
    elif os.environ.get('NO_LOGIN'): print('error: Unauthorized', file=sys.stderr); sys.exit(1)
    else: print('alice@example.org')
    sys.exit(0)
if args[:2]==['config','current-context']: print('test-context'); sys.exit(0)
if args[:2]==['auth','can-i']:
    needle=os.environ.get('DENY', '')
    if needle and needle in ' '.join(args): print('no'); sys.exit(1)
    if os.environ.get('DENY_CLIENT') and 'clients.jumpstarter.dev' in args: print('no'); sys.exit(1)
    print('yes'); sys.exit(0)
namespace = args[1] if args[:1]==['-n'] else ''
if namespace: args=args[2:]
if args[:3]==['get','namespace','auto-apps-release']:
    if os.environ.get('RELEASE_MISSING'): sys.exit(0)
    print(json.dumps({'metadata':{'labels':{'app.kubernetes.io/part-of':'auto-apps'},'annotations':{'auto-apps.dev/buildspace':os.environ.get('RELEASE_OWNER','buildspace-example-auto-apps'),'auto-apps.dev/repository':'example/auto-apps'}}})); sys.exit(0)
if args[:2]==['get','projects.project.openshift.io']:
    if os.environ.get('DENY_PROJECT_LIST'): print('Forbidden',file=sys.stderr); sys.exit(1)
    names=['other-project'] if os.environ.get('HIDE_PROJECT') else ['other-project','buildspace-example-auto-apps']
    print(json.dumps({'items':[{'metadata':{'name':name}} for name in names]})); sys.exit(0)
if args[:2]==['get','projects.project.openshift.io/buildspace-example-auto-apps']:
    if os.environ.get('DENY_PROJECT_GET'): print('Forbidden',file=sys.stderr); sys.exit(1)
    print('project.project.openshift.io/buildspace-example-auto-apps'); sys.exit(0)
if args[:2]==['get','namespace']:
    print(json.dumps({'metadata':{'labels':{'app.kubernetes.io/part-of':os.environ.get('NS_LABEL','auto-apps')}}})); sys.exit(0)
if args[:2]==['get','clusterrole']: print('clusterrole/'+args[2]); sys.exit(0)
if args[:2]==['get','sa']:
    if args[2]=='ado-build' and os.environ.get('NO_AIB_SA'): sys.exit(1)
    if args[-1]=='json':
        print(json.dumps({'secrets':[{'name':'mock-dockercfg'}]})); sys.exit(0)
    print('serviceaccount/'+args[2]); sys.exit(0)
if args[:2]==['get','scc']:
    print(json.dumps({'allowPrivilegedContainer':bool(os.environ.get('PRIV_SCC')),'runAsUser':{'type':'RunAsAny'},'allowedCapabilities':['SETFCAP'],'userNamespaceLevel':'RequirePodLevel' if os.environ.get('REQUIRE_USERNS') else 'AllowHostLevel'})); sys.exit(0)
if args[:2]==['get','service']: print('service/'+args[2]); sys.exit(0)
if args[:3]==['get','imagestream','auto-apps'] and namespace=='auto-apps-release':
    if os.environ.get('RELEASE_MISSING'): sys.exit(0)
    print(json.dumps({'metadata':{'annotations':{'auto-apps.dev/buildspace':os.environ.get('RELEASE_STREAM_OWNER','buildspace-example-auto-apps')}}})); sys.exit(0)
if args[:2]==['get','imagestream']: print('imagestream/'+args[2]); sys.exit(0)
if args[:3]==['get','configmap','builder-devspaces-config']: print('automotive-dev-operator-system'); sys.exit(0)
if args[:3]==['get','configmap','jumpstarter-devspaces-config']: print(os.environ.get('JMP_CONFIG_NAMESPACE','auto-jumpstarter')); sys.exit(0)
if args[:3]==['get','task','buildah']:
    if os.environ.get('NO_BUILD_TASK'): sys.exit(1)
    task={'apiVersion':'tekton.dev/v1','spec':{
        'params':[{'name':name,'type':'string'} for name in ['IMAGE','CONTEXT','DOCKERFILE','BUILD_EXTRA_ARGS','TLS_VERIFY','SKIP_PUSH']]+[{'name':'BUILD_ARGS','type':'array','default':['']}],
        'results':[{'name':'IMAGE_URL','type':'string'},{'name':'IMAGE_DIGEST','type':'string'}],
        'workspaces':[{'name':'source'},{'name':'dockerconfig','optional':True},{'name':'rhel-entitlement','optional':True}],
        'steps':[{'securityContext':{'capabilities':{'add':['SETFCAP']},'privileged':bool(os.environ.get('PRIV_TASK'))}}]}}
    if os.environ.get('MISSING_DIGEST'): task['spec']['results'].pop()
    if os.environ.get('EXTRA_WORKSPACE'): task['spec']['workspaces'].append({'name':'other'})
    print(json.dumps(task)); sys.exit(0)
if args[:3]==['get','configmap','resolvers-feature-flags']:
    print(json.dumps({'data':{'enable-cluster-resolver':'false' if os.environ.get('NO_RESOLVER') else 'true'}})); sys.exit(0)
if args[:3]==['get','configmap','cluster-resolver-config']:
    print(json.dumps({'data':{'allowed-namespaces':os.environ.get('RESOLVER_ALLOW',''),'blocked-namespaces':os.environ.get('RESOLVER_BLOCK','')}})); sys.exit(0)
if args[:3]==['get','configmap','auto-apps-buildspace']:
    if os.environ.get('NO_CONFIG'): print('Error from server (NotFound): configmaps "auto-apps-buildspace" not found', file=sys.stderr); sys.exit(1)
    if any('jsonpath=' in a for a in args): print('example/auto-apps')
    else: print(json.dumps({'data':{'GIT_REPO':os.environ.get('CONFIG_REPO','example/auto-apps'),'PAC_ENDPOINT':'https://pac.example.test'}}))
    sys.exit(0)
if args[:1]==['get'] and args[1].startswith('repositories.pipelinesascode.tekton.dev/'):
    print('https://github.com/example/auto-apps'); sys.exit(0)
if args[:3]==['get','secret','github-webhook-config']:
    if any('jsonpath=' in a for a in args): print('dGVzdC13ZWJob29r')
    elif os.environ.get('NO_SECRET'):
        if '--ignore-not-found' in args: sys.exit(0)
        print('NotFound',file=sys.stderr); sys.exit(1)
    else: print('secret/github-webhook-config')
    sys.exit(0)
if args[:2]==['create','configmap']:
    print(json.dumps({'kind':'ConfigMap','metadata':{'name':args[2]}})); sys.exit(0)
if args[:2] in (['apply','-f'],['create','-f'],['patch','secret']):
    payload=sys.stdin.read()
    with open(os.environ['MOCK_LOG'],'a') as f: f.write(json.dumps(['payload',payload])+'\n')
    sys.exit(0)
if args[:2]==['create','secret']: sys.exit(0)
if args[:2]==['get','pipelineruns.tekton.dev']:
    print(json.dumps({'items':[{'metadata':{'name':'finished'},'status':{'completionTime':'now'}},{'metadata':{'name':'running'},'status':{}}]})); sys.exit(0)
if args[:2]==['delete','pipelineruns.tekton.dev']: sys.exit(0)
print('Unexpected mock oc call: '+repr(args),file=sys.stderr); sys.exit(97)
'''
CURL = r'''#!/usr/bin/env python3
import json, os, sys
args=sys.argv[1:]
with open(os.environ['MOCK_LOG'], 'a') as f: f.write(json.dumps(['curl',*args])+'\n')
if os.environ.get('DENY_GITHUB'): print('HTTP 403',file=sys.stderr); sys.exit(22)
if '--data-binary' in args: sys.stdin.read(); print('{}')
else: print('[]')
'''

class AccessTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.directory = Path(self.tmp.name)
        self.bin = self.directory / 'bin'
        self.bin.mkdir()
        for name, script in [('oc', OC), ('curl', CURL)]:
            target = self.bin / name
            target.write_text(script)
            target.chmod(0o755)
        self.log = self.directory / 'calls.jsonl'
        self.env = dict(os.environ, PATH=f'{self.bin}:{os.environ["PATH"]}', MOCK_LOG=str(self.log))
        for key in ('BUILDSPACE_NAMESPACE','PAC_ENDPOINT','CAIB_SERVER','JMP_GRPC_ENDPOINT','JMP_LOGIN_ENDPOINT','GITHUB_PAT','JUMPSTARTER_NAMESPACE','BUILDER_NAMESPACE','GRANT_PLATFORM_USERS_EDIT','AIB_NAMESPACE','AIB_SERVICE_ACCOUNT','BUILDAH_SCC'):
            self.env.pop(key, None)
        subprocess.run(['git','init','-q',str(self.directory)],check=True)
        subprocess.run(['git','remote','add','origin','https://github.com/example/auto-apps.git'],cwd=self.directory,check=True)

    def run_script(self, name, *args, **env):
        self.log.write_text('')
        result=subprocess.run(['bash',str(ROOT/'scripts'/name),*args],cwd=self.directory,env=dict(self.env,**env),input='',text=True,capture_output=True,timeout=120)
        return result, [json.loads(line) for line in self.log.read_text().splitlines()]

    def test_auth_failure_before_token_or_mutation(self):
        result,calls=self.run_script('buildspace.sh',NO_LOGIN='1')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('OpenShift authentication failed',result.stderr)
        self.assertIn('Unauthorized',result.stderr)
        self.assertIn('oc login',result.stderr)
        self.assertFalse(any(c[0]=='curl' or 'patch' in c or '--show-console' in c for c in calls))

    def test_denied_secret_patch_before_token_or_mutation(self):
        result,calls=self.run_script('buildspace.sh',DENY='patch secrets/github-webhook-config')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('patch secrets/github-webhook-config',result.stderr)
        self.assertIn('grant-buildspace-access.sh',result.stderr)
        self.assertFalse(any(c[0]=='curl' or c[:2]==['payload',''] or c[1:3]==['-n','other'] for c in calls))
        self.assertFalse(any(c[0]=='payload' for c in calls))

    def test_missing_config(self):
        result,calls=self.run_script('buildspace.sh',NO_CONFIG='1')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('Buildspace configuration missing',result.stderr)
        self.assertFalse(any(c[0]=='curl' for c in calls))

    def test_repo_mismatch_rejected(self):
        result,calls=self.run_script('buildspace.sh',CONFIG_REPO='other/project')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('Buildspace belongs to other/project',result.stderr)
        self.assertFalse(any(c[0]=='curl' for c in calls))

    def test_user_preflight_no_console_lookup(self):
        result,calls=self.run_script('check-buildspace-access.sh',NO_CONSOLE='1')
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertIn('access verified',result.stdout)
        self.assertIn('Runtime identities are NOT checked here',result.stdout)
        self.assertIn('grant-jumpstarter-access.sh --check',result.stdout)
        self.assertFalse(any(any(a.startswith('--as=') for a in c) for c in calls))
        self.assertFalse(any('--show-console' in c or c[0]=='payload' for c in calls))
        self.assertTrue(any('--subresource=log' in c for c in calls))
        self.assertIn(['oc','get','projects.project.openshift.io','-o','json'],calls)
        self.assertIn(['oc','get','projects.project.openshift.io/'+NS,'-o','name'],calls)

    def test_preflight_requires_actual_project_visibility(self):
        for options in ({'HIDE_PROJECT':'1'}, {'DENY_PROJECT_LIST':'1'}, {'DENY_PROJECT_GET':'1'}):
            with self.subTest(options=options):
                result,calls=self.run_script('check-buildspace-access.sh',**options)
                self.assertNotEqual(result.returncode,0)
                self.assertIn('OpenShift Project API' if 'DENY_PROJECT_GET' not in options else 'project details are inaccessible',result.stderr)
                self.assertNotIn('access verified',result.stdout)
                self.assertFalse(any(c[0]=='payload' for c in calls))
                self.assertFalse(any(any(a.startswith('--as=') for a in c) for c in calls))

    def test_webhook_setup_does_not_depend_on_project_listing(self):
        result,calls=self.run_script('buildspace.sh',GITHUB_PAT='FAKE-TEST-PAT',HIDE_PROJECT='1')
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertFalse(any('projects.project.openshift.io' in c for c in calls))

    def test_setup_only_patches_existing_secret(self):
        result,calls=self.run_script('buildspace.sh',GITHUB_PAT='FAKE-TEST-PAT',NO_CONSOLE='1')
        self.assertEqual(result.returncode,0,result.stderr)
        patches=[json.loads(c[1]) for c in calls if c[0]=='payload']
        self.assertEqual(len(patches),1)
        self.assertEqual(patches[0]['data']['webhook.secret'],'dGVzdC13ZWJob29r')
        self.assertEqual(set(patches[0]['data']),{'provider.token','webhook.secret'})
        self.assertFalse(any('--show-console' in c or 'create' in c or 'apply' in c for c in calls if c[0]=='oc'))

    def test_github_denial_no_secret_patch(self):
        result,calls=self.run_script('buildspace.sh',GITHUB_PAT='FAKE-TEST-PAT',DENY_GITHUB='1')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('HTTP 403',result.stderr)
        self.assertFalse(any(c[0]=='payload' for c in calls))

    def test_admin_explicit_endpoints_no_console_lookup(self):
        result,calls=self.run_script('grant-buildspace-access.sh','alice@example.org', '--allow-cleanup',PAC_ENDPOINT='https://pac.example.test',CAIB_SERVER='https://caib.example.test',JMP_GRPC_ENDPOINT='grpc.example.test',JMP_LOGIN_ENDPOINT='login.example.test',NO_CONSOLE='1')
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertFalse(any('--show-console' in c or c[0]=='curl' for c in calls))
        payloads=[c[1] for c in calls if c[0]=='payload']
        import yaml
        objects=[item for p in payloads for item in yaml.safe_load_all(p) if item]
        bindings=[o for o in objects if o.get('kind')=='RoleBinding']
        self.assertTrue(all(o['metadata']['namespace']==NS for o in bindings))
        self.assertFalse(any(o.get('kind')=='ClusterRoleBinding' for o in objects))
        human=[o for o in bindings if o['subjects'][0]['kind']=='User']
        self.assertEqual(len(human),2)
        self.assertTrue(all(o['subjects'][0]['name']=='alice@example.org' for o in human))
        role=next(o for o in objects if o.get('kind')=='Role' and o['metadata']['name']=='auto-apps-buildspace-operator')
        secret=next(r for r in role['rules'] if r['resources']==['secrets'])
        self.assertEqual(secret['resourceNames'],['github-webhook-config'])
        self.assertEqual(set(secret['verbs']),{'get','patch'})
        for resource,group in [('namespaces',''),('projects','project.openshift.io')]:
            rules=[r for r in role['rules'] if resource in r['resources']]
            self.assertEqual(rules,[{'apiGroups':[group],'resources':[resource],'resourceNames':[NS],'verbs':['get']}])
        self.assertFalse(any(o.get('kind')=='ClusterRole' for o in objects))
        self.assertTrue(any('clients.jumpstarter.dev' in c and '--as=system:serviceaccount:'+NS+':pipeline' in c for c in calls))
        self.assertFalse(any('create' in c and 'secret' in c for c in calls if c[0]=='oc' and c[:3]!=['oc','auth','can-i']))

    def test_admin_default_role_only_and_runtime_failure_reported(self):
        result,calls=self.run_script('grant-buildspace-access.sh','bob',DENY_CLIENT='1',NO_SECRET='1')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('Human-user grant installed',result.stderr)
        self.assertIn('grant-jumpstarter-access.sh',result.stderr)
        self.assertTrue(any(c[0]=='oc' and 'create' in c and 'secret' in c for c in calls))
        human=[json.loads(c[1]) for c in calls if c[0]=='payload' and c[1].lstrip().startswith('{') and json.loads(c[1]).get('kind')=='RoleBinding']
        self.assertEqual(len(human),1)
        self.assertEqual(human[0]['subjects'][0]['name'],'bob')

    def test_admin_refuses_unrelated_namespace(self):
        result,calls=self.run_script('grant-buildspace-access.sh','bob',NS_LABEL='other')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('Refusing to use existing namespace',result.stderr)
        self.assertFalse(any(c[0]=='payload' for c in calls))

    def test_jumpstarter_grant_scoped_to_pipeline_and_required_resources(self):
        import yaml
        result,calls=self.run_script('grant-jumpstarter-access.sh')
        self.assertEqual(result.returncode,0,result.stderr)
        objects=[o for c in calls if c[0]=='payload' for o in yaml.safe_load_all(c[1]) if o]
        self.assertEqual(len(objects),2)
        role,binding=objects
        self.assertEqual(role['kind'],'Role')
        self.assertEqual(binding['kind'],'RoleBinding')
        self.assertTrue(all(o['metadata']['namespace']=='auto-jumpstarter' for o in objects))
        self.assertEqual(role['rules'],[
            {'apiGroups':['jumpstarter.dev'],'resources':['clients'],'verbs':['create','get','delete']},
            {'apiGroups':[''],'resources':['secrets'],'verbs':['get']},
            {'apiGroups':[''],'resources':['configmaps'],'resourceNames':['jumpstarter-service-ca-cert'],'verbs':['get']},
        ])
        self.assertEqual(binding['roleRef']['name'],role['metadata']['name'])
        self.assertEqual(binding['roleRef']['kind'],'Role')
        self.assertEqual(binding['subjects'],[{'kind':'ServiceAccount','name':'pipeline','namespace':NS}])
        self.assertIn('ALL Secrets',result.stderr)
        for verb,resource,namespace in (
            ('create','clients.jumpstarter.dev','auto-jumpstarter'),
            ('get','clients.jumpstarter.dev','auto-jumpstarter'),
            ('delete','clients.jumpstarter.dev','auto-jumpstarter'),
            ('get','secrets','auto-jumpstarter'),
            ('get','configmaps/jumpstarter-service-ca-cert','auto-jumpstarter'),
            ('create','secrets',NS),('get','secrets',NS),('delete','secrets',NS),
        ):
            self.assertTrue(any(c[:7]==['oc','auth','can-i',verb,resource,'-n',namespace]
                and '--as=system:serviceaccount:'+NS+':pipeline' in c for c in calls), (verb,resource,namespace))

    def test_jumpstarter_check_is_read_only_and_detects_missing_runtime_rights(self):
        result,calls=self.run_script('grant-jumpstarter-access.sh','--check')
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertFalse(any(c[0]=='payload' for c in calls))
        for denied in ('create clients.jumpstarter.dev -n auto-jumpstarter',
                       'get secrets -n auto-jumpstarter',
                       'get configmaps/jumpstarter-service-ca-cert -n auto-jumpstarter'):
            with self.subTest(denied=denied):
                result,calls=self.run_script('grant-jumpstarter-access.sh','--check',DENY=denied)
                self.assertNotEqual(result.returncode,0)
                self.assertIn('Jumpstarter runtime authorization not verified',result.stderr)
                self.assertFalse(any(c[0]=='payload' for c in calls))

    def test_jumpstarter_refuses_unrelated_buildspace_or_namespace_mismatch(self):
        for env in ({'NS_LABEL':'foreign'},{'JMP_CONFIG_NAMESPACE':'other'},
                    {'JUMPSTARTER_NAMESPACE':'other'}):
            with self.subTest(env=env):
                result,calls=self.run_script('grant-jumpstarter-access.sh',**env)
                self.assertNotEqual(result.returncode,0)
                self.assertFalse(any(c[0]=='payload' for c in calls))

    def test_container_build_migration_is_scoped(self):
        result,calls=self.run_script('grant-container-build-access.sh')
        self.assertEqual(result.returncode,0,result.stderr)
        import yaml
        objects=[o for c in calls if c[0]=='payload' for o in yaml.safe_load_all(c[1]) if o]
        self.assertEqual(len(objects),6)
        self.assertFalse(any(o['kind']=='ConfigMap' for o in objects))
        self.assertTrue(all(o['metadata']['namespace']==NS for o in objects))
        self.assertFalse(any(o.get('kind')=='ClusterRoleBinding' for o in objects))
        sa=next(o for o in objects if o['kind']=='ServiceAccount')
        self.assertEqual(sa['metadata']['name'],'auto-apps-container-builder')
        bindings={o['metadata']['name']:o for o in objects if o['kind']=='RoleBinding'}
        self.assertEqual(bindings['auto-apps-container-image-builder']['roleRef']['name'],'system:image-builder')
        self.assertEqual(bindings['auto-apps-container-image-builder']['subjects'],[{'kind':'ServiceAccount','name':'auto-apps-container-builder','namespace':NS}])
        self.assertEqual(bindings['auto-apps-container-image-puller']['roleRef']['name'],'system:image-puller')
        self.assertEqual(bindings['auto-apps-container-image-puller']['subjects'],[{'kind':'ServiceAccount','name':'ado-build','namespace':'automotive-dev-operator-system'}])
        role=next(o for o in objects if o['kind']=='Role')
        self.assertEqual(role['rules'],[{'apiGroups':['security.openshift.io'],'resources':['securitycontextconstraints'],'resourceNames':['pipelines-scc'],'verbs':['use']}])
        self.assertTrue(any('--as=system:serviceaccount:'+NS+':auto-apps-container-builder' in c and 'update' in c and '--subresource=layers' in c for c in calls))
        self.assertTrue(any('--as=system:serviceaccount:automotive-dev-operator-system:ado-build' in c and 'get' in c and '--subresource=layers' in c for c in calls))
        self.assertFalse(any(c[0]=='curl' or '--show-console' in c for c in calls))

    def test_container_build_check_is_read_only(self):
        result,calls=self.run_script('grant-container-build-access.sh','--check')
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertFalse(any(c[0]=='payload' for c in calls))
        result,calls=self.run_script('grant-container-build-access.sh','--check',DENY='update imagestreams.image.openshift.io/auto-apps')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('registry authorization check failed',result.stderr)
        self.assertFalse(any(c[0]=='payload' for c in calls))

    def test_container_build_invalid_platform_configuration(self):
        for options, message in (({'NO_AIB_SA':'1'},'AIB ServiceAccount'),({'PRIV_SCC':'1'},'does not match the non-privileged'),({'NS_LABEL':'other'},'Refusing to use existing namespace')):
            with self.subTest(options=options):
                result,calls=self.run_script('grant-container-build-access.sh',**options)
                self.assertNotEqual(result.returncode,0)
                self.assertIn(message,result.stderr)
                self.assertFalse(any(c[0]=='payload' for c in calls))

    def test_standard_task_and_resolver_preflight_refuses_invalid_configuration(self):
        for options, message in (
            ({'NO_BUILD_TASK':'1'}, 'Task openshift-pipelines/buildah unavailable'),
            ({'MISSING_DIGEST':'1'}, 'parameter/result/workspace contract'),
            ({'EXTRA_WORKSPACE':'1'}, 'parameter/result/workspace contract'),
            ({'PRIV_TASK':'1'}, 'parameter/result/workspace contract'),
            ({'NO_RESOLVER':'1'}, 'cluster resolver is disabled'),
            ({'RESOLVER_ALLOW':'some-other-ns'}, 'namespace policy'),
            ({'RESOLVER_BLOCK':'openshift-pipelines'}, 'namespace policy'),
            ({'RESOLVER_BLOCK':'*'}, 'namespace policy'),
            ({'REQUIRE_USERNS':'1'}, 'does not match the non-privileged'),
            ({'BUILDAH_SCC':'auto-apps-buildah-userns'}, 'Unset the legacy BUILDAH_SCC'),
        ):
            with self.subTest(options=options):
                result,calls=self.run_script('grant-container-build-access.sh',**options)
                self.assertNotEqual(result.returncode,0,result.stderr)
                self.assertIn(message,result.stderr)
                self.assertFalse(any(c[0]=='payload' for c in calls))

    def test_cluster_resolver_explicit_allow_with_wildcard_block(self):
        result,calls=self.run_script('grant-container-build-access.sh','--check',RESOLVER_ALLOW='openshift-pipelines',RESOLVER_BLOCK='*')
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertFalse(any(c[0]=='payload' for c in calls))

    def test_cleanup_deletion_optional(self):
        result,calls=self.run_script('cleanup.sh','--delete',DENY='delete pipelineruns.tekton.dev')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('--allow-cleanup',result.stderr)
        self.assertFalse(any(c[0]=='oc' and c[-3:]==['delete','pipelineruns.tekton.dev','finished'] for c in calls))
        result,calls=self.run_script('cleanup.sh','--delete')
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertTrue(any(c[-3:]==['delete','pipelineruns.tekton.dev','finished'] for c in calls))
        self.assertFalse(any(c[-3:]==['delete','pipelineruns.tekton.dev','running'] for c in calls))

    def test_release_grants_only_scoped_access(self):
        import yaml
        result,calls=self.run_script('grant-release-access.sh',RELEASE_MISSING='1')
        self.assertEqual(result.returncode,0,result.stderr)
        objects=[o for c in calls if c[0]=='payload' for o in yaml.safe_load_all(c[1]) if o]
        self.assertEqual(len(objects),8)
        self.assertFalse(any(o['kind']=='ClusterRoleBinding' for o in objects))
        role=next(o for o in objects if o['kind']=='Role' and o['metadata']['name']=='auto-apps-release-promote')
        self.assertEqual(role['metadata']['namespace'],'auto-apps-release')
        self.assertEqual(role['rules'],[{'apiGroups':['image.openshift.io'],'resources':['imagestreams'],'resourceNames':['auto-apps'],'verbs':['get','update']}])
        self.assertTrue(any('--as=system:serviceaccount:'+NS+':auto-apps-release-publisher' in c and 'update' in c and 'auto-apps-release' in c for c in calls))
        self.assertTrue(any('--as=system:serviceaccount:automotive-dev-operator-system:ado-build' in c and '--subresource=layers' in c and 'auto-apps-release' in c for c in calls))
        self.assertFalse(any(o['kind']=='RoleBinding' and o['roleRef']['name']=='system:image-builder' for o in objects))

    def test_release_preflight_is_read_only(self):
        result,calls=self.run_script('grant-release-access.sh','--check')
        self.assertEqual(result.returncode,0,result.stderr)
        self.assertFalse(any(c[0]=='payload' for c in calls))
        result,calls=self.run_script('grant-release-access.sh','--check',RELEASE_MISSING='1')
        self.assertNotEqual(result.returncode,0)
        self.assertIn('Release namespace missing',result.stderr)
        self.assertFalse(any(c[0]=='payload' for c in calls))

    def test_release_refuses_foreign_namespace_or_stream(self):
        for env in ({'RELEASE_OWNER':'foreign'},{'RELEASE_STREAM_OWNER':'foreign'}):
            with self.subTest(env=env):
                result,calls=self.run_script('grant-release-access.sh',**env)
                self.assertNotEqual(result.returncode,0)
                self.assertIn('Refusing to adopt unrelated',result.stderr)
                self.assertFalse(any(c[0]=='payload' for c in calls))

if __name__ == '__main__':
    unittest.main()

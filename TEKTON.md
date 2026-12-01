# auto-apps – Tekton CI / Pipelines as Code

## Integration

Extract the delta into the root of the auto-apps Git repository. The archive adds
`.tekton/`, `scripts/`, `tests/ci/` and this document. It does not replace the
existing AIB manifest, production Containerfile, CMake files, RPM SPEC or
SELinux policy. Review and commit the files before triggering the first build:

```sh
tar -xzf /path/to/auto-apps-tekton.tar.gz
git add .tekton scripts tests/ci TEKTON.md
git commit -m 'ci: add ARM64 Tekton build and AutoSD runtime validation'
git push
```

The pipeline follows the supplied Tekton example's OpenShift Pipelines as Code,
Automotive Dev Operator (CAIB), Jumpstarter and QEMU architecture. Pushes to
`main` and pull requests targeting `main` trigger it. The default development
build image is **quay.io/shetze/codespaces:new**, both for the native RPM build
step and the per-run CAIB workspace. The example's separate RHADP builder,
pipeline and exporter tool images remain responsible for CAIB/Jumpstarter
orchestration. The application's runtime container is based on the same
CentOS Stream 10 ARM64 base as the existing project Containerfile.

## Pipeline stages

All six task definitions are stored in `.tekton/tasks/` and resolved from the
Git event revision. No external Tekton/Artifact Hub task catalog is required.
The project-local `auto-apps-clone` task uses Git in the configured build image
and checks out the exact event SHA, full ancestry and all advertised tags into
an empty per-run PVC. It assumes a public GitHub HTTPS repository (as used by
auto-apps); private repositories require separate checkout authentication.
It does not initialize submodules, consistent with the original pipeline.
An Artifact Hub 404 for `git-clone:0.9` occurs before a PipelineRun exists;
updating this repository's pipeline and pushing to `main` fixes that resolver
dependency without changing cluster configuration or RBAC.
Run `python3 tests/ci/test_clone_task.py` for offline regression tests.

| Task | Purpose |
| --- | --- |
| clone-repo | Fetch the event commit, full history and tags (release calculation in Makefile.rpm). |
| build-rpm | Verify exact Git SHA, clean tracked sources and ARM64; build and run CTest; build RPM and SELinux subpackage in a fresh checkout; compile CI-only read-only SOME/IP probe; record matching RPM NVRs, source RPM and binary SHA256 digests. |
| setup-jmp | Create a run-specific Jumpstarter client and a scoped Kubernetes Secret. |
| build-images | Create a run-specific CAIB workspace and RPM repository; build the app container from the exact RPM; generate a CI-only AIB manifest using pinned RPM versions in root and QM and the run-specific app OCI image; build ARM64 QEMU qcow2. |
| flash-validate | Acquire a QEMU lease; flash the exact disk image; boot; verify guest runtime with an explicit serial result marker. |
| cleanup (finally) | Release the run's lease, delete its workspace and client, and remove its client Secret. Preserve credentials if remote cleanup fails. |

The shared Tekton PVC contains `.ci-artifacts/` (RPM copies, metadata, generated
AIB manifest and flash/validation logs). No branch RPMs are published into the
shared RPM repository. The build returns `disk-image` and `app-image` task
results. OCI artifacts and ImageBuild records are retained for inspection;
configure registry retention independently. A run-specific workspace/client
name is derived from the namespace and PipelineRun name.

The CI manifest excludes the unrelated starter package `auto-app` from the
production example manifest. The test only installs the relevant auto-apps
packages; existing vsomeip, dlt, QM, other required repos and service settings
are preserved. The app container name remains `localhost/auto-apps` inside
both partitions. Dependencies are still resolved from the configured upstream
repositories: this is artifact isolation, not a fully reproducible hermetic
system build. The `codespaces:new` tag and orchestration tool tags are mutable.

## Provision, delegate access and trigger

The administrative bootstrap and the GitHub setup are intentionally separate.
Run all commands from the auto-apps repository (the GitHub URL is derived from
`origin`). No GitHub PAT is required for the administrative bootstrap.

### 1. Administrator: create the buildspace and grant access

Use an authenticated OpenShift administrator context. Obtain the exact
case-sensitive account name from the intended user's `oc whoami` output. This
can be an email-like or federated login name; it need not already have an
OpenShift `User` object. Grant access only to trusted repository operators:

```sh
oc whoami
oc whoami --show-server
scripts/grant-buildspace-access.sh alice@example.org
# Optional: allow this operator to delete PipelineRuns in this buildspace.
scripts/grant-buildspace-access.sh alice@example.org --allow-cleanup
```

The script creates or reconciles the repository's buildspace namespace, waits
for the Pipelines operator's `pipeline` ServiceAccount, installs namespaced
Role/RoleBindings, creates the endpoint ConfigMaps, precreates the webhook
Secret without credentials (only if absent), and reconciles the PaC Repository.
It preserves existing webhook credentials. Existing namespaces must have the
`app.kubernetes.io/part-of=auto-apps` label and must not belong to another
repository. Inspect an unrelated or differently labelled namespace before
adopting it; the script refuses to silently adopt it. The same command can be
run for additional users; independent hashed binding names preserve previous
user grants. Rerunning without `--allow-cleanup` does not revoke a previous
cleanup grant. The script prints exact revocation commands for each user.

The administrator can override `BUILDSPACE_NAMESPACE`, `BUILDER_NAMESPACE`,
`PAC_ENDPOINT`, `CAIB_SERVER`, `JMP_GRPC_ENDPOINT`, `JMP_LOGIN_ENDPOINT`.
The current PipelineRun uses `auto-jumpstarter`; the bootstrap rejects a
nondefault `JUMPSTARTER_NAMESPACE` to prevent inconsistent permissions. Adapt
both the PipelineRun and bootstrap if the platform uses another namespace.
Set all four endpoint variables for nonstandard routes or when console route
lookup is not permitted. Otherwise the administrator uses
`oc whoami --show-console` to derive missing endpoints. The ordinary user
reads the stored PaC endpoint and never queries the console route.
If using a namespace override, use the same `BUILDSPACE_NAMESPACE` in every
subsequent command. A changed endpoint may require removing the obsolete GitHub
webhook manually. Do not silently redirect an existing repository's webhook.

### 2. Delegated user: verify rights and configure the GitHub webhook

```sh
oc whoami
scripts/check-buildspace-access.sh
scripts/buildspace.sh
scripts/trigger-pipeline.sh main
```

`check-buildspace-access.sh` is a read-only preflight (add `--cleanup` to
check the optional deletion permission). `buildspace.sh` verifies the active
OpenShift login, exact named-resource permissions and configuration before
requesting a PAT. Authentication errors advise `oc login`; authorization errors
show the specific missing verb/resource/namespace and the administrator
command. The PAT must have the GitHub repository/webhook and PaC permissions
required by the repository's integration. Set `GITHUB_PAT` or use the hidden
interactive prompt (preferred over a command-line PAT). The script checks
GitHub webhook-list access before patching the precreated Secret, then creates
or updates the matching webhook. It keeps existing webhook signing material.
An error while writing the GitHub hook after the Secret patch is not atomic;
correct the GitHub permission or endpoint problem and rerun. No OpenShift
resource privileges are granted by the GitHub PAT.

`trigger-pipeline.sh [branch] [commit]` sends a signed push-style event for an
already pushed commit; the branch must match the PaC trigger configuration
(default `main`). For real pull requests use GitHub's normal webhook events.
View runs and logs without namespace-admin rights:

```sh
oc get pipelineruns -n buildspace-<owner>-<repository> -w
tkn pipelinerun logs -f -n buildspace-<owner>-<repository>
```

`cleanup.sh` lists completed PipelineRuns; `cleanup.sh --delete` requires the
optional cleanup grant. It never deletes all ImageBuilds in a shared namespace.
Do not prune a buildspace before investigating failed cleanup. Use exact
resource names for further CAIB/Jumpstarter cleanup.

### 3. RBAC contract: human user

All of the following permissions are granted by a `Role` and a `RoleBinding`
in **one buildspace namespace**, not through a ClusterRoleBinding. The user
needs the normal authenticated API discovery and self-access-review permissions
provided to authenticated OpenShift users. These are not added by this script.

| Resource (API group) | Names | Verbs | Purpose |
| --- | --- | --- | --- |
| configmaps (core) | auto-apps-buildspace | get | Read repository and PaC endpoint |
| repositories (pipelinesascode.tekton.dev) | `<namespace>-pac` | get | Verify the repository binding |
| secrets (core) | github-webhook-config | get, patch | Read/replace provider PAT and preserve webhook signing secret; manual trigger |
| pipelineruns, taskruns (tekton.dev) | all in this namespace | get, list, watch | Inspect execution and status |
| pods (core) | all in this namespace | get, list, watch | Locate task pods |
| pods/log (core subresource) | all in this namespace | get | Inspect task logs |
| pipelineruns (tekton.dev) | all in this namespace | delete (optional) | Remove runs via cleanup script |

No namespace creation, Role/RoleBinding management, pod creation/exec,
PipelineRun creation, arbitrary Secret read/create, cluster-wide rights, or
`admin`/`edit` role is needed for these user scripts. Kubernetes RBAC cannot
restrict top-level `create` to a resource name, which is why the administrator
precreates the webhook Secret and the ordinary setup only merge-patches it.
RBAC also cannot restrict deletion to completed PipelineRuns; the optional
Role allows deleting any PipelineRun in the buildspace, even though
`cleanup.sh` selects completed runs. The namespaced read permissions do not
restrict logs/status to specific users' runs. This is a shared project space.

**Trust boundary:** `get secrets/github-webhook-config` exposes the repository's
stored PAT and signing secret. Anyone with this operator role is trusted to
administer that integration and to submit signed events; use a scoped,
repository-specific PAT and configure PaC trusted-author/approval controls.
Do not grant this role to an untrusted external contributor or the general
`platform-users` group. A separate observer role without secret access would
be needed for such users; not provided here. No blanket group grant is made.
Existing grants from older setup scripts (including any manually added
`platform-users` edit or admin role) remain effective until explicitly removed
by the administrator. RBAC is additive; the script does not revoke unrelated
permissions or promise the user's total effective access is limited to this
role. Inspect existing bindings and user/group memberships on migration.

### 4. RBAC contract: bootstrap administrator and pipeline ServiceAccount

The bootstrap requires `cluster-admin` **or** equivalent delegated privileges:

| Scope | Required resources / actions |
| --- | --- |
| Cluster | get/create namespaces, patch namespace labels; get the two named platform ClusterRoles |
| `openshift-config-managed` | get `configmaps/console-public` if discovering endpoints (not needed when all four endpoints are explicit) |
| Buildspace | get `serviceaccounts/pipeline`; get/create/patch ConfigMaps and PaC Repository; get/create the webhook Secret |
| Buildspace RBAC | get/create/patch Roles and RoleBindings; permission to define their rules and bind the referenced Roles/ClusterRoles (already holding their permissions or appropriate `escalate`/`bind` authorization) |
| ServiceAccount verification | impersonate the buildspace pipeline ServiceAccount and its groups `system:serviceaccounts`, `system:serviceaccounts:<namespace>` and `system:authenticated`; perform self-access reviews using that identity |

These are administrative bootstrap permissions, **not** rights granted to the
human operator. Normal authentication/API discovery is also required. The
bootstrap relies on admission policies allowing these objects. The optional
`scripts/devspace.sh <username>` is a different administrative workflow from
the example; it grants namespace `admin` for a Dev Spaces namespace and is
not required for the buildspace. It is not covered by the delegated user role.

The `pipeline` ServiceAccount is a separate identity. The bootstrap binds the
existing platform ClusterRoles `pipelines-access-role` and
`jumpstarter-access-role` locally, as in the supplied example, and adds a local
Role for `create/get/delete` of dynamic per-run client Secrets. These Secrets
cannot be limited by RBAC name prefixes. The ServiceAccount is therefore
trusted with the namespace's secrets and should run only approved CI code.
A RoleBinding referencing a ClusterRole is still namespaced; it does not
confer privileges in the shared builder or Jumpstarter namespace. After
creating the human grant the bootstrap checks the actual ServiceAccount's
`create/get/delete` on local Secrets and `clients.jumpstarter.dev` in
`auto-jumpstarter`, using impersonation. Missing rights are reported; the
script exits nonzero and tells the administrator that the user grant has
already been installed but runtime access is not verified. Do not rerun with
a broader human role to work around this error.

The exact rules of the two platform ClusterRoles and the CAIB API authorization
mechanism are external to this repository. Inspect them on the installed
cluster, as administrator:

```sh
oc get clusterrole pipelines-access-role jumpstarter-access-role -o yaml
oc -n auto-jumpstarter get rolebindings
oc -n automotive-dev-operator-system get rolebindings
```

The platform administrator must configure any missing service-side access,
including Jumpstarter client lifecycle and lease policy, CAIB workspace and
image-build access, internal registry access, SCC/admission and storage. The
bootstrap deliberately does not install a ClusterRoleBinding or grant blanket
rights to other shared namespaces. The direct Kubernetes access checks are not
a complete test of provider authentication or authorization; the first real
PipelineRun remains necessary. The actual external-role rules and provider
versions were not available in the delivery environment.

### 5. Migration from the original setup

Extract the access-update archive into the same project root, commit it, and
have an administrator run `grant-buildspace-access.sh` once for each intended
operator. The old webhook and Secret are retained if present. Inspect previous
RoleBindings (including legacy `platform-users` grants) before revoking them.
This change replaces the former single-script privileged setup; neither an
ordinary user nor an administrator must enter a PAT to run the grant script.

## Validation contract

The build checks the project's CMake/CTest suite, the CI manifest
transformation tests and the SELinux packaging regression tests
(`tests/ci/test_selinux_packaging.py`). The guest checks, as root on the demo QEMU target:

- expected commit metadata, ARM64 architecture, automotive SELinux policy,
  enforcing mode before and after the validation;
- installed root RPM database queries without header/signature diagnostics,
  a readable Bash RPM and vSomeIP policy RPM, a provider of `/bin/sh`, an
  executable shell, and dependency checks of Bash, auto-apps,
  auto-apps-selinux and vsomeip3-selinux;
- identical expected RPM NVRs on root, in QM and the running application
  containers, and SHA256 equality for executable and IPC configuration copies;
- matching source-RPM identity and the SHA256 hash of the policy payload;
  exactly one enabled auto-apps module at priority 200 in the automotive store,
  an enabled vSomeIP module, and CIL equality between the stored auto-apps
  module and the shipped `.pp` (converted on the target using the same HLL
  converter); all five live allow permissions implicated in the Multimedia
  OFFLINE regression;
- active root and QM systemd units (including both native resource agents and
  both socket units);
- both private resource sockets listening as Unix sequential-packet sockets
  with mode 0600;
- actual controller status events over SOME/IP: two distinct consecutive valid
  snapshots for QM, Engine, Multimedia and Sensors; current health telemetry,
  no UNKNOWN/OFFLINE/TIMEOUT/PENDING for MemoryMax, CPUWeight and CPU affinity.
  Normal or intentionally degraded demo health is accepted, failed/stale is not.

The probe uses the unused Multimedia client identity (0x1002) in this headless
CI run. It does not issue SET commands, disable SELinux, restart services, or
modify resource settings. Do not run the ncurses client simultaneously with it.
Failures produce guest service logs, SELinux AVCs and socket/telemetry context.
This is a boot/resource/communication smoke test, not a complete functional
safety or performance test. Video, interactive tuning, reverse camera, and
stress tests are not part of this initial gate.

The RPM/header and policy-store checks run before waiting for services, so a
missing module or unreadable Bash header is reported directly. A skipped RPM
header is a failure even if RPM exits zero. These checks use normal RPM
verification settings and never pass `--nosignature`, `--nodigest` or
`--nodeps`. This is not a new cryptographic package-signing infrastructure:
locally built RPMs are not necessarily signed, and these checks do not prove
that every package has a trusted signature. For the packaging migration and
manual diagnosis see [SELINUX-PACKAGING.md](SELINUX-PACKAGING.md).

## Cluster prerequisites / first-run checks

- OpenShift Pipelines and PaC, CAIB/Shipwright with workspace and internal OCI
  registry support, Jumpstarter and QEMU exporter with `type=virtual,device=qemu`.
- Native ARM64 build nodes with `auto.node-role/builder=true`, writable shared
  PVC (4 GiB requested), permissions/SCC suitable for the tool images and the
  catalog clone task. The supplied `codespaces:new` image must actually contain
  an ARM64 toolchain with the project's SPEC BuildRequires, RPM/SELinux tooling,
  PyYAML, Git and `createrepo_c`. The scripts fail on missing mandatory tools.
- The CAIB CLI available in the example's `ghcr.io/rhadp/builder:latest` must
  support `workspace create --arch --image --client`, `workspace sync/exec`,
  `container build --internal-registry` (quiet image reference output), and
  `image build-dev --workspace --client --format qcow2 --internal-registry`.
  The CAIB workspace must expose `/workspace/src` and `/workspace/export` to
  the build, and the AIB and exporter services must have access to their
  internal registry artifacts. Verify these contracts on the installed version.
- The Jumpstarter exporter image must provide `oc`, `jmp`, `j`, Python/pexpect,
  flasher and power drivers, and a serial driver exposing `j serial pipe -i`.
  Override the PipelineRun `console-driver` param if the driver's name differs.
  The existing AIB manifest configures the demo root password `password`;
  the serial adapter assumes this and a getty/root shell. For a different
  manifest supply the appropriate password via a protected environment binding
  (`AUTO_APPS_CI_ROOT_PASSWORD`) and adjust the adapter if the console differs.
- The cluster's example `pipelines-access-role` and `jumpstarter-access-role`
  must already exist; see the RBAC contract above. The example's `--insecure-tls --unsafe` Jumpstarter client
  setup is retained for the lab deployment; revisit these flags and all mutable
  image tags before production use. PR code can execute with the buildspace
  service-account permissions: enforce trusted-author/approval rules in PaC.

## Local verification performed on the supplied snapshot

- Parsed all six Tekton YAML files and checked local task parameter/workspace
  references; Bash syntax checked setup scripts and embedded Tekton scripts.
- Python source compiled for syntax; 4 new manifest generator tests passed;
  12 existing Python deployment/configuration tests passed.
- No live OpenShift/CAIB/Jumpstarter execution, ARM64 RPM build, C++ probe build
  or QEMU boot was possible in the delivery environment. The first actual
  PipelineRun is therefore the integration test for the external tooling and
  target runtime. Do not treat the local checks as evidence of a passing run.

## Access-management regression checks

Run `python3 -m unittest discover -s tests/ci -p 'test_buildspace_access.py'`
for the offline mock-CLI checks of login, denied permissions, namespace-scoped
RBAC, endpoint discovery and secret handling. These do not connect to a real
cluster or GitHub and do not establish that the external platform roles work.

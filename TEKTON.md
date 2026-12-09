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
build image is **quay.io/shetze/codespaces:new** for checkout and the already
working native RPM build. The OCI build resolves the operator-provided `openshift-pipelines/buildah`
Task using the Tekton cluster resolver. The platform controls its Buildah
image and execution settings.
The CAIB workspace uses the platform default toolchain image, not Codespaces.
The example's separate RHADP builder,
pipeline and exporter tool images remain responsible for CAIB/Jumpstarter
orchestration. The application's runtime container is based on the same
CentOS Stream 10 ARM64 base as the existing project Containerfile.

## Pipeline stages

Seven project-local task definitions are stored in `.tekton/tasks/` and resolved
from the Git event revision. The eighth Task, `buildah`, is resolved from
`openshift-pipelines` by Tekton. No external Tekton/Artifact Hub catalog is
required.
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
| build-container | Build the application OCI image directly with Buildah from `.ci-artifacts/app-context`, push a per-run tag to the internal OpenShift registry, return the actual pushed digest. |
| setup-jmp | Create a run-specific Jumpstarter client and a scoped Kubernetes Secret. |
| build-images | Create a run-specific CAIB workspace and RPM repository; consume the Buildah image digest; generate a CI-only AIB manifest using pinned RPM versions in root and QM and the immutable app image; stage byte-exact validation files via relative `source_path`; build ARM64 QEMU qcow2. |
| flash-validate | Acquire a QEMU lease with the explicit client config; flash the exact disk image; boot; synchronize and verify the guest clock; verify the installed validator and build metadata against the workspace; verify guest runtime with an explicit serial result marker; return the validated revision. |
| publish-release | Only on a validated push to main: promote the exact application image digest into the separate release namespace, update the versioned release tag and rolling aliases. |
| cleanup (finally) | Release the run's lease, delete its workspace and client, and remove its client Secret. Preserve credentials if remote cleanup fails. |

The shared Tekton PVC contains `.ci-artifacts/` (RPM copies, metadata, generated
AIB manifest, byte-exact `validate-target.sh` copy and flash/validation logs). No branch RPMs are published into the
shared RPM repository. The build returns `disk-image` and `app-image` task
results. The standard Buildah Task publishes `IMAGE_URL` and `IMAGE_DIGEST` results.
The pipeline constructs the immutable application reference from the latter. Successful main builds also produce `release-image` and `release-tag` task results. OCI artifacts and ImageBuild records are retained for
inspection; configure registry retention independently. A run-specific workspace/client
name is derived from the namespace and PipelineRun name.

The CI manifest excludes the unrelated starter package `auto-app` from the
production example manifest. The test only installs the relevant auto-apps
packages; existing vsomeip, dlt, QM, other required repos and service settings
are preserved. The app container name remains `localhost/auto-apps` inside
both partitions. Dependencies are still resolved from the configured upstream
repositories: this is artifact isolation, not a fully reproducible hermetic
system build. The `codespaces:new` and orchestration tool tags are mutable.
The standard Buildah Task and its image are platform-managed and can change
with a Pipelines operator upgrade; record the resolved Task and image digest
for controlled deployments.

For the release-enabled pipeline, run the separate release provisioning script
before pushing the update (see [Release promotion](#release-promotion)).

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
# If Jumpstarter runtime access is missing, the bootstrap stops after the
# local grants. Review the shared-namespace trust boundary below, then:
scripts/grant-jumpstarter-access.sh
scripts/grant-jumpstarter-access.sh --check
scripts/grant-buildspace-access.sh alice@example.org
# Optional: allow this operator to delete PipelineRuns in this buildspace.
scripts/grant-buildspace-access.sh alice@example.org --allow-cleanup
```

The script creates or reconciles the repository's buildspace namespace, waits
for the Pipelines operator's `pipeline` ServiceAccount, installs namespaced
Role/RoleBindings, creates the endpoint ConfigMaps, precreates the webhook
Secret without credentials (only if absent), and reconciles the PaC Repository.
It verifies the Jumpstarter runtime access through `grant-jumpstarter-access.sh --check`,
and then invokes `grant-container-build-access.sh` to provision the dedicated
Buildah identity and registry permissions described below. If the Jumpstarter
check fails, the local configuration is retained; explicitly provision the
shared-namespace grant and rerun the bootstrap.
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
check the optional deletion permission). It also verifies that the buildspace
appears in the actual OpenShift Project API list and that project details can
be read, using the current user's identity. This is separate from permission
checks for known namespaced resources. A signed PaC webhook may work even when
the project is missing from the console's project selector. If visibility is
missing, the administrator should rerun `grant-buildspace-access.sh <user>`;
allow the project authorization cache to refresh, then rerun the preflight
and reload the console. Do not grant cluster-wide namespace list/get rights
or an admin/edit role to repair project visibility. `buildspace.sh` verifies the active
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
| namespaces (core) | this buildspace only | get | OpenShift Project API's namespaced authorization review |
| projects (project.openshift.io) | this buildspace only | get | Read OpenShift project metadata |
| configmaps (core) | auto-apps-buildspace | get | Read repository and PaC endpoint |
| repositories (pipelinesascode.tekton.dev) | `<namespace>-pac` | get | Verify the repository binding |
| secrets (core) | github-webhook-config | get, patch | Read/replace provider PAT and preserve webhook signing secret; manual trigger |
| pipelineruns, taskruns (tekton.dev) | all in this namespace | get, list, watch | Inspect execution and status |
| pods (core) | all in this namespace | get, list, watch | Locate task pods |
| pods/log (core subresource) | all in this namespace | get | Inspect task logs |
| pipelineruns (tekton.dev) | all in this namespace | delete (optional) | Remove runs via cleanup script |

The metadata rules are deliberately part of the existing namespaced operator
Role, not a ClusterRoleBinding. OpenShift evaluates project membership using
`get namespaces` with the project's namespace context. That is not equivalent
to granting ordinary cluster-scoped `oc get namespaces` access. The normal
OpenShift authenticated-user permissions provide the filtered project list;
the actual project list is the verification contract. No blanket `view` role
is added; further console panels may require separate, justified permissions.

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
creating the human grant the bootstrap calls the read-only Jumpstarter runtime
check described below. It checks the actual ServiceAccount using impersonation.
Missing rights are reported; the bootstrap exits nonzero and tells the
administrator that the user grant is already installed. Do not rerun with a
broader human role to work around this error.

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

### 4a. Jumpstarter runtime provisioning (explicit administrator opt-in)

The `setup-jmp` task runs `jmp admin create client ... --out <file>` as
`system:serviceaccount:<buildspace>:pipeline`. It creates a Client CR in
`auto-jumpstarter`, reads it until its credentials are available, retrieves the
referenced Secret and reads the CA certificate ConfigMap (current upstream
Jumpstarter implementation). The final task deletes the Client. The local
`jumpstarter-access-role` binding in the buildspace does not authorize these
operations in `auto-jumpstarter`.

For an existing buildspace, no webhook reconfiguration is needed. With an
administrator context, run from the project root:

```sh
scripts/grant-jumpstarter-access.sh --check
# If denied, review the following trust boundary before granting access:
scripts/grant-jumpstarter-access.sh
scripts/grant-jumpstarter-access.sh --check
scripts/grant-container-build-access.sh --check
scripts/grant-release-access.sh --check
```

The grant script checks the buildspace label, PaC URL, pipeline ServiceAccount
and configured Jumpstarter namespace. It creates a per-buildspace Role and
RoleBinding in `auto-jumpstarter` only. It never grants rights to a human user,
installs a ClusterRoleBinding, or binds the broad platform Jumpstarter role
in the shared namespace. The exact additional permissions are:

| Resource in `auto-jumpstarter` | Verbs |
| --- | --- |
| clients.jumpstarter.dev | create, get, delete |
| secrets | get |
| configmaps/jumpstarter-service-ca-cert | get |

The read-only `--check` also verifies create/get/delete of Secrets in the
buildspace. It does not read or print credential Secret contents. It does not
validate the CAIB API or Jumpstarter gRPC lease policy.

**Shared namespace trust boundary:** ordinary Kubernetes RBAC cannot limit
these dynamic Client and credential Secret names by prefix or ownership. This
Role therefore permits getting any named Secret and creating/getting/deleting
any Client in `auto-jumpstarter`. This may expose other clients' or platform
credentials; the existing CLI workflow is only appropriate for explicitly
trusted CI identities in an isolated demo environment. Review PaC admission
and trusted-author/PR policies before applying the grant. For untrusted or
multi-tenant workloads, use a dedicated Jumpstarter namespace (requires an
explicit pipeline/endpoint migration) or a trusted service that mediates
client provisioning and returns only the run's credentials. Do not apply
this grant in such an environment without that isolation. The script prints
commands to revoke only its own Role and RoleBinding. Existing external
bindings are not removed.

The delegated user runs `check-buildspace-access.sh` with their own context;
that script verifies only the human operator. All three administrative
`--check` commands require an administrator or equivalent privileges,
including ServiceAccount/group impersonation. A namespace-read denial for
an ordinary user is expected and is not grounds for elevating that user.

### 5. Migration from the original setup

Extract the access-update archive into the same project root, commit it, and
have an administrator run `grant-buildspace-access.sh` once for each intended
operator. The old webhook and Secret are retained if present. Inspect previous
RoleBindings (including legacy `platform-users` grants) before revoking them.
This change replaces the former single-script privileged setup; neither an
ordinary user nor an administrator must enter a PAT to run the grant script.

## Platform-standard Buildah container builds (no Shipwright)

### Migration of an existing buildspace

Extract the standard-Buildah update into the existing repository. Remove the
obsolete project-local Task and script explicitly; extracting an archive
cannot delete existing files. The regression tests require these deletions.
Use the same OpenShift administrator context and repository/`BUILDSPACE_NAMESPACE`
as for the original installation before pushing the new PipelineRun definition:

```sh
tar -xzf /path/to/auto-apps-tekton-standard-buildah-update.tar.gz
git rm --ignore-unmatch .tekton/tasks/auto-apps-build-container.yaml scripts/ci/build-container.sh
unset BUILDAH_SCC
oc whoami
scripts/grant-container-build-access.sh
scripts/grant-container-build-access.sh --check
python3 tests/ci/test_buildah_pipeline.py
python3 tests/ci/test_clone_task.py
# Review, commit and push the update; the existing PaC webhook starts the run.
```

This returns the Buildah ServiceAccount's existing namespaced SCC grant to
`pipelines-scc`. It does not create, modify or delete any cluster SCC. Any SCC
created during user namespace experiments or legacy `auto-apps-registry-ca`
ConfigMap is no longer needed by this pipeline. They are intentionally not
deleted automatically: inspect other consumers before removing them. Any
extra grants added outside the setup script are not revoked automatically.
Cancel any stalled old PipelineRun before starting another run. Existing
PipelineRuns retain their original definitions.

This is the administrative step for the standard Buildah migration. Separately provision release promotion as described below. Do not
rerun `buildspace.sh`, change the GitHub PAT, install Shipwright, or alter the
CAIB workspace image allowlist. Fresh installations run the same migration
from `grant-buildspace-access.sh`. The ordinary operator's role is unchanged;
`check-buildspace-access.sh` checks human rights, whereas the administrator's
`--check` verifies the two runtime identities without mutating resources.

The migration checks the existing namespace label and PaC Repository URL.
It reads the AIB namespace from `builder-devspaces-config` (default
`automotive-dev-operator-system`). It assumes the actual AIB build pods use
`ado-build`, as in current Automotive Dev Operator upstream. Verify the
installed version instead of granting rights to every service account:

```sh
oc -n automotive-dev-operator-system get sa
oc -n automotive-dev-operator-system get pipelineruns \
  -o custom-columns=NAME:.metadata.name,SA:.spec.taskRunTemplate.serviceAccountName
# If the installed version uses a different AIB build identity, set it explicitly:
AIB_SERVICE_ACCOUNT=actual-aib-service-account scripts/grant-container-build-access.sh
AIB_SERVICE_ACCOUNT=actual-aib-service-account scripts/grant-container-build-access.sh --check
```

`AIB_NAMESPACE` can override the default only if consistent with the existing
builder configuration. The selected identity must exist. The script does not
install an operator or guess an alternate identity if its default is missing.
The administrator must be able to read the installed `openshift-pipelines/buildah`
Task and resolver configuration (if present in the Pipelines namespace), the
registry service, SCC, named ClusterRoles, AIB ServiceAccount and buildspace
resources; create/apply the namespaced ServiceAccount, ImageStream, Role and
RoleBindings;
use/bind the respective permissions, and impersonate both service accounts
with their normal authenticated groups for authorization checks. The user
never needs these administrative rights. All newly written objects are in
the project buildspace.

### Identities, security and registry

| Resource / identity | Scope / purpose |
| --- | --- |
| `auto-apps-container-builder` ServiceAccount | Used only by the `build-container` PipelineTask via `spec.taskRunSpecs[].serviceAccountName` (Tekton v1). |
| `auto-apps-container-build-scc` Role and RoleBinding | Grant `use` of the existing `pipelines-scc` only to the dedicated SA in the buildspace. |
| `auto-apps-container-image-builder` RoleBinding | `system:image-builder` to the new SA in the buildspace. |
| `auto-apps-container-image-puller` RoleBinding | `system:image-puller` in the buildspace to the named AIB SA in the builder namespace. |
| `auto-apps` ImageStream | All run-specific application image tags in the buildspace. |

The role bindings do not confer permissions in the shared builder namespace
and do not change the default `pipeline` SA. Registry roles apply to the
project namespace, not just one ImageStream. Other pre-existing grants remain
effective. The setup checks SCC authorization and registry layer get/update
(builder) and get (AIB puller) with SA impersonation. It rejects a privileged
SCC or one incompatible with the standard Task's UID/capability requirements,
including an SCC requiring a pod user namespace. No custom SCC is required.

The `build-container` PipelineTask uses the Tekton cluster resolver with
`kind=task`, `name=buildah`, `namespace=openshift-pipelines`. Its input contract
was checked against the installed Task: `IMAGE`, `DOCKERFILE`, `CONTEXT`,
`BUILD_EXTRA_ARGS`, `TLS_VERIFY` and `SKIP_PUSH`; results `IMAGE_URL` and
`IMAGE_DIGEST`; required workspace `source`. It uses the platform default
storage driver (`vfs` in the inspected Task). The Buildah step requests
`SETFCAP` but not `privileged: true`. No CRI-O user namespace annotations,
`hostUsers` override, custom SCC annotation or project-local Buildah script
are used. This intentionally uses the supported standard-Task security
model, not the stronger native pod user namespace isolation attempted
previously. Do not change the cluster SCC or grant privileged rights if the
next run fails. The preflight checks the Task interface and known resolver
configuration before changing Buildah grants. It never enables a disabled
resolver or changes cluster namespace policy automatically.

The source workspace contains the generated `.ci-artifacts/app-context` and
its `Containerfile`; the build is explicitly `linux/arm64`. The standard Task
uses the dedicated ServiceAccount's Tekton-initialized Docker credentials
for the internal registry. The optional `dockerconfig` workspace is omitted
intentionally; do not copy credentials into the source PVC. `TLS_VERIFY=true`
and `SKIP_PUSH=false` are explicit. The platform's standard credential and
CA injection must work, including trust of the internal registry certificate.
The setup warns if the ServiceAccount has no linked credentials, but a
successful RBAC preflight cannot prove that the correct credentials and CA
reach the Buildah process. If push fails, inspect the actual TaskRun and pod,
then fix the platform credential/CA integration (or bind an appropriately
scoped Docker config Secret using the optional workspace). Do not disable TLS
verification. No project-local registry CA ConfigMap is mounted anymore.

### Artifact identity and AIB handoff

The build image is tagged `auto-apps:run-<PipelineRun UID>` in the current
buildspace's internal registry. The standard Task returns the digest of the
pushed image as `IMAGE_DIGEST`. The `build-images` task receives the reference
`image-registry.openshift-image-registry.svc:5000/<buildspace>/auto-apps@sha256:...`
constructed from that result and the same namespace/repository as the push.
The AIB task accepts only an immutable digest from that project repository. The
existing manifest generator writes `source`, `digest`, and
`name: localhost/auto-apps` to both root and QM. It does not resolve `latest`
from a shared application repository. The platform's AIB build must use its
own registry credentials for the pull (current upstream ADO sets up cluster
SA auth and passes `BUILDAH_REGISTRY_AUTH_FILE`); granting the pull Role alone
does not prove the installed AIB version can pull a private image by digest.
No application image credentials are inserted into the generated manifest.

The remaining CAIB steps are unchanged in purpose: create a default workspace,
sync both RPMs, create the local repository, and submit `caib image build-dev`
to build the qcow2. Shipwright API and `caib container build` are no longer
used. The new stage has a 40 minute timeout; overall PipelineRun timeout is
5h (tasks 4h45m, finally 15m, including the 10 minute promotion task). The existing cleanup retains application tags
and does not delete unrelated registry artifacts.

### First-run diagnostics

```sh
NS=buildspace-shetze-auto-apps
oc -n "$NS" get pipelineruns,taskruns,pods
oc -n "$NS" get imagestream auto-apps
oc -n "$NS" get istag
# With the Buildah task pod name from the list:
oc -n "$NS" describe pod <build-container-pod>
oc -n "$NS" logs <build-container-pod> -c step-build
oc -n openshift-pipelines get task buildah -o yaml
oc -n openshift-pipelines get cm resolvers-feature-flags cluster-resolver-config -o yaml
```

The Pipelines operator manages the Buildah image. The inspected Task pins its
RHEL 9 Buildah image by digest. The image must support ARM64 and the node
must be able to pull it from `registry.redhat.io`. If the step cannot be
scheduled or its image cannot be pulled, inspect the pod events and its
ServiceAccount imagePullSecrets. For internal registry push errors, check the
standard Tekton Docker credential injection and service CA bundle. If the
build succeeds but the AIB pull fails, verify the actual AIB pod
ServiceAccount, registry credentials and private image support on the
installed operator/AIB version; retain the run's image and digest for
diagnosis.

A failure before creation of the build-container pod can be a cluster
resolver issue rather than a Buildah issue. Inspect the TaskRun conditions,
ResolutionRequests and the operator-managed resolver configuration. The
resolver namespace may vary by installation. Neither the builder SA nor the
human operator needs write access to the shared Task.

A previous `ContainerBuild` CR stuck without status is not automatically
removed by this migration. It belongs to the old CAIB path and may have an
associated registry auth Secret. Inspect and remove only that exact obsolete
resource as administrator if it is no longer needed, according to the
installed operator's cleanup behavior.

## Release promotion

### Provisioning (administrator, once per buildspace)

The release namespace is **`auto-apps-release`**, containing ImageStream
`auto-apps`. This is a separate project in the existing OpenShift integrated
registry, not a second registry. It is explicitly bound to the originating
buildspace and Git repository. The administrator must opt in to this migration;
it is not performed by the ordinary buildspace setup or webhook script.

```sh
# In the auto-apps Git repository, using an administrator context:
scripts/grant-release-access.sh
scripts/grant-release-access.sh --check
```

If the AIB pods use an identity other than `ado-build`, set
`AIB_SERVICE_ACCOUNT` consistently with `grant-container-build-access.sh`.
The script does not change SCCs, the normal pipeline or Buildah identity,
existing releases, the webhook or GitHub PAT. It creates the namespace and
ImageStream only when absent and refuses to adopt unrelated objects.

| Identity | Permission |
| --- | --- |
| `auto-apps-release-publisher` (in buildspace) | `get` on the source ImageStream `auto-apps` and its `layers` subresource; `get,update` on the single pre-created release ImageStream `auto-apps` |
| Actual AIB build ServiceAccount (default `automotive-dev-operator-system/ado-build`) | `system:image-puller` within `auto-apps-release` |
| Buildah ServiceAccount | No additional access to the release namespace |
| Human operator | No additional access by default; grant read or pull access separately if needed |

Bootstrap requires an administrator who can create the namespace and named
resources, create/bind the corresponding namespaced Roles, bind the puller
ClusterRole, and impersonate the publisher and AIB identities for the access
checks. `--check` is read-only. The ordinary `pipeline` and Buildah identities
are not granted release write access. Permissions are additive; audit any
pre-existing grants independently.

**Trust boundary:** the PaC `when` expressions and the validation result are
workflow gates, not a security boundary against malicious CI code. The
publisher identity is in the buildspace and can update the named release
ImageStream, including its tags. Only enable release publication for trusted
repository authors/CI definitions. Protect `main` and restrict PaC PR execution
to trusted contributors; the supplied source-provenance workflow is not a
secure environment for arbitrary third-party PR code. For untrusted PRs use a
separate trusted release pipeline/namespace and admission controls that prevent
PR-created workloads from selecting the publisher identity. The script does not
change cluster-wide PaC policy or grant access to external contributors.

### Promotion semantics

`publish-release` is an ordinary task (not `finally`). It runs after successful
`flash-validate` on a `push` to `main` only. Pull-request runs validate but do not
promote. `flash-validate` returns `validated-revision` only after the actual
guest success marker has been checked. The promotion verifies that revision,
RPM metadata, run-specific source tag and the immutable digest supplied by AIB.
No second container build is performed.

The destination ImageStream receives:

- `release-<version_release>-<first 16 digest hex characters>`: retained tag
  identifying the validated RPM version and exact image (e.g.
  `release-0.4-24.el10-5aab3028c0a97694`). It is never repointed to different
  content by the script; the digest suffix avoids ordinary rebuild collisions.
- `release` and `stable`: rolling aliases for the most recently promoted
  successful main run. Both are advanced together in the ImageStream spec.
  An older commit that completes or is rerun later can become stable; this
  policy means last successful promotion, not highest Git/RPM version. Use the
  retained tag or digest for reproducible deployments.

The script updates ImageStream `spec.tags` with `ImageStreamImage` references to
an exact digest and `referencePolicy: Local`, using the current resourceVersion
for optimistic concurrency. This uses the same OpenShift ImageStream tagging
mechanism as `oc tag`; it does not push new layers or copy/rebuild the image.
It preserves earlier release tags and their provenance annotations. It checks
that all three tags resolve in ImageStream status to the expected digest before
returning success. On overlapping promotions, the later successful spec update
wins; if another promotion overtakes the status check, the older task reports
a failure rather than forcing the aliases back. A failed reconciliation may
leave desired tags in spec; inspect status and fix the cause before consuming.
The source tags are not deleted by the pipeline. Retain the release tags and
configure registry pruning/retention accordingly. This is same-cluster storage,
not an independent backup; test pulls from the destination namespace on the
installed registry before deleting any source project or tags.

The task records Git SHA, RPM version, PipelineRun name and validated disk
reference as annotations on each tag. The disk reference is provenance, not a
promise that CAIB retains the disk indefinitely. Promotion happens before the
existing `finally` cleanup. A cleanup failure can therefore make the overall
PipelineRun fail even though runtime validation and publication succeeded.

### Use the released application image in a regular CAIB build

```sh
oc -n auto-apps-release get istag
oc -n auto-apps-release get imagestream auto-apps -o json | jq '.spec.tags'
DIGEST=$(oc -n auto-apps-release get istag auto-apps:stable -o jsonpath='{.image.metadata.name}')
printf '%s\n' "$DIGEST"
```

In **both** `content.container_images` and `qm.content.container_images` of
your production manifest, replace the `localhost/auto-apps` entry with:

```yaml
- source: image-registry.openshift-image-registry.svc:5000/auto-apps-release/auto-apps
  tag: stable
  name: localhost/auto-apps
```

Prefer `digest: sha256:...` instead of `tag: stable` for a controlled build.
Keep the other container images and the internal `localhost/auto-apps` name.
The AIB builder pulls with its own configured registry credentials. This
migration does not modify `auto-apps.aib.yml` or the CI manifest generator.

**RPMs are not published by this change.** A production OS build must also
obtain the matching application and SELinux RPM versions from a persistent RPM
repository (or another deliberately retained export). Read the version from the
release tag annotations and pin the exact NVRs in root and QM. The current CI
workspace is deleted in cleanup; do not assume the release image tag also
publishes the two RPMs. The CI controller probe remains inside the released
container because the validated image is published unchanged. The retention of
other OS dependencies/lockfiles is outside this change.

### Jumpstarter validation and cleanup

`JMP_CLIENT_CONFIG` is still set for compatibility, but lease acquisition,
both `jmp shell` calls and lease deletion now pass `--client-config` explicitly.
This avoids relying on the CLI version's environment variable support or a
default client in the isolated temporary HOME. The isolated HOME remains
intentional: do not forward unrelated Tekton registry credentials to the
exporter. CAIB workspace creation and the QEMU test itself are unchanged.

Run `python3 tests/ci/test_release_promotion.py` (requires `jq` and PyYAML) and
`python3 tests/ci/test_buildspace_access.py` to check the workflow and grant
contracts offline. Mocked ImageStream status does not establish that the real
registry can serve a destination digest or that the exporter can acquire its
lease; confirm both in the next actual pipeline run.

## Validation contract

The build checks the project's CMake/CTest suite, the CI manifest
transformation tests, SELinux packaging regression tests
(`tests/ci/test_selinux_packaging.py`) and direct Buildah task wiring and
artifact-handling tests (`tests/ci/test_buildah_pipeline.py`), plus the
mocked qmc migration/target checks (`tests/ci/test_qmc_target_validation.py`)
and the serial preflight/provenance checks (`tests/ci/test_boot_test.py`,
standard library only, with simulated serial commands and clock).
The image requires a qmc-capable QM package and a matching AIB/CAIB builder.
An older builder that generates legacy outer `qm.container.d/*.conf` files
will fail the QM startup migration guard; fix the image-builder integration,
not the application Quadlets.
The CI manifest copies the RPM-stage `.ci-artifacts/metadata.json` and the
checked-out `scripts/ci/validate-target.sh` (staged as
`.ci-artifacts/validate-target.sh`) through relative `source_path` references.
Neither file is embedded as inline YAML `text`: AIB would expand its manifest
variables inside inline text, including Bash's `$name` to `auto-apps`.
The original metadata is not reserialized. CAIB must support uploading local
manifest file references from the generated manifest's directory.

After serial login, `boot_test.py` performs mandatory preflight checks before
executing the guest validator:

- read the guest's UTC epoch and log its offset from the pipeline pod clock;
  if the absolute offset exceeds five seconds, set the guest system clock
  to a fresh pipeline epoch via `date -u -s @<epoch>`;
- re-read the guest clock, require an absolute offset of at most five seconds,
  and fail if either read, clock adjustment or read-back verification fails;
- compare both installed files (`/usr/libexec/auto-apps-ci-validate.sh` and
  `/etc/auto-apps-ci-build.json`) with SHA256 expectations calculated from the
  original workspace script and RPM metadata (including its expected revision),
  never from hashes supplied by the built image. Missing files, unexpected
  bytes, serial timeout or nonzero remote status stop validation;
- only then execute the verified guest script. Separate random result markers
  distinguish actual command status from the echo of serial input.

The clock fix is deliberately scoped to the disposable test guest. It assumes
the pipeline node clock is correct, requires neither RTC nor guest NTP, and
never writes a hardware clock. It does not repair the QEMU exporter's boot-time
clock configuration. An earlier guest clock caused RPM to reject signatures
created after that clock's date despite correct header digests; clock correction
restores normal verification without suppressing any RPM diagnostics.
These file hashes are an integrity/provenance check against pipeline artifacts,
not an attestation of an untrusted guest or its `sha256sum` executable.

The guest checks, as root on the demo QEMU target:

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
  converter); live allow permissions for the QM-local resource proxy and
  the new QM routing host (including cross-partition stream connectto,
  vSomeIP lock file and socket lifecycle);
- a qmc-based outer QM launcher (no legacy outer Quadlet configuration,
  including vendor/AIB-generated files); actual launched OCI bind mounts for
  `/run/ipc`, `/run/vsomeip` and `/run/dlt`, plus shared vSomeIP/DLT socket
  device/inode identity across Root and QM and the router's filesystem view
  (Root `stat -L /proc/<router-host-pid>/root/run/vsomeip/vsomeip-0`); the router
  also has to hold the listening kernel socket FD inside its own Podman
  container. Inspect the router's filesystem from Root: `stat` executed in
  `qm_container_ipc_t` was denied `getattr` on the `qm_file_t` socket. Do not
  broaden application SELinux permissions solely for the diagnostic;
- initial `qm.service` MemoryMax around 40% of host RAM (one percentage point
  tolerance), the corresponding kernel `memory.max`, CPUWeight=idle, and no
  independent finite qmc payload memory cap; log the actual cgroup and slice;
- a single QM `routingmanagerd` process, with both Root routing units masked
  and inactive, and no Root client dependency on QM or those units;
- controlled cold client startup on the **disposable CI guest**: stop QM,
  verify no router process or routing socket, stop/start Engine, Sensors and
  Controller, check their application logs and stable invocation IDs and
  container PIDs for 10 seconds, then start QM. Search the complete log of
  each newly started container: repeated reconnect warnings can displace the
  startup marker from the last 500 lines. Require Engine to start and remain
  held in Parking during the outage. Require those same client instances
  to survive QM startup and the subsequent protocol probe;
- active Root and QM application/resource helper units and their private
  resource socket units (plus the host DLT socket); use `qmc exec` to reach
  the outer QM environment, retaining `podman exec` for inner containers;
- both private resource sockets listening as Unix sequential-packet sockets
  with mode 0600; the QM-local socket is absent on Root. The shared `/run/ipc`
  mount is not proof of isolation of the Root socket pathname from QM; DAC
  and SELinux restrictions remain necessary;
- actual controller status events over SOME/IP: two distinct consecutive valid
  snapshots for QM, Engine, Multimedia and Sensors; current health telemetry,
  no UNKNOWN/OFFLINE/TIMEOUT/PENDING for MemoryMax, CPUWeight and CPU affinity.
  Normal or intentionally degraded demo health is accepted, failed/stale is not.
  Engine and Multimedia must both report effective CPU affinity `0x2` (CPU 1)
  for the supplied two-vCPU contention baseline. The read-only probe must
  also receive the Engine mode `Parking=3` and parking hold `ON=1` after QM
  starts. It does not release the hold.

The probe uses the unused Multimedia client identity (0x1002) in this headless
CI run. The protocol probe does not issue SET commands or change SELinux or
resource settings. The preceding controlled cold-start test intentionally
stops/starts QM and the three Root client units and must only be run on a
fresh disposable CI guest. The serial guest test timeout is 660 seconds and
the outer validation shell timeout is 1100 seconds (including up to 60 seconds
of serial preflight command deadlines). The default lease is 30 minutes in
both the Task and Pipeline; the nominal 650-second flash and 1100-second serial
budgets plus their 15-second kill grace periods fit this lease, excluding
orchestration overhead. Do not run the ncurses client
simultaneously with the probe.
Failures produce guest service logs (including `qm.service` and QM-local logs
via `qmc exec`), SELinux AVCs and socket/telemetry context.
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

- OpenShift Pipelines and PaC, the cluster resolver with access to
  `openshift-pipelines/buildah`, an appropriate `pipelines-scc`, the internal
  OpenShift OCI registry and platform credential/CA injection, CAIB with workspace and
  image-build support, Jumpstarter and QEMU exporter with `type=virtual,device=qemu`.
  Shipwright / Builds for Red Hat OpenShift is not required.
- Native ARM64 build nodes with `auto.node-role/builder=true`, writable shared
  PVC (4 GiB requested), permissions/SCC suitable for the tool images and the
  repository-local tasks. The supplied `codespaces:new` image must contain
  an ARM64 toolchain with the project's SPEC BuildRequires, RPM/SELinux tooling,
  PyYAML and Git. The default CAIB workspace must contain `createrepo_c`.
  The standard Buildah image must run natively on ARM64. The scripts fail on
  missing mandatory tools.
- The CAIB CLI available in the example's `ghcr.io/rhadp/builder:latest` must
  support `workspace create --arch --client`, `workspace sync/exec`, and
  `image build-dev --workspace --client --format qcow2 --internal-registry`,
  including automatic upload of relative `add_files[].source_path` references
  for the CI manifest's two local files.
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

- Parsed the Tekton YAML files and checked local task parameter/workspace
  references; Bash syntax checked setup scripts and embedded Tekton scripts.
- Python source compiled for syntax; 4 new manifest generator tests passed;
  12 existing Python deployment/configuration tests passed.
- The standard Buildah regression tests check the resolver, Task parameter and
  workspace wiring, removal of custom isolation overrides and immutable
  digest manifest rendering. RBAC tests exercise mock `oc` commands.
- No live OpenShift/Buildah/CAIB/Jumpstarter execution, ARM64 RPM build, C++ probe build
  or QEMU boot was possible in the delivery environment. The first actual
  PipelineRun is therefore the integration test for the external tooling and
  target runtime. Do not treat the local checks as evidence of a passing run.

## Access-management regression checks

Run `python3 -m unittest discover -s tests/ci -p 'test_buildspace_access.py'`
for the offline mock-CLI checks of login, denied permissions, namespace-scoped
RBAC, endpoint discovery, secret handling and Buildah authorization. These do not connect to a real
cluster or GitHub and do not establish that the external platform roles work.

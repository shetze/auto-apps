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

## Provision and trigger

Run from the repository root with an authenticated `oc` CLI and a GitHub PAT
with repository and webhook permissions:

```sh
scripts/buildspace.sh
scripts/trigger-pipeline.sh main
```

`buildspace.sh` derives the GitHub repository from `origin` and creates
`buildspace-<owner>-<repository>`, config maps, service-account role bindings,
PaC Repository, webhook Secret and GitHub webhook. It prompts for the PAT if
`GITHUB_PAT` is not set. A rerun preserves the webhook secret and updates the
matching hook instead of replacing unrelated hooks. The setup also supports
`BUILDSPACE_NAMESPACE`, `BUILDER_NAMESPACE`, `JUMPSTARTER_NAMESPACE`,
`PAC_ENDPOINT`, `CAIB_SERVER`, `JMP_GRPC_ENDPOINT`, `JMP_LOGIN_ENDPOINT`.
The default endpoints follow the example cluster's route naming. Override all
nonstandard endpoints explicitly. Set `GRANT_PLATFORM_USERS_EDIT=1` only if
required and every member is trusted.

`trigger-pipeline.sh [branch] [commit]` sends a signed push-style event for an
already pushed commit; the branch must match the PaC trigger configuration
(default `main`). This is for buildspace administrators only. For real pull
requests use GitHub's normal webhook events. View PipelineRuns via:

```sh
oc get pipelineruns -n buildspace-<owner>-<repository> -w
tkn pipelinerun logs -f -n buildspace-<owner>-<repository>
```

`devspace.sh <username>` is optional. `cleanup.sh` lists completed PipelineRuns
in the repository buildspace; `cleanup.sh --delete` removes those runs. Unlike
the example, it does not delete all ImageBuilds in a shared namespace. Do not
prune a buildspace before investigating failed cleanup. Use exact resource
names for further CAIB/Jumpstarter cleanup.

## Validation contract

The build checks the project's CMake/CTest suite and the additional CI manifest
transformation tests. The guest checks, as root on the demo QEMU target:

- expected commit metadata, ARM64 architecture, automotive SELinux policy,
  enforcing mode before and after the validation;
- active root and QM systemd units (including both native resource agents and
  both socket units);
- identical expected RPM NVRs on root, in QM and the running application
  containers, and SHA256 equality for executable and IPC configuration copies;
- installed auto-apps policy package hash, module presence and all the live
  allow permissions implicated in the Multimedia OFFLINE regression;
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
  must already exist. The example's `--insecure-tls --unsafe` Jumpstarter client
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

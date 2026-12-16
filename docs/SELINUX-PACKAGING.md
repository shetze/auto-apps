# AutoSD SELinux RPM packaging

## Scope

Only the Root OS installs `auto-apps-selinux`. The QM environment and
application containers use the same kernel policy and do not install an
independent SELinux policy into it.

## QM routing manager

The sole routing manager runs as `qm_container_ipc_t`. The vendor vSomeIP
policy RPM is required. The module permits local stream connections between
`ipc_t` and `qm_container_ipc_t` in both directions and vSomeIP-specific
file/socket operations. Named `vsomeip.lck` transitions assign
`vsomeip_var_run_t` to that filename when created by `qm_container_ipc_t`
under `ipc_var_run_t` or `qm_file_t` directories. The vSomeIP-specific file
permissions include `unlink`; the module grants no blanket `qm_file_t`
regular-file deletion or generic `ipc_var_run_t` file access. Private
resource-agent socket permissions and peer checks constrain helper access.
Verify actual filesystem labels, the policy store and cross-partition traffic
on the AutoSD target in enforcing mode. Investigate actual AVCs before
changing policy.

The CI validator compares Root, outer QM and the router's filesystem socket
inode. It accesses the router's filesystem through `/proc/<host-pid>/root`
as Root and independently verifies listening kernel socket FD ownership in
the router. The diagnostic requires no extra application-domain `stat`
permissions; unavailable procfs access fails validation.

## Client and server in QM

The two Multimedia Quadlets share the `qm_container_ipc_t` domain and
vSomeIP IPC directory. The client has its own filesystem and cgroup.
Only the server receives the Multimedia workload mutex mount. Separating
the units does not create separate SELinux domains. A signal to a disposable
QM process in the [Root demonstration](DEMO-RUNNER.md#live-root-inspection-in-tmux)
shows one permitted path under the current policy. It does not establish
access to every QM process. No additional policy grants are needed by the UI.

## Shared-memory lock

The Root boot staging service creates `/run/auto-apps-shared/mutex` (0660,
root:root) in a Root-owned 0755 directory, initializes the process-shared
robust mutex, and applies `auto_apps_mutex_t` using `restorecon`. qmc bind
mounts only the dedicated shared directory, while the Engine and Multimedia
Quadlets bind the file read/write. This is intentionally separate from the
read-only boot configuration and from the resource-agent sockets.

The new type permits directory traversal for the two IPC domains and `qm_t`;
`qm_t` has file read/attribute access for mount handling, while `ipc_t` and
`qm_container_ipc_t` receive file `open`, `getattr`, `read`, `write`, and `map`
permissions. This policy adds no directory write, file creation, unlink,
relabel or general shared-IPC file permissions. Other existing policy rules
must still be assessed on the actual target; this is not an exclusive
per-executable type. The writable mapping is a deliberate trust-boundary
exception for a synthetic experiment. Any authorized writer can corrupt the
native lock bytes; robust recovery is not protection against tampering.
Do not enable permissive mode or grant broad permissions to resolve mount or
mapping errors. Examine actual AVCs and verify the shared inode and contexts.

The [AutoSD shared memory documentation](https://sigs.centos.org/automotive/autosd-10/building/configuring_communication_ipc_shared_memory.html)
describes cross-partition volume and SELinux requirements. This demo uses its
own dedicated `/run` file mapping rather than the example `/dev/shm/qm` layout.

## Package lifecycle

- `auto-apps-selinux` must have the same version/release as `auto-apps` and
  requires `selinux-policy-automotive` and `vsomeip3-selinux` throughout its
  installed lifetime. The policy's `require` block depends on their types.
- `%posttrans selinux` installs the compiled `.pp` into the explicit
  `automotive` store at priority **200** (`semodule -n -s automotive -X 200 -i`).
  This is after the package-level install scriptlets, including the
  vSomeIP RPM's `%post`. `-n` avoids a kernel reload during the store commit.
- Where `selinuxenabled` reports enabled, the scriptlet requests a separate
  reload with `semodule -s automotive -R` and restores the existing executable
  labels. In an offline installroot where SELinux is not enabled, the kernel
  reload is deferred until boot; the image builder is responsible for image
  filesystem labeling. The offline builder must not expose a
  writable host SELinux policy interface as though it were the target kernel.
- The module must be present at priority 200 and enabled after installation.
  Failures are reported, with a nonzero scriptlet exit code, not discarded.
  RPM does not roll back an installed payload on a failed post-transaction
  scriptlet. Therefore a successful RPM query is not an acceptance test;
  inspect the build log and run the policy-store/kernel checks on the image.
- Final erase is handled in `%preun` rather than `%postun`, while the policy
  dependencies and utilities are still installed. It removes only the
  priority-200 copy, skips removal on upgrade, and is idempotent if the copy
  is absent. A live kernel reload is attempted after removal. Local modules are preserved. The runtime snapshot directory is ephemeral
  and recreated at boot.
- The module packages `auto-apps.fc`, which assigns `auto_apps_config_t` to
  `/run/auto-apps-config` and descendants. Only the read-only numeric boot
  snapshot is shared; the dedicated type grants read/traverse access to
  `ipc_t`, `qm_t` and `qm_container_ipc_t`, not write access. Root applies
  the context with `restorecon` when staging the boot profile. The writable
  Root `/etc/auto-apps` directory is not shared with application containers.

The explicit commands are intentional: RPM macro expansions can vary across
policy packages and releases; a failed policy installation must not be hidden.

## Build and fresh-image acceptance

Commit the sources before building: `Makefile.rpm` archives Git HEAD and
calculates the release from Git history. The SPEC and source archive are
regenerated for every `rpm` or `srpm` target. Use matching RPM versions in
the application container and image manifest. Publish both RPMs together for
non-CI builds; CI uses its isolated per-run repository.

```sh
python3 tests/ci/test_selinux_packaging.py
make -f Makefile.rpm rpm
```

Build an AutoSD image with the matching RPM pair. On its root OS, without
manually installing the module or changing enforcement, inspect:

```sh
rpm -q auto-apps auto-apps-selinux vsomeip3-selinux bash
rpm -q --whatprovides /bin/sh
rpm -V --nofiles --noscripts bash auto-apps auto-apps-selinux vsomeip3-selinux
semodule -s automotive -lfull | grep -E 'auto-apps|vsomeip'
semodule -s automotive -l | grep -E '^(auto-apps|vsomeip)$'
getenforce
sesearch -A -s qm_container_ipc_t -t qm_t \
  -c unix_stream_socket -p connectto /sys/fs/selinux/policy
```

Expect the same version and release for both auto-apps packages, no RPM
verification diagnostics, both policy modules enabled, `200 auto-apps pp`
(or `cil` if the store retains only CIL) and `Enforcing`. The Controller must
report valid MemoryMax, CPUWeight and CPU affinity for Multimedia as well as
QM, Engine and Sensors. The Tekton guest checks enforce these requirements,
including exact stored CIL and live allow permissions.

## Policy overrides and troubleshooting

The package owns only the priority-200 copy of the module. It preserves
administrator overrides and warns if a higher-priority copy exists. CI images
require exactly one enabled auto-apps module at priority 200. If validation
finds another priority, inspect the store and the module's ownership; remove
only a verified unintended override with the matching `semodule -s automotive -X <priority> -r auto-apps` command after backing it up. Do not remove
intentional local policy. For immutable deployments correct the image inputs
and rebuild.

RPM header verification must run with a correct system clock, valid trust
keys and normal signature/digest checks. An exit-zero query with diagnostics
about skipped headers is a validation failure. CI synchronizes the guest
clock before RPM queries. Diagnose clock, trust configuration, RPM inputs and
image construction if verification fails; do not suppress signature/digest
checks or rebuild the RPM database as an acceptance workaround.

## Verification and limitations

The regression tests execute the SPEC's shell bodies with simulated SELinux
commands and the real guest validation functions with simulated RPM and
SELinux output. They also exercise the actual Makefile across two Git commits.
They do not prove RPM transaction ordering, real kernel policy compilation,
AIB filesystem labeling, live kernel reload, or controller behavior. Those
require the actual ARM64 AutoSD image build/boot and Tekton validation. AIB
may not propagate all RPM scriptlet failures; the post-boot gate independently
checks the result and fails rather than repairing the image.

References: [RPM transaction scriptlets](https://rpm.org/docs/latest/manual/file_triggers.html),
[Fedora independent policy packaging](https://fedoraproject.org/wiki/SELinux/IndependentPolicy),
[SELinux policy module priorities](https://fedoraproject.org/wiki/SELinuxModularityPackagingGuidance),
[semodule(8)](https://man7.org/linux/man-pages/man8/semodule.8.html).

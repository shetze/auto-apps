# AutoSD SELinux RPM packaging

## Scope

The packaging rules below remain applicable. The single-QM-router migration
updates `auto-apps.te` and the deployment while retaining the same policy
installation and validation contract. Only the root OS
installs `auto-apps-selinux`; the QM environment and application containers do
not install an independent SELinux policy into the shared kernel.

## QM routing manager

The routing manager now runs as `qm_container_ipc_t`. The old project-specific
`vsomeip_t` daemon rules are removed; the vendor vSomeIP policy RPM is still
required. The module permits local stream connections between `ipc_t` and
`qm_container_ipc_t` in both directions and vSomeIP-specific file/socket
operations. The named `vsomeip.lck` transitions cover creation under both
`ipc_var_run_t` and `qm_file_t` directories, assigning `vsomeip_var_run_t` only
to that filename. The latter covers the suspected parent label of the lock
file that produced an `unlink` AVC at QM shutdown. The observed file label was
`qm_file_t`; the actual parent label still needs target verification. Existing
vSomeIP-specific file permissions include `unlink`; no blanket `qm_file_t`
regular-file deletion or generic `ipc_var_run_t` file access is granted.
No new policy grants access to the private resource-agent sockets. The final
policy store and live cross-partition traffic must be validated on the actual
AutoSD target in enforcing mode; if a vendor version uses other labels or
paths, inspect the AVCs and correct only the relevant policy.

The CI diagnostic `stat` inside `qm_container_ipc_t` was denied `getattr` on
the live `qm_file_t` routing socket even though Root and outer QM could see the
same filesystem inode. The validator now compares the inode through the actual
router's `/proc/<host-pid>/root` filesystem view as Root, retaining its
separate listening-FD ownership check. No extra application-domain policy
permission is added for the diagnostic. Access to that procfs view must be
available to the Root CI validator; if not, report the failure rather than
skip the check or relax application policy.

## Package lifecycle

- `auto-apps-selinux` must have the same version/release as `auto-apps` and
  requires `selinux-policy-automotive` and `vsomeip3-selinux` throughout its
  installed lifetime. The policy's `require` block depends on their types.
- `%posttrans selinux` installs the compiled `.pp` into the explicit
  `automotive` store at priority **200** (`semodule -n -s automotive -X 200 -i`).
  This is after the package-level install scriptlets, including the current
  vSomeIP RPM's `%post`. `-n` avoids a kernel reload during the store commit.
- Where `selinuxenabled` reports enabled, the scriptlet requests a separate
  reload with `semodule -s automotive -R` and restores the existing executable
  labels. In an offline installroot where SELinux is not enabled, the kernel
  reload is deferred until boot; the image builder is responsible for image
  filesystem labeling. This follows the observed vSomeIP package's separation
  of store changes and kernel reload. The offline builder must not expose a
  writable host SELinux policy interface as though it were the target kernel.
- The module must be present at priority 200 and enabled after installation.
  Failures are reported, with a nonzero scriptlet exit code, not discarded.
  RPM does not roll back an installed payload on a failed post-transaction
  scriptlet. Therefore a successful RPM query is not an acceptance test;
  inspect the build log and run the policy-store/kernel checks on the image.
- Final erase is handled in `%preun` rather than `%postun`, while the policy
  dependencies and utilities are still installed. It removes only the
  priority-200 copy, skips removal on upgrade, and is idempotent if the copy
  is absent. A live kernel reload is attempted after removal. No custom
  file-context declarations exist in this TE-only module, so there is no
  module-specific labeling to undo on erase. Local modules are preserved.
- Do not copy vSomeIP's `extra_varrun` deletion or `varrun-convert.sh` calls:
  the auto-apps module adds no new file-context or varrun mappings.

The explicit commands are intentional: RPM macro expansions can vary across
policy packages and releases; a failed policy installation must not be hidden.

## Build and fresh-image acceptance

Apply this delta on top of the project and the preceding Tekton/access deltas.
Commit the changes before building, because `Makefile.rpm` archives Git HEAD
and calculates the release from Git history. The SPEC and source archive are
now regenerated for every `rpm` or `srpm` target (even when only HEAD changes).
Publish both RPMs together and remove stale higher-version repository copies.

```sh
python3 tests/ci/test_selinux_packaging.py
make -f Makefile.rpm rpm
```

Build a fresh AutoSD image with the new RPM pair. On its root OS, without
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
including exact stored CIL and the other allow permissions from the incident.

## Existing installations: legacy priority 400

A legacy package or a manual `semodule -i` may have installed a priority-400
copy. The new RPM does not silently delete that copy, since it might contain
an intentional local administrator override. It warns if a higher-priority
copy is present. Fresh CI images reject duplicates of the auto-apps module.

After installing the new RPM, first inspect both priorities. On a writable
**test system only**, if the priority-400 module is confirmed to be the obsolete
package/manual debug copy, back it up and remove that exact priority:

```sh
mkdir -p /root/auto-apps-policy-backup
(cd /root/auto-apps-policy-backup && \
 semodule -s automotive -X 400 --hll -E auto-apps)
semodule -s automotive -X 400 -r auto-apps
semodule -s automotive -lfull | grep -E 'auto-apps|vsomeip'
```

Do not remove the override before confirming the priority-200 module is
installed. Do not remove a deliberately customized local module. If the image
is immutable, rebuild it instead of attempting a live migration. If there are
higher priorities other than 400, inspect those separately.

## Independent RPM header failure

The observed `bash-5.2.26-7.el10.aarch64` header failed RSA/SHA256 signature
verification, even though its digests were OK and `/bin/sh` worked. This made
RPM skip the provider of `/bin/sh`. Querying with `--nosignature` established
that connection; it is **not** an acceptance workaround. This change does not
repair the CentOS/RPM header signature or change trust keys, repositories,
SELinux enforcement, or verification settings. The Tekton validation now
fails on header/query diagnostics (including an exit-zero skipped header) and
on dependency failures. If the header issue recurs, investigate the source RPM,
key/trust configuration and image creation separately, without disabling
verification or rebuilding the RPM database as a workaround.

## Evidence and limitations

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

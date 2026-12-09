# Auto Apps Controller – AutoSD 10 runtime resource demonstrator

The Controller is **demo-only**, not a safety-certified controller or an
alternative to AutoSD partition/SELinux isolation. SOME/IP client IDs and the
`tuning_enabled` flag are not authentication. The local Controller UI password
protects the two interactive entry points only; it is not server-side access
control, does not authenticate SOME/IP clients, and does not protect telemetry
or tuning requests issued by other programs. Do not deploy writable tuning
outside a trusted, isolated demonstration setup.

## Architecture

| Process/unit | Placement | Responsibility |
| --- | --- | --- |
| `routingmanagerd.service` (Quadlet) | QM `qm_container_ipc_t` container | Sole SOME/IP routing host; creates shared `vsomeip-0` |
| `controller.service` (Quadlet) | Root `ipc_t` container | SOME/IP health, bounded tuning decisions, 1 Hz `ATC4` snapshots |
| `auto-apps-controller-host-agent.socket` + `.service` | Root systemd socket + native helper | Read/adjust only `qm.service`, `engine.service`, `sensors.service` |
| `controller-qm-agent.service` (Quadlet) | QM `qm_container_ipc_t` container | SOME/IP endpoint `0x1005` for multimedia cgroup requests |
| `auto-apps-qm-resource-agent.socket` + `.service` | QM systemd socket + native helper | Read/adjust only `multimedia.service` |

Neither SOME/IP container has a host systemd bus mounted. The two native
helpers use the same restricted `controller-host-agent` binary, in different
systemd namespaces and explicitly separate scopes:

- Root helper: default `AUTO_APPS_AGENT_SCOPE=root`; private `SOCK_SEQPACKET`
  socket `/run/ipc/auto-apps-controller/host.sock`.
- QM helper: `AUTO_APPS_AGENT_SCOPE=qm`; private `SOCK_SEQPACKET` socket
  `/run/auto-apps-qm-agent/qm.sock`.

Both allow only three specific cgroup knobs (MemoryMax, CPUWeight, AllowedCPUs),
validate target and values, check the connecting peer has UID 0, and accept
neither filesystem paths nor arbitrary systemctl arguments. The helper returns
actual values from a native partition-local systemd D-Bus read after successful
writes. Only a manual resource SET invokes the bounded `systemctl set-property`
subprocess. Periodic reads never spawn `systemctl`. For QM, all
resource operations run under the **QM systemd manager**, not the Root manager.
The QM SOME/IP proxy uses the packaged `/usr/share/auto-apps/vsomeip-ipc.json`
with the proven UDS route, not the old, refused `10.88.0.1:31000` TCP endpoint.
The global `/etc/vsomeip.json` files are not modified. The older optional
`configure-qm-agent-vsomeip.py` utility remains available for diagnostics, but
is **not** in the QM agent's normal startup path.

The Root controller does not require the QM service or routing socket to
start. Its native Root resource helper remains a local dependency; periodic
Root resource observation and local state/timeout bookkeeping run before
SOME/IP registration and during routing outages. Remote queries and command
dispatch depend on registration and endpoint availability. Deregistration
invalidates remote health/values and clears queued commands; an in-flight
operation may already have taken effect and must not be assumed rolled back.
The normal vSomeIP re-registration path and fresh GETs restore telemetry.
Because the sole routing host is now subject to QM limits, a QM failure may
interrupt the control/health UI and cross-partition service discovery even
while all Root processes continue running. Local process availability does
not imply end-to-end communication availability. The demo is not a safety
architecture in which an ASIL function relies on QM for its safe operation.

**Migration:** The older native `auto-apps-qm-agent.service` must be absent or
disabled on an upgraded target, to prevent duplicate client ID `0x1005`.
Only the new QM Quadlet offers that SOME/IP service. The old native Root
`auto-apps-controller.service` likewise must not run beside `controller.service`.

## Controller resource socket activation

AutoSD uses `ipc_t` for the Root SOME/IP controller container,
`qm_container_ipc_t` for the QM SOME/IP proxy container, and separate Root/QM
systemd managers. **Neither native resource helper creates its own listener.**

| systemd scope | Socket unit | Exact AF_UNIX address | FD name |
| --- | --- | --- | --- |
| Root | `auto-apps-controller-host-agent.socket` | `/run/ipc/auto-apps-controller/host.sock` | `auto-apps-root-controller` |
| QM | `auto-apps-qm-resource-agent.socket` | `/run/auto-apps-qm-agent/qm.sock` | `auto-apps-qm-resource` |

Both sockets use **`ListenSequentialPacket=`**, `Accept=no`, `SocketMode=0600`
and `DirectoryMode=0700`. `ListenStream=` is incompatible with the existing
SOCK_SEQPACKET request/response clients. Socket ownership, `bind()` and
`listen()` are managed exclusively by the owning partition's systemd. The
helpers inherit exactly one listener at FD 3 and validate `LISTEN_PID`,
`LISTEN_FDS`, optional `LISTEN_FDNAMES`, `SO_TYPE`, `SO_ACCEPTCONN`, and the
exact socket pathname. They fail closed on missing/wrong activation instead
of falling back to a second bind or unlinking a foreign path.

Both native helpers use `Type=notify`, signalling `READY=1` after the inherited
listener is validated. The corresponding Quadlet is ordered after the helper;
resource tuning retains the fixed 28-byte ATC1 command protocol; the new
read-only ATR1 query is 12 bytes, with a 40-byte response. The
native agents no longer need `ReadWritePaths` for listener creation. The QM
socket unit owns the private `/run/auto-apps-qm-agent` directory: do not use
`RuntimeDirectory=` in the helper at the same time. The QM proxy mounts the
QM-local socket directory read-only; it no longer receives the obsolete
Root-created `/run/auto-apps-qm-agent` or Root Controller socket mounts.
Root/QM vsomeip and DLT continue using the shared `/run/ipc`, `/run/vsomeip`
and `/run/dlt` mount paths. The outer bind mounts are now defined as JSON
in `/etc/qmc.conf.d/50-volumes.conf`; application Quadlets still use
`Volume=` internally. The host tmpfiles and vSomeIP/DLT socket units are
required and ordered before `qm.service` by
`/etc/systemd/system/qm.service.d/50-auto-apps-ipc.conf`. This avoids a race
with qmc's earlier boot startup.
**Security note:** the Root host socket still resides under `/run/ipc`, which is
shared with QM for existing middleware needs. Its directory entry may therefore
be visible from QM despite the removed *direct* Controller directory mount.
Mode `0700` on its directory, mode `0600` on the socket, peer credential
checks and the automotive SELinux policy must enforce access control; a
filesystem pathname alone does not provide partition isolation.

A native QM systemd service **must not** use the Quadlet-specific
`SecurityLabelType=` setting; that directive is only used on the
`controller-qm-agent.container` (`qm_container_ipc_t`). Do not change SELinux
to permissive or grant broad privileges as part of this fix. Socket inode
labels and `SO_PEERCRED` UID=0 checks remain security boundaries requiring
on-target validation.

### Migration from the legacy socket arrangement

The previous manifest mistakenly enabled **two Root socket units**, with
`controller.socket` pointing to the Root `host.sock` and
`auto-apps-controller-host-agent.socket` pointing to the *QM* `qm.sock`.
Both specified `ListenStream`, whereas the clients require SOCK_SEQPACKET.
This could cause a "refusing to replace foreign path" startup error in the
native agent. In the new image, **only the correctly paired Root socket** is
delivered and enabled. The QM socket unit exists **inside QM**, not Root.

For **in-place upgrades**, first stop/disable the obsolete Root
`controller.socket` if it is still installed, and verify that no other
process is listening on `host.sock` before starting the new unit. Do not
blindly `rm` socket nodes during a live upgrade. A clean boot of the rebuilt
AIB image resets `/run` and avoids legacy socket nodes; the new socket units
will create the appropriate paths. Also ensure the old native
`auto-apps-qm-agent.service` and old `auto-apps-controller.service` are not
running alongside the current containerized SOME/IP services.

**SELinux warning:** Socket activation resolves path ownership and listener
startup conflicts, but it does not by itself grant container processes
permission to connect to the socket inode. Investigate actual AVC records
and add only narrowly scoped policy rules if needed. Avoid `--privileged`,
`chmod 777` and host D-Bus mounts.

## Monitor and manual tuning

### Configure the local PIN/password

The RPM ships a **demo-only default PIN `1234`**, stored as a PBKDF2 verifier
at `/etc/auto-apps/controller-password.hash` (0600, parent 0700). It is not
pre-entered in the prompt. Replace it for any non-demo deployment; this local
console lock is not SOME/IP authentication. RPM upgrades preserve modified
verifiers via `%config(noreplace)`. A missing or invalid verifier still fails
closed: there is no fallback to the factory PIN. Radio, video and the existing
interference monitor are unaffected.

For the AutoSD deployment, first enter QM from Root with `qmc exec -t bash`.
Run the following in the QM environment, where the
`systemd-multimedia` container is running:

```sh
podman exec -ti systemd-multimedia multimedia-client --set-controller-password
podman exec -ti systemd-multimedia multimedia-client
```

The first command works without a SOME/IP connection and asks twice for the
same credential. Use a PIN or password of 4–128 printable ASCII characters;
prefer a long password if unauthorized people may have access to the console.
The input is masked, and the password is not passed on the command line,
in an environment variable or in a log message. The client stores only a
randomly salted PBKDF2-HMAC-SHA256 verifier (600,000 iterations) in
`/etc/auto-apps/controller-password.hash` inside the container (mode `0600`).
The setup command replaces the verifier atomically only after confirmation.
Shell access to the container allows provisioning or resetting the local UI
credential; a short numeric PIN is only a demonstration deterrent.

The verifier survives restarting the client, not necessarily recreating the
container (e.g. Quadlet replacement or a new image). To reuse it after a
container replacement, keep a private copy outside the container in QM:

```sh
umask 077
mkdir -p "$HOME/.config/auto-apps"
podman cp systemd-multimedia:/etc/auto-apps/controller-password.hash \
    "$HOME/.config/auto-apps/controller-password.hash"
chmod 600 "$HOME/.config/auto-apps/controller-password.hash"
# After container recreation, before launching the client:
podman exec systemd-multimedia mkdir -p /etc/auto-apps
podman cp "$HOME/.config/auto-apps/controller-password.hash" \
    systemd-multimedia:/etc/auto-apps/controller-password.hash
podman exec systemd-multimedia chmod 600 /etc/auto-apps/controller-password.hash
```

For native execution or a separately provisioned persistent configuration,
`AUTO_APPS_CONTROLLER_PASSWORD_FILE` may point to a different regular file.
Its parent must already exist (except for the default `/etc/auto-apps` path).
For example, as an unprivileged user:

```sh
mkdir -p -m 700 "$HOME/.config/auto-apps"
export AUTO_APPS_CONTROLLER_PASSWORD_FILE="$HOME/.config/auto-apps/controller-password.hash"
multimedia-client --set-controller-password
multimedia-client
```

The verifier is loaded when the client starts. After changing it, restart the
client. Missing, malformed, symlinked, non-regular or group/other-accessible
verifier files fail closed. Keep backups private: a verifier can be used to
try passwords offline. The factory demo PIN is publicly known; there is no
new server-side secret or SELinux permission. Building the client
requires OpenSSL development headers (`openssl-devel` on AutoSD/Fedora).

### Interactive access and tuning

- `C`: on first access, open the masked PIN/password prompt. Successful
  confirmation opens the Controller in `[VIEW]` mode and authenticates this
  radio-client process. Escape cancels the prompt without opening the view.
  Subsequent opens in the same process need no password.
- `T`: while in the resource view, enable `[EDIT]` without a second password
  check. This still requires a connected, fresh Controller with server tuning
  enabled. The tuning grant lasts until the radio client exits (`Q`); pressing
  `T` again is idempotent and does not lock the session.
- In a prompt, use Enter to confirm, Backspace to delete, Ctrl+U to clear and
  Escape to cancel. All ordinary keys (including `C`, `T`, `Q`, `+` and `-`)
  are password input rather than application shortcuts. A failed attempt
  imposes a two-second local retry delay that is not reset by closing/reopening
  the prompt. No repeated prompt is required for individual tuning operations.
- In `[EDIT]`, Up/Down selects an option, `+/-` changes the proposal, Enter
  submits and Escape cancels the proposal (or closes the view if none is
  pending). `D` enters/leaves CPU diagnostics and `C` closes the Controller;
  both discard any unsubmitted edit but retain the session tuning grant.
  Losing fresh telemetry or server tuning permission disables all SET actions
  and discards any pending edit; the grant resumes when availability returns.
  Only a new radio-client process requires authentication again.

Confirmation is asynchronous; `APPLIED` appears only after a matching
service/helper response. Closing the view or exiting the client does not undo
already applied settings or cancel requests already submitted. Automatic QM mitigation continues to
operate independently of the local UI. Live measurements have separate
per-knob statuses (`UNKNOWN`, `OFFLINE`, `TIMEOUT`, `DENIED`, `UNSUPPORTED`).

**CPUWeight includes `idle` below numeric `1`.** For example the QM row
allows `11 -> 1 -> idle` with `-`, and `idle -> 1` with `+`. The wire protocol
encodes `idle` as `0`; the systemd agent translates `0` into the literal
`CPUWeight=idle` (never `CPUWeight=0`). Numeric weights are bounded to
1–10000 for services and 1–100 for QM. A missing systemd value is displayed
as `default (100)`; `MemoryMax=infinity` is `unlimited`. CPUWeight and
memory/affinity bounds are independent from synthetic demo workload budgets.

### Outer QM runtime and resource hierarchy

The qmc/crun-based QM service replaces the outer Podman container. Its
upstream unit uses `Slice=-.slice`, `Delegate=yes` and
`DelegateSubgroup=supervisor`: QM is normally a peer of `system.slice` and
`user.slice`, with a delegated payload cgroup beneath `qm.service`. Inner
application services (including `multimedia.service`) remain managed by the
QM-local systemd/Podman stack. The actual hierarchy is observable via
`systemctl show -p Slice -p ControlGroup qm.service engine.service` and
`systemd-cgls` on Root. Do not compare the QM and Engine CPUWeight numbers as
if they were siblings: QM competes with the entire `system.slice` at the
root level, and the Engine competes with other services within that slice.
CPUWeight is a relative scheduling weight, not a CPU reservation or a CPU
utilization percentage. `idle` is a separate scheduling mode.

The Root helper continues to target `qm.service` through systemd and discovers
its actual `ControlGroup` dynamically (including its parent effective CPU
mask). The QM helper continues to target its local `multimedia.service`.
No change to the protocol, whitelisted units, tuning bounds or automatic
mitigation policy is needed for this migration.

The manifest sets `MemoryMax=40%` and `CPUWeight=idle` in
`/etc/systemd/system/qm.service.d/60-auto-apps-resources.conf`. The controller
reads/tunes the service limit, not a separate qmc JSON `memory-max` limit.
The old manifest-level `qm.memory_limit` setting is replaced by this single
project-owned service drop-in; a qmc-compatible AIB must not emit legacy outer
Quadlets or a hidden independent payload cap. The default limit covers the
launcher and its entire QM subtree. Runtime changes still use
`systemctl set-property --runtime` with the existing checks. A stricter
ancestor/payload limit would constrain that tuning and must be investigated.
The CI target validator checks the unit and kernel memory limit and rejects an
additional finite OCI payload memory cap.

The Controller snapshot protocol is **ATC4** (previously ATC3). In addition
to automatic policy state it includes the parent effective CPU mask and
windowed CPU diagnostics for Engine and Multimedia. The decoder accepts
legacy ATC3 snapshots, but old clients cannot decode ATC4. The existing
fixed 28-byte `ATC1` command protocol and SOME/IP IDs are unchanged.
The read-only `ATR1` request/response bundles the three resource values,
individual statuses and the parent mask. Both helpers and the QM proxy
must be updated with the Controller.

CPU-budget changes use 5 ms increments. Engine/Multimedia requests greater
than the configured period are rejected by the target service. Affinity
proposals include individual available CPUs (e.g. `0x1`, `0x2`) and the full
parent mask. The helper validates against the *parent* effective cpuset,
not the unit's own currently restricted cpuset, so re-expansion is possible
without granting CPUs outside the partition.

### Polling and diagnostics

`AUTO_APPS_RESOURCE_POLL_SECONDS` defaults to 15 (range 5–300 seconds).
Each round issues one batched resource request per target (three Root, one QM).
The native agents reuse a partition-local private systemd D-Bus connection
and read the unit's properties and effective cpuset. No systemd bus is mounted
into the SOME/IP containers. Synthetic tuning GETs are separate (5 seconds),
and snapshots and incoming health are independent of resource polling (1 Hz
publication). Confirmed manual SET responses update the visible resource value
without waiting for the next poll. The QM resource-status age is the time
since its resource read, not a 1 Hz health heartbeat.

Press `D` inside the Controller to toggle the diagnostics page. It shows
separate CPU and RAM states, the configured period/deadline, completed jobs,
worker CPU utilization, work-only off-CPU time, cumulative and windowed work
and cycle misses, skipped releases, lateness of releases/Engine phase changes,
and the measured miss rate. Engine/Multimedia health uses `demo_health` v2;
Sensors retains v1 and does not provide these synthetic-job diagnostics.

Work interference retains the previous threshold (`target CPU ms * 1.10 +
10 ms`). Cycle deadlines instead measure completion relative to the anchored
release; missed slots are counted and not replayed. A synthetic CPU warning
remains visible for two seconds after a miss; setting the budget to zero
clears it on the next health report while retaining cumulative counters.
Neither synthetic threshold is a validated functional safety deadline.
Engine phase lateness is observed separately; it is not a communication
latency measurement or an end-to-end safety claim.

Work wall/off-CPU sums cover completed jobs, excluding intentional sleep.
Worker CPU share uses CPU-clock deltas between health reports (initial or
unavailable-clock fallback: completed-work accounting). Runqueue sum/max
uses `/proc/thread-self/schedstat` during work; max is the greatest cumulative
runqueue wait of one completed job, **not** the maximum single descheduling
interval. It is unknown if schedstats is unavailable. Guest steal is an
aggregate `/proc/stat` delta; zero does not establish host isolation.
Counters are local to the service lifetime. The displayed work-miss rate
is based on observed windows (up to 60 seconds; at least 10 seconds coverage),
not on a single instantaneous health flag.

### Two-vCPU virtual baseline

The supplied AIB defaults are Engine 50 ms and Multimedia 25 ms, with a
100 ms period and 100 ms synthetic cycle deadline for each. The independent
periods/deadlines can be changed through `ENGINE_DEMO_PERIOD_MS`,
`ENGINE_DEMO_DEADLINE_MS`, `RADIO_DEMO_PERIOD_MS`, `RADIO_DEMO_DEADLINE_MS`.
Periods are 5–2000 ms; deadlines are 1 ms through the period. CPU budget
zero disables synthetic CPU work; nonzero peak budget must fit the period.
Drive/Reverse/Parking and radio-only use half the peak; Fast and moving
video use the full peak. The supplied Multimedia mutex now defaults to FREE
for a stable baseline, but HELD remains available for deliberate interference.
RT scheduling remains opt-in and is not automatically enabled.

The default two-vCPU demo deliberately places **Engine and Multimedia on
CPU 1 (`0x2`)** using `AllowedCPUs=1` in each application Quadlet's `[Service]`
section. CPU 1 must be online and available to both partitions. The outer QM
service, routing manager, Sensors and Controller are not pinned by this default.
For the isolation comparison, leave Engine at `0x2` and change Multimedia to
`0x1` in the Controller (QM must allow CPU 0). Both CPU budgets can be changed
for different clusters; deployment tests validate the configured ranges and
require the initial Multimedia controller baseline to match the initial RADIO
CPU budget instead of fixing a specific budget. An additional A/B test may
pin the Controller and Root agent to CPU 0 using the following guest-side
commands:

```sh
systemctl set-property --runtime controller.service AllowedCPUs=0
systemctl set-property --runtime auto-apps-controller-host-agent.service AllowedCPUs=0
```

Do not automatically move PID 1 or kernel threads: CPU 0 may already be
saturated. For comparison, keep the same playback, mutex, RAM, CPU budgets
and affinities, and compare miss-counter deltas over several 60-second
cycles with and without the Controller. A stop of the Controller also stops
automatic CPU adjustment. Inspect Engine/Multimedia and resource helper logs.
No hypervisor access is needed for this test; guest-only settings cannot
guarantee host scheduling latency or a functional safety property.

## Automatic synthetic CPU regulation

The Controller may adjust **only the Multimedia service's synthetic CPU-work
budget**. Never Engine workload, QM MemoryMax, CPUWeight, affinity, RAM,
mutex or RT scheduling automatically. It requires:

1. Opt-in `AUTO_APPS_CONTROLLER_TUNING=1` and a confirmed, current Multimedia
   CPU budget from the SOME/IP GET method.
2. Five consecutive distinct valid v2 windows with completed jobs and a measured
   *work-interference threshold violation* (not just `DEGRADED` due to RAM/mutex problems).
3. No current manual or automatic CPU-write request and at least 60 seconds
   since the last confirmed reduction. Samples with >=75% work-only off-CPU time are
   treated as **ambiguous blocking/throttling**, not proven CPU demand, and
   cannot trigger automatic reduction.

Each reduction halves the current budget down to a minimum of **5 ms**, one
step per acknowledgement. A timeout invalidates the assumed current budget,
forces a new GET, and backs off instead of repeating writes blindly.

The policy captures the baseline from the first confirmed GET. Optionally
`AUTO_APPS_MM_CPU_BASELINE_MS=25` defines the desired initial target, even
if a previous Controller already reduced the running Multimedia process.
The supplied AIB manifest uses this value, matching
`RADIO_DEMO_CPU_MS=25`. A successful **manual** Multimedia CPU change becomes
the new baseline and cancels the current recovery interval.

When CPU **and available RAM health** remain normal and no window contains
work misses, cycle misses or skipped releases for **90 consecutive seconds**, the Controller restores at most
one doubling step toward (never beyond) that baseline. Each further step
requires another stable interval. Incoming RAM failure, CPU warnings without
measured overruns, missing health or a stale/unknown CPU GET all block new
automatic actions. Successful reductions and restorations are counted
separately; previous/confirmed budget and cause are shown in the display.
Every proposal, ACK/denial and timeout is recorded in `controller.service`
logs with the old and new CPU budgets.

This is a bounded **synthetic load experiment**, not a guarantee that actual
CPU utilization will meet any target under all workloads.

## Build and deployment

The native helper now links `libsystemd` (build dependencies: `systemd-devel`
and `pkgconfig`). Unpack the change overlay at the project root, commit if building via
`Makefile.rpm` (`git archive HEAD`), and rebuild the RPM, application container
image, and AIB image from `auto-apps.aib.yml`.

Root checks (on the AutoSD Root host):

```sh
systemctl status auto-apps-controller-host-agent.socket auto-apps-controller-host-agent.service controller.service
systemctl show auto-apps-controller-host-agent.socket -p ActiveState -p Listen -p SocketMode
ss -xlnp | grep host.sock
ls -lZ /run/ipc/auto-apps-controller/host.sock
journalctl -b -u auto-apps-controller-host-agent.socket -u auto-apps-controller-host-agent.service --no-pager -n 100
systemctl show qm.service engine.service sensors.service -p CPUWeight -p MemoryMax -p ActiveState -p ControlGroup -p Slice
journalctl -b -u qm.service --no-pager -n 100
qmc inspect --oci --field /mounts
qmc inspect --oci --field /linux/resources
systemd-cgls
```

QM checks (first enter `qmc exec -t /bin/bash` from Root):

```sh
systemctl status auto-apps-qm-resource-agent.socket auto-apps-qm-resource-agent.service controller-qm-agent.service multimedia.service
systemctl show auto-apps-qm-resource-agent.socket -p ActiveState -p Listen -p SocketMode
ss -xlnp | grep qm.sock
ls -ldZ /run/auto-apps-qm-agent
ls -lZ /run/auto-apps-qm-agent/qm.sock
journalctl -b -u auto-apps-qm-resource-agent.socket -u auto-apps-qm-resource-agent.service -u controller-qm-agent.service --no-pager -n 100
systemctl show multimedia.service -p CPUWeight -p MemoryMax -p ControlGroup -p ActiveState
```

An inherited listener failure is now logged as
`HOST-AGENT: systemd socket activation: <reason>`; the old
`refusing to replace foreign path` and `HOST-AGENT: bind` paths are no longer
used. First confirm that **both socket and service units** are active before
interpreting any QM `OFFLINE` value. Look for `RESOURCE-AGENT: scope=QM` and
`VSOMEIP identity: Controller QM Agent client=0x1005`. A live socket unit and
successful helper start still do not guarantee SELinux permits the
`qm_container_ipc_t` container to connect. Check AVC records if the QM
resource path remains unavailable. Verify read-only resource values before
any manual tuning operation.

The QM native helper's write gate is `AUTO_APPS_HOST_AGENT_TUNING`; set to
`0` to disable QM-side systemd writes. The Root helper has the same separate
gate; both are explicitly `1` in this **demo** manifest. `SCHED_FIFO` stays
service-specific and requires additional explicit authorization.

## Validation limits

Local unit and configuration tests cover idle CPUWeight, mixed manual/auto
budget behavior, stable recovery, timeouts, and the Root/QM application/unit
layout. The actual AutoSD 10 image, its SOME/IP routing, systemd manager
access, SELinux permissions, and running cgroups must be validated on target.

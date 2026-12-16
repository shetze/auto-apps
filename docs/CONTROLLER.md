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
| `multimedia-client.service` (Quadlet) | QM `qm_container_ipc_t` container | Interactive UI, local load and driving requests. Inherits QM limits and has no separate Controller tuning target. |
| `controller.service` (Quadlet) | Root `ipc_t` container | Drive Guardian, parking assistance, measurement cells, tuning and 1 Hz `ATS1` snapshots |
| `auto-apps-controller-host-agent.socket` + `.service` | Root systemd socket + native helper | Read/adjust only `qm.service`, `engine.service`, `sensors.service` |
| `controller-qm-agent.service` (Quadlet) | QM `qm_container_ipc_t` container | SOME/IP endpoint `0x1005` for multimedia cgroup requests |
| `auto-apps-qm-resource-agent.socket` + `.service` | QM systemd socket + native helper | Read/adjust only `multimedia.service` |

Neither SOME/IP container has a host systemd bus mounted. The two native
helpers use the same restricted `controller-host-agent` binary, in different
systemd namespaces and explicitly separate scopes:

- Root helper: argument `--root`; private `SOCK_SEQPACKET`
  socket `/run/ipc/auto-apps-controller/host.sock`.
- QM helper: argument `--qm`; private `SOCK_SEQPACKET` socket
  `/run/auto-apps-qm-agent/qm.sock`.

Both allow only three specific cgroup knobs (MemoryMax, CPUWeight, AllowedCPUs),
validate target and values, check the connecting peer has UID 0, and accept
neither filesystem paths nor arbitrary systemctl arguments. The helper returns
actual values from a native partition-local systemd D-Bus read after successful
writes. Only a manual resource SET invokes the bounded `systemctl set-property`
subprocess. Periodic reads never spawn `systemctl`. For QM, all
resource operations run under the **QM systemd manager**, not the Root manager.
The QM SOME/IP proxy uses the packaged `/usr/share/auto-apps/vsomeip-ipc.json`
with local UDS routing. The packaged diagnostic utility
`configure-qm-agent-vsomeip.py` is not part of the QM agent's startup path.

The Root controller does not require the QM service or routing socket to
start. Its native Root resource helper remains a local dependency; periodic
Root resource observation and local state/timeout bookkeeping run before
SOME/IP registration and during routing outages. Remote queries and command
dispatch depend on registration and endpoint availability. Deregistration
invalidates remote health/values and clears queued commands; an in-flight
operation may already have taken effect and must not be assumed rolled back.
The normal vSomeIP re-registration path and fresh GETs restore telemetry.
Because the sole routing host is subject to QM limits, a QM failure may
interrupt the control/health UI and cross-partition service discovery even
while all Root processes continue running. Local process availability does
not imply end-to-end communication availability. The demo is not a safety
architecture in which an ASIL function relies on QM for its safe operation.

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
resource tuning uses the fixed 24-byte ATC1 command protocol; the read-only
ATR1 query is 12 bytes, with a 40-byte response. The QM socket unit owns the
private `/run/auto-apps-qm-agent` directory. Only the QM proxy mounts the
QM-local socket directory read-only. The Root controller mounts its own
private resource-agent directory read-only. The shared vSomeIP and DLT
paths `/run/ipc`, `/run/vsomeip` and `/run/dlt` are outer QM JSON bind mounts
in `/etc/qmc.conf.d/50-volumes.conf`; application Quadlets use `Volume=`.
The host tmpfiles and DLT socket unit are required and ordered before
`qm.service` by `/etc/systemd/system/qm.service.d/50-auto-apps-ipc.conf`.
The sole routing manager in QM creates the SOME/IP listener itself.
**Security note:** the Root host socket resides under `/run/ipc`, which is
shared with QM for middleware. Its directory entry may therefore
be visible from QM even without a direct Controller directory mount.
Mode `0700` on its directory, mode `0600` on the socket, peer credential
checks and the automotive SELinux policy must enforce access control; a
filesystem pathname alone does not provide partition isolation.

A native QM systemd service **must not** use the Quadlet-specific
`SecurityLabelType=` setting; that directive is only used on the
`controller-qm-agent.container` (`qm_container_ipc_t`). Do not change SELinux
to permissive or grant broad privileges for diagnosis. Socket inode
labels and `SO_PEERCRED` UID=0 checks remain security boundaries requiring
on-target validation.

## Profile storage boundary

The Root native helper accepts bounded List/Load/Save profile requests from
Controller on the existing private socket. It stores only validated numeric
profiles under `/etc/auto-apps/<name>` with Root ownership and mode 0600.
The Controller supplies a fresh, confirmed snapshot for Save. The QM helper
rejects profile requests. No writable Root directory is mounted into QM.
At boot the Root staging service publishes a read-only snapshot under
`/run/auto-apps-config`; the Root and QM generators use it for cgroup limits.
The local console PIN and application-ID checks are demonstration controls,
not cryptographic authorization for a hostile SOME/IP peer.

## Monitor and manual tuning

### Configure the local PIN/password

The RPM ships a **demo-only default PIN `1234`**, stored as a PBKDF2 verifier
at `/etc/auto-apps/controller-password.hash` (0600, parent 0700). It is not
pre-entered in the prompt. Replace it for any non-demo deployment; this local
console lock is not SOME/IP authentication. RPM upgrades preserve modified
verifiers via `%config(noreplace)`. A missing or invalid verifier fails
closed: there is no fallback to the factory PIN. Radio, video and the
interference monitor are unaffected.

For the AutoSD deployment, first enter QM from Root with `qmc exec -t bash`.
Run the following in the QM environment, where the
`systemd-multimedia-client` container is running:

```sh
podman exec -ti systemd-multimedia-client multimedia-client --set-controller-password
podman exec -ti systemd-multimedia-client multimedia-client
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
podman cp systemd-multimedia-client:/etc/auto-apps/controller-password.hash \
    "$HOME/.config/auto-apps/controller-password.hash"
chmod 600 "$HOME/.config/auto-apps/controller-password.hash"
# After container recreation, before launching the client:
podman exec systemd-multimedia-client mkdir -p /etc/auto-apps
podman cp "$HOME/.config/auto-apps/controller-password.hash" \
    systemd-multimedia-client:/etc/auto-apps/controller-password.hash
podman exec systemd-multimedia-client chmod 600 /etc/auto-apps/controller-password.hash
```

The verifier path is fixed in each client filesystem. For native use,
provision the private `/etc/auto-apps` directory with appropriate ownership
and permissions and run `multimedia-client --set-controller-password`.

The verifier is loaded when the client starts. After changing it, restart the
client. Missing, malformed, symlinked, non-regular or group/other-accessible
verifier files fail closed. Keep backups private: a verifier can be used to
try passwords offline. The factory demo PIN is publicly known; this mechanism provides no
server-side credential check or SELinux authorization. Building the client
requires OpenSSL development headers (`openssl-devel` on AutoSD/Fedora).

### Interactive access and tuning

- `O`: on first access, open the masked PIN/password prompt. Successful
  confirmation opens the Controller in `[VIEW]` mode and authenticates this
  multimedia-client process. Escape cancels the prompt without opening the view.
  Subsequent opens in the same process need no password. The `O` shortcut is
  not advertised in the radio status line before authentication; it appears
  green after view authentication, yellow after tuning authentication, and red
  (`O*`) when the session has confirmed unsaved changes.
- `T`: while in the resource view, open a separate masked confirmation prompt
  for the same PIN/password before first enabling `[EDIT]`. This requires a
  connected, fresh Controller with server tuning enabled, both when opening
  the prompt and when accepting it. Cancel or an incorrect PIN leaves tuning
  locked. The tuning grant lasts until the radio client exits (`Q`); pressing
  `T` again is idempotent and does not lock the session.
- In a prompt, use Enter to confirm, Backspace to delete, Ctrl+U to clear and
  Escape to cancel. All ordinary keys (including `O`, `C`, `D`, `A`, `s`, `S`, `T`, `Q`, `+` and `-`)
  are password input rather than application shortcuts. A failed attempt
  imposes a two-second local retry delay that is not reset by closing/reopening
  the prompt. No repeated prompt is required for individual tuning operations.
- In the Resource Guard, Page Up and Page Down select the first row of the
  previous or next page in both view and edit mode. The page size follows
  terminal height. The heading shows page number and visible row range.
  Paging discards a pending proposal without sending it. The selected row
  is highlighted even on monochrome terminals.
- The header shows `TUNING UNLOCKED | NO CHANGES` on a clean grant and
  `TUNING UNLOCKED | UNSAVED CHANGES` after a confirmed change. The same
  session state controls the radio indicator.
- In `[EDIT]`, Up/Down selects an option, `+/-` changes the proposal, Enter
  submits and Escape cancels the proposal (or closes the view if none is
  pending). `I` cycles resource, CPU and shared-mutex diagnostics and `O` closes the Controller;
  both discard any unsubmitted edit but retain the session tuning grant.
  Losing fresh telemetry or server tuning permission disables all SET actions
  and discards any pending edit; the grant resumes when availability returns.
  Only a new multimedia-client process requires authentication again.

- `U`: in authenticated `[EDIT]` (resource or diagnostics view), toggle
  automatic Multimedia CPU adjustment. OFF is the factory default. The
  state is reported by the Controller, and an acknowledged change updates
  the unsaved indicator. A pending CPU SET must finish before switching.
  OFF freezes the effective synthetic CPU budget; it does not restore the
  previous baseline or disable monitoring.
- In `[EDIT]`, `W` opens the profile name dialog; Enter saves or replaces
  the named file on Root. `L` lists valid stored profiles; use Up/Down and
  Enter to apply one. Save as `defaults` to select the next boot settings.
  The name and selection dialogs are modal; Escape cancels. See
  [CONFIGURATION.md](CONFIGURATION.md) for profile schema and application
  semantics. Loading requires compatible startup-only fields and sends
  one confirmed live SET at a time; it is not an atomic transaction. A
  successful save or complete load clears the session's unsaved indicator.
  Failed, cancelled or incomplete operations do not clear it. A confirmed
  SET that changes a value marks the setting unsaved; reverting it to its
  pre-edit value clears that setting's flag. Proposals, failed commands and
  automatic CPU mitigation alone do not set the flag. The indicator tracks
  confirmed client-initiated changes, not other clients or external changes.
- `R`: in unlocked tuning (resource or diagnostic view), reset the local
  interference-monitor overrun measurement for all services with fresh CPU
  telemetry. The result states how many of the three services were reset.
  This is a measurement action, not a profile setting or a remote SET.

Confirmation is asynchronous; `APPLIED` appears only after a matching
service/helper response. Closing the view or exiting the client does not undo
already applied settings or cancel requests already submitted. When enabled, automatic QM mitigation continues to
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

The outer QM container uses the qmc/crun-based systemd service. Its
upstream unit uses `Slice=-.slice`, `Delegate=yes` and
`DelegateSubgroup=supervisor`: QM is normally a peer of `system.slice` and
`user.slice`, with a delegated payload cgroup beneath `qm.service`. Inner
application services (including `multimedia.service`) are managed by the
QM-local systemd/Podman stack. The actual hierarchy is observable via
`systemctl show -p Slice -p ControlGroup qm.service engine.service` and
`systemd-cgls` on Root. Do not compare the QM and Engine CPUWeight numbers as
if they were siblings: QM competes with the entire `system.slice` at the
root level, and the Engine competes with other services within that slice.
CPUWeight is a relative scheduling weight, not a CPU reservation or a CPU
utilization percentage. `idle` is a separate scheduling mode.

The Root helper targets `qm.service` through systemd and discovers its actual
`ControlGroup` dynamically (including its parent effective CPU mask). The QM
helper targets its local `multimedia.service`.

The supplied profile sets `qm.memory_max=40` and `qm.cpu_weight=0` (idle).
A systemd generator emits these settings into `qm.service.d/90-auto-apps-profile.conf`
in the generator output directory. The controller
reads/tunes the service limit, not a separate qmc JSON `memory-max` limit.
A qmc-compatible AIB must not emit outer Quadlets or an independent finite
payload cap. The default limit covers the launcher and its entire QM subtree.
Runtime changes use `systemctl set-property --runtime` with the helper's value
checks. A stricter ancestor/payload limit would constrain that tuning and must
be investigated.
The CI target validator checks the unit and kernel memory limit and rejects an
additional finite OCI payload memory cap.

The Controller snapshot protocol is **ATS1** (984 bytes), with complete
resource nodes including shared-mutex mode/status and metrics, parent masks,
CPU diagnostics and automatic policy state. Tuning commands use the fixed
24-byte `ATC1` protocol, without a separate version field. Controller/AutoLoad
remains local (knob 8); Engine and Multimedia/SharedMutex use knob 9 (0–2)
through their existing workload method. The read-only `ATR1` request/response
bundles the three resource values, individual statuses and the parent mask.
Deploy matching Controller, proxy, native helpers and workload services;
there is no legacy wire-format decoder. See [PROTOCOLS.md](PROTOCOLS.md)
for exact binary layouts and the message-type identifiers.

CPU-budget changes use 5 ms increments. Engine/Multimedia requests greater
than the configured period are rejected by the target service. Affinity
proposals include individual available CPUs (e.g. `0x1`, `0x2`) and the full
parent mask. The helper validates against the *parent* effective cpuset,
not the unit's own currently restricted cpuset, so re-expansion is possible
without granting CPUs outside the partition.

### Polling and diagnostics

`controller.poll_seconds` defaults to 15 (range 5–300 seconds).
Each round issues one batched resource request per target (three Root, one QM).
The native agents reuse a partition-local private systemd D-Bus connection
and read the unit's properties and effective cpuset. No systemd bus is mounted
into the SOME/IP containers. Synthetic tuning GETs are separate (5 seconds),
and snapshots and incoming health are independent of resource polling (1 Hz
publication). Confirmed manual SET responses update the visible resource value
without waiting for the next poll. The QM resource-status age is the time
since its resource read, not a 1 Hz health heartbeat.

Press `I` inside the Controller to cycle resource → CPU diagnostics → shared-mutex diagnostics → resource. CPU diagnostics shows
separate CPU and RAM states, the configured period/deadline, completed jobs,
worker CPU utilization, work-only off-CPU time, cumulative and windowed work
and cycle misses, skipped releases, lateness of releases/Engine phase changes,
and the measured miss rate. All workload services use `ATH1` health telemetry. Engine and Multimedia
provide CPU windows and shared-mutex diagnostics. Sensors reports real worker
CPU utilization and CPU/RAM health, but no synthetic-job windows or shared
mutex diagnostics. Its frame-deadline misses are reported by the interference
monitor. The QM partition exposes resource settings through the native agent,
not per-worker health, CPU timing or shared-mutex telemetry. In the diagnostic
views `N/A` means the metric is not applicable to that target; `--` means a
supported measurement is missing or stale. A measured zero is displayed as
zero, not as `--`.

Start with the three bold labels in the CPU view. Compare Engine and
Multimedia across each row. **CPU share** is the worker percentage shown
in the Interference Monitor. **Work misses / total** and **Cycle misses / total**
each show the latest reporting window on the left and the cumulative count
since that service started on the right. **Skipped / total** follows the
same convention. For example, `3/2308` means three misses in the latest
window, already included in 2,308 since startup. The Monitor’s local reset
does not clear the Controller totals. See **Samples/window ms** for the
number of samples and the actual window length.

Work interference uses the threshold (`target CPU ms * 1.10 +
10 ms`). Cycle deadlines instead measure completion relative to the anchored
release; missed slots are counted and not replayed. A synthetic CPU warning
remains visible for two seconds after a miss; setting the budget to zero
clears it on the next health report while retaining cumulative counters.
Neither synthetic threshold is a validated functional safety deadline.
The legacy Engine phase-lateness field is now unknown (`--`): journey
scheduling moved to the multimedia client. It is not a communication latency
measurement or an end-to-end safety claim.

Work wall/off-CPU sums cover completed jobs, excluding intentional sleep.
Worker CPU share uses CPU-clock deltas between health reports (initial or
unavailable-clock fallback: completed-work accounting). Runqueue sum/max
uses `/proc/thread-self/schedstat` during work; max is the greatest cumulative
runqueue wait of one completed job, **not** the maximum single descheduling
interval. It is unknown if schedstats is unavailable. Guest steal is an
aggregate `/proc/stat` delta; zero does not establish host isolation.
Source counters are cumulative over the service lifetime. The `Overrun events`
row in the interference monitor shows the work-overrun count for Engine and
Multimedia, and the frame-deadline miss count for Sensors. `R` establishes a
local zero reference for the current client without clearing source counters,
health, the miss-rate window, or automatic mitigation. A detected provider
counter/sequence restart starts a new measurement epoch; a mere disconnect
preserves the reference. The diagnostics page continues to show source totals.
The displayed work-miss rate is based on observed windows (up to 60 seconds; at least 10 seconds coverage),
not on a single instantaneous health flag.

### Shared mutex: cross-partition interference

Use `O`, authenticate to view, then `T` and authenticate again for tuning.
Select the `Engine / Shared mutex` and `Multimedia / Shared mutex` rows with
arrows, adjust with `+`/`-` and confirm each with Enter. `Local mutex` remains
independent. Only confirmed changes affect the dirty indicator. Save with
`W` or load with `L` in the resource view, as for other knobs.

| Mode | Value | Effect |
| --- | ---: | --- |
| OFF | 0 | Worker does not acquire the common lock. |
| BLOCKING | 1 | Wait for the lock with periodic cancellation checks. |
| TIMED | 2 | Skip the job if the nominal 50 ms acquisition budget expires. |

Both participants must opt in and have nonzero active CPU workloads to
contend. Press `I` twice from the resource view to see mapping availability,
worker state, latest/current wait and hold times, lifetime maxima, contention,
timeout, owner recovery and error counters. These values are provider-lifetime
measurements, not Controller-local resettable overrun offsets. `R` still only
resets the existing monitor overrun counters. `N/A` denotes a non-participant (QM partition or Sensors); `--` denotes
missing or stale telemetry from a participant. An available mapping does not
prove that the lock is held.
See [SHARED-MUTEX.md](SHARED-MUTEX.md) for a step-by-step experiment and
troubleshooting.

### Two-vCPU virtual baseline

The supplied `/etc/auto-apps/defaults` profile specifies Engine 80 ms and
Multimedia 25 ms peak CPU budget with 100 ms period/deadline. Use the profile
keys `engine.period_ms`, `engine.deadline_ms`, `multimedia.period_ms` and
`multimedia.deadline_ms` to configure the startup timing. Periods are 5–2000 ms;
deadlines are 1 ms through the period. CPU budget zero disables synthetic CPU
work; nonzero peak budget must fit the period. Slow/Reverse/Halt/Parking and
radio-only use half the peak (Engine 40 ms, Multimedia 12.5 ms); Fast and moving video use the respective full
peak. The local mutex defaults to FREE; HELD simulates intra-process interference.
Engine and Multimedia shared-mutex modes default to OFF.
RT scheduling is opt-in (`engine.allow_rt`); the initial priority is zero.

Engine and Multimedia deliberately share CPU 1 (`0x2`) in the factory
profile. The generated systemd drop-ins express this as `AllowedCPUs=1`.
CPU 1 must be online and available to both partitions. QM as a whole,
Sensors and Controller are unrestricted by default. Change Multimedia to
`0x1` in the Controller for an isolation comparison (QM must allow CPU 0).
Both workloads can be adjusted for different clusters and saved as named
profiles; `defaults` is applied on the next boot. An additional A/B test may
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

1. Startup permission `controller.tuning_enabled=1`, independent live opt-in
   `controller.auto_load_enabled=1` (toggle `U`), and a confirmed current
   Multimedia CPU budget from the SOME/IP GET method.
2. Five consecutive distinct valid CPU windows with completed jobs and a measured
   *work-interference threshold violation* (not just `DEGRADED` due to RAM/mutex problems).
3. No current manual or automatic CPU-write request and at least 60 seconds
   since the last confirmed reduction. Samples with >=75% work-only off-CPU time are
   treated as **ambiguous blocking/throttling**, not proven CPU demand, and
   cannot trigger automatic reduction.

OFF is the shipped default. A switch transition clears accumulated evidence;
OFF blocks reductions and restorations, while manual tuning and health
collection continue. It does not undo a previous reduction. A switch request
is rejected while a CPU write awaits confirmation; retry after it completes.
If a previously sent SET timed out, its remote effect cannot be ruled out;
subsequent GETs determine the effective value. Save as `defaults` to persist
the selected state for the next boot.

Each reduction halves the current budget down to a minimum of **5 ms**, one
step per acknowledgement. A timeout invalidates the assumed current budget,
forces a new GET, and backs off instead of repeating writes blindly.

The active profile's `multimedia.cpu_ms` sets the initial recovery baseline.
A successful manual Multimedia CPU change (including loading a profile)
becomes the new baseline and cancels the current recovery interval. Saving
a profile captures the confirmed current budget, including any automatic
reduction, rather than a hidden pre-reduction value.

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

The native helper links `libsystemd` (build dependencies: `systemd-devel`
and `pkgconfig`). Build the RPM from committed sources (`Makefile.rpm` uses
`git archive HEAD`), then build the application container and AIB image from
`auto-apps.aib.yml`.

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

An inherited listener failure is logged as
`HOST-AGENT: systemd socket activation: <reason>`. First confirm that **both socket and service units** are active before
interpreting any QM `OFFLINE` value. Look for `RESOURCE-AGENT: scope=QM` and
`VSOMEIP identity: Controller QM Agent client=0x1005`. A live socket unit and
successful helper start still do not guarantee SELinux permits the
`qm_container_ipc_t` container to connect. Check AVC records if the QM
resource path remains unavailable. Verify read-only resource values before
any manual tuning operation.

The boot profile's `controller.tuning_enabled` gates both native resource
helpers and the Controller's writes, including profile storage. The shipped
demo enables it. A disabled gate permits observation but not SET or profile
operations. `SCHED_FIFO` also requires the service-specific authorization
and Linux capability.

## Validation limits

Local unit and configuration tests cover idle CPUWeight, mixed manual/auto
budget behavior, stable recovery, timeouts, and the Root/QM application/unit
layout. The actual AutoSD 10 image, its SOME/IP routing, systemd manager
access, SELinux permissions, and running cgroups must be validated on target.

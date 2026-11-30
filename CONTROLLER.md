# Auto Apps Controller – AutoSD 10 runtime resource demonstrator

The Controller is **demo-only**, not a safety-certified controller or an
alternative to AutoSD partition/SELinux isolation. SOME/IP client IDs and the
`tuning_enabled` flag are not authentication. Do not deploy writable tuning
outside a trusted, isolated demonstration setup.

## Architecture

| Process/unit | Placement | Responsibility |
| --- | --- | --- |
| `controller.service` (Quadlet) | Root `ipc_t` container | SOME/IP health, bounded tuning decisions, 1 Hz `ATC3` snapshots |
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
actual values from `systemctl show` after successful writes. For QM, all
resource operations run under the **QM systemd manager**, not the Root manager.
The QM SOME/IP proxy uses the packaged `/usr/share/auto-apps/vsomeip-ipc.json`
with the proven UDS route, not the old, refused `10.88.0.1:31000` TCP endpoint.
The global `/etc/vsomeip.json` files are not modified. The older optional
`configure-qm-agent-vsomeip.py` utility remains available for diagnostics, but
is **not** in the QM agent's normal startup path.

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
resource requests still use the same fixed 28-byte controller protocol. The
native agents no longer need `ReadWritePaths` for listener creation. The QM
socket unit owns the private `/run/auto-apps-qm-agent` directory: do not use
`RuntimeDirectory=` in the helper at the same time. The QM proxy mounts the
QM-local socket directory read-only; it no longer receives the obsolete
Root-created `/run/auto-apps-qm-agent` or Root Controller socket mounts.
Root/QM vsomeip and DLT continue using existing shared `/run/ipc` mounts.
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

In `multimedia-client`, press `C` for the Controller view, `T` to enable edit,
Up/Down to select an option, `+/-` to change the proposal, Enter to submit and
Esc to cancel. Confirmation is asynchronous; `APPLIED` appears only after a
matching service/helper response. Live measurements have separate per-knob
statuses (`UNKNOWN`, `OFFLINE`, `TIMEOUT`, `DENIED`, `UNSUPPORTED`).

**CPUWeight includes `idle` below numeric `1`.** For example the QM row
allows `11 -> 1 -> idle` with `-`, and `idle -> 1` with `+`. The wire protocol
encodes `idle` as `0`; the systemd agent translates `0` into the literal
`CPUWeight=idle` (never `CPUWeight=0`). Numeric weights are bounded to
1–10000 for services and 1–100 for QM. A missing systemd value is displayed
as `default (100)`; `MemoryMax=infinity` is `unlimited`. CPUWeight and
memory/affinity bounds are independent from synthetic demo workload budgets.

The `Controller` snapshot protocol is **ATC3** (previously ATC2). It now
includes baseline/current synthetic Multimedia CPU ms, last automatic action
and cause, reductions, restorations and pending state. The Multimedia Client
must be rebuilt with the Controller. The existing fixed 28-byte `ATC1`
command protocol and SOME/IP service/client IDs are unchanged.

## Automatic synthetic CPU regulation

The Controller may adjust **only the Multimedia service's synthetic CPU-work
budget**. Never Engine workload, QM MemoryMax, CPUWeight, affinity, RAM,
mutex or RT scheduling automatically. It requires:

1. Opt-in `AUTO_APPS_CONTROLLER_TUNING=1` and a confirmed, current Multimedia
   CPU budget from the SOME/IP GET method.
2. Five consecutive fresh CPU-health samples reporting a measured CPU
   *deadline overrun* (not just `DEGRADED` due to RAM/mutex problems).
3. No current manual or automatic CPU-write request and at least 60 seconds
   since the last confirmed reduction. Samples with >=75% off-CPU time are
   treated as **ambiguous blocking/throttling**, not proven CPU demand, and
   cannot trigger automatic reduction.

Each reduction halves the current budget down to a minimum of **20 ms**, one
step per acknowledgement. A timeout invalidates the assumed current budget,
forces a new GET, and backs off instead of repeating writes blindly.

The policy captures the baseline from the first confirmed GET. Optionally
`AUTO_APPS_MM_CPU_BASELINE_MS=150` defines the desired initial target, even
if a previous Controller already reduced the running Multimedia process.
The supplied AIB manifest uses this value, matching
`RADIO_DEMO_CPU_MS=150`. A successful **manual** Multimedia CPU change becomes
the new baseline and cancels the current recovery interval.

When CPU **and available RAM health** remain normal and the last CPU deadline
miss is zero for **90 consecutive seconds**, the Controller restores at most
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

Unpack the change overlay at the project root, commit if building via
`Makefile.rpm` (`git archive HEAD`), and rebuild the RPM, application container
image, and AIB image from `auto-apps.aib.yml`.

Root checks (on the AutoSD Root host):

```sh
systemctl status auto-apps-controller-host-agent.socket auto-apps-controller-host-agent.service controller.service
systemctl show auto-apps-controller-host-agent.socket -p ActiveState -p Listen -p SocketMode
ss -xlnp | grep host.sock
ls -lZ /run/ipc/auto-apps-controller/host.sock
journalctl -b -u auto-apps-controller-host-agent.socket -u auto-apps-controller-host-agent.service --no-pager -n 100
systemctl show qm.service engine.service sensors.service -p CPUWeight -p MemoryMax -p ActiveState
```

QM checks (first enter `podman exec -it qm /bin/bash` from Root):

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

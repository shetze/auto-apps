# Auto Apps 0.9 — demonstration architecture

**Scope:** the AIB-defined AutoSD 10 target in `auto-apps.aib.yml`, the native
helpers, the SOME/IP applications, and their configuration and verification
paths. This is an implementation description, not a normative safety concept.
For day-to-day operations see [Demo overview](README.md), [Controller](CONTROLLER.md),
[Configuration](CONFIGURATION.md), [Protocols](PROTOCOLS.md),
[SELinux packaging](SELINUX-PACKAGING.md)
and [CI/CD](TEKTON.md).

The diagrams are UML deployment, component, sequence and state-machine views.
Every embedded SVG has a corresponding editable diagrams.net/draw.io source.
Open the linked `.drawio` file in draw.io to modify shapes and connectors.
The SVG previews are generated from the same layout; when editing a diagram,
export an updated SVG alongside the source so Markdown and the editable file
stay consistent. Paths to implementation files below are relative to the
repository root.

## 1. Purpose and architectural boundaries

The demo exposes the effects of intentional resource interference between
vehicle-like services and quality-managed multimedia workloads. It separates
three mechanisms that must not be confused:

- **Functional application behavior:** Engine vehicle modes, camera activation,
  radio volume, video presentation and SOME/IP service availability.
- **Synthetic interference:** explicit CPU-time budgets, deliberate memory
  allocations, local mutex blocking and optional cross-partition mutex blocking; periodic observation of timing and resource
  effects. These are adjustable test stimuli, not systemd resource limits.
- **Real platform controls:** cgroup v2 memory ceilings, CPU weights and
  effective CPU affinity. A scoped native resource helper applies changes
  through the responsible systemd manager. Engine real-time priority is a
  separately bounded synthetic-worker scheduling setting.

The experiment deliberately permits contention on a two-vCPU target. It
supports comparisons between an unconstrained shared CPU, differentiated
weights, affinity isolation and bounded memory. It does **not** establish
Freedom from Interference (FFI), worst-case timing guarantees, an ASIL/SIL
classification or a certified safety architecture. Root and QM refer to
runtime placement, not to the certification status of these applications.

For product scope, see the [Red Hat In-Vehicle OS overview](https://www.redhat.com/en/resources/in-vehicle-operating-system-detail).
It describes a noncontainerized ASIL execution space. The AutoSD demo
runs Engine, Sensors and Controller in Root containers, so their placement
cannot be used as evidence of that product configuration.

## 2. Deployment: Root and QM execution domains

![UML deployment diagram](diagrams/01-deployment.svg)

[Editable draw.io deployment diagram](diagrams/01-deployment.drawio)

The Root OS hosts the native systemd manager and the Engine, Sensors and
Controller Quadlet containers under `ipc_t`. The outer QM partition is the
qmc/crun container managed by Root `qm.service`. It has its own systemd
manager and inner Podman/Quadlet containers under `qm_container_ipc_t`.
The Multimedia service and client use separate QM Quadlets. Both run the
same image. Only the server mounts the shared workload mutex. The client
container keeps an idle `sleep infinity` process so that `radio` can attach
a fresh foreground UI with its own terminal using `qmc exec` and `podman exec`.

| Unit or executable | Runtime placement | Responsibility |
| --- | --- | --- |
| `engine.service` / `engine-service` | Root, `ipc_t` | Physical vehicle dynamics, local watchdog and synthetic CPU/RAM/mutex workload; bounded RT option |
| `sensors.service` / `sensors-service` | Root, `ipc_t` | Simulated reverse camera, ultrasonic data and sensor health |
| `controller.service` / `controller-service` | Root, `ipc_t` | Drive Guardian, status aggregation, dispatch, policy, profile orchestration |
| `auto-apps-controller-host-agent.service` | Root native | Root resource scope; persistent profile storage |
| `qm.service` | Root-managed qmc/crun | Outer resource boundary for all QM processes |
| `multimedia.service` / `multimedia-service` | QM, `qm_container_ipc_t` | Radio, load, server-side media decoding/streaming |
| `multimedia-client.service` / `multimedia-client` | QM, `qm_container_ipc_t` | Interactive terminal, local load and Demo Runner |
| `routingmanagerd.service` | QM, `qm_container_ipc_t` | Sole vSomeIP routing host |
| `controller-qm-agent.service` | QM, `qm_container_ipc_t` | SOME/IP proxy to QM native resource helper |
| `auto-apps-qm-resource-agent.service` | QM native | QM-local Multimedia cgroup scope |

### 2.1 Middleware and IPC

The deployed applications use `config/vsomeip-ipc.json` installed at
`/usr/share/auto-apps/vsomeip-ipc.json`; `vsomeip-identity.hpp` establishes
stable application identities. The outer QM configuration mounts shared
`/run/vsomeip`, `/run/ipc` and `/run/dlt` paths, plus a dedicated
`/run/auto-apps-shared` mount for the optional cross-partition lock (diagram 08). Root's router and router
socket are masked; the sole router in QM owns the vSomeIP listener. DLT
logging is auxiliary and not an alternate control path. Most application
containers use `Network=none`; Multimedia uses host networking in the AIB
manifest, but the specified demo transport is the shared UDS path. The
standalone Quadlet files in the repository are not the complete AIB topology.

Registration, endpoint availability and valid health are distinct states.
The Root applications are not ordered after the QM router: Engine can
continue its simulated state progression and local worker activity without
QM, and Controller can observe Root resource limits independently. Loss of
the sole QM router interrupts remote service discovery and telemetry; Root
process availability does not imply usable cross-partition communication.

### 2.2 Resource hierarchy and private control sockets

The outer `qm.service` cgroup includes the entire QM environment, including
its native manager, routing service and nested application workloads. Root
Engine and Sensors are outside that hierarchy. A child Multimedia limit
cannot grant resources disallowed by its parent. The Root manager is
responsible for `qm.service`, `engine.service` and `sensors.service`; the QM
manager owns both Multimedia units. Controller tuning targets only `multimedia.service`.

The Controller does not mount a host D-Bus socket. Root systemd creates
`/run/ipc/auto-apps-controller/host.sock`, and QM systemd creates
`/run/auto-apps-qm-agent/qm.sock`, both as `ListenSequentialPacket=` sockets
with `Accept=no`, directory mode 0700 and socket mode 0600. The native helper
validates the systemd-provided FD name/type/path, checks the peer UID and
uses a fixed unit allowlist from `controller-agent-scope.hpp`. The QM socket
is local to QM. The Root socket's parent tree is shared with QM, so pathname
visibility alone is not isolation; Unix permissions, peer credentials and
SELinux are required. No arbitrary unit, file path or systemctl argument is
accepted.

`controller-systemd.cpp` implements partition-local D-Bus resource reads;
`controller-systemd.hpp` contains value conversion, range and parent-cpuset
checks and the bounded runtime SET path. `controller-host-agent.cpp` uses
the same executable in explicit `--root` and `--qm` scopes. The Root scope
also implements profile operations. See [Controller socket details](CONTROLLER.md)
for service ordering and target diagnosis.

## 3. Logical service architecture and interfaces

![UML component diagram](diagrams/02-components.svg)

[Editable draw.io component diagram](diagrams/02-components.drawio)

All service instances are 1. `services.hpp` defines the IDs; the application
IDs are fixed by the same definitions and vSomeIP identity configuration.
The logical message paths below use the shared router rather than indicating
separate physical connections.

| Service / client | Service or client ID | Methods / events relevant to the demo |
| --- | --- | --- |
| Multimedia (Radio) | `0x1000` | Slide requests `0x0009`, radio play, volume and station methods `0x0001`–`0x0005`; camera-active lease `0x0006`; video catalog/control `0x0007`, frames `0x8006` / `0x400a`; metadata group `0x4001`; health `0x8005` / `0x4004` |
| Engine | `0x1001` | Reverse GET `0x0001`; mode SET `0x0003` (Controller only); motion `0x8005` / `0x400b`; reverse `0x8001` / `0x4002`; mode `0x8003` and hold `0x8004` / `0x4008`; health `0x8002` / `0x4003` |
| Multimedia client | client `0x1002` | Radio requests, drive requests via Controller; ATV1 motion, metadata, health, video, camera and Controller subscriptions |
| Sensors | `0x1003` | Camera `0x8001` / `0x4005`; ultrasonic `0x8002` / `0x4006`; camera status `0x8003` / `0x4007`; health `0x8004` / `0x4009` |
| Controller | `0x1004` | SET `0x0001`; profile `0x0002`; drive `0x0003`, measurements `0x0004`, PAS1 `0x8011` / `0x4011`; status FIELD `0x8010` / `0x4010` |
| QM resource proxy | `0x1005` | Apply / resource query `0x0001` |

Engine, Multimedia and Sensors also implement `DEMO_TUNE_METHOD_ID=0x0008`
for workload GET/SET. Health is separate from application data so a
subscriber to reverse state does not implicitly consume CPU diagnostics.
The client and server both receive ATV1. The server still uses mode for reverse volume.
Camera frames use the reliable event interface defined by the Sensors
protocol; in this deployment middleware uses its local IPC configuration.

### 3.1 Functional data paths

Engine is authoritative for the applied vehicle mode and actual Parking state. Multimedia
subscribes to mode, temporarily reducing the radio volume to 30% in Reverse.
The radio starts off. Fast leaves volume unchanged.
Sensors subscribes to atomic Engine motion and derives the fixed obstacle’s
clearance from position. The camera remains active through a stop and forward
clearance. Independent PAR1 range feedback goes to the always-active Controller
Parking Assistant, which limits reverse speed and latches a protective stop.
The client subscribes to mode and assist status and decides whether to render
radio, video, camera, monitor or Controller overlays; it does not invent an
Engine state when telemetry is stale. The multimedia client owns the journey state machine and Demo Runner. Both
manual and timed drive commands use the Controller Guardian; the UI waits for
the authoritative Engine field rather than changing the displayed mode
optimistically. Radio/video controls keep their existing direct service paths.

The terminal client uses ncursesw for rendering. The Multimedia service owns
the installed ASCII/ANSI library, libcaca decoding and the playback clock
(`mm-video.cpp`, `mm-video-server.cpp`). The UI (`mm-video-client.hpp`)
requests a catalog and a leased playback session, and consumes reliable
character/colour frame events (`mm-video-protocol.hpp`). No media file is
opened by the client. The simulated camera and distance protocol is distinct:
frames are generated by `sensors-simulation.cpp` and validated by
`sensors-protocol.hpp` / `sensors-client-state.hpp`. At 30 km/h and above, the client
replaces an open video view with a warning and the server suppresses frames.
Both use the last valid Engine motion sample and resume below the threshold.
The camera uses a separate
presentation lease; both leases expire when the client disappears.

### 3.2 Video playback and interference

![UML video playback sequence](diagrams/10-video-sequence.svg)

[Editable draw.io video playback sequence](diagrams/10-video-sequence.drawio)

The message handler returns a catalog or updates small playback-control state
without decoding media. The Multimedia CPU worker loads selected media into
server memory and produces frames. Synthetic CPU work, optional local mutex
holding and shared-mutex acquisition run on that same worker, so a delayed
or blocked worker cannot generate frames. Successful cycles permit video work
in their slack; a timed-out cycle suppresses it until another successful/idle
cycle. With synthetic load disabled, normal video work continues. The actual
video decode/serialization time is additional CPU demand, not included in the
synthetic CPU-work sample, but it does affect cycle scheduling and the worker's
total CPU utilization. Synthetic radio RAM allocation still belongs to the
radio main thread; decoded video is additional real memory demand in the
Multimedia cgroup.

The server clock advances past missed deadlines without enqueuing old frames.
The client accepts only the current session, fresh sequence and control serial,
retaining the latest decoded wire frame. It never advances its own local media
clock. Speed warnings, reverse-camera and Controller overlays pause the video lease's
media clock; the client requires a new frame after resume. There is no claim
of bounded transport latency or a qualified media safety interlock. See
[ANIMATIONS.md](ANIMATIONS.md) for limits and [PROTOCOLS.md](PROTOCOLS.md)
for the exact message layouts.

## 4. Client journey state machine and Engine workload model

The [supervision diagram](VEHICLE-DYNAMICS.md#startup-and-departure) shows
who can request movement, which component authorizes it and where lease
expiry is enforced. The journey diagram below describes the UI timer only.

![UML state machine for the automatic client journey](diagrams/05-engine-state.svg)

[Editable draw.io client journey state machine](diagrams/05-engine-state.drawio)

The Engine starts in Parking with zero speed and only applies drive commands
from Controller. The multimedia client uses the nominal 60-second departure
and traffic-light cycles (`demo-modes.hpp`, `drive::Journey`) or selects a mode
manually. The always-active Controller Guardian (`drive-state-machine.hpp`)
validates intent, mediates direction changes via Halt and confirmed standstill,
and supervises client renewal, Engine feedback and acknowledgements. Engine
(`vehicle-dynamics.hpp`) integrates traction, rolling/air resistance and
braking with monotonic elapsed time. It publishes ATV1 atomic motion at 5 Hz
alongside legacy fields. Its independent five-second lease (600 ms in Reverse) triggers emergency
braking on loss of Controller/routing. A normal or emergency Park is only
reported after actual standstill. The UI phase clock waits for confirmed
transitions; the automatic journey does not bypass the Guardian.

See [Parking assistant](PARKING-ASSISTANT.md) and [Vehicle model and Guardian](VEHICLE-DYNAMICS.md) for parameters,
state transitions, timing, protocol and fault experiments. The 60-second
cycle timing in the UML above is nominal and the diagram shows **client
intent**, not the physical state machine. These mechanisms remain best-effort
under interference, not a certified stop or real vehicle safety mechanism.

### 4.1 CPU, RAM and mutex interference

`config/profiles/defaults` is the factory profile, not a substitute for confirmed
runtime values. In 0.9, Engine has a peak 80 ms CPU-time budget with a 100 ms
period and 100 ms cycle deadline. Fast uses the full budget; the other modes
use half, including Parking. Multimedia has 25 ms peak and 100 ms
period/deadline. Radio-only uses half and active moving video/camera uses the
full budget when allowed. In terms of single-core synthetic demand:

| Mode / workload | Engine per period | Multimedia per period | Combined synthetic demand on CPU 1 |
| --- | ---: | ---: | ---: |
| Parking/Slow, radio only | 40 ms | 12.5 ms | 52.5% |
| Reverse/Slow, moving image visible | 40 ms | 25 ms | 65% |
| Fast, radio on, video blocked | 80 ms | 12.5 ms | 92.5% |

These are requested worker CPU budgets divided by the common period, not
measurements or guarantees. Actual CPU demand includes service control,
rendering, routing, systemd, kernel activity and other tasks. Idle weighting
on QM, host scheduling, affinity and blocking can change response time
substantially. Engine and Multimedia start on CPU 1 (mask 2); the initial QM
memory cap is 40%, CPUWeight is idle, Engine/Multimedia weight is 100. Root
and QM resource settings are generated from the profile. Engine RAM defaults
to 10 MiB, Multimedia to 256 MiB, Sensors to 0; synthetic allocations are
independent of cgroup MemoryMax. The local mutex defaults to FREE; holding it is an
intentional intra-process contention stimulus. The shared mutex defaults to
OFF for both Engine and Multimedia. RT defaults to SCHED_OTHER (priority 0),
with bounded Engine priority 1–5 only when permitted and with CAP_SYS_NICE.

The interactive client can additionally act as an uncontrolled process in the
separate QM client container. Its optional CPU workers run as ordinary process
threads; a separate RAM worker faults in anonymous private pages with no
synthetic headroom check or total allocation ceiling. Neither worker changes
service budgets, cgroup settings, scheduling policy or saved profiles.
The requested CPU steps are bounded by the client's allowed CPUs at each
increase, while actual process CPU is measured independently. The memory
rate is bounded, but total memory is not. Service-local safety/headroom checks
cannot prevent memory pressure created by this other process. Each container has its own unit limits.
Both share the ancestor QM limits and compete for its resources. The kernel may
select a victim in either container under QM-wide memory pressure.
See [CLIENT-LOAD.md](CLIENT-LOAD.md).

### 4.2 Cross-partition synchronization: shared mutex

![UML deployment detail of the shared lock](diagrams/08-shared-mutex-deployment.svg)

[Editable draw.io shared-mutex deployment diagram](diagrams/08-shared-mutex-deployment.drawio)

The optional shared-mutex experiment intentionally introduces a temporal
coupling between the synthetic Engine and Multimedia CPU workers despite
separate cgroup resources. It is not a SOME/IP RPC and does not use a socket
or a controller agent for the lock itself. Both processes map the same
boot-owned inode `/run/auto-apps-shared/mutex` with `MAP_SHARED`. The outer QM
qmc mount exposes the dedicated directory and the two application Quadlets
bind only the file. The file is labeled `auto_apps_mutex_t` by the packaged
policy; the root profile staging service initializes and labels it before
Engine or QM can start. Root owns its lifecycle; no worker creates, unlinks
or replaces the lock, and no application payload is stored there.

`demo-shared-mutex.hpp` initializes a native `pthread_mutex_t` once using
`PTHREAD_PROCESS_SHARED` and `PTHREAD_MUTEX_ROBUST` (default non-PI protocol).
Both workers must use the same compatible Linux/libc ABI. The file header
checks the layout version and size; this is not a portable serialized
pthread object. Normal process/container restart leaves the inode intact;
reboot recreates the ephemeral runtime file. The kernel's shared futex and
robust-owner-death handling provide the synchronization.

![UML sequence diagram of the cross-partition interference](diagrams/09-shared-mutex-sequence.svg)

[Editable draw.io shared-mutex sequence diagram](diagrams/09-shared-mutex-sequence.drawio)

Each participating worker independently selects OFF, BLOCKING or TIMED.
At a periodic CPU release, it snapshots its settings and local state,
releases `main_mutex` before any cross-partition wait, then requests the
shared lock. The lock protects only the synthetic CPU job; if local HELD is
also configured, that worker reacquires its own local mutex *after* obtaining
the shared lock. Neither the application callbacks nor the Controller take
the shared lock. Therefore this feature demonstrates a missed synthetic
periodic function, not a direct mutex dependency of the actual Engine vehicle
mode state machine. Health/control can continue while the CPU worker waits,
subject to normal resource availability and independent local locking. In
Multimedia the same worker also produces video frames, so a delayed or skipped
CPU job can now delay or suppress an actual delivered frame.

BLOCKING has no application wait deadline; short monotonic timed waits allow
a worker to notice mode changes and shutdown. TIMED has a fixed nominal 50 ms
acquisition budget. Timeout skips the job and records both the timeout and
skipped release; it does not pretend that the job executed. A mode change
cancels a pending acquisition when observed, and an already acquired job
may finish before the new mode takes effect. A dead owner produces
`EOWNERDEAD`; because there is no protected application data, the next owner
marks the lock consistent and records a recovery. A live stalled owner can
still block BLOCKING mode. Fatal lock errors skip the job and are visible in
telemetry. Missing mapping rejects enabled startup or runtime activation;
OFF can still be used in a standalone setup without the mapping.

The shared-lock wait is outside the work-only CPU interval and is included
in release lateness and cycle completion relative to the original release.
The auto-load policy still evaluates completed-job CPU work-overrun evidence,
not shared-lock contention or timeouts by themselves. This preserves the
separation between scheduling and synchronization interference. See the
[experiment guide](SHARED-MUTEX.md) for mode semantics, diagnosis and an
on-target comparison with separate CPU affinities.

### 4.3 Measuring the effects

Engine and Multimedia separate application/control, CPU-work and RAM-work
activity. `demo-cpu.hpp` paces the CPU worker against a monotonic wall-time
period; the measured work budget uses thread CPU time rather than arbitrary
busy-loop iteration counts. It records work execution, off-CPU time while
work is outstanding, release delay, runqueue timing where available, work
misses, cycle misses and skipped releases. It aggregates windows without
counting intentional periodic sleep as work interference. `demo-health.hpp`
encodes a single fixed ATH1 health payload for all three workload services.
Engine and Multimedia report valid CPU windows and shared-mutex metrics when
available; Sensors reports basic worker health without those measurements.
A forced report may repeat the same window sequence, so duplicated windows
are not independent observations. Kernel diagnostics (for example scheduler
statistics and guest steal) can be unavailable.

Controller subscribes to health, tracks freshness and builds diagnostic
snapshots. Its miss-rate history covers observed windows (up to 60 seconds,
with at least 10 seconds coverage for the displayed rate). The monitor in
`mm-client-state.hpp` uses local offsets against provider totals to measure a
new interval. `R` resets those local offsets only for fresh providers, not
source counters, Controller history, or regulation state. This allows
repeatable measurements without restarting the services.

## 5. Controller execution and tuning

![UML sequence diagram for live tuning](diagrams/03-tuning-sequence.svg)

[Editable draw.io tuning sequence](diagrams/03-tuning-sequence.drawio)

The Controller in `controller-service.cpp` is a coordinator, not a general
remote shell. It keeps a mutex-protected Snapshot with four resource nodes
(QM, Engine, Multimedia, Sensors), recent health, per-knob read-back status,
command serial and regulator provenance. The threads are intentionally
separate: 1 Hz status heartbeat/timeout bookkeeping, Root and QM resource
observation (factory 15 s), workload GET observation (5 s), and queued
command dispatch. Slow native systemd operations do not block the status
heartbeat. Root agent calls are serialized separately. Deregistration
invalidates remote values, clears queued commands and prevents deferred SETs
from crossing a lost routing session.

### 5.1 Protocol and routing contracts

| Contract | Implementation / purpose |
| --- | --- |
| `ATC1` | Fixed 24-byte network-order command with serial, target, knob, value, status. Controller/AutoLoad (target 4, knob 8, 0/1) remains local. SharedMutex (knob 9, 0/1/2) is supported only by Engine and Multimedia. Existing knob IDs are preserved. |
| `ATR1` | Read-only batch resource query and reply (three knobs and effective parent CPU mask), used for periodic observation. |
| `ATS1` | Fixed 984-byte status snapshot (1 Hz); four complete resource nodes with CPU and shared-mutex diagnostics, last command, and automatic policy state. |
| `ATH1` | Fixed 164-byte workload health payload; validity bits distinguish measured from unavailable data. |
| `ATP1` | Bounded List/Load/Save profile packet, name and canonical numeric data. Root helper validates and stores files. |

The type identifiers are stable labels, not layout versions. There is one
current layout per message type; deploy matched peers without a compatibility
decoder. The complete wire layouts and SOME/IP IDs are in
[PROTOCOLS.md](PROTOCOLS.md).

The authenticated console uses `ATC1` via Controller. Controller validates
client ID, server tuning permission, serial, target and bounds; accepted
remote commands return PENDING until confirmation. For Root cgroups the
native Root helper applies and reads back the systemd property. For Multimedia
cgroups the SOME/IP proxy forwards to the QM-local helper. For workload
settings Controller issues the service's own `DEMO_TUNE` method: no cgroup
agent is involved. Controller/AutoLoad is a local switch with immediate
confirmed reply; it is never sent to any workload or native resource helper.

The matching serial, target, knob, status and value are used to interpret
completion. Timeout or disconnect does not prove that the remote operation
had no effect. A subsequent GET re-establishes the confirmed value. For a
cpuset expansion, the native helper checks the parent's effective CPU mask,
not just the currently restricted child mask. In profile loading the outer
QM mask can be expanded temporarily to permit a new Multimedia affinity.

### 5.2 Automatic load regulation (opt-in)

![UML state machine for optional load regulation](diagrams/06-auto-policy.svg)

[Editable draw.io regulator state machine](diagrams/06-auto-policy.drawio)

The closed loop in `controller-auto-policy.hpp` acts **only** on Multimedia
synthetic CPU milliseconds. The factory boot profile has
`controller.auto_load_enabled=0`, independent of the startup-only
`controller.tuning_enabled=1`. Thus 0.9 starts with automatic actions OFF but
manual tuning permitted. In unlocked tuning, `U` switches the server's live
state; a confirmed change marks the session dirty. The chosen value can be
saved as a named profile or as `defaults`. An explicitly saved ON in
`defaults` is honored at the next boot if tuning is permitted. Legacy v1
profiles implicitly use OFF.

An enabled policy needs a confirmed current CPU budget, fresh valid CPU-window
windows with completed work, no conflicting CPU SET and no indicated RAM
fault. Five distinct consecutive measured work-overrun windows can propose
one halving step, bounded below by 5 ms, with 60-second reduction cooldown.
A stable recovery window of 90 seconds (normal CPU health, no work/cycle
misses or skipped releases, no available RAM fault) allows a bounded doubling
step toward the confirmed manual baseline. A subsequent recovery step needs
another stable interval. Windows dominated by work-only off-CPU time (at
least 75%) are ambiguous and cannot trigger automatic reduction. Repeated,
missing or stale windows cannot accumulate evidence.

Each policy write is acknowledged by the Multimedia service. A timeout
invalidates the assumed current budget; a fresh GET is required before
further action. Manual Multimedia CPU SETs take precedence, with the
acknowledged value becoming the baseline. Switching OFF clears observation
streaks, leaves the current budget unchanged and prevents new automatic
reductions **and** restorations; it does not revert the baseline, cgroups or
other services. An outstanding CPU SET must finish (or time out) before a
switch is accepted; a queued automatic command that has expired is discarded.
An already sent request can still have an uncertain remote effect after a
timeout. The active state remains independent of the console lifetime.
Automatic reductions and recoveries are counted separately and shown in
Controller status. This closed loop is not a platform-level scheduler or a
safety mechanism.

## 6. Configuration and profile lifecycle

![UML profile persistence and boot sequence](diagrams/04-profile-sequence.svg)

[Editable draw.io profile sequence](diagrams/04-profile-sequence.drawio)

The numeric schema in `demo-profiles.hpp` is shared by the services, UI,
native profile generator and native storage. `demo-profile-store.hpp`
constrains names, file types and ownership, rejects traversal and symlinks,
validates all numeric fields and writes through a temporary file with fsync
and atomic rename. Only the Root helper has write authority over
`/etc/auto-apps/<name>`; QM cannot write the boot snapshot or profiles through
the QM resource helper.

1. The Root generator (`tools/auto-apps-profile-generator`,
   `auto-apps-profile-config.cpp`) reads `/etc/auto-apps/defaults` at boot and
   emits systemd drop-ins. The `auto-apps-config.service` freezes a validated
   snapshot at `/run/auto-apps-config/defaults` before consumers start.
2. Root and QM consumers use the same staged profile. The QM generator
   reads the staged data and produces the Multimedia unit drop-in. The
   application containers mount the snapshot read-only. Service restart or
   daemon-reload does not silently select a newly saved boot profile.
3. Manual tuning changes live values, not the staged file. `W` requests a
   save of the Controller's confirmed current resource/workload settings,
   the independent AutoLoad switch and active startup-only fields. A stale,
   unknown or in-flight value prevents save. An automatic reduction already
   applied is captured as the actual Multimedia CPU setting, not a hidden
   historical baseline. The Root helper stores the canonical v3 file.
4. `L` lists valid named profiles and loads a selected file. The client
   validates startup-only compatibility and affinity constraints before
   sending sequential acknowledged SETs. It switches regulation OFF first
   if currently enabled, sets the Multimedia CPU baseline and other knobs,
   and enables regulation last only if the selected profile requests ON.
   A failure or cancellation stops further writes; there is no rollback
   of already confirmed writes. Regulation can therefore remain OFF after
   a partial load. Inspect and repair the actual state before saving.
5. A file named `defaults` is special: it determines the next complete boot.
   A named profile otherwise has no effect on future boot. Existing v1
   profiles are read with AutoLoad OFF; v1/v2 profiles both migrate the new
   shared-mutex knobs to OFF and retain explicitly stored workload settings.
   All new saves and staged profiles use version 3.

See the [complete profile schema and upgrade procedure](CONFIGURATION.md).
The RPM preserves administrator-modified defaults; changing the factory
Engine default to 80 ms does not overwrite an existing explicitly saved 50 ms.

## 7. Controller console and session state

![UML Controller UI state machine](diagrams/07-controller-ui-state.svg)

[Editable draw.io Controller UI state machine](diagrams/07-controller-ui-state.drawio)

`controller-auth.cpp` / `controller-auth.hpp` implement a local verifier,
masked challenge and retry delay. The PIN hash is PBKDF2-based; the demo
ships a publicly documented factory PIN, so it is not production security.
First open (`O`) requires a view challenge. First unlock (`T`) requires a
separate challenge and currently fresh, permitted server tuning. The grant
is scoped to the client process and survives closing or switching views and
transient loss of connectivity. A new process must authenticate again.
Stale status prevents new SETs even if the local grant is still valid.

`controller-dirty-state.hpp` records original and acknowledged current values
per edited knob, plus the independent automatic-load switch. Confirmed
manual changes set the red `O*` indication; returning to the original value
clears that entry. A completed save or fully applied profile load clears the
session's dirty state, while failed/partial operations do not. Proposals,
failed commands, local measurement reset and autonomous CPU changes do not
mark dirty. The client consumes asynchronous snapshots; state is not assumed
changed merely because a request was sent. `controller-profile-ui.hpp`
implements modal profile selection and save with serial-matched completion.

The local PIN **does not authenticate network requests**. The client-ID
check and startup tuning flag are a bounded demo guard, not cryptographic
authorization. This distinction matters especially because all application
traffic shares the middleware route. Do not expose writable tuning to an
untrusted peer.

## 8. Build, deployment and verification

`CMakeLists.txt` builds the service binaries and the dependency-light unit
tests, including protocol, regulation, resource bounds, profiles, mode
transitions, health and local session state. `Makefile.rpm` derives the RPM
version (0.9) and release from committed Git history; its archive uses Git
HEAD, not uncommitted changes. `auto-apps.spec.in` packages executables,
profile generator, factory defaults, animations and a separate SELinux
subpackage. `auto-apps.aib.yml` defines deployment units, labels, mounts and
profile staging. The root and QM images and application containers must be
updated together for the new protocol and profile schema. Do not use the
older standalone Quadlets as a replacement for the AIB composition.

The Tekton pipeline in `.tekton/` builds and verifies the RPMs and container
image, prepares and validates the target through Jumpstarter, and publishes
only accepted artifacts according to [TEKTON.md](TEKTON.md). The read-only
CI controller probe observes distinct fresh ATS1 snapshots and verifies the
initial Engine Parking/hold state, actual Engine CPU budget, policy switch
and resource settings against the staged profile, including both shared-mutex
modes and successful mappings. A separate video probe verifies catalog retrieval,
remote playback, frame delivery and Stop inside the QM Multimedia container.
`scripts/ci/validate-target.sh`
also checks package versions, root/QM topology, single router, security
labels, resource limits, shared-mutex inode identity and boot-profile consistency. Unit tests alone
cannot prove correct socket ownership, SELinux access, qmc/cgroup behavior,
physical scheduling or on-target integration. The target validation must be
run with SELinux enforcing and the matched 0.9 build.

### 8.1 Suggested on-target experiment and acceptance checks

Use a new boot with the factory profile or inspect the existing persistent
configuration before changing it. Keep the vehicle mode, video lease and
CPU/RAM/local-mutex/shared-mutex settings comparable across runs.

| Check | Expected observation |
| --- | --- |
| Boot; inspect `radio` → `O` | Engine / Demo CPU ms = 80, automatic load OFF; Engine Parking; telemetry still active |
| Try `U` in view-only mode | No switch; authenticate with `T` first |
| `U` in unlocked tuning | ON after Controller ACK; `O*` red for confirmed unsaved change |
| Induce actual Multimedia CPU overrun windows | When OFF, no auto SET; when ON, reductions only after valid evidence and cooldown; manual settings still editable |
| Switch OFF after a reduction | No further reduction/recovery; current budget remains; counters and monitoring remain available |
| Save named ON and OFF profiles, load each | AutoLoad state and other acknowledged live values restored; no restart required |
| Save ON as `defaults`, reboot | ON restored if tuning permitted, Engine saved CPU budget restored; save OFF and reboot to restore default behavior |
| Reboot without saving an ON edit | Persistent OFF retained, assuming `defaults` was OFF |
| Isolate Multimedia on CPU 0; compare with both workers on CPU 1 | Record work/cycle-miss deltas and CPU share; do not infer safety guarantees from a successful demo |

For the explicit factory behavior after an upgrade, verify that the Root
persistent defaults actually contain `engine.cpu_ms=80` and
`controller.auto_load_enabled=0`, and that the staged file and installed
Root/QM binaries match the chosen profile. Do not overwrite tuned defaults
unintentionally.

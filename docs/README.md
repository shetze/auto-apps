# Auto Apps multimedia demo

The repository contains a set of applications that demonstrate how
typical automotive applications use SOME/IP to talk to each
other. These apps work both natively and in a container.

See [ARCHITECTURE.md](ARCHITECTURE.md) for deployment, components, sequences,
state machines and editable draw.io diagrams, and [PROTOCOLS.md](PROTOCOLS.md)
for service IDs, message layouts and validation rules. Commands and relative file paths
in this guide assume the repository root unless stated otherwise.

## QM runtime (AutoSD 10)

AutoSD 10 uses the qmc/crun-based QM implementation. The outer QM container
is started by `qm.service`. The AIB manifest installs shared IPC mounts under
`/etc/qmc.conf.d/50-volumes.conf` and service ordering under
`/etc/systemd/system/qm.service.d/`. A native generator reads the Root boot
profile to produce the resource-limit drop-ins. Inner application containers use
Podman/Quadlet.

Use a qmc-capable Automotive Image Builder (AIB/CAIB) and QM RPM. The image
requires a native QM rootfs with `rpm` for package identity checks and
administration. Outer `qm.container` and `qm.container.d/*.conf` files are
incompatible with this configuration; check builder and vendor settings if
`qm.service` fails its configuration guard.

From the Root partition:

```sh
rpm -q qm
systemctl status qm.service
journalctl -b -u qm.service --no-pager
qmc inspect
qmc exec /usr/bin/rpm -q auto-apps
qmc exec -t bash
```

The controller's 40% initial memory ceiling and idle CPU weight apply to the
whole `qm.service`, including nested workloads, not a separate OCI payload
limit. See [CONTROLLER.md](CONTROLLER.md) for the cgroup hierarchy.
See the upstream [QM configuration reference](https://github.com/containers/qm/blob/main/docs/docs/configuration.md)
for the container/service settings split.

## One routing manager, in QM

The sole `routingmanagerd` runs in the QM `systemd-routingmanagerd` Podman
container (`qm_container_ipc_t`, client ID `0x0101`). Root's native
`routingmanagerd.service` **and** `routingmanagerd.socket` are persistently
masked by AIB. The QM routing process binds `/run/vsomeip/vsomeip-0` itself.
Root tmpfiles creates the shared IPC directories and aliases; systemd owns
the DLT and private resource-agent listeners. Both the router and clients
explicitly use the packaged `/usr/share/auto-apps/vsomeip-ipc.json` (local UDS
routing, no network offers).

Root Engine, Sensors and Controller **must start even when QM is stopped**.
Their Quadlets wait for host tmpfiles and the local boot profile (and Controller's own native Root resource helper), never for `qm.service`, `routingmanagerd.service`, the
routing socket unit, or the existence of `vsomeip-0`. Container readiness is
conmon readiness, not SOME/IP registration. The application clients use the
vSomeIP asynchronous registration/reconnection path; they cannot elect
themselves as routing hosts. The Engine CPU/RAM workloads continue locally; its motion lease expires
and it brakes autonomously to Parking without Controller renewal. Sensors reports no
valid direction while disconnected and still runs
its local health/load loop, and Controller keeps observing Root resources.
SOME/IP offers/telemetry and remote tuning require connectivity. Loss of QM
therefore demonstrates functional communication dependence, **not** a need to
restart or stop the Root application processes. This is a demo architecture,
not a claim of safety independence or bounded communication recovery.

Build the image from the matching RPM/SELinux module, application container
and AIB manifest. Never unlink a live routing socket or lock file.

On an isolated demo target, after saving any tuning settings:

```sh
systemctl is-enabled routingmanagerd.service routingmanagerd.socket
# Both: masked
systemctl stop qm.service
systemctl stop engine.service sensors.service controller.service
systemctl start engine.service sensors.service controller.service
for unit in engine.service sensors.service controller.service; do
    systemctl is-active "$unit" || break
done
systemctl is-active qm.service   # inactive
pgrep -af '^([^[:space:]]*/)?routingmanagerd([[:space:]]|$)'      # no process while QM is stopped
ls -lZ /run/vsomeip/             # no live vsomeip-0 listener
systemctl start qm.service
qmc exec systemctl status routingmanagerd.service
qmc exec podman logs systemd-routingmanagerd
stat -Lc '%d:%i' /run/vsomeip/vsomeip-0
qmc exec stat -Lc '%d:%i' /run/vsomeip/vsomeip-0
# Inspect the actual router filesystem as Root; require one matching PID.
router_pid=$(pgrep -f '^([^[:space:]]*/)?routingmanagerd([[:space:]]|$)')
if [[ $router_pid =~ ^[0-9]+$ ]]; then
    stat -Lc '%d:%i' "/proc/$router_pid/root/run/vsomeip/vsomeip-0"
fi
```

Compare the socket device/inode values and check registration/telemetry in
Engine, Sensors, Controller and Multimedia logs. The CI guest also verifies
that the QM process owns the listening kernel FD and that the *same* Root
client processes register and exchange telemetry after QM comes up. It fails
if a socket remains after stopping QM; it does not delete it.
The SELinux policy includes explicit Root/QM IPC stream connections and
vSomeIP file/socket permissions for the QM router. Investigate actual AVCs
with `ausearch -m AVC,USER_AVC -ts recent -i` while enforcing remains active;
do not relax the private resource-helper socket policy.

## Controller / resource tuning (AutoSD 10)

The Root Controller runs inside an **`ipc_t`** container, with a separate
restricted native Root systemd resource helper. In QM, a
**`qm_container_ipc_t`** SOME/IP proxy for client ID `0x1005` communicates
with a restricted native QM systemd helper over a private Unix socket. Thus
both partitions keep their own systemd resource authority while the SOME/IP
services use the established shared UDS route. The applications use the packaged IPC-only configuration rather than the
global `/etc/vsomeip.json`.

Run the interactive radio from the AutoSD Root partition:

```sh
radio
```

The RPM installs `/usr/bin/radio`, which invokes `qmc exec -i -t podman exec
-i -t systemd-multimedia-client multimedia-client` and forwards its arguments. Run
`radio --set-controller-password` to replace the demo credential in the
running client container. The client Quadlet starts at boot with an idle process.
Each interactive session starts with the radio off. Press Escape to turn it on. Inside QM, use `podman exec -it
systemd-multimedia-client multimedia-client` directly.

For an independent process-local CPU and RAM interference experiment, use
`Shift+Up/Down` and `Ctrl+Up/Down`. This intentionally bypasses the service
workload model, not the kernel's resource controls. See
[CLIENT-LOAD.md](CLIENT-LOAD.md) for rate semantics, measurement and OOM
limitations before running a memory exhaustion test.

`O` is a hidden Controller shortcut until the first successful local PIN
(default demo PIN `1234`). The status line then shows a green `O`. Press `T`
and confirm the same PIN again to unlock live tuning. The `O` is yellow
while tuning is unlocked, and red (`O*`) after confirmed unsaved changes.
In tuning mode, press `U` to toggle automatic Multimedia CPU adjustment
(factory default OFF), `W` to save a named profile or `L` to browse and load
one; a successful save or complete load clears the unsaved indicator.
Press `R` to reset the local interference-monitor overrun counters. Save
under the name `defaults` to use the settings at next system boot. See [CONFIGURATION.md](CONFIGURATION.md) for all settings,
profile storage and bounds.

Closing the view or entering diagnostics preserves both local session grants.
Loss of fresh Controller data disables SET actions until it is available again;
exit the radio client to end both grants. The public default PIN is demo-only.
This is a local console lock, not SOME/IP authentication. See [CONTROLLER.md](CONTROLLER.md)
for native configuration, verifier storage, container-recreation persistence and
security limitations. Client builds require `openssl-devel`.

The two-vCPU image defaults to Engine and Multimedia on CPU 1 (`AllowedCPUs=1`,
mask `0x2`), leaving the outer QM service and other services unrestricted.
Change Multimedia to mask `0x1` in the Controller for the isolation comparison.

CPUWeight can be lowered from numeric `1` to `idle` and raised again
(`11 -> 1 -> idle -> 1`). The Controller records automatic Multimedia CPU
load reductions when the independent `U` switch is ON, restores the configured target in bounded steps after 90 seconds
of stable CPU/RAM telemetry, and respects successful manual changes.
It never automatically changes actual cgroup limits or real-time scheduling.
Disabling the switch leaves the confirmed current budget in place. Save the
profile as `defaults` if the chosen switch position should survive a reboot.

The Controller publishes **ATS1** status snapshots. All three workload services
use the fixed **ATH1** health payload; Sensors reports basic health, while Engine
and Multimedia also report CPU windows and shared-mutex metrics when valid.
Magic values identify message types, not layout versions. Deploy matching applications
and native resource agents together; see [PROTOCOLS.md](PROTOCOLS.md). Press `I` in the Controller view
to cycle CPU diagnostics, shared-mutex diagnostics and the resource view. See **[CONTROLLER.md](CONTROLLER.md)** for
architecture, tuning controls, security
boundaries, target-system checks, and integration limitations. This is a
demonstration controller, **not** a safety controller.

For a repeatable cross-partition interference comparison, see
[Shared mutex experiment](SHARED-MUTEX.md).

## The apps

### engine-service

The Engine owns the **applied** simulated vehicle state and starts in PARK,
including when QM is unavailable. It no longer schedules a vehicle journey.
The multimedia client selects modes either directly or through its own
monotonic timed state machine. See [Driving and Demo Runner](DEMO-RUNNER.md)
for the keys, cycle timings and runnable presentation examples.

Every drive intent goes from multimedia-client (`0x1002`) to Controller
(`0x1004`, method `0x0003`). Controller validates the requested mode and
issues independent authorized commands to Engine (`0x1001`, method `0x0003`).
The old direct parking-hold SET `0x0002` is retired. Engine publishes atomic
mode/velocity/standstill/emergency/position/parking-origin telemetry on `0x8005`/`0x400b` at 5 Hz;
legacy mode `0x8003` and actual Parking `0x8004` remain at 1 Hz. The reverse
field `0x8001`/`0x4002` and GET method `0x0001` retain their wire layout and
remain true while Reverse is selected or physical velocity is negative.

Client renews non-Park intent once per second; Controller's three-second
watchdog detects a lost client. Controller renews authorized Engine commands
every 500 ms (150 ms in Reverse); Engine's five-second watchdog (600 ms in Reverse) autonomously applies emergency
braking if those commands stop. Parking means actual standstill, not an
instantaneous change of speed. A fresh explicit intent is needed after a
fault. See [Vehicle model](VEHICLE-DYNAMICS.md) for timings and limitations.
CPU/RAM workers retain their independent synthetic workload settings.

`engine.cpu_ms` is the peak CPU-time budget per work cycle in the boot
profile. Slow, Reverse, Halt and Parking use half the budget; Fast uses the
full budget. `engine.period_ms` and `engine.deadline_ms` are startup-only
parameters. The supplied 80/100 ms configuration yields 40%/80% synthetic
single-core demand. Separate control, CPU and RAM workers avoid coupling
phase timing to synthetic work except for deliberate mutex interference.

### multimedia-service

This is a service that emulates a radio, regularly publishing
information about the current song, radio station and volume. It
accepts requests to turn on/off, switch channel, and change volume.
If the engine service is available it subscribes to the direction events:
Reverse temporarily lowers volume to 30%. Fast leaves the base volume unchanged.
After four seconds without a mode heartbeat the service restores base volume. Manual volume
changes during Reverse become the new base volume.

`multimedia.cpu_ms` sets the full CPU-time budget per work cycle. Radio-only
playback uses half of this budget; an active, unpaused server video session or
fresh rear-camera presentation uses the full budget. Only the camera uses the
scalar lease `0x0006` (`RADIO_SET_CAMERA_ACTIVE_METHOD_ID`) renewed every second.
Server video uses its own playback lease (method `0x0007`). Each lease expires
after three seconds without renewal. Browsing the library, a speed warning and
unavailable camera frames do not count as active playback. If neither radio nor
moving media is active, no synthetic CPU workload is generated. A video session
still works when the synthetic budget is zero.
`multimedia.period_ms` and `multimedia.deadline_ms` configure the independent
period and deadline in the same way as Engine. The supplied profile baseline is 25 ms
per 100 ms period (12.5%/25% demand), with the local synthetic mutex FREE.
The optional common lock is OFF by default in both applications; see the
[shared-mutex experiment](SHARED-MUTEX.md) for cross-partition blocking.
The same Multimedia CPU worker performs synthetic work and video frame production;
radio metadata and synthetic RAM operations retain their separate main thread.

### sensors-service

This independent simulation service listens to Engine pose and motion and generates
rear-view camera frames plus four ultrasonic distances and an independent
Controller rear-clearance field over local SOME/IP IPC.
It requires no actual camera or ultrasonic hardware. It additionally publishes
an independent **1 Hz health heartbeat** (`0x8004`, eventgroup `0x4009`) using
the same 164-byte `ATH1` format as Engine and Multimedia. Sensors leaves
the synthetic CPU-window and shared-mutex validity fields unset. The metrics
come from the actual sensors worker thread (thread CPU time, elapsed time,
frame deadline misses and retained camera payload buffer capacity); this is
not whole-process RSS. An optional synthetic sensors CPU/RAM/MUTEX
workload is adjustable through the Controller; its default is zero. See below for the
wire format, configuration and safety limitations.

### multimedia-client

This is a command line program that displays the current state of the
multimedia service, as well as allowing you to control radio playback. The keyboard controls
are displayed on the screen. `V` opens a full-screen remote ASCII/ANSI video
library with a minimum terminal size of 100x31 characters (including the status line). Select animations
with the arrow keys and Enter. Playback loops until `X` returns to the video
selection; `V` returns directly to radio, and `Q` quits. `ESC` returns to the
selection while playing and to radio from the selection. With the parking camera active, it preempts the monitor or video library,
but not the basic radio view. At **30 km/h or higher**, a static warning replaces
the video library or player. Client and producer independently check the last
accepted Engine speed in mm/s before rounding for display. A mode change or
loss of telemetry cannot clear a high-speed warning. Below 30 km/h the
previous view and playback resume unless another overlay is active. Close
the video view with `X`, `V` or Escape. Radio-only views remain visible.

`C` starts the automatic journey from Parking; lowercase `s` requests
Parking at the next Halt. Right/Left step through the manual speed ladder
(Reverse ↔ Halt ↔ Slow ↔ Fast), cancelling the automatic journey. From Park,
Right selects Slow and Left Reverse. In manual mode, `s` requests Halt, or
Park if already halted. `S` (Shift+s) or three consecutive `s` presses within
750 ms cancel the journey, request Parking directly and reset local monitor
overrun baselines. The shared status line is present in radio, monitor, video,
camera and speed warning. The second field echoes the last public input. It starts at
`WAIT` and appends `AUTO` or `STOP REQ` during an automatic journey.
The separate `DEMO:` field tracks script progress. Ordinary lease
renewals are invisible. A separate `DRV:` warning indicates a late ACK or
communication error. The radio footer shows radio controls and `?` help.
`radio --demo presentation.md` explicitly enables the client portion of the [Demo Runner](DEMO-RUNNER.md);
Press `D` once to start. Any key except resize then cancels the unattended
run. Use `--demo-guided` for manual pause and resume outside measurements. The `O`
shortcut opens the PIN dialog; after authentication the status indicator is
visible and changes colour when tuning is granted. Password and profile
dialogs own their keyboard input. The compact monitor uses fixed-width
value columns for **Engine / Sensors / QM / Multimedia**, independent of terminal
width. It reports the sensors worker's health and performance alongside its
camera state and (when fresh) all four ultrasonic distances. `Overrun events`
shows each service's reported work-overrun count (Sensors: frame-deadline
misses), since its start or the last local reset. `R` in unlocked Controller
tuning resets the displayed measurement baseline for services with fresh
telemetry. Emergency Park also resets all known local monitor baselines.
Source counters, health, and automatic regulation are not reset;
unknown or stale measurements show `--`. The monitor requires 87×17 characters.
At 28 rows it adds CPUWeight, Allowed CPUs and Memory max from the Controller.
QM shows partition resources rather than worker health. The UI marks motion
stale after one second without an update and shows `-- km/h`. A stale Reverse state does not automatically activate a
camera, and stale high-speed telemetry does not unblock video.

## Building

Use a C++14 compiler, CMake, Boost 1.75 or later with Boost.JSON,
vsomeip3, ncursesw, OpenSSL, libsystemd and libcaca development files.
Install Python 3 and PyYAML for the deployment checks. From the project root
with a current CMake installation, run

```sh
cmake -S . -B build -DBUILD_TESTING=ON
cmake --build build
(cd build && ctest --output-on-failure)
```

For RPM builds, use the build requirements in `auto-apps.spec.in`. Commit
the intended sources first because the archive is built from Git HEAD.

```sh
make -f Makefile.rpm srpm
make -f Makefile.rpm rpm
```

## ASCII/ANSI videos

The multimedia-service uses libcaca to decode multi-frame `.caca`, modern ANSI/UTF-8 `.ansi` / `.ans`
(form-feed + newline frame separators), single-frame text, and directories of
sorted ANSI frames. The service owns the file library, reads and decodes the selected animation,
and publishes the character/colour cells as `VFR1` SOME/IP events. The
multimedia-client renders received frames into its own
full-screen ncursesw window, without starting another terminal application.
The input size is **not** fixed at 100x30: the terminal must provide at least
100x31 characters **and** fit the selected animation's native dimensions
plus one status row. Smaller videos are centred. Files are loaded on selection
by the service, not by the client;
input size and frame count are bounded.

The default library is `${CMAKE_INSTALL_DATADIR}/auto-apps/animations`
(e.g. `/usr/share/auto-apps/animations` in an RPM installation). The bundled
`city-traffic.ansi` is a complete 10-second demo, 100x30, 10 FPS.

Install additional artwork in the configured installation data directory.
The library is read from the Multimedia service container. The client log is
`/tmp/multimedia-client-vsomeip.log`.

A frame directory can contain `0000.ansi`, `0001.ansi`, etc. Playback defaults
to 10 FPS, but a plain text `.fps` sidecar containing an integer between 1 and
60 overrides this. For a file, use `my-video.caca.fps`; for a directory, use
`animation.fps`. See [ANIMATIONS.md](ANIMATIONS.md) for details.

In video mode, SOME/IP radio telemetry continues running. Playback control
and frame delivery use separate method/event IDs; no volume, station or Engine
commands are sent. The client has no video-file or libcaca dependency and
keeps only the latest accepted frame. A stall is indicated explicitly once
frames become stale. CPU starvation, local/shared mutex blocking and skipped
CPU cycles can directly delay the server's video work. See
[ANIMATIONS.md](ANIMATIONS.md) and [PROTOCOLS.md](PROTOCOLS.md).
Export Durdraw `.dur` files to ANSI; native `.dur` is not supported.

## Simulated rear camera and parking sensors

`sensors-service` is a **simulation only**: it does not open a camera device or
read real hardware. It listens to atomic Engine pose/motion via SOME/IP and
renders the FRONT of a stationary obstacle, together with four consistent
ultrasonic readings. The Controller consumes independent rear clearance and
limits reverse speed before latching a protective stop. The camera stays
active at standstill and during departure until the obstacle is 5 m away.
See [Parking assistant](PARKING-ASSISTANT.md) for rules and experiments.

The multimedia-client uses the following display priority:

| Vehicle / camera state | UI state | Visible content |
| --- | --- | --- |
| Any mode | Radio, monitor closed | Radio (no forced camera) |
| Camera inactive | Monitor expanded (`M`) | Radio + interference monitor |
| Camera active (including assist stop and clearing) | Monitor expanded (`M`) | Full-screen simulated rear camera |
| Camera inactive, below 30 km/h | Video library/player (`V`) | Remote animation / browser |
| Camera active (including assist stop and clearing) | Video library/player (`V`) | Full-screen simulated rear camera |
| At least 30 km/h | Video library/player (`V`) | Static warning |
| At least 30 km/h | Radio, monitor closed or expanded | Radio or radio + monitor |

Server playback **pauses** while the camera
has priority. When rear clearance reaches 5 m during forward departure, the selection and playback state are
restored. While the parking camera is active, `V` may close an open video library and `M`
may collapse an open monitor; `X` cannot dismiss the automatic camera overlay.
`Q` still exits. The simple radio display never forces the camera open.

Five independent SOME/IP fields/eventgroups are provided by service
`0x1003`, instance `0x0001`:

| Event | Eventgroup | Meaning / wire format |
| --- | --- | --- |
| `0x8001` | `0x4005` | `CAM1`: camera frame with width, height, epoch, sequence, printable ASCII/color cells |
| `0x8002` | `0x4006` | `ULT1`: four ultrasonic distances in mm, validity mask, epoch, sequence |
| `0x8003` | `0x4007` | `CST1`: inactive/active/fault, epoch and sequence (1 Hz heartbeat) |
| `0x8004` | `0x4009` | `ATH1`: CPU/RAM health, real sensors-worker CPU share, frame overrun, buffer bytes, health sequence (1 Hz) |
| `0x8005` | `0x400c` | `PAR1`: rear clearance with source motion sequence and position, independent of camera |

**Transport:** Applications use the shared Unix-domain SOME/IP IPC route
(`/usr/share/auto-apps/vsomeip-ipc.json`); the sensor service is not exposed as
an IP/UDP service by this configuration. A 100x30 camera event contains
approximately 6 KiB of data. The ultrasound event is 5 Hz, and camera frames
are sent only while the parking camera is active and Engine motion is fresh. Frames use bounded 2-byte cells
(printable ASCII + 4-bit foreground and background ANSI color indexes). The
client renders the received cells directly with ncursesw. Each
sensor value is simulated and must not be used for real driver assistance or
safety functions.

By default the camera runs at **100x30, 10 FPS**. Set
`sensors.camera_width`, `sensors.camera_height` and `sensors.camera_fps` in
`/etc/auto-apps/defaults` for the next system boot. Dimensions may be 100–240
columns and 30–80 rows; FPS may be 1–30. The terminal must fit the native
frame plus one status row and one ultrasonic footer (minimum 100x32).
The overlay displays ultrasonic measurements in millimeters; values under
3000 mm are yellow and at or below 650 mm red (demo thresholds).

On service loss, fault status, expired status heartbeat (3 s), expired frame
(1.2 s), or expired ultrasonic sample (2 s), the client displays an explicit
unavailable/stale indication. It never reuses the last frame as live video.
A camera epoch prevents frames from an earlier camera activation period from being replayed.
The Sensors health event is subscribed independently of the camera, so its
performance remains visible when the parking camera is inactive.
CPU share is measured for the sensors worker thread, not all vsomeip helper
threads. Allocated RAM denotes the retained camera-frame payload buffer
capacity, not the resident memory of the entire service. The monitor marks
old health telemetry stale after four seconds without a valid heartbeat.

The AIB deployment runs `sensors-service` in Root (`ipc_t`). The CMake
target, RPM and application container include the service. A standalone
`sensors.container` Quadlet is available. The packaged IPC JSON assigns
application `Sensors` client ID `0x1003`. Run
`ctest --output-on-failure` after building; `sensors-test` exercises the wire
format, simulation, state transitions, freshness handling and larger frames.

## Vehicle-cycle and Sensors-health verification

Run `demo-modes-test`, `drive-runner-test`, `sensors-test` and the deployment
regression tests through CTest. The drive test covers the protocol, lease,
manual and automatic transitions, matching replies, timeout, parser, pause,
late-cue behavior and identical example timelines.
On a disposable target, start `radio`, verify PARK and RADIO OFF, press Escape for playback and use Right/Left
through all adjacent manual modes, including Halt before changing direction.
Verify the Engine's reported mode and automatic volume/camera behavior.
Press `C` to start the timed departure and traffic-light cycles; request a
stop with lowercase `s` and verify PARK at the next Halt. Test `S` and `sss`
for direct Park and local counter reset, and `?` for the help overlay.
Close the client or interrupt Controller while moving and verify Engine
returns to PARK without restarting, and no movement resumes on reconnect.
Run `radio --demo presentation.md`, start with `D`, test automatic scripted PIN verification/resume (manual operation still requires PIN)
and cancellation by keyboard input. For the full Root-managed presentation including QM shutdown,
follow the preflight and rehearsal instructions in [DEMO-RUNNER.md](DEMO-RUNNER.md). Without `--demo`, no demo indicator or runner controls appear.
This simulation is not a real vehicle-control or functional-safety system.

## Controller resource sockets (systemd socket activation)

Root systemd creates and listens on
`/run/ipc/auto-apps-controller/host.sock` through
`auto-apps-controller-host-agent.socket`.  QM systemd separately creates
`/run/auto-apps-qm-agent/qm.sock` through
`auto-apps-qm-resource-agent.socket`.  Both are **AF_UNIX SOCK_SEQPACKET**
listeners (24-byte ATC1 commands and 12/40-byte ATR1 read requests/replies), mode `0600` in
private directories.  The shared `controller-host-agent` binary consumes
systemd's single inherited FD (fd 3) and never calls `bind()`, `chmod()` or
`unlink()` on these sockets. It validates `LISTEN_PID`, `LISTEN_FDS`, socket
name, type, listening state and path before accepting a request.

The QM-local socket directory is created by the **QM socket unit**, not via
Root tmpfiles and not via `RuntimeDirectory` of the helper.  Only the
QM-local controller proxy mounts it read-only.  The vSomeIP and DLT Root-to-QM IPC paths use shared mounts.  Each native resource helper uses
`Type=notify` and sends READY only after receiving its valid listener;
SOME/IP containers are ordered after their helper services.

SELinux permissions for `ipc_t` / `qm_container_ipc_t` socket connections
must be verified on AutoSD 10 in enforcing mode. Do not make socket paths
world-writable or unlink sockets belonging to live services. See
[CONTROLLER.md](CONTROLLER.md) for target-system diagnostics.

See [Controller measurements and JSON slides](MEASUREMENTS-SLIDES.md) for the runtime media library, bounded measurement store, API and automatic rehearsal modes.

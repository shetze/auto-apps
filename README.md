# Auto Apps multimedia demo

This directory contains a set of applications that demonstrate how
typical automotive applications use SOME/IP to talk to each
other. These apps work both natively and in a container.

## QM runtime (AutoSD 10)

AutoSD 10 uses the qmc/crun-based QM implementation. The outer QM container
is started by `qm.service`. The AIB manifest installs shared IPC mounts under
`/etc/qmc.conf.d/50-volumes.conf` and service ordering/resource limits under
`/etc/systemd/system/qm.service.d/`. Inner application containers use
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
Their Quadlets wait for host tmpfiles (and Controller's own native Root
resource helper), never for `qm.service`, `routingmanagerd.service`, the
routing socket unit, or the existence of `vsomeip-0`. Container readiness is
conmon readiness, not SOME/IP registration. The application clients use the
vSomeIP asynchronous registration/reconnection path; they cannot elect
themselves as routing hosts. The Engine cycle and CPU/RAM workloads continue
locally, Sensors reports no valid direction while disconnected and still runs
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

Press `C` in `multimedia-client` for the password-protected Controller monitor
and enter the demo default PIN `1234` once per radio-client process. Press `T`
to unlock live tuning without re-entering the PIN. To replace the default PIN,
configure a local password in the running Multimedia container (or natively
with the same client).
From Root, use `qmc exec` to enter QM and then the inner Podman container:

```sh
qmc exec -t podman exec -it systemd-multimedia multimedia-client --set-controller-password
qmc exec -t podman exec -it systemd-multimedia multimedia-client
```

When already inside QM, run the inner `podman exec -it ...` command directly.

Closing the view or entering diagnostics preserves the local session grant.
Loss of fresh Controller data disables SET actions until it is available again;
exit the radio client to end the grant. The public default PIN is demo-only.
This is a local console lock, not SOME/IP authentication. See [CONTROLLER.md](CONTROLLER.md)
for native configuration, verifier storage, container-recreation persistence and
security limitations. Client builds require `openssl-devel`.

The two-vCPU image defaults to Engine and Multimedia on CPU 1 (`AllowedCPUs=1`,
mask `0x2`), leaving the outer QM service and other services unrestricted.
Change Multimedia to mask `0x1` in the Controller for the isolation comparison.

CPUWeight can be lowered from numeric `1` to `idle` and raised again
(`11 -> 1 -> idle -> 1`). The Controller records automatic Multimedia CPU
load reductions, restores the configured target in bounded steps after 90 seconds
of stable CPU/RAM telemetry, and respects successful manual changes.
It never automatically changes actual cgroup limits or real-time scheduling.

The Controller status wire format is **ATC4**. Engine and Multimedia publish
`demo_health` v2 windows; Sensors publishes v1. Deploy matching applications
and native resource agents together. Press `D` in the Controller view
to toggle CPU diagnostics. See **[CONTROLLER.md](CONTROLLER.md)** for
architecture, tuning controls, security
boundaries, target-system checks, and integration limitations. This is a
demonstration controller, **not** a safety controller.

## The apps

### engine-service

The simulated engine starts in **Parking with the Parking hold ON** and
remains there indefinitely, even before SOME/IP is available or before a radio
client connects. Press `P` in the basic radio view or expanded interference
monitor to release the hold. The engine follows a **60-second cycle** starting in
Reverse:

| Phase | Duration | Elapsed time |
| --- | ---: | ---: |
| Reverse | 10 s | 0–10 s |
| Forward (Drive) | 20 s | 10–30 s |
| Fast | 10 s | 30–40 s |
| Forward (Drive) | 15 s | 40–55 s |
| Parking | 5 s | 55–60 s |

The engine transitions back to Reverse after Parking, unless the Parking
switch was enabled. With `P Parking: [ON]`, the engine **holds indefinitely at
the next Parking phase**, including when the client disconnects; switching it
`OFF` while parked starts a fresh **Reverse 10s → Forward 20s** sequence
immediately. Turning it off before Parking simply lets the current cycle run.
The engine owns the hold state, not the UI. Restarting Engine restores the
initial held Parking state; routing reconnects and client exit do not reset it.
Phase deadlines use a monotonic clock and are anchored to the start of the cycle rather than to completion of
CPU/RAM demo work, avoiding accumulated timing drift. Very long scheduler or
memory stalls may still delay the publication of a transition.

The authoritative four-mode SOME/IP field uses event `0x8003` in eventgroup
`0x4008` of service `0x1001`; values are `Drive=0`, `Reverse=1`, `Fast=2`,
`Parking=3`. It is sent immediately on changes and refreshed every second.
The Parking switch uses idempotent method `0x0002` (0=OFF, 1=ON) and status
field `0x8004` in the same eventgroup. The reverse boolean field (`0x8001`, eventgroup `0x4002`) and `get_reverse`
method provide the reverse-only interface used by sensors-service. Only Reverse activates the simulated rear camera.

With `ENGINE_DEMO_CPU_MS` set to the peak CPU budget per cycle, Drive, Reverse
and Parking use half the CPU work; Fast uses the full budget. The independent fixed period `ENGINE_DEMO_PERIOD_MS` (100 ms by default)
and relative cycle deadline `ENGINE_DEMO_DEADLINE_MS` (default: period)
are not changed by tuning the peak budget. The AIB baseline of 50 ms gives
25%/50% synthetic single-core demand. Separate control, CPU and RAM workers
avoid coupling phase timing to synthetic work, except when the deliberate
mutex interference demo is enabled.

### multimedia-service

This is a service that emulates a radio, regularly publishing
information about the current song, radio station and volume. It
accepts requests to turn on/off, switch channel, and change volume.
If the engine service is available it subscribes to the direction events:
Reverse temporarily lowers volume to 30%, and Fast increases the normal
volume by **10 percentage points** (capped at 100%). Automatic changes do
not accumulate; on Drive the original base volume is restored. A missing mode
heartbeat also retires the volume boost after four seconds. Manual volume
changes during Reverse become the new base volume.

`RADIO_DEMO_CPU_MS` sets the full CPU-time budget per work cycle. Radio-only
playback uses half of this budget, while *actually visible* moving video or
live rear camera frames use the full budget. The client announces video
presentation using SOME/IP method `0x0006` (`RADIO_SET_VIDEO_ACTIVE_METHOD_ID`)
every second. The service drops the video load after three seconds without
a fresh presentation update. Browsing the video library, a Fast warning and
unavailable camera frames do not count as video playback. If neither radio
nor moving video is playing, no synthetic CPU workload is generated.
`RADIO_DEMO_PERIOD_MS` and `RADIO_DEMO_DEADLINE_MS` configure the independent
period and deadline in the same way as Engine. The AIB baseline is 25 ms
per 100 ms period (12.5%/25% demand), with the synthetic mutex FREE.
Multimedia CPU work runs separately from playback/metadata/RAM operations.

### sensors-service

This independent simulation service listens to engine direction and generates
rear-view camera frames plus four ultrasonic distances over local SOME/IP IPC.
It requires no actual camera or ultrasonic hardware. It additionally publishes
an independent **1 Hz health heartbeat** (`0x8004`, eventgroup `0x4009`) using
the 48-byte `demo_health` v1 protocol. The shared decoder also
accepts the Engine/Multimedia 116-byte v2 diagnostic windows. The metrics
come from the actual sensors worker thread (thread CPU time, elapsed time,
frame deadline misses and retained camera payload buffer capacity); this is
not whole-process RSS. An optional synthetic sensors CPU/RAM/MUTEX
workload is adjustable through the Controller; its default is zero. See below for the
wire format, configuration and safety limitations.

### multimedia-client

This is a command line program that displays the current state of the
multimedia service, as well as allowing you to control radio playback. The keyboard controls
are displayed on the screen. `V` opens a full-screen local ASCII/ANSI video
library with a minimum display size of 100x30 characters. Select animations
with the arrow keys and Enter. Playback loops until `X` returns to the video
selection; `V` returns directly to radio, and `Q` quits. `ESC` returns to the
selection while playing and to radio from the selection. With Reverse active, the camera preempts the monitor or video library,
but not the basic radio view. In **Fast**, an open video library or an active
animation is replaced by a **static safety notice** (no moving images); the
animation pauses and resumes at its previous frame when Drive returns.
`X`, `V` or Escape can close the blocked video view. If no video view is open,
the normal radio display remains visible and the automatic volume boost is
applied by multimedia-service. The client keeps Fast video blocked if the
last known Fast field becomes stale rather than assuming driving speed is low.

`P` toggles the Parking hold in the basic radio view and in the expanded
interference monitor (`M`). The radio view shows `P Parking: [ON]` or `[OFF]`
on its controls line. The setting is acknowledged by the Engine's SOME/IP
field; `[WAIT]` indicates an outstanding request (three-second timeout) and
`[--]` means the state is unavailable or not yet known. Only one request may
be outstanding. The command is available even if a Reverse camera or Fast
safety warning overlays the expanded monitor; it is not a video-only or
Controller shortcut. The compact monitor uses fixed-width
value columns for **Multimedia / Engine / Sensors**, independent of terminal
width. It reports the sensors worker's health and performance alongside its
camera state and (when fresh) all four ultrasonic distances. At least 70x17
terminal characters are needed for the first table rows; 70x23 displays the
complete table and explanation. If engine mode updates stop for over four
seconds, the last known mode remains visible marked `stale` rather than
flashing `? DIR`. A stale Reverse state does not automatically activate a
camera, and a stale Fast state does not unblock video.

## Building

The apps depend on Boost, vsomeip3, ncursesw, OpenSSL, libsystemd and libcaca
(the development package is `libcaca-devel` on Fedora/EPEL). Build with CMake:

```
 $ cmake .
 $ make
```

There is also a makefile that allows building rpms and srpms:

```
 $ make -f Makefile.rpm srpm
 $ make -f Makefile.rpm rpm
```

## ASCII/ANSI videos

libcaca decodes multi-frame `.caca`, modern ANSI/UTF-8 `.ansi` / `.ans`
(form-feed + newline frame separators), single-frame text, and directories of
sorted ANSI frames. The multimedia-client renders the decoded frames into its own
full-screen ncursesw window, without starting another terminal application.
The input size is **not** fixed at 100x30: the terminal must provide at least
100x30 characters **and** be at least as large as the selected animation's
native dimensions. Smaller videos are centred. Files are loaded on selection;
input size and frame count are bounded.

The default library is `${CMAKE_INSTALL_DATADIR}/auto-apps/animations`
(e.g. `/usr/share/auto-apps/animations` in an RPM installation). The bundled
`city-traffic.ansi` is a complete 10-second demo, 100x30, 10 FPS.

To use a different local library, set:

```sh
export MM_VIDEO_DIR="$HOME/animations"
multimedia-client
```

A frame directory can contain `0000.ansi`, `0001.ansi`, etc. Playback defaults
to 10 FPS, but a plain text `.fps` sidecar containing an integer between 1 and
60 overrides this. For a file, use `my-video.caca.fps`; for a directory, use
`animation.fps`. `RADIO_VIDEO_DIR` is an alternative environment variable. `MM_CLIENT_LOG_FILE` configures the client log destination (`RADIO_CLIENT_LOG_FILE` is an alternative). See `animations/README.md` for details.

In video mode, the multimedia service's SOME/IP connection and radio telemetry continue running.
Video playback itself does not issue volume, station or engine commands. It
sends a leased presentation-state signal used to scale the service's synthetic
CPU workload; it is not a real audio/video decoder on multimedia-service. Export Durdraw `.dur` files to ANSI; the native `.dur` format is not supported.

## Simulated rear camera and parking sensors

`sensors-service` is a **simulation only**: it does not open a camera device or
read real hardware. It listens to the engine's reverse field event via SOME/IP
and publishes a deterministic rear-view ASCII/ANSI animation together with four
matching ultrasonic distance readings. Engine-service remains authoritative for
reverse; sensors-service never changes vehicle direction.

The multimedia-client uses the following display priority:

| Engine | UI state | Visible content |
| --- | --- | --- |
| Forward / Parking / Unknown | Radio, monitor closed | Radio |
| Reverse | Radio, monitor closed | Radio (no camera) |
| Forward / Parking / Unknown | Monitor expanded (`M`) | Radio + interference monitor |
| Reverse | Monitor expanded (`M`) | Full-screen simulated rear camera |
| Forward / Parking / Unknown | Video library/player (`V`) | Local animation / browser |
| Reverse | Video library/player (`V`) | Full-screen simulated rear camera |
| Fast | Video library/player (`V`) | Static warning |
| Fast | Radio, monitor closed or expanded | Radio or radio + monitor |

Local animation playback **pauses**, rather than restarting, while the camera
has priority. On leaving reverse, the same frame and the selection state are
restored. While reverse is active, `V` may close an open video library and `M`
may collapse an open monitor; `X` cannot dismiss the automatic camera overlay.
`Q` still exits. The simple radio display never forces the camera open.

Four versioned, independent SOME/IP field/eventgroups are provided by service
`0x1003`, instance `0x0001`:

| Event | Eventgroup | Meaning / wire format |
| --- | --- | --- |
| `0x8001` | `0x4005` | `CAM1`: camera frame with width, height, epoch, sequence, printable ASCII/color cells |
| `0x8002` | `0x4006` | `ULT1`: four ultrasonic distances in mm, validity mask, epoch, sequence |
| `0x8003` | `0x4007` | `CST1`: inactive/active/fault, epoch and sequence (1 Hz heartbeat) |
| `0x8004` | `0x4009` | `demo_health` v1: CPU/RAM health, real sensors-worker CPU share, frame overrun, buffer bytes, health sequence (1 Hz) |

**Transport:** Applications use the shared Unix-domain SOME/IP IPC route
(`/usr/share/auto-apps/vsomeip-ipc.json`); the sensor service is not exposed as
an IP/UDP service by this configuration. A 100x30 camera event contains
approximately 6 KiB of data. The ultrasound event is 5 Hz, and camera frames
are sent only while the engine reports Reverse. Frames use bounded 2-byte cells
(printable ASCII + 4-bit foreground and background ANSI color indexes). The
client converts them to a libcaca canvas and renders them with ncursesw. Each
sensor value is simulated and must not be used for real driver assistance or
safety functions.

By default the camera runs at **100x30, 10 FPS**. The independent sensors-service
process supports the following environment overrides (restart to take effect):

```sh
SENSORS_CAMERA_WIDTH=160 SENSORS_CAMERA_HEIGHT=50 SENSORS_CAMERA_FPS=15 sensors-service
```

Camera dimensions may be 100..240 columns and 30..80 rows; FPS may be 1..30.
The terminal must fit both the 100x30 minimum and the native camera dimensions.
The overlay displays ultrasonic measurements in millimeters; values under
1500 mm are yellow and under 500 mm red (demo thresholds).

On service loss, fault status, expired status heartbeat (3 s), expired frame
(1.2 s), or expired ultrasonic sample (2 s), the client displays an explicit
unavailable/stale indication. It never reuses the last frame as live video.
A camera epoch prevents frames from an earlier Reverse period from being replayed.
The Sensors health event is subscribed independently of the camera, so its
performance remains visible while Forward/Fast/Parking have disabled frames.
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

## Parking-cycle and Sensors-health verification

Build and test with `cmake -S . -B build && cmake --build build &&
ctest --test-dir build --output-on-failure`. `demo-modes-test` exercises the
initial held Parking (no automatic departure), five phases and exact
60-second schedule, anchored deadline catch-up, Parking hold/release including
the immediate Reverse transition, radio/monitor control availability, Fast video
blocking and CPU/volume rules.
`sensors-health-test` exercises the real-worker telemetry sampler, missed
frame deadlines, sequence monotonicity and `demo_health` wire format.
`demo-health-test` covers Sensors availability, telemetry aging and recovery.

On the target system, launch the multimedia client in the basic radio view.
The mode should be `PARK` and
`P Parking: [ON]` should remain visible until the operator acts. Press `P`:
the label changes through `[WAIT]` to `[OFF]` and the cycle begins immediately
with Reverse, followed by 20 seconds Forward. Press `P` again to request a
hold at the next Parking phase; it should remain there until released. Repeat
with the expanded monitor (`M`). Watch the `ENGINE: CPU demo metrics` and Sensors health fields for CPU/performance
samples. The specified 60-second period is the requested simulation schedule,
not a real vehicle-control or functional-safety implementation.

## Controller resource sockets (systemd socket activation)

Root systemd creates and listens on
`/run/ipc/auto-apps-controller/host.sock` through
`auto-apps-controller-host-agent.socket`.  QM systemd separately creates
`/run/auto-apps-qm-agent/qm.sock` through
`auto-apps-qm-resource-agent.socket`.  Both are **AF_UNIX SOCK_SEQPACKET**
listeners (28-byte ATC1 commands and 12/40-byte ATR1 read requests/replies), mode `0600` in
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

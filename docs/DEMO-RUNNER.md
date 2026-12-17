# Driving controls and timed Demo Runner

Auto Apps models a vehicle, not a real driving system. The multimedia client
owns both the interactive and timed drive intent; the Root Controller validates
transitions and issues authorized commands to Engine. Engine remains authoritative
for physical speed, applied mode, workload and published motion telemetry. Radio, video and
sensor reactions still follow Engine telemetry. No automatic driving occurs
at service startup, without a client or on reconnect.

## Interactive driving

Start `radio` on Root. The radio is off. Press Escape for manual playback. The bundled script sends `RADIO:ON` at 8 s. In radio, monitor, video, camera and speed warning:

| Key | Action |
| --- | --- |
| Right | Faster: Reverse → Halt → Slow → Fast; from Park, Slow |
| Left | Slower: Fast → Slow → Halt → Reverse; from Park, Reverse |
| `C` | Start the automatic journey from confirmed Park |
| `s` | Request Park at the next Halt in automatic mode; manually, Halt first, then Park on the next press |
| `S` (Shift+s), or `sss` | Emergency braking immediately requested; PARK after standstill, cancel automatic journey/presentation, reset local monitor counters |
| `D` | Start `--demo` or `--demo-guided` from PARK. Pause/resume only in guided mode outside measurements |
| `A` | Abort an explicitly loaded demo and request Park |
| `?` | Keyboard help; close with `?` or Escape |
| `O` | Open / close Controller (local PIN required for first access) |
| Shift+Up / Shift+Down | Increase/decrease local client CPU demand by 25% of one logical CPU |
| Ctrl+Up / Ctrl+Down | Increase/decrease local client RAM growth rate by 16 MiB/s; zero holds, negative releases |

Manual arrows use the Engine-reported mode, not the most recently queued
intent. Until a mode change is acknowledged and reflected in telemetry, further
arrows are ignored; there is no queued jump from Fast to Reverse. Arrow keys
cancel the automatic journey when accepted. `sss` means three consecutive
lowercase `s` presses within 750 ms measured from the first press; an unrelated
key cancels the gesture. `S` bypasses the normal stop sequence and can request
Park even when Engine telemetry is stale, provided the Controller route is
available. The emergency action resets the **local** counter baselines for all
known radio, Engine and Sensors sources, without changing their cumulative
wire counters, health or automatic load policy. Counts can increase again
immediately; unknown sources remain unknown. `A` is a demo abort, not a
measurement reset. PIN and profile-name dialogs own their text input; close them before using
shortcuts. In non-text profile dialogs, physical emergency Park or demo abort
also cancel the profile operation (already confirmed changes are retained).
Regular driving and demo start/resume shortcuts are available in the Controller
view outside profile dialogs. The help view does not hide an active
rear-camera or speed-warning view. The modified vertical arrows are physical-only
[client fault injection](CLIENT-LOAD.md), independent of the Controller grant.
Close help, PIN and profile dialogs before adjusting them; existing injected
load continues while those dialogs are open. Emergency Park and demo abort do
not reset the faulty process's load. Normal client exit releases it.

The second status field shows the last public input, whether entered at the
keyboard (`RIGHT`, `s`, `M`, etc.) or dispatched by the DemoRunner (including
structured actions such as `DRIVE:FAST`, `VIEW:CPU`, `SET:QM:CPU_WEIGHT:31`).
It starts at `WAIT`; `AUTO` or `STOP REQ` is appended during an automatic
journey. The field is an input echo, not an acknowledgement or confirmed
vehicle state. It persists until the next public input. Internal WAIT/CHECK/HOLD/SYNC
cues, lease renewals, terminal resize, and private PIN/profile-name typing do
not overwrite the last input. Long labels may be shortened with `~` in the
status bar; the monitor and Controller show the input separately. The
independent `DEMO:RUN`, `DEMO:WAIT`, `DEMO:PAUSE` etc. progress field reports
the runner state and cue position, and is absent without an explicitly
loaded demo. A separate `DRV:ACK WAIT` warning appears for a pending ACK of
at least 500 ms, and `DRV:OFFLINE` or other errors remain visible. The first field reports Engine mode and signed actual km/h (`-- km/h` if stale).
`BRAKE` indicates emergency braking; `CL:C`, `CL:M`, or `CL:CM` marks local
client CPU/RAM fault injection independently of service health.

The familiar automatic cycle is scheduled by the client with steady-clock deadlines.
Phase times below are nominal: the phase clock waits for confirmed mode
transitions and for actual standstill in Halt. The Guardian mediates the
Reverse → Slow request through Halt and physical standstill. A confirmed parking-assist
stop can end the Reverse phase before its nominal deadline. See [Parking assistant](PARKING-ASSISTANT.md):

| Phase | First departure | Following cycles |
| --- | ---: | ---: |
| Reverse | 10 s | — |
| Slow | 15 s | 10 s |
| Fast | 15 s | 35 s |
| Slow | 15 s | 10 s |
| Halt | 5 s | 5 s |

The Controller validates ATD1 intent (see [PROTOCOLS](PROTOCOLS.md)). Motion
requires Controller and fresh Engine motion telemetry. Park may be requested
with a connected Controller even if the Engine telemetry is stale. Regular
requests have one outstanding UI slot. Emergency Park supersedes that slot
with a new serial and requests immediate emergency braking rather than an
instantaneous Park. The Controller admission ACK is not the applied mode:
ATV1 feedback confirms the transition and exact standstill. The demo runner
waits for these confirmations before emitting subsequent timed cues; overdue
cues may run later than their nominal time. Non-Parking intent renews once a
second; missing renewals for 3 s, missing Engine feedback for 1 s or missing
Engine ACK for 1 s trigger the Guardian's emergency action. Engine itself
brakes when its five-second lease expires (600 ms in Reverse). Controller error, link loss or a
four-second client timeout cancels local intent and stops renewals. A new
explicit command is required after a fault and confirmed Park. Normal exit
requests Park best effort. None of these timings is a guaranteed real-time
safety bound. See [Vehicle model](VEHICLE-DYNAMICS.md).
The resource tuning PIN and profile logic remain separate from drive safety.
V4 background actions explicitly reuse the local tuning grant; they do not
bypass the normal server-side command checks.

## Starting the full English presentation (v4)

Edit [presentation-source.md](presentation/presentation-source.md) for speech
and directions, and [presentation.demo](presentation/presentation.demo) for actions.
Run `python3 tools/generate-presentation.py` from the repository root after either change.
The generated [presentation.md](presentation/presentation.md) embeds the same
141 cues as the standalone script. Both runtime files install in `/etc/auto-apps/`.
See the [editing guide](presentation/audio-chapters.md#editing-the-presentation),
[scene timing](presentation/scene-timing.md) and [timing diagram](PRESENTATION-AUDIO-TIMING.md).

```sh
radio --list-demos
radio --check-demo presentation.md
radio --demo presentation.md        # D starts; thereafter automatic
radio --demo-automatic presentation.md  # no D needed
radio --presentation presentation.md --check
radio --presentation presentation.md --allow-qm-stop  # automatic, silent
```

Run the full presentation on an isolated AutoSD test instance from a Root
terminal; **it deliberately stops qm.service**. Use matching Root and QM RPMs
and presentation files, factory settings, a healthy system, CPUs 0 and 1,
available animations and a terminal at least 100 x 32. The script checks the
initial workload and CPU placement assumptions; it does not silently overwrite
the boot configuration to establish a baseline. To play the newly prepared
narration on a workstation, use:

```sh
python3 tools/auto-apps-presentation presentation.md --remote root@TARGET \
    --audio-dir ./prepared-audio --allow-qm-stop
```

The workstation needs noninteractive SSH authentication, ffplay and ffprobe.
The target needs matching Root and QM builds. The client runs in the
separate `multimedia-client.service` Quadlet. The target's Root
supervisor executes all host actions; a separate read-only event stream selects
local clips. Do not separately start an audio player or press D/Enter. See the
[automatic cue sheet](presentation/audio-chapters.md). Local `--audio-dir` on
Root is supported if an audio device and tools are available there, but playback
on the workstation avoids adding that load to the measured platform.

For an automatic client run, physical input cancels rather than pausing it;
resize remains permitted. Ctrl-C cancels the Root supervisor. The scripted
Controller and tuning challenges each verify the public factory demo PIN after a
two-second visible dialog, outside the UI/lease thread. They are internal waits,
not human gates. A changed verifier, cancellation or failed challenge aborts;
interactive access still requires manual entry. Never put PINs in a script or
trace. Existing session grants can be reused. For troubleshooting only,
`radio --demo-guided presentation.md` or full `--guided` retains D/Enter gates.

### Clock, background work and visibility

Version 4 uses a monotonic presentation clock. Normal bounded predicate or
acknowledgement waits consume available slack but do not shift subsequent
absolute timestamps. An unattended cue more than two seconds late can re-anchor
within a cumulative five-second per-chapter budget. Larger lateness aborts;
no manual LATE gate and no replayed burst. Unmet predicates time out after 60 s;
SET confirmation has a 30 s bound. Guided mode preserves the explicit manual
pause/resume behavior. With chapter playback, `SYNC` re-anchors the clock
after the required view is rendered, with a bounded 20 s display wait.
A silent automatic presentation using the bundled script keeps the continuous
clock through these checks and allows 1.8 s for launch in the initial PARK interval.
The v2-03 script opens each PIN dialog 2.7 seconds before its chapter.
The previous explanation covers the two-second prompt and verification.
The next chapter requires successful authentication and the requested view. The live vehicle/watchdog do not
pause with the timeline. Audio is chapter-synchronized, not sample-clock locked;
small OS/SSH/player startup latencies and within-chapter drift remain possible.

`BG:SET` sends a validated SET without switching views. It requires the
existing authenticated session tuning grant, fresh enabled Controller state,
and the normal command gate. The manual editing path still requires the
visible Controller. Commands remain serialized and require the correlated
ACK **and** effective readback before another action can advance. The monitor
shows `REQUESTED` and `CONFIRMED` on a separate persistent line; the mutex
view also shows configured mode and wait budget independently of worker
state. `HOLD:n` starts once the preceding action has completed, a view has
rendered, and no authentication or profile operation is outstanding. It
keeps the view for at least n seconds; changes in the actual visible view
restart the hold. A window that is too small cannot complete a hold.
Manual intervention may pause/abort rather than enforce a stale visual plan.

`SLIDE:<id>[:cell,cell,...]` requests a static VFR1 character frame from the
Multimedia service. `PREFETCH:SLIDE:<id>` prepares it without switching views.
Templates are JSON files installed under `/usr/share/auto-apps/slides/`; see
[MEASUREMENTS-SLIDES.md](MEASUREMENTS-SLIDES.md). The matching editable 16:9
SVGs are generated from the same JSON. Static slides have no video lease.
Camera, 30 km/h video warning and authentication keep their existing priority;
diagnostic slides are not video playback. Use `VIEW:RADIO` or another live
view to leave a slide. Architecture and summary remain external SVGs because
QM is unavailable after the fault. Reverse still lowers the volume to 30%. The script does not set a base volume.

### Repeatable CPU and mutex experiments

The three CPU measurements use FAST, radio-only Multimedia and unchanged
synthetic budgets (Engine peak 80 ms, Multimedia peak 50 ms). A uses QM idle,
B uses QM CPUWeight 31, C additionally places Multimedia on CPU 0 (mask 1)
while Engine remains on CPU 1 (mask 2). The Controller owns 10 bounded cells.
`MEASURE:0:30:A_Idle` starts cell 0 for 30 seconds; `WAIT:MEASURE:0` verifies
its generation and validity. The Controller finishes independently of the
client. Each window has its own RESET cue 350 ms before MEASURE. RESET
zeros the three local overrun displays using fresh telemetry. The Controller
continues to difference cumulative source counters over
fresh reports bracketing the nominal window; actual elapsed time and sample
mean are reported, not exact cgroup utilization or a guaranteed timing bound.
Configuration/mode changes, stale telemetry, counter regression or source loss
invalidate the window. `SLIDE:cpu-comparison:0,1,2` requests the results directly
from the Controller through the Multimedia service. The table marks invalid
and missing observations explicitly. Prefetch only completed, pinned generations;
no slide rendering overlaps the scripted measurement windows. The mutex phase
retains CPU isolation, uses PARK and raises Multimedia peak CPU to 100 ms.
The Engine TIMED acquisition budget is 50 ms, not an end-to-end deadline.

The presentation saves/reuses `presentation-baseline` and
`presentation-isolated` profiles (these names may be overwritten), leaves the
isolated configuration active, and never saves over `defaults`. Restore the
original factory configuration before a repeat. Abort is not transactional:
previously confirmed changes remain and an in-flight command can complete.

### Live Root inspection in tmux

The v2-03 schedule reserves a 43-second `HOST:QM` slot while parked.
The supervisor reserves at least 40 seconds even in a shorter custom script.
The upper pane refreshes selected lines from `ps axfZ` every second. Read the
SELinux context and host PID. The lower pane shows `qmc exec podman ps` and
up to eight links from `/proc/<pid>/fd` for the multimedia server. Visibility
depends on the active host policy. The client container stays up between UI
sessions, so its idle process is expected.

At 12 seconds the descriptor list appears. At about 18 seconds into this chapter Root requests a uniquely named transient QM service
running `/usr/bin/sleep 45`. Watch it appear above. At about 30 seconds Root
sends SIGTERM through a pidfd after matching the exact command and cgroup.
The process must exit before the sequence can continue. The sleeper expires
on its own if the demonstration is interrupted. No application is targeted.
Ctrl-C closes this private tmux session and cancels the presentation.
Use a terminal of at least 120 × 36 for readability. The target needs tmux,
procps-ng, QM systemd-run and Python with pidfd support. The later drive
starts in the original terminal after a fresh PARK check.

### Standalone Root tests

Use an interactive Root terminal on an isolated AutoSD test instance. Start
with the four services active and a fresh stationary PARK report. Close
other driving clients first. No main presentation, profile changes, media
files or controller PIN are needed. Standalone runs use fixed local actions
and do not read a QM script. No audio is played in this mode.

| Command | Result |
|---|---|
| `radio --presentation-host --inspect` | Root containers and QM inspection, including the disposable sleep process. Leaves QM running. |
| `radio --presentation-host --fault --allow-qm-stop` | Only the driving test and verification. Stops QM. |
| `radio --presentation-host --allow-qm-stop` | Inspection followed by the driving test. Stops QM. |
| `radio --presentation-host --fault --check` | Print the selected built-in plan without executing actions or contacting services. |

Add `--guided` for Enter gates before the timed sections. Once driving
starts, leave the keyboard alone. Ctrl-C cancels the private session.
After a stop run `systemctl start qm.service` on Root and wait for fresh
PARK before repeating. The supervisor never restarts QM automatically.

### Three-pane driving view

Use 120 columns by 36 rows if possible (minimum 90 by 30 for the fault view).
The outer terminal must support color. The image includes ncurses-term and
the supervisor passes TERM=tmux-256color explicitly into Podman. Check the
layout on a workstation with `python3 tests/smoke-drive-panes.py` from the
repository. This interactive test uses real tmux and simulated processes.

- Top, blue QM label. A new driving client turns on the radio and selects
  SLOW. The client pane stays in place when QM disappears.
- Middle, red Root label. A filtered live journal shows Engine motion and
  drive lease expiry. The supervisor queries the journal independently.
- Bottom, red Root label. A read-only action log shows QM status and a
  preview of the stop request at 18 seconds into DRIVE. No shell accepts input here.
  The supervisor performs final checks after the preview. It reports success
  only after confirming the clean stop, ordered expiry and stationary PARK,
  and the original Engine invocation.

The 27-second drive slot starts with confirmed positive speed in SLOW.
The preview lasts nine seconds on schedule and at least three seconds
if delayed. The stop itself takes a variable amount of time. Root retains
journal samples from the stop request onward and checks for the ordered
sequence for up to 30 seconds after shutdown. On timeout, inspect
`HOST_EVIDENCE_SAMPLE` in the trace. The verified result remains visible
in tmux for two seconds before
the supervisor returns to the terminal and prints the journal excerpt.
The standalone fault run skips the full client handoff. A fresh PARK check
and the shutdown checks remain mandatory. Inspect
`/run/auto-apps-presentation.trace` for HOST_STANDALONE or HOST_HANDOFF,
HOST_MOVING_CONFIRMED, HOST_STOP_PREVIEW, HOST_FAULT_REQUEST and HOST_PASS.

### Root handoff and trace

The Root wrapper verifies the canonical cue sequence (including the v4 clock
marker) in Root and QM before running. The client must confirm PARK and exit
with the designated handoff status before the Root suffix runs. Root lists the
containers, starts a new driving-only client and checks recent positive-speed
Engine journal telemetry before stopping QM. It checks lease expiry and
stationary PARK afterwards. The driving-only client displays `FAULT:DRIVING`
rather than a misleading DONE; any key cancels. By default neither the client
nor Root waits for a key at chapter boundaries. The supervisor publishes ordered,
run-specific chapter events; the audio player starts the matching clip only at
that event. The handoff itself still requires the designated exit and fresh PARK;
QM event messages do not authorize any Root action. `--guided` is an explicit
manual troubleshooting mode, incompatible with automatic audio playback. The supervisor confirms at least
eight seconds of observed movement and a fresh sample before stopping QM.
PASS requires inactive QM with Result=success, ordered post-fault lease expiry
and fresh stationary PARK, and the same active Engine service invocation.
After a confirmed clean QM stop the wrapper restores and clears the stale
client terminal, then displays the actual journal evidence. The child exit
status remains in the Root trace. Do not play EVIDENCE before
`PRESENTATION:PASS`; there is no key at that gate.
A missing handoff, dead driving client or stale motion sample aborts the experiment. No arbitrary commands or privileged Root
IPC are exposed to the QM client. The wrapper only implements five predefined
host actions and requires a trusted Root-owned script and the explicit shutdown
flag. QM remains stopped after the demonstration; restore it with
`systemctl start qm.service` from Root. Ctrl-C interrupts the wrapper.

`PRESENTATION TRACE` records planned/actual cue times, waiting, pauses, view
transitions, SET confirmation, captures and aborts in the multimedia client log
`/tmp/multimedia-client-vsomeip.log` inside its container. The Root continuation
writes its own trace to `/run/auto-apps-presentation.trace`. No PIN or password
keystrokes are included. For a new target, compare these traces with the chapter schedule before rehearsal. See [audio timing](PRESENTATION-AUDIO-TIMING.md).

## Script syntax

Use `# auto-apps-controls: 4` before the first instruction (inside the first
`auto-apps-demo` fenced block for Markdown). Versions 2 and 3 remain supported.
All formats use `at <seconds[.mmm]> <ACTION>`, nonnegative nondecreasing
absolute offsets. Equal-time cues are processed in order. Limits are 24 hours,
4096 cues and 1 MiB per file. All cues are validated before execution. Blank
lines and `#` comments are ignored. Markdown prose and other code fences are
ignored; no arbitrary commands, paths, includes or PINs are accepted.

```text
# auto-apps-controls: 4
at 0 WAIT:READY
at 3 WAIT:PARK
at 5 SLIDE:PARKING
at 6 HOLD:6
at 20 VIEW:MONITOR
at 22 DRIVE:REVERSE
at 24 WAIT:CAMERA
at 36 WAIT:PA_STOP
at 38 HOLD:6
```

| Action | Meaning |
| --- | --- |
| `DRIVE:PARK/HALT/SLOW/FAST/REVERSE` | Confirmed adjacent intent, never a direct Fast-to-Reverse jump |
| `WAIT:READY/PARK/HALT/SLOW/FAST/REVERSE` | Service and motion predicates; Halt/Park require standstill |
| `WAIT:PA_STOP/CAMERA/CAMERA_CLEAR/VIDEO_CATALOG/VIDEO_FRAME` | Parking and display predicates |
| `RADIO:ON`, `VOLUME:60`, `WAIT:VOLUME_60/VOLUME_30` | Legacy presentation radio/volume controls (v3+) |
| `CHECK:FACTORY` | Verify expected initial resource/workload configuration |
| `VIEW:RADIO/MONITOR/VIDEO/RESOURCE/CPU/MUTEX` | Select a particular view rather than blindly toggling |
| `TUNE`, `RESET` | Existing tuning grant and local counter reset |
| `SET:<TARGET>:<KNOB>:<VALUE>` | Typed controller request; validates bounds, waits for ACK and effective readback |
| `BG:SET:<TARGET>:<KNOB>:<VALUE>` | v4 only: same validated SET without forcing Resource view |
| `TOUR:TUNING:<1..45>` | v4, divide the specified seconds across all Live Tuning pages. Requires the unlocked Resource Guard. Resizing restarts the tour. |
| `FOCUS:MULTIMEDIA:CPU_MS` | v4, center Multimedia / Demo CPU ms without sending a command. The subsequent SET keeps the row centered. |
| `HOLD:<1..45>` | v4 only: confirmed-view dwell in seconds |
| `SLIDE:<id>[:cells]`, `PREFETCH:SLIDE:<id>[:cells]` | v4: installed JSON static slide or dynamic template; ordered unique cells 0–9 |
| `MEASURE:<cell>:<seconds>:<label>`, `WAIT:MEASURE:<cell>` | v4: Controller-owned measurement (2–300 s), then wait for its valid generation |
| `SYNC` / `SYNC:<ID>` | v4 only: automatic chapter anchor after the view is ready; optional uppercase ID; explicit guided mode pauses until D |
| `SAVE:<NAME>`, `LOAD:<NAME>` | Named profiles through the existing profile protocol; scripted SAVE:defaults rejected |
| `HOST:ROOT/QM/DRIVE/STOP_QM/JOURNAL` | Exact ordered host suffix, only executed by the explicit Root wrapper |

Use individual values, not the slash-separated notation shown in the table.
SET supports CPU_WEIGHT, AFFINITY (CPU bitmask), CPU_MS, SHARED_MUTEX
(0=off, 1=blocking, 2=timed), and AUTO_LOAD, for valid target/knob pairs.
Targets are QM, ENGINE, MULTIMEDIA, SENSORS and CONTROLLER. Existing version 2
keys (letters/digits, +, -, _, SPACE, ENTER, ESC, UP, DOWN, LEFT, RIGHT,
PAGEUP, PAGEDOWN, BACKSPACE) still use the normal view-dependent keyboard
handler. A/D/Q are reserved for physical input. Modified arrows for process
fault injection are physical-only. The runner is not a transactional test or
safety assertion language. Review scripts before running them.

Files must be basenames ending in `.md` or `.demo`, not symlinks. Restart the
client after editing. Both copies of a full presentation must have matching
canonical cues; `--check` verifies this without running the sequence.

## Installing custom scripts

The client executes inside the QM `systemd-multimedia-client` container and reads
its `/etc/auto-apps/`, not the Root host's independent profile directory. Both
sample files are `%config(noreplace)` in the RPM and arrive in the application
image through RPM installation. Modified older scripts may be preserved by RPM
as the installed files with the new versions written as `.rpmnew`. Review and
migrate local scripts or copy the matching new examples from the RPM/repository.
To temporarily copy a local script from Root into a running application
container without sharing the entire host configuration/PIN directory, use:

```sh
qmc exec -i podman exec -i systemd-multimedia-client sh -c 'umask 077; cat > /etc/auto-apps/my-demo.md' < my-demo.md
radio --check-demo my-demo.md
radio --demo my-demo.md
```

For persistence across container recreation package the file into the custom
application image. For the full Root-managed sequence, also install the matching
Root-owned copy under `/etc/auto-apps/` and validate with `--presentation FILE --check`.
SELinux policy and existing IPC mounts need no new socket or host access for the
runner. Rebuild/install matching RPM, SELinux subpackage, app container and AIB
image together. The SVGs are repository documentation; terminal slides use
JSON definitions installed by CMake/RPM; regenerate external SVGs with `python3 tools/create-presentation-slides.py`.

## Verification on target

1. Start the new image and verify Engine remains in PARK without QM. Start
   QM and the client. Check RADIO OFF, Escape to start, and another OFF after
   reopening the UI. Verify unchanged volume in Fast, adjacent modes, the C cycle,
   reverse/camera behavior and 30 km/h video warning. Verify `s`, `S`, `sss`,
   the local reset and `?` help, with no unsolicited demo indicator.
2. Start a non-Parking mode, terminate the client or Controller and observe
   the lease return to PARK. Restart the service/client; verify no auto resume.
3. Load both example scripts explicitly using `--demo`. Check the same cue
   order, pause/resume, both PINs, abort and malformed-script rejection.
4. Rehearse v4 with factory settings. Inspect the trace and compare A/B/C
   windows, effective readback, uninterrupted mutex view, holds, profile
   confirmation and slide transitions. Verify stale samples or interrupted
   measurements fail closed and do not produce fake values.
5. On a disposable target only, run the full Root sequence after --check.
   Verify the parked handoff, fresh motion evidence, deliberate QM shutdown,
   lease-expiry log and stationary PARK. Restart QM manually after the session.
   Also verify cancellation or stale/missing telemetry prevents shutdown.

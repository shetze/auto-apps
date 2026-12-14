# Driving controls and timed Demo Runner

Auto Apps models a vehicle, not a real driving system. The multimedia client
owns both the interactive and timed drive intent; the Root Controller validates
transitions and issues authorized commands to Engine. Engine remains authoritative
for physical speed, applied mode, workload and published motion telemetry. Radio, video and
sensor reactions still follow Engine telemetry. No automatic driving occurs
at service startup, without a client or on reconnect.

## Interactive driving

Start `radio` on Root. In radio, monitor, video, camera and Fast warning:

| Key | Action |
| --- | --- |
| Right | Faster: Reverse → Halt → Slow → Fast; from Park, Slow |
| Left | Slower: Fast → Slow → Halt → Reverse; from Park, Reverse |
| `C` | Start the automatic journey from confirmed Park |
| `s` | Request Park at the next Halt in automatic mode; manually, Halt first, then Park on the next press |
| `S` (Shift+s), or `sss` | Emergency braking immediately requested; PARK after standstill, cancel automatic journey/presentation, reset local monitor counters |
| `D` | Start / pause / resume an explicitly loaded demo |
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
rear-camera or Fast-warning view. The modified vertical arrows are physical-only
[client fault injection](CLIENT-LOAD.md), independent of the Controller grant.
Close help, PIN and profile dialogs before adjusting them; existing injected
load continues while those dialogs are open. Emergency Park and demo abort do
not reset the faulty process's load. Normal client exit releases it.

The second status field shows the last public input, whether entered at the
keyboard (`RIGHT`, `s`, `M`, etc.) or dispatched by the DemoRunner (including
structured actions such as `DRIVE:FAST`, `VIEW:CPU`, `SET:QM:CPU_WEIGHT:31`).
It starts at `WAIT`; `AUTO` or `STOP REQ` is appended during an automatic
journey. The field is an input echo, not an acknowledgement or confirmed
vehicle state. It persists until the next public input. Internal WAIT/CHECK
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
The resource tuning PIN, profile logic and local/Shared Mutex demonstrations
remain separate and unchanged in their authorization model.

## Starting the full English presentation

The RPM installs `presentation.md` (English speaker manuscript with executable
fences) and `presentation.demo` (cue-only counterpart). Both contain the same
94 cues: 89 client actions and five Root actions. `[PAUSE]` is a speaker marker,
not an executable command. The timeline is estimated at 140 spoken words per
minute plus observation intervals. Press D after the introduction, when the
radio client has appeared. Nominal duration from D to the end of the speech is
about 36 minutes, plus the introduction, authentication and variable waits.

```sh
radio --list-demos
radio --check-demo presentation.md
radio --demo presentation.md        # client portion only
radio --demo presentation.demo      # identical client cues
radio --presentation presentation.md --check
radio --presentation presentation.md --allow-qm-stop
```

Run the full presentation on an isolated AutoSD test instance from a Root
terminal; **it deliberately stops qm.service**. Use matching Root and QM RPMs
and presentation files, factory settings, a healthy system, CPUs 0 and 1,
available animations and a terminal at least 100 x 32. The opening architecture
illustration and the introduction are presented separately, before starting D.
The script checks its initial workload and CPU placement assumptions. It does
not silently overwrite the boot configuration to establish a baseline.

D starts, pauses or resumes the active timeline. A aborts and requests Park.
Physical emergency S also aborts. Physical input pauses a running script before
handling the key. A timeline pause does not freeze vehicle motion or lease
renewal. The existing Controller and tuning PIN challenges require manual
entry and D to resume; never put PINs in a script. Alternatively unlock the
Controller and tuning in advance (O, authenticate, T, authenticate, O) and
adjust the spoken introduction to tuning accordingly. A canceled challenge
aborts the presentation. Authentication is not bypassed by structured actions.

Version 3 cues include telemetry predicates and acknowledged tuning actions.
While a condition is outstanding, `DEMO:WAIT` freezes the timeline and later
cues are shifted by the waiting time. An unmet predicate times out after 60 s;
structured SET confirmation has a 30 s bound. Manual pauses are excluded from
these limits. An aborted experiment does not roll back previously confirmed
resource changes. A cue more than two seconds late pauses rather than replaying
a backlog. The presenter can use D to adjust pacing; there is no speech engine
or automatic synchronization to spoken words.

The full Root wrapper validates the canonical cue sequence in both Root and
QM, then launches the normal QM client. The client must confirm PARK and exit
with the designated handoff status before the Root suffix runs. Root lists the
containers, starts a new driving-only client and checks recent positive-speed
Engine journal telemetry before stopping QM. It checks lease expiry and
stationary PARK in the journal afterwards. A missing handoff, dead driving
client or stale motion sample aborts the experiment. No arbitrary commands or
privileged Root IPC are exposed to the QM client. The wrapper only implements
five predefined host actions and requires a trusted Root-owned script and the
explicit shutdown flag. QM remains stopped after the demonstration; restore it
with `systemctl start qm.service` from Root. Ctrl-C interrupts the wrapper.

The presentation saves/reuses `presentation-baseline` and
`presentation-isolated` profiles (these names may be overwritten), leaves the
isolated configuration active, and never saves over `defaults`. Restore the
original factory configuration before a repeat. The CPU experiments hold the
mode and workload fixed within each comparison, with nominal 12-second
observation windows after local counter resets. The synthetic multimedia
budget is increased deliberately to make contention plausible. Actual overrun
counts and improvements are not promised. Verify the complete sequence on the
target before a public presentation, including qmc exit-status propagation,
video/parking state and journal availability.

## Script syntax

Use `# auto-apps-controls: 3` before the first instruction (inside the first
`auto-apps-demo` fenced block for Markdown). Version 2 scripts with the previous
keyboard meanings remain supported; version 3 adds bounded structured actions.
Both formats use `at <seconds[.mmm]> <ACTION>`, nonnegative nondecreasing
absolute offsets. Equal-time cues are processed in order. Limits are 24 hours,
4096 cues and 1 MiB per file. All cues are validated before execution. Blank
lines and `#` comments are ignored. Markdown prose and other code fences are
ignored; no arbitrary commands, paths, includes or PINs are accepted.

```text
# auto-apps-controls: 3
at 0 WAIT:READY
at 0 WAIT:PARK
at 2 DRIVE:REVERSE
at 2 WAIT:REVERSE
at 10 DRIVE:HALT
at 10 WAIT:HALT
at 11 DRIVE:SLOW
at 11 WAIT:SLOW
at 20 DRIVE:HALT
at 20 WAIT:HALT
at 21 DRIVE:PARK
at 21 WAIT:PARK
```

| Action | Meaning |
| --- | --- |
| `DRIVE:PARK/HALT/SLOW/FAST/REVERSE` | Confirmed adjacent intent, never a direct Fast-to-Reverse jump |
| `WAIT:READY/PARK/HALT/SLOW/FAST/REVERSE` | Service and motion predicates; Halt/Park require standstill |
| `WAIT:PA_STOP/CAMERA/CAMERA_CLEAR/VIDEO_CATALOG/VIDEO_FRAME` | Parking and display predicates |
| `RADIO:ON`, `VOLUME:60`, `WAIT:VOLUME_60/ VOLUME_30` | Presentation radio and volume controls |
| `CHECK:FACTORY` | Verify expected initial resource/workload configuration |
| `VIEW:RADIO/MONITOR/VIDEO/RESOURCE/CPU/MUTEX` | Select a particular view rather than blindly toggling |
| `TUNE`, `RESET` | Existing tuning grant and local counter reset |
| `SET:<TARGET>:<KNOB>:<VALUE>` | Typed controller request; validates bounds, waits for ACK and effective readback |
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

The client executes **inside the QM multimedia application container** and
reads its `/etc/auto-apps/`, not the Root host's independent profile directory.
Both sample files are `%config(noreplace)` in the RPM and arrive in the
application image through the existing RPM installation. Modified older
scripts may be preserved by RPM as the installed files with the new versions
written as `.rpmnew`. Review and migrate local scripts or copy the matching
new examples from the RPM/repository; `radio --check-demo FILE` rejects legacy
scripts without a supported control marker. Version 2 remains supported; migrate old keyboard meanings explicitly. To temporarily copy
a local script from Root into a running application container without sharing
the entire host configuration/PIN directory, use:

```sh
qmc exec -i podman exec -i systemd-multimedia sh -c 'umask 077; cat > /etc/auto-apps/my-demo.md' < my-demo.md
radio --check-demo my-demo.md
radio --demo my-demo.md
```

For persistence across container recreation package the file into the custom
application image. For the full Root-managed sequence, also install the matching
Root-owned copy under /etc/auto-apps/ and validate with --presentation FILE --check. SELinux policy and existing IPC mounts need no new socket
or host access for the runner. Rebuild/install the matching RPM, SELinux
subpackage, app container and AIB image together; older clients' direct
parking-hold request is no longer implemented by Engine.

## Verification on target

1. Start the new image and verify Engine remains in PARK without QM. Start
   QM and the client. Check adjacent manual modes and automatic C cycle, including
   reverse volume and camera, and Fast video warning. Verify `s`, `S`, `sss`,
   the local reset and `?` help, with no unsolicited demo indicator.
2. Start a non-Parking mode, terminate the client or Controller and observe
   the lease return to PARK. Restart the service/client; verify no auto resume.
3. Load both example scripts explicitly using `--demo` after resetting the initial view. Check the same
   cue order. Pause, resume, authenticate manually, abort, and validate a
   deliberately malformed script with `--check-demo`.
4. Rehearse version 3 with the initial factory profile, confirm wait predicates,
   named profiles, view changes and effective SET readback. Verify the two
   experiments use comparable measurement windows.
5. On a disposable target only, run the full Root sequence after --check.
   Verify the parked handoff, fresh motion evidence, deliberate QM shutdown,
   lease-expiry log and stationary PARK. Restart QM manually after the session.
   Also verify cancellation or stale/missing telemetry prevents shutdown.

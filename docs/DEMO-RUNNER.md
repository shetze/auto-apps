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

The second status field reports `WAIT` (manual/idle), `AUTO`, `STOP REQ` or
`DEMO` (running script, takes precedence over the cycle label). A paused script
has its own `DEMO:PAUSE` progress indicator, but the second field reports the
underlying journey. There is no demo progress field without `--demo`. Routine
lease renewals never change the second field; a separate `DRV:ACK WAIT` warning
appears for a pending ACK of at least 500 ms, and `DRV:OFFLINE` or other errors
remain visible. The first field reports Engine mode and signed actual km/h (`-- km/h` if stale).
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

## Starting a presentation

The RPM installs `presentation.demo` (commands only) and `presentation.md`
(commands embedded in a German speaker manuscript) in `/etc/auto-apps/`.
They contain exactly the same 34 cues over 295 seconds. Neither one is loaded
without an explicit `--demo FILE` argument.

```sh
radio                           # no demo loaded
radio --demo presentation.demo  # explicitly load the cue-only file
radio --demo presentation.md
radio --list-demos
radio --check-demo presentation.md
```

Wait for Engine PARK and available services. Start in the plain, powered-on
radio view, with monitor, video and Controller closed. For the bundled demo
use a terminal of at least 100×31 and ensure animations are available. `D`
starts the timeline at t=0. `D` again pauses it; `D` resumes from the same time
position. Physical input pauses a running script before it is handled,
so the presenter can intervene. `A` aborts and requests Park; restart using
`D` from the plain radio view in Park. The script's final state is not implicitly
changed on normal completion; the supplied scripts end with an explicit normal
stop from Halt (or already Park). `S` can be used as an explicit scripted
Park-and-reset cue without aborting the script. Only the physical emergency
gesture aborts it. Pausing the presentation timeline does **not** pause the
independently running automatic journey or lease; use `A` or emergency `S`
to park the simulated car.

A command that opens a PIN prompt pauses the timeline. Authenticate manually
and press `D` to resume. Cancelling a challenge aborts the paused script and requests Park. PINs
must not appear in scripts. No scripted key is ever injected into a password
prompt; resource tuning continues to require the existing local grant and
server configuration. Script commands use the normal view-dependent keyboard
handler (for example `O` opens Controller, `I` selects Controller diagnostics,
`U` toggles automatic load regulation and `R` resets monitor counters only when
tuning is granted). The runner waits while a SET, unconfirmed mode change or
asynchronous profile operation is outstanding. Normal lease renewals do not
stall unrelated cues. A cue more than two seconds late pauses and re-anchors
at that cue rather than replaying a backlog; verify the UI and resume with `D`.
Physical input always has priority. The modified arrows for uncontrolled
client load are intentionally not script commands. Pausing or aborting the
presentation does not cancel already active client load. A failed drive request or loss of Controller/Engine availability aborts the
script. Other existing service operations retain their existing UI error
handling; a script is not a transactional test or an assertion language.

## Script syntax

Plain UTF-8 `.demo` files begin with the required marker
`# auto-apps-controls: 2` before their first command, then contain one
`at <seconds[.mmm]> <KEY>` instruction per line. Empty lines, other `#`
comments and trailing `#` comments are ignored. The marker is required also
inside the first executable Markdown fence. Old scripts used conflicting
key meanings; rejecting them prevents an old Controller `C` from starting
a journey or old numeric drive commands from being silently ignored.
Migrate the actual sequence before adding the marker. In particular use
`O` instead of old Controller `C`, `I` instead of diagnostics `D`, and `U`
instead of automatic load `A`. Replace numeric mode jumps with adjacent
arrow steps, or `S` for an intentional Park-and-reset cue.
Timestamps are absolute from start of the active timeline, nonnegative and
nondecreasing. Up to three decimal places give millisecond resolution. Equal
timestamps dispatch in file order, one event per UI iteration; scheduling
resolution and service response times limit precision. The maximum offset is
24 hours, maximum 4096 cues. The entire file is validated before execution.

```text
# auto-apps-controls: 2
# short drive and camera sequence; start from PARK
at 2 M
at 5 LEFT
at 14 RIGHT
at 15 RIGHT
at 25 RIGHT
at 40 LEFT
at 44 LEFT
at 45 s
at 47 M
```

Keys are letters/digits, `+`, `-`, `_`, `SPACE`, `ENTER`, `ESC`, `UP`, `DOWN`,
`LEFT`, `RIGHT`, `PAGEUP`, `PAGEDOWN`, `BACKSPACE`; `Q`, `A` and `D` (both
cases) are reserved for physical input. Digits are not drive commands.
For Markdown files use fenced blocks with the exact info string
`auto-apps-demo`. All prose and other fenced code blocks are ignored. Example:

````markdown
## Setting off

Watch the volume when the simulated vehicle reverses.

```auto-apps-demo
# auto-apps-controls: 2
at 0 LEFT
at 9 RIGHT
at 10 RIGHT
```

## Arriving

We park again.

```auto-apps-demo
at 24 LEFT
at 25 s
```
````

No shell commands, includes, arbitrary paths or network calls are supported.
Files are selected by basename ending in `.demo` or `.md`; other extensions
and symlinks are rejected by the loader. Limit: 1 MiB per file. The script
is parsed into memory at process start; edits require restarting the client.
The key stream is not a sandbox against an administrator who can modify
trusted demo configuration: it can perform actions available in the current
UI, including tuning after the presenter has unlocked it. Review scripts
before running them. For stable presentation timing, keep profile selection
and experimental resource changes under operator supervision.

## Installing custom scripts

The client executes **inside the QM multimedia application container** and
reads its `/etc/auto-apps/`, not the Root host's independent profile directory.
Both sample files are `%config(noreplace)` in the RPM and arrive in the
application image through the existing RPM installation. Modified older
scripts may be preserved by RPM as the installed files with the new versions
written as `.rpmnew`. Review and migrate local scripts or copy the matching
new examples from the RPM/repository; `radio --check-demo FILE` rejects legacy
scripts until they have the new control marker. To temporarily copy
a local script from Root into a running application container without sharing
the entire host configuration/PIN directory, use:

```sh
qmc exec -i podman exec -i systemd-multimedia sh -c 'umask 077; cat > /etc/auto-apps/my-demo.md' < my-demo.md
radio --check-demo my-demo.md
radio --demo my-demo.md
```

For persistence across container recreation package the file into the custom
application image. SELinux policy and existing IPC mounts need no new socket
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
4. Observe drive errors under load and ensure the UI stays responsive. Tune
   resource profiles separately; no specific overrun counts are promised.

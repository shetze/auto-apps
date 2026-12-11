# Driving controls and timed Demo Runner

Auto Apps models a vehicle, not a real driving system. The multimedia client
owns both the interactive and timed drive intent; the Root Controller relays
bounded mode commands to Engine. Engine remains authoritative for its applied
mode, workload and published reverse/mode/parking fields. Radio, video and
sensor reactions still follow Engine telemetry. No automatic driving occurs
at service startup, without a client or on reconnect.

## Interactive driving

Start `radio` on Root. In radio, monitor, video, camera and Fast warning:

| Key | Action |
| --- | --- |
| `0` | Park immediately (cancel the automatic journey) |
| `1` | Reverse (manual) |
| `2` | Slow (manual) |
| `3` | Fast (manual) |
| `4` | Halt (manual, distinct from Park) |
| `S` | From Park, start automatic journey; during it, request Park at the next Halt; in a manual mode, Park |
| `F6` | Start / pause / resume the loaded demo script |
| `F7` | Abort the demo and request Park, including in modal views |

Keys 0–4/S are not drive commands inside PIN, profile or Controller views.
Direct commands disable the automatic journey. The familiar automatic
cycle is scheduled by the client with steady-clock deadlines:

| Phase | First departure | Following cycles |
| --- | ---: | ---: |
| Reverse | 10 s | — |
| Slow | 15 s | 10 s |
| Fast | 15 s | 35 s |
| Slow | 15 s | 10 s |
| Halt | 5 s | 5 s |

The Controller routes the new ATD1 protocol; see [PROTOCOLS](PROTOCOLS.md).
An explicit drive action requires Controller and fresh Engine mode telemetry.
The client sends one request at a time; when a change is pending, new manual
intent supersedes the queued intent but never overlaps the in-flight request.
Non-Parking commands renew once a second (a renewal is also acknowledged).
Controller error, link loss or a four-second client timeout cancels local
intent and stops renewals. Engine parks after its five-second lease expires
if no further valid command arrives. The actual field is never replaced by
an optimistic display. On normal exit the client requests Park best effort;
an outstanding command or unavailable route can prevent the final request.
The lease is a demo fallback, not an independently guaranteed real-time or
functional safety mechanism; scheduler or lock delays can extend reaction.
The resource tuning PIN, profile logic and local/Shared Mutex demonstrations
remain separate and unchanged in their authorization model.

## Starting a presentation

The RPM installs `presentation.demo` (commands only) and `presentation.md`
(commands embedded in a German speaker manuscript) in `/etc/auto-apps/`.
They contain exactly the same 29 cues over 295 seconds. Neither one launches
itself on startup.

```sh
radio                           # default: presentation.md
radio --demo presentation.demo  # choose another script explicitly
radio --demo presentation.md
radio --list-demos
radio --check-demo presentation.md
```

Wait for Engine PARK and available services. Start in the plain, powered-on
radio view, with monitor, video and Controller closed. For the bundled demo
use a terminal of at least 100×31 and ensure animations are available. F6
starts the timeline at t=0. F6 again pauses it; F6 resumes from the same time
position. Actual physical input pauses a running script before it is handled,
so the presenter can intervene. F7 aborts and requests Park; restart using F6
from the plain radio view in Park. The script's final state is not implicitly
changed on normal completion; put an explicit `0` at the end if desired
(the supplied scripts do). Pausing the presentation timeline does **not**
pause the independently running automatic journey or lease; use F7 or a
manual Park command to stop the simulated car.

A command that opens a PIN prompt pauses the timeline. Authenticate manually
and press F6 to resume. Cancelling a challenge aborts the paused script. PINs
must not appear in scripts. No scripted key is ever injected into a password
prompt; resource tuning continues to require the existing local grant and
server configuration. Script commands use the normal view-dependent keyboard
handler (for example `D` selects Controller diagnostics; `R` resets monitor
counters only when tuning is granted). The runner waits while a SET, drive
request or asynchronous profile operation is outstanding. A cue more than
two seconds late pauses and re-anchors at that cue rather than replaying a
backlog; verify the UI and resume with F6. Physical input always has priority.
A failed drive request or loss of Controller/Engine availability aborts the
script. Other existing service operations retain their existing UI error
handling; a script is not a transactional test or an assertion language.

## Script syntax

Plain UTF-8 `.demo` files contain one `at <seconds[.mmm]> <KEY>` instruction
per line. Empty lines, `#` comments and trailing `#` comments are ignored.
Timestamps are absolute from start of the active timeline, nonnegative and
nondecreasing. Up to three decimal places give millisecond resolution. Equal
timestamps dispatch in file order, one event per UI iteration; scheduling
resolution and service response times limit precision. The maximum offset is
24 hours, maximum 4096 cues. The entire file is validated before execution.

```text
# short drive and camera sequence
at 0 0
at 2 M
at 5 1
at 15 2
at 25 3
at 40 4
at 45 0
at 47 M
```

Keys are letters/digits, `+`, `-`, `_`, `SPACE`, `ENTER`, `ESC`, `UP`, `DOWN`,
`PAGEUP`, `PAGEDOWN`, `BACKSPACE`; `Q` and runner function keys are reserved.
For Markdown files use fenced blocks with the exact info string
`auto-apps-demo`. All prose and other fenced code blocks are ignored. Example:

````markdown
## Setting off

Watch the volume when the simulated vehicle reverses.

```auto-apps-demo
at 0 1
at 10 2
```

## Arriving

We park again.

```auto-apps-demo
at 25 0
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
application image through the existing RPM installation. To temporarily copy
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
   QM and the client. Check all manual modes and automatic S cycle, including
   reverse volume and camera, and Fast video warning.
2. Start a non-Parking mode, terminate the client or Controller and observe
   the lease return to PARK. Restart the service/client; verify no auto resume.
3. Run both example scripts after resetting the initial view. Check the same
   cue order. Pause, resume, authenticate manually, abort, and validate a
   deliberately malformed script with `--check-demo`.
4. Observe drive errors under load and ensure the UI stays responsive. Tune
   resource profiles separately; no specific overrun counts are promised.

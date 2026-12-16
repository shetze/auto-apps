# Controller measurements and Multimedia slide provider

## Responsibilities and scope

The Root Controller owns a volatile `std::array<Record,10>` (Cell-0 through
Cell-9). Only one measurement is admitted at a time; it collects observations
from existing health reports and confirmed configuration. It does not interpret
slides, run user expressions, write files, or allocate sample histories.
The aggregation runs in the Controller's status loop, not in the drive Guardian
loop. The small bounded store is serialized by the existing state lock; transport
and encoding run outside that lock. This is demo code, not qualified FFI or a
real-time guarantee.

The Multimedia service owns the runtime JSON library and renders a single
static VFR1 character frame, including measurement-backed templates. It fetches
ordered records directly from the Controller. It uses one bounded worker and
one pending request, with a five-second response timeout. The client owns the
frame renderer, requests, correlation state and a one-frame prefetch cache;
it never computes measurement aggregates or interprets a slide layout.
Live telemetry, camera, drive and video lease behavior are independent of slides.
Diagnostic slides remain displayable at FAST; they are not moving video and
cannot start or override video playback. Reverse camera and video warning retain
priority. External introduction/summary SVGs work even after QM shutdown.

## Measurement contract

| State | Meaning |
|---|---|
| EMPTY | No record; generation 0 |
| RECORDING | One active interval |
| VALID | Completed observations |
| INVALID | Invalidated by stale/source/configuration/counter/timing evidence |
| ABORTED | Explicit operator cancellation |

Start replaces the selected cell only after admission. The controller assigns
a nonzero monotonic generation (unique in the current boot, including process
restarts); GET with generation 0 selects the latest, a nonzero generation must
match exactly. A new measurement cannot replace a recording cell. A read may
request up to ten unique cells atomically and in any specified order. Clear
and abort require the exact nonzero generation. Completed results persist in
Root memory across MM client/service and QM restart; Controller restart or
system reboot discards them. An in-progress interval can complete after client
exit only if all necessary telemetry remains available and conditions remain
valid. A QM outage invalidates a window that needs Multimedia; it does not
erase completed records. An explicit cancellation is best effort if transport
or the initial start acknowledgement was lost.

The requested duration is 2–300 seconds, with a monotonic clock. The initial
fresh sample may precede the start; completion needs fresh source reports at
or after the nominal end within 2.5 seconds of it. Samples older than four
seconds, changed confirmed settings, mode changes, emergency, source loss,
regressing sequence/counters or excessive sampling delay invalidate the
interval. Auto balancing must be disabled and Engine/Multimedia telemetry
available; Sensors are included if fresh at admission. Unsupported/missing
metrics are distinguished from zero. The stored initial Controller snapshot
includes configured resource limits, CPU affinities, workloads, periods and
mutex settings; unsupported settings remain marked. The store records actual
elapsed milliseconds, sample counts, arithmetic mean CPU centipercent from
fresh distinct reports, cumulative work/cycle/skip deltas, observed maxima,
mutex deltas and observed peak synthetic allocated RAM. These are sample-based
observations, not exact time-integrated cgroup accounting, RSS or certified
worst-case bounds. Source report boundaries are not simultaneous. QM itself
has configuration but no application-level worker counters; missing values
remain missing. No source counter reset is required. The bundled script retains one local monitor reset to match the recorded narration; this does not change the stored source counters. There is no disk export yet.

### Controller protocol (method 0x0004, service 0x1004)

See `controller-measurement-protocol.hpp` for authoritative exact codecs.
All words big endian. AMQ1: magic u32, token u64, op u32 (Start=1, Get=2,
Abort=3, Clear=4), duration_ms u32, number of cells u32, label length u32,
ordered pairs (cell u32, generation u64), label ASCII bytes (max 40). START
uses exactly one cell, zero generation and a nonempty label. GET has no label
or duration and accepts 1–10 cells. ABORT/CLEAR accept one nonzero generation.
AMR1: magic u32, token u64, error u32 (None=0, Busy=1, Unavailable=2,
Denied=3, Invalid=4, Generation=5), count u32; each record includes cell u32,
generation u64, state u32, reason u32, requested and elapsed u32 milliseconds,
start/end u64 monotonic milliseconds, label length u32, existing ATS1 snapshot,
4 fixed metrics blocks (16 u32 words each, including u64 RAM), then label.
Only the Multimedia client ID can write when Controller tuning is enabled;
client and Multimedia service can read. Client ID is not authentication.
The interactive PIN is a local gate, not server-side authentication. Use
only in the trusted isolated demo environment.

### Slide protocol (method 0x0009, service 0x1000)

`mm-slide-protocol.hpp` defines SLQ1: magic 4 bytes, token u64, catalog flag
u8, id length u8, cell count u8, ID ASCII bytes and ordered (cell u8,
generation u64) pairs. IDs are 1–48 lowercase ASCII letters/digits/hyphens/
underscores, first letter/digit. No absolute path, symlink, traversal, or
executable expression is accepted. Catalog uses VLS1, a slide response is a
single VFR1 frame whose session equals the request token. SLE1 is magic,
token u64 and error u8 (Invalid=1, Busy=2, NotFound=3, Template=4,
Measurements=5, Timeout=6, Unavailable=7, Denied=8). The client has an
8-second timeout; static frames do not expire like a video stream. The
service checks returned ordered cells and generations; a stale response or
malformed template is not silently reused. A cached dynamic prefetch is allowed
only for nonzero pinned generations. A fresh client can request latest cells;
it does not need previous run-local state. The client aborts a scripted view
if the requested response fails. A failed prefetch may retry on display.

## JSON slide library

Sources: `docs/presentation/slides/*.json`. CMake installs them below
`/usr/share/auto-apps/slides/`; RPM includes that directory in both Root and
QM application images. Edit or add JSON, install updated files into the service
container and request again: no recompile. Files are bounded to 64 KiB and
currently use printable ASCII text. `schema.json` documents the supported
shape; runtime structural/binding/geometry checks are authoritative.
`columns`, `flow`, `architecture`, `timeline` display 1–4 panels and a takeaway;
`title` displays body text; `canvas` displays literal lines; `table` renders
measurement-backed values. Static diagrams are 96x22 character frames;
allow at least 96x24 terminal dimensions. Wider result tables grow with the
number of requested columns. Geometry and text overflow are checked; a long
field is marked with `...`. No arbitrary code or formatting expressions.

`cpu-comparison.json` shows actual requested cell labels and measured values.
The supported scalar bindings include `cell`, `generation`, `label`, `state`,
`duration_seconds`, `requested_seconds`; `configuration.<node>.<field>`
(cpu_weight, affinity, memory_max, cpu_ms, ram_mib, demo_mutex, shared_mutex,
rt_priority); `metrics.<node>.<field>` (samples, cpu_mean, work_misses,
cycle_misses, skipped, max_work_ms, max_cycle_ms, max_off_ms, mutex_contentions,
mutex_timeouts, mutex_recoveries, mutex_errors, mutex_max_wait_ms,
mutex_max_hold_ms, ram_peak_mib, period_ms, deadline_ms). Nodes are `qm`,
`engine`, `multimedia`, `sensors`. Invalid cells display INVALID, empty cells
and unavailable metrics use `--`; `highlight: nonzero` marks nonzero values.
Additional static layouts and bindings can be added without involving the
Controller's code. A chart-specific renderer or exact cgroup accounting is not
part of this implementation. Generate the bundled conceptual SVGs with
`python3 tools/create-presentation-slides.py`.

## Example cues (v4)

```text
# auto-apps-controls: 4
at 0 VIEW:RESOURCE
at 5 TUNE
at 10 VIEW:MONITOR
at 12 MEASURE:0:30:A_Idle
at 44 WAIT:MEASURE:0
at 45 PREFETCH:SLIDE:cpu-comparison:0
at 49 SLIDE:cpu-comparison:0
at 50 HOLD:6
```

`MEASURE` requires the existing tuning grant and waits for Controller admission.
`WAIT:MEASURE` validates the generation started by this run. `SLIDE` uses pinned
generations for cells started by this runner and latest for cells untouched
by it; a new runner can read `SLIDE:cpu-comparison:0,1,2` without recording
again. Prefetch and slide requests do not overlap an active scripted measure.
`HOLD` begins after the frame is rendered at sufficient terminal dimensions.
The bundled presentation uses cells 0/1/2, confirmed tuning and fresh reads.
The [first comparison](PRESENTATION-AUDIO-TIMING.md) includes a seven-second
speech pause. The client still checks the generation and VALID state. A
failed measurement aborts the script even if the audio slot has elapsed.
No fixed expected numerical outcome is implied. Old presentation scripts using
`MEASURE:A` or `VIEW:COMPARE` must be migrated; mixed deployed binaries are
not supported. Test an updated Root/QM build on an isolated AutoSD target.

## Automatic verification and rehearsal

Scripted Controller and TUNE challenges automatically verify the documented
public demo credential through the existing PBKDF2 verifier and Gate. They
show the dialog for at least two seconds; verification runs on a bounded
background worker, and the UI continues renewing its drive lease. A changed
credential is rejected (not bypassed). No credential is put in the script,
trace or wire request. Interactive access remains manual. `radio --demo-automatic
presentation.md` automatically starts once ready and re-anchors at chapter
boundaries. `radio --presentation presentation.md --allow-qm-stop` also runs
the guarded Root tail on the isolated target. No planned operator pauses;
failed predicates or excessive lateness abort. Use explicit `--guided` only
for manual troubleshooting. The [automatic audio run card](presentation/audio-chapters.md)
describes playback of the existing clips on a workstation using the same
Root supervisor.

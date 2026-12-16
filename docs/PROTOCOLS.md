# Auto Apps — communication protocols

This document specifies the current application payloads of the demo, not
SOME/IP itself. The authoritative implementations are `services.hpp`,
`controller-protocol.hpp`, `demo-health.hpp`, `demo-profiles.hpp`,
`sensors-protocol.hpp`, `mm-video-protocol.hpp`, `drive-protocol.hpp`, and `demo-modes.hpp` in the repository root.
For deployment, trust boundaries and execution sequences see
[ARCHITECTURE.md](ARCHITECTURE.md) and [CONTROLLER.md](CONTROLLER.md).

## 1. Design and deployment contract

- Magic values identify message **types**, not revisions of their layouts.
  The trailing `1` in each identifier is a fixed character. Do not increment
  it when changing a layout or add a version-negotiation field. The transport
  service/instance/method/event IDs identify the interface independently.
- There is one current layout for each message type, shared by all senders
  and receivers. Wire compatibility with previous builds is not required.
  Rebuild and deploy all applications, native Root/QM resource helpers and
  the CI probe together. A change of layout requires matching binaries even
  when the magic value remains unchanged. Mixed builds are not supported;
  a same-length layout change cannot be detected by the identifier alone.
- Multibyte integers are unsigned big-endian unless explicitly described
  otherwise. `u8`, `u16`, `u32`, `u64` denote exact byte widths (1, 2, 4, 8).
  Offsets below are zero-based byte offsets into the application payload;
  SOME/IP headers and local socket framing are not included. No native C++
  struct padding or host byte order is transmitted.
- Structured decoders check the current identifier and exact size (or the
  declared variable-length fields), enum bounds and required validity rules.
  Command execution additionally checks permissions, target scope and value
  bounds. A magic value is neither authentication nor an integrity check.
  See [CONTROLLER.md](CONTROLLER.md) for the demo-only authorization model.
- Persistent profile **files** have a separate schema and lifecycle; their
  `version=3` and migration from earlier files remain supported. The shared
  mutex's mmap layout and password verifier also have their own storage
  contracts; they are not serialized communication messages.

## 2. Interfaces and transports

The SOME/IP services use instance `0x0001`. In the AIB configuration, their
traffic is routed through the single QM `routingmanagerd` using local
Unix-domain IPC; the following payloads do not depend on transport byte
alignment. The fixed client IDs of Multimedia UI, Controller and QM agent
are `0x1002`, `0x1004` and `0x1005`, respectively (see `services.hpp` and
`config/vsomeip-ipc.json`).

### 2.1 Methods (request/reply)

| Service ID | Method ID | Operation | Payload |
| --- | --- | --- | --- |
| `0x1000` Multimedia | `0x0001` | Is playing | scalar reply (0/1) |
| | `0x0002` | Set playing | scalar request (0/1); previous playing state in reply |
| | `0x0003` | Get volume | scalar reply (0–100) |
| | `0x0004` | Change volume | signed 32-bit delta; scalar resulting volume |
| | `0x0005` | Switch station | scalar reply (0) |
| | `0x0006` | Set actual rear-camera presentation | scalar request (0/1), echoed; camera presentation lease |
| | `0x0007` | Video catalog / playback control | VCT1 request; VLS1 or VST1 reply |
| | `0x0009` | Static/dynamic slide catalog or frame | SLQ1 request; VLS1/VFR1 or SLE1 reply |
| `0x1001` Engine | `0x0001` | Get reverse state | scalar reply (0/1) |
| | `0x0003` | Set/renew applied mode | ATD1; only Controller sender; legacy direct `0x0002` retired |
| `0x1000`, `0x1001`, `0x1003` | `0x0008` | Workload GET/SET | ATC1; Controller is the permitted sender |
| `0x1004` Controller | `0x0001` | Tuning SET | ATC1; multimedia-client request and reply |
| | `0x0002` | Profile List/Load/Save | ATP1; multimedia-client request and reply |
| | `0x0003` | Validated drive intent | ATD1; Controller admission ACK, independent Engine commands |
| | `0x0004` | Controller measurement store | AMQ1 request; AMR1 reply |
| `0x1005` QM agent | `0x0001` | QM resource GET/SET or batched read | ATC1 or ATR1; Controller to QM proxy |

The server starts with playback off. On first availability the client sends
`Set playing(0)` to clear playback left by a previous session. On reconnect
within the same session it sends the current requested state. The server
publishes `-off-` as the song title while paused outside a RAM warning.

Scalar values use a four-byte network-order argument (`payload_with_arg` /
`payload_get_arg` in `services.hpp`); the signed volume delta is represented
as a 32-bit two's-complement value. GET and station-switch handlers do not
need a request argument; the UI's generic request helper sends a scalar.
The older scalar helpers read the first four bytes and return zero for a
short payload; they are not the strict structured decoders described below.

#### ATD1 drive command (24 bytes)

All six words are unsigned 32-bit network order. The same payload type is
used on client→Controller and Controller→Engine method `0x0003`; Controller
allocates its own Engine serials. The fixed magic is unchanged, and the old
16- and 20-byte layouts are rejected. Only `Pending` is valid for a request.

| Offset | Field | Value |
| ---: | --- | --- |
| 0 | magic | `0x41544431` (ATD1) |
| 4 | serial | nonzero request correlation ID |
| 8 | mode | 0 Slow, 1 Reverse, 2 Fast, 3 Parking, 4 Halt |
| 12 | status | 5 Pending; 0 Ok, 1 Invalid, 2 Unavailable, 3 Denied, 4 Failed, 8 Timeout; other shared status values reserved |
| 16 | flags | 0 new intent/command, 1 renewal of non-Park, 2 emergency Park; all other values invalid |
| 20 | reverse ceiling | 0 for QM intent or non-Reverse; 1–2778 mm/s for authorized Engine Reverse commands |

Controller permits the configured multimedia client ID `0x1002`, Engine
permits Controller ID `0x1004`. These are demo consistency checks, not
cryptographic authentication or proof of partition isolation. Controller
acknowledges admission of the requested intent, not completed execution.
The Guardian issues independent Engine commands and correlates their serial,
mode, flags and reverse ceiling. The Controller rejects a nonzero ceiling in QM intent; Engine rejects Reverse without a nonzero ceiling. Emergency supersedes an outstanding motion command; a late
response cannot match the new pending command. Engine feedback determines
actual motion. The client renews non-Park intent at 1 Hz (3 s Controller
lease); the Controller renews authorized non-Park commands nominally every
500 ms (5 s Engine lease), except Reverse at 150 ms (600 ms Engine lease). It monitors a 1 s Engine ACK deadline and 1 s
motion freshness. Loss of either lease results in emergency braking, not an
instantaneous speed change. A renewal cannot start a new journey after a
fault or restart. Mixed builds are unsupported. Driving is independent of
resource tuning. See [Driving and physical model](VEHICLE-DYNAMICS.md).

#### ATV1 Engine motion FIELD (36 bytes)

| Offset | Field | Value |
| ---: | --- | --- |
| 0 | magic | `0x41545631` (ATV1) |
| 4 | sequence | nonzero increasing heartbeat serial, wraps past zero |
| 8 | mode | applied Engine mode, same enum as ATD1 |
| 12 | velocity | signed 32-bit two's-complement mm/s (forward positive) |
| 16 | flags | bit 0 exact standstill; bit 1 emergency latch; remaining bits zero |
| 20 | position | signed 64-bit two’s-complement mm (forward positive) |
| 28 | parking origin | signed 64-bit mm; origin of current virtual parking scene (nonnegative) |

The client and server use the magnitude of the signed speed before rounding
for the video warning at 30 km/h. The mode field alone cannot clear it.
Nominally published at 5 Hz, additionally on mode changes and reconnect.
A nonzero velocity that rounds below one mm/s is encoded as ±1 to preserve
its direction until actual standstill. PARK requires exact standstill;
emergency can only accompany HALT/PARK. Receivers reject invalid lengths,
flags, inconsistent signs and unreasonable speeds. Duplicate/out-of-order
sequence numbers cannot refresh the observation age. Controller requires two
successive fresh samples after connection or a gap before admitting motion.
The old 20-byte motion layout is rejected. The legacy mode/parking fields remain available at 1 Hz and the reverse
field covers selected Reverse **or physical reverse motion** until stopped.

### 2.2 Fields and events (publish/subscribe)

| Service ID | Event ID | Eventgroup ID | Payload / meaning |
| --- | --- | --- | --- |
| `0x1000` Multimedia | `0x8001` | `0x4001` | Scalar volume |
| | `0x8002` | `0x4001` | Station name (raw string bytes) |
| | `0x8003` | `0x4001` | Song title (raw string bytes) |
| | `0x8004` | `0x4001` | Artist (raw string bytes) |
| | `0x8005` | `0x4004` | ATH1 health |
| | `0x8006` | `0x400a` | VFR1 video frame (reliable EVENT, not a FIELD) |
| `0x1001` Engine | `0x8001` | `0x4002` | Legacy scalar reverse state (0/1) |
| | `0x8002` | `0x4003` | ATH1 health |
| | `0x8003` | `0x4008` | Scalar engine mode (authoritative) |
| | `0x8004` | `0x4008` | Scalar actual Parking state (0/1) |
| | `0x8005` | `0x400b` | ATV1 atomic mode / signed velocity / standstill / emergency / position / parking origin FIELD |
| `0x1003` Sensors | `0x8001` | `0x4005` | CAM1 camera frame |
| | `0x8002` | `0x4006` | ULT1 ultrasonic distances |
| | `0x8003` | `0x4007` | CST1 camera state |
| | `0x8004` | `0x4009` | ATH1 health |
| | `0x8005` | `0x400c` | PAR1 rear clearance, independent of camera activation |
| `0x1004` Controller | `0x8010` | `0x4010` | ATS1 full status snapshot, nominally 1 Hz |
| | `0x8011` | `0x4011` | PAS1 parking assist state, nominally 5 Hz |

**PAR1 rear clearance (20 bytes):** big-endian magic `0x50415231` (offset 0),
nonzero source ATV1 sequence (4), signed 64-bit sampled position in mm (8),
signed 32-bit clearance in mm (16). Negative clearance represents penetration;
range saturates at ±100 m. Sensors publishes only on new, fresh Engine motion.
Controller requires an exact recent ATV1 sequence/position match, no more than
600 ms old, and compensates intervening displacement in the same scene.
A duplicate sample cannot extend validity. The range is independent of CAM1/ULT1.

**PAS1 parking assist state (12 bytes):** big-endian magic `0x50415331` (0),
nonzero increasing report sequence (4), state (8): 0 Inactive, 1 Approach,
2 Limiting, 3 Blocked, 4 Clearing, 5 Fault. Controller publishes it every
200 ms and on state change. Client expires it after 1 s. Neither report nor
camera presentation can authorize motion. See [Parking assistant](PARKING-ASSISTANT.md).

Engine modes: `0` Slow, `1` Reverse, `2` Fast, `3` Parking, `4` Halt.
Reverse state and the mode field remain distinct active interfaces; neither
is a wire-version selector. Radio metadata uses byte strings without a
length prefix or terminating NUL. The demo RAM failure marker is
`__RADIO_DEMO_RAM_FAILURE__` in the station field. Health messages have their
own eventgroups and nominal 1 Hz heartbeats; camera frames and ultrasound
use independent streams, see [README.md](README.md).

### 2.3 Native resource helper sockets

The same ATC1 and ATR1 codecs are used by Controller to its Root helper, and
by the QM SOME/IP proxy to its partition-local helper. ATP1 is additionally
used for Root-native profile storage. The sockets use `AF_UNIX`
`SOCK_SEQPACKET`: one application packet per request/reply, without an
additional length prefix. The systemd socket units own the listeners:

| Scope | Socket | Allowed operations |
| --- | --- | --- |
| Root | `/run/ipc/auto-apps-controller/host.sock` | Root resource ATC1 / ATR1; profile ATP1 |
| QM | `/run/auto-apps-qm-agent/qm.sock` | QM-local Multimedia resource ATC1 / ATR1 |

Resource commands are limited to fixed units and knobs; the native helpers
never accept arbitrary shell text, paths or systemd unit names. See
`controller-host-ipc.hpp`, `controller-host-agent.cpp`,
`controller-qm-agent.cpp` and `controller-agent-scope.hpp`.

## 3. Message types at a glance

| Identifier | Magic (hex) | Payload size (bytes) | Purpose |
| --- | --- | ---: | --- |
| ATC1 | `41544331` | 24 | Tuning command and reply |
| ATS1 | `41545331` | 984 | Controller status snapshot |
| ATR1 | `41545231` | 12 / 40 | Resource query / reply |
| ATP1 | `41545031` | 24 + name + data | Profile request / reply |
| ATH1 | `41544831` | 164 | Health telemetry for every workload service |
| ATD1 | `41544431` | 24 | Drive intent or authorized command and reply |
| ATV1 | `41545631` | 36 | Applied mode, speed, flags and positions |
| PAR1 | `50415231` | 20 | Rear clearance and matching pose |
| PAS1 | `50415331` | 12 | Parking assistance |
| AMQ1 | `414d5131` | 28 + 12 per reference + label | Measurement request |
| AMR1 | `414d5231` | 20 + 1288 per record + labels | Measurement reply |
| SLQ1 | `534c5131` | 15 + ID + 9 per cell | Slide or catalog request |
| SLE1 | `534c4531` | 13 | Slide error |
| VCT1 | `56435431` | 19 + name | Video catalog/control request |
| VLS1 | `564c5331` | 19 + entries | Video catalog reply |
| VST1 | `56535431` | 17 | Playback status reply |
| VFR1 | `56465231` | 29 + 6 × width × height | Video frame |
| CAM1 | `43414d31` | 16 + 2 × width × height | Camera frame |
| CST1 | `43535431` | 13 | Camera state |
| ULT1 | `554c5431` | 21 | Ultrasonic readings |

## 4. ATC1 — tuning commands and replies

`controller::Command` is six `u32` words. The tag is the same for requests
and replies; their roles are determined by the method, direction and status.

| Offset | Field | Meaning |
| ---: | --- | --- |
| 0 | magic | ATC1 |
| 4 | serial | Correlates request/reply and status confirmation |
| 8 | target | Resource node or Controller (table below) |
| 12 | knob | Parameter ID (table below) |
| 16 | value | Parameter value, in the units below |
| 20 | status | Command status (table below) |

There is no version word. Targets: `0` QM, `1` Engine, `2` Multimedia,
`3` Sensors, `4` Controller. Only `Controller/AutoLoad` may use target 4;
it is handled locally and never forwarded to an agent.

| Knob ID | Parameter | Values and bounds (`controller::valid`) |
| ---: | --- | --- |
| 1 | MemoryMax | QM: 20–40%; services: 0 (unlimited) or 64–4096 MiB |
| 2 | CpuWeight | 0 = idle; 1–10000; QM maximum 100 |
| 3 | Affinity | CPU mask bits 0–31; 0 = inherited; checked against parent cpuset |
| 4 | DemoCpu | 0–2000 ms; Sensors 0–300; Engine/Multimedia also bounded by configured period |
| 5 | DemoRam | 0–1024 MiB |
| 6 | DemoMutex | 0 FREE, 1 HELD |
| 7 | RtPriority | 0–5, further restricted by service policy |
| 8 | AutoLoad | 0 OFF, 1 ON (Controller only) |
| 9 | SharedMutex | 0 OFF, 1 BLOCKING, 2 TIMED (Engine/Multimedia only) |

QM exposes only the first three knobs; Sensors does not expose SharedMutex.
Real-time scheduling changes require additional permission. A read-back may
use a special value such as `0xffffffff` (unavailable) or `0xfffffffe`
(default CPUWeight); SET bounds are therefore checked by the handler rather
than applying SET rules to every decoded reply.

| Status | Meaning |
| ---: | --- |
| 0 | Ok (applied/confirmed) |
| 1 | Invalid |
| 2 | Unavailable |
| 3 | Denied |
| 4 | Failed |
| 5 | Pending (SET request / queued operation) |
| 6 | Unsupported |
| 7 | Unknown (GET request / unobserved status) |
| 8 | Timeout |

The decoder checks size, magic, target, knob, the Controller/AutoLoad pairing
and status range. The Controller further checks client identity, tuning gate,
serial and bounds for UI SET requests. GETs on lower-level resource/workload
interfaces use Unknown; SETs use Pending. A Pending response is not proof of
application. The final confirmation may arrive in the ATS1 last-command field;
clients match serial, target and knob, and compare the reported value. A
subsequent read-back is needed after a timeout or disconnect.

## 5. ATS1 — Controller status

A complete snapshot contains four identical 228-byte node records, an embedded
24-byte ATC1 command and ten policy/control words. All fields are `u32`, except
that the embedded ATC1 is the six-word layout defined above. Nodes are in order
QM, Engine, Multimedia, Sensors; Controller is not an extra node.

| Absolute offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | magic ATS1 |
| 4 | 4 | sequence |
| 8 | 228 | QM node |
| 236 | 228 | Engine node |
| 464 | 228 | Multimedia node |
| 692 | 228 | Sensors node |
| 920 | 24 | last command (ATC1) |
| 944 | 4 | automatic (successful reduction count) |
| 948 | 4 | tuning_enabled (0/1) |
| 952 | 4 | auto_restores (successful restore count) |
| 956 | 4 | auto_baseline (Multimedia CPU ms) |
| 960 | 4 | auto_current (Multimedia CPU ms) |
| 964 | 4 | auto_pending (0 none, 1 reduce, 2 restore) |
| 968 | 4 | auto_last_reason (see below) |
| 972 | 4 | auto_last_from (CPU ms) |
| 976 | 4 | auto_last_to (CPU ms) |
| 980 | 4 | auto_enabled (0/1) |

`auto_last_reason` values: 0 None, 1 CpuOverrun, 2 StableHealth, 3
ManualOverride, 4 Timeout, 5 Rejected. Unknown CPU budgets are `0xffffffff`.

### Node record (offsets relative to node start)

| Offset | Size | Field |
| ---: | ---: | --- |
| 0 | 4 | available (0/1) |
| 4 | 4 | health (0 unknown, 1 normal, 2 degraded, 3 failed, 4 stale) |
| 8 | 4 | age_ms (`0xffffffff` if unavailable) |
| 12 | 32 | eight resource values |
| 44 | 32 | eight resource statuses (ATC1 status codes) |
| 76 | 4 | parent_mask (effective parent CPU mask) |
| 80 | 104 | CPU diagnostic record (26 words) |
| 184 | 44 | shared-mutex diagnostic record (11 words, section 8) |

Both arrays use the order MemoryMax, CpuWeight, Affinity, DemoCpu, DemoRam,
DemoMutex, RtPriority, SharedMutex (knob IDs 1–7 and 9). Unsupported or
unobserved slots remain unknown rather than being omitted.

### CPU diagnostic record

Consecutive `u32` words, in this order; the byte offset is 4 × word index.

| Word(s) | Field(s) in wire order | Meaning |
| --- | --- | --- |
| 0–3 | cpu_level, ram_level, window_valid, active | health levels 0–3 and flags 0/1 |
| 4–7 | window_ms, period_ms, deadline_ms, samples | observation window and job timing |
| 8–12 | share, off_ms, max_off_ms, runqueue_ms, max_runqueue_ms | share in hundredths of percent; timing in ms |
| 13–15 | work_misses, work_total, max_work_overrun_ms | window count, cumulative count, peak ms |
| 16–18 | cycle_misses, cycle_total, max_cycle_overrun_ms | window count, cumulative count, peak ms |
| 19–22 | skipped, skipped_total, phase_late_ms, steal | release counts, ms, guest steal in hundredths of percent |
| 23–25 | rate_tenths, coverage_ms, max_release_late_ms | work misses/min × 10, observation coverage and release latency |

Unknown optional numeric measurements use `0xffffffff`. A valid CPU window
requires a nonzero deadline and period, with deadline ≤ period. CPU/RAM
health can be available even without a valid synthetic CPU window. Sensors
and the QM resource node do not provide such windows. Consumers also check
node availability and freshness. A fixed record does not imply valid data.

## 6. ATR1 — batched resource observation

The 12-byte query contains three `u32` words: magic (offset 0), serial (4),
target (8; 0–3 only). The 40-byte reply repeats the query followed by three
values (offsets 12, 16, 20: MemoryMax, CpuWeight, Affinity), their respective
ATC1 statuses (24, 28, 32) and effective parent CPU mask (36). No write
operation or user-supplied path can be expressed by this packet. The sender
checks echoed serial and target before accepting a reply.

## 7. ATP1 — profile management

Six `u32` words followed by length-delimited byte strings:

| Offset | Field |
| ---: | --- |
| 0 | magic ATP1 |
| 4 | serial (nonzero) |
| 8 | operation: 1 List, 2 Load, 3 Save |
| 12 | ATC1 status |
| 16 | name length (n ≤ 48) |
| 20 | data length (d ≤ 4096) |
| 24 | n bytes of name |
| 24 + n | d bytes of data |

Total size must be exactly `24 + n + d` and below 8192 bytes. List uses an
empty name; Load/Save require an allowed name (ASCII alphanumeric first,
then alphanumerics, `_` or `-`; `qm-partition` reserved). There are no NUL
terminators or paths. Requests use Pending. List and Load have empty request
data. List returns newline-separated names; Load returns canonical numeric
profile text; Save carries profile text in the request and confirms success
in its reply. The native Root helper validates and stores profiles in its
fixed directory; it never executes the text. See [CONFIGURATION.md](CONFIGURATION.md)
for the separate persistent schema, migration rules and storage semantics.

## 8. ATH1 — health telemetry and shared-mutex metrics

`demo_health::Message` has a single 164-byte representation. All three
workload providers send the entire record. Sensor health sets the basic
CPU/RAM flags as appropriate, but not the CPU-window or shared-mutex validity
fields. Engine and Multimedia use those fields when measured. The format does
not change when a worker is disabled or a measurement is unavailable.

| Offset | Type | Field |
| ---: | --- | --- |
| 0 | u32 | magic ATH1 |
| 4 | u8 | CPU health level: 0 unknown, 1 normal, 2 degraded, 3 failed |
| 5 | u8 | RAM health level (same codes) |
| 6 | u8 | flags: bit 0 CPU metrics valid, bit 1 RAM metrics valid, bit 2 CPU active, bit 3 CPU window valid |
| 7 | u8 | reserved (must be zero) |
| 8 | u32 | health sequence |
| 12 | u32 | cpu_share_centi_percent |
| 16 | u32 | cpu_wall_ms |
| 20 | u32 | cpu_off_ms |
| 24 | u32 | cpu_overrun_ms |
| 28 | u32 | cpu_deadline_misses (source lifetime) |
| 32 | u64 | ram_requested_bytes |
| 40 | u64 | ram_allocated_bytes |
| 48 | u32 | ram_allocation_failures (source lifetime) |
| 52 | 17 × u32 | CPU window (below) |
| 120 | 11 × u32 | shared-mutex metrics (below) |

Bits 4–7 are reserved and must be zero; CPU active requires a valid window.
Consumers must honor validity before interpreting measurements. The basic
health and CPU/RAM measurements do not require a synthetic CPU window.
CPU-window fields have the following fixed order, with all times in ms unless
specified:

| Word(s) | Field(s) |
| --- | --- |
| 0–2 | window_sequence, window_ms, cpu_samples |
| 3–4 | cpu_period_ms, cycle_deadline_ms |
| 5–9 | work_misses, cycle_misses, skipped_releases, cycle_misses_total, skipped_total |
| 10–11 | max_work_off_ms, max_cycle_overrun_ms |
| 12–16 | runqueue_ms, max_runqueue_ms, phase_late_ms, guest_steal_centi_percent, max_release_late_ms |

A valid CPU window requires nonzero period/deadline, deadline ≤ period and
work/cycle misses ≤ completed samples. Optional unavailable scheduler metrics
use `0xffffffff`. Repeated `window_sequence` values may represent the same
window; a new health sequence alone does not establish a new observation.
The regulator acts only on appropriate fresh, valid CPU windows, not basic
health or mutex wait time alone.

### Shared-mutex diagnostic record (ATH1 and ATS1)

Both formats use the same eleven `u32` fields (`demo_mutex::Metrics` in
`demo-mutex-metrics.hpp`). Offsets are relative to the record start.

| Offset | Field | Meaning |
| ---: | --- | --- |
| 0 | valid | 0 unmeasured, 1 valid |
| 4 | available | 0 unavailable, 1 mapped/available |
| 8 | activity | 0 idle, 1 waiting, 2 held |
| 12 | wait_ms | latest/current wait time |
| 16 | max_wait_ms | source-lifetime maximum wait |
| 20 | hold_ms | latest/current hold time |
| 24 | max_hold_ms | source-lifetime maximum hold |
| 28 | contentions | contention events |
| 32 | timeouts | timed acquisition failures |
| 36 | recoveries | owner-death recoveries |
| 40 | errors | lock errors |

All durations are monotonic wall-clock milliseconds. The counters and maxima
are source-lifetime observations; a valid flag of zero is not a measured zero.
See [SHARED-MUTEX.md](SHARED-MUTEX.md) for interpretation and limitations.

## 9. Sensor messages

The three existing type identifiers are stable. Epoch and sequence distinguish
stream sessions and sample order; neither is a protocol version.

### CAM1 — camera frame

| Offset | Type | Field |
| ---: | --- | --- |
| 0 | u32 | magic CAM1 |
| 4 | u16 | width (100–240) |
| 6 | u16 | height (30–80) |
| 8 | u32 | epoch |
| 12 | u32 | sequence |
| 16 | 2 × width × height bytes | row-major glyph/color pairs |

Each glyph must be printable ASCII (32–126); the color byte contains ANSI
foreground in the low nibble, background in the high nibble. No terminal
escape sequences are transmitted. The decoder verifies the exact frame size
and dimensions before allocating the cell array.

### CST1 — camera status

13 bytes: magic at 0 (`u32`), state at 4 (`u8`: 0 inactive, 1 active,
2 fault), epoch at 5 (`u32`), sequence at 9 (`u32`). Unknown (255) is an
internal state, not a transmitted value.

### ULT1 — ultrasonic data

21 bytes: magic at 0 (`u32`), epoch at 4 (`u32`), sequence at 8 (`u32`),
validity mask at 12 (`u8`, only bits 0–3), four `u16` distances in mm at
13, 15, 17, 19 (rear sensors, left to right). Zero denotes no valid distance;
consumers honor the mask. No native alignment bytes are present.

## 10. Verification and changes

The controller and health codec tests check exact sizes, identifiers and
byte order, round trips, missing measurements, malformed flags/enums and
rejection of obsolete layouts. Native IPC and socket activation tests use
ATC1/ATR1 over real local sockets. CPU, sensor and shared-mutex tests exercise
the common ATH1 representation; the target CI probe uses ATS1 and the same
codec as the UI. See [TEKTON.md](TEKTON.md) for target checks.

When modifying a layout, update the corresponding codec, all call sites,
wire-layout tests and this document together; refresh affected UML source
and SVG files. Do not preserve old field offsets merely for compatibility
or add legacy decoder branches. Do preserve value validation and meaningful
unavailable states. Persistent schema migrations are intentionally outside
this wire-format policy.

## Video catalog, playback control and frame stream

The server is `0x1000`, instance 1. Only the Multimedia UI identity `0x1002`
can invoke method `0x0007`. Method `0x0006` is now exclusively the separate
rear-camera presentation lease. VCT1, VLS1, VST1 and VFR1 identify types, not
layout versions. Video events (`0x8006`, group `0x400a`) are reliable ET_EVENT
messages, not cached fields. All multibyte values use network byte order.

### VCT1 request (19 + name bytes)

| Offset | Type | Field |
| ---: | --- | --- |
| 0 | 4 bytes | `VCT1` |
| 4 | u64 | Nonzero session token (monotonically increasing steady-clock value on this host) |
| 12 | u32 | Request serial, incremented for each control request |
| 16 | u8 | List=0, Start=1, Run=2, Pause=3, Stop=4 |
| 17 | u16 | Name length (0 except Start: 1–255) |
| 19 | bytes | Selected catalog basename, not NUL terminated |

Names may not be `.` or `..`, contain control bytes, `/` or `\`. The service
resolves a Start by exact name against a fresh server-side library scan;
client paths are never used. List returns VLS1, other actions return VST1.
Start opens a new session; repeated Start with its same token cannot restart a
stopped or expired session. Run resumes or renews an active session; Pause
freezes its logical media clock and renews the lease; Stop ends the session.
Duplicate/older serials cannot overwrite newer accepted control state. A newer
session supersedes the old one; leases expire after three seconds. UI renewals
are nominally 1 Hz. The service supports a single stream, not multi-client
playback. The session token correlates messages; it is not authentication.

### VLS1 catalog reply (19 + entries bytes)

| Offset | Type | Field |
| ---: | --- | --- |
| 0 | 4 bytes | `VLS1` |
| 4 | u64 | Request session |
| 12 | u32 | Request serial |
| 16 | u8 | Result (0 failure, 1 success) |
| 17 | u16 | Entry count, at most 512, zero on failure |
| 19 | variable | Repeated entry: u8 directory flag (0/1), u16 name length, name bytes |

Catalog payloads are bounded to 128 KiB and contain no filesystem paths.

### VST1 control reply (17 bytes)

| Offset | Type | Field |
| ---: | --- | --- |
| 0 | 4 bytes | `VST1` |
| 4 | u64 | Request session |
| 12 | u32 | Request serial |
| 16 | u8 | Idle=0, Loading=1, Playing=2, Paused=3, Error=4 |

Start returns Loading while the worker is preparing media. Subsequent control
replies expose load failure or the current playback state. Idle also indicates
an expired, superseded or unknown session. Detailed decode errors are logged
by the service. Run/Pause do not reopen an expired stream.

### VFR1 frame event (29 + 6 × width × height bytes)

| Offset | Type | Field |
| ---: | --- | --- |
| 0 | 4 bytes | `VFR1` |
| 4 | u64 | Playback session |
| 12 | u32 | Media clock sequence (starts at 0, advances across dropped frames and loops) |
| 16 | u16 | Frame width |
| 18 | u16 | Frame height |
| 20 | u16 | Maximum width of selected animation |
| 22 | u16 | Maximum height of selected animation |
| 24 | u8 | Nominal frames per second (1–60) |
| 25 | u32 | Accepted control serial when this frame was produced |
| 29 | repeated 6 bytes | u32 Unicode code point, u8 foreground colour, u8 background colour |

Dimensions are nonzero and bounded to 4096; each frame has at most 131072
cells. Current dimensions cannot exceed animation maxima. Glyph 0 marks a
fullwidth continuation; other glyphs are Unicode scalars excluding C0/C1
control characters. ANSI colour IDs 0–15 are in libcaca/DOS order, 16 denotes
default and 17 transparent (rendered as default). No terminal escape sequences
or libcaca private canvas structures are sent. A 100×30 frame uses 18,029
payload bytes (about 180 kB/s at 10 FPS, excluding transport overhead).
Decoders enforce exact lengths, enum/colour/glyph bounds and geometry before
allocating a frame. The UI filters sessions, duplicate/out-of-order sequences
and control serials preceding its last local transition. It keeps only the
latest frame and shows stale-stream state rather than treating an old image
as live. A producer stall skips elapsed media-clock steps rather than queuing
old frames. See [ANIMATIONS.md](ANIMATIONS.md) for timing and pause behavior.

## Measurement and slide methods

See [MEASUREMENTS-SLIDES.md](MEASUREMENTS-SLIDES.md) for wire layouts, bounds,
correlation, permissions, validity and runtime JSON format.

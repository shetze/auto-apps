# Simulated rear parking assistant

This is an illustrative one-dimensional vehicle/obstacle simulation, **not**
a real driver assistance system, a qualified safety function or a timing proof.
It works independently of the resource-tuning PIN, automatic load mitigation,
QM camera presentation, and client-side fault injection.

```mermaid
flowchart TD
  UI[QM multimedia-client: requests and display] -->|ATD1 intent, no speed ceiling| CG[Root Controller: Guardian and Parking Assistant]
  CG -->|ATD1 authorized mode and reverse ceiling| E[Root Engine: longitudinal motion and local lease]
  E -->|ATV1 position, scene origin, signed speed| S[Root Sensors: fixed rear obstacle]
  E -->|ATV1| CG
  E -->|ATV1| UI
  S -->|PAR1 independent matched rear range| CG
  S -->|CAM1, ULT1, CST1| UI
  CG -->|PAS1 assist status| UI
```

All communication still uses the shared QM routing manager. The actuator
accepts only the configured Controller sender and rejects reverse commands
without a nonzero speed ceiling. Configured SOME/IP client IDs are consistency
checks, not cryptographic authorization or proof of isolation.

## Virtual scene and camera

The Engine integrates signed velocity and position using elapsed monotonic time.
Each virtual parking scene has an origin and a stationary obstacle **6 m behind
that origin**. Its front faces the rear camera; the ASCII scene draws a front
windscreen, headlights, radiator grille and front registration plate. Size
and proximity guides use the same clearance as the ultrasound measurements.
At a stop, the image contents are stationary (only heartbeat sequences change).
The four ultrasound values are in mm; the rendered labels convert mm to cm.
The independent control range is signed, including penetration, and saturates
at ±100 m. The two middle simulated echoes equal the longitudinal clearance;
the outer sensors have a 100 mm offset. This is not a geometrical sensor model.

After forward motion and confirmed PARK at least 5 m forward of the previous
scene origin, Engine records a new parking origin. Sensors derives the new
stationary obstacle from that marker. This deliberately models the next parking
space, so multiple presentation cycles show a fresh obstacle. No obstacle moves
or respawns during approach, HALT, or clearing. Restarting Sensors alone does
not move the obstacle; restarting Engine resets the whole simulated world.

Camera activation follows actual Reverse selection/motion, remains active at
standstill and throughout forward departure, and clears only with positive
velocity and at least 5 m clearance. The radio-only view is not forced open;
monitor and video views retain the existing automatic camera overlay.
Press `M` before selecting Reverse to see the approach even with radio
playback off. The protective stop uses PAR1 independently of this view. Loss of
fresh Engine feedback invalidates the camera epoch; the client never presents
expired frames as live images.

## Controller policy and limits

| Parameter | Default |
| --- | ---: |
| Initial rear clearance | 6000 mm |
| Maximum reverse speed | 2778 mm/s (~10 km/h) |
| Assumed service brake contribution | 2.5 m/s² |
| Conservative reaction budget | 1.2 s |
| Minimum reserved clearance | 400 mm |
| Creep ceiling at clearance ≤ 1000 mm | 2 km/h |
| Protective stop trigger | 650 mm |
| Reverse inhibit release | ≥ 1500 mm, actual forward movement |
| Camera exit | ≥ 5000 mm, actual forward movement |
| Rear range validity | 600 ms |
| Reverse renewal / Engine lease | 150 / 600 ms |

For clearance `d` (m), the allowed reverse speed solves
`v*t + v*v/(2*a) <= max(0, d - 0.4)` with `t=1.2 s` and `a=2.5 m/s²`:
`v_max = sqrt((a*t)^2 + 2*a*max(0,d-0.4)) - a*t`.
The result is limited to 10 km/h (2 km/h inside 1 m), rounded down in
50 mm/s increments except at the full-speed limit. The budget comprises a
600 ms matched-observation age and a 600 ms reverse lease; additional actual
IPC/scheduling delay is not guaranteed bounded. A separate imminent-clearance
check requests emergency braking if estimated service-brake stopping distance
with short command latency already exceeds the remaining reserve.

Controller uses PAR1 from Sensors even with camera off, cross-checks each
sample with a recent ATV1 sequence and position, and compensates subsequent
observed displacement in the same scene. Ahead-of-motion arrivals are buffered;
old, unmatched or duplicate samples do not renew validity. It will not admit
Reverse without a valid range. Loss of range while reversing requests emergency
braking and cancels intent. The Engine's short reverse lease provides an
independent fallback if the Controller or shared routing disappears.

| State / status bar | Behavior |
| --- | --- |
| Inactive (no PA field) | Fresh rear range; no active parking manoeuvre |
| `PA:ON` | Reverse available, normal approach, or held camera |
| `PA:LIM` | Controller commands reduced reverse ceiling |
| `PA:STOP` | HALT with latched reverse inhibit (also while braking to stop) |
| `PA:CLR` | Forward departure after reverse inhibit is released |
| `PA:ERR` | Assist telemetry unavailable or stale; no new Reverse |

The Guardian keeps the admitted Reverse lease while the protective HALT is
latched, so ordinary renewals cannot restart movement. New Reverse requests
are denied; even an intervening HALT or PARK does not clear the latch. SLOW is
admitted from confirmed HALT/standstill. Release requires actual forward
movement and fresh clearance of at least 1.5 m. A Controller process restart
loses its in-memory latch but cannot admit reverse in the stop zone; Engine
watchdog brakes independently and the new Controller requires fresh PARK and
explicit intent. No authenticated replay protection or worst-case execution-time
analysis is provided by this demo.

The automatic journey (`C`) can end its initial reverse phase at a confirmed
assist HALT and continue with SLOW. The nominal 10 s reverse phase remains as
a fallback if the obstacle is farther away. Existing scripted RIGHT/RIGHT
pairs acknowledge the protective HALT with their first RIGHT and depart with
the second; manual RIGHT from protective HALT directly requests SLOW.

## Validation and isolated target experiment

1. Start the updated matching RPM/container build; use at least 100x32 terminal
   cells. Open radio (`radio`), open the monitor (`M`), start from PARK.
2. LEFT requests Reverse. Observe signed speed, `PA:LIM` and the growing car
   front. Wait for `HALT 0 km/h`, `PA:STOP`. The image and range remain fixed.
3. Press LEFT repeatedly. There must be no further movement. RIGHT requests
   SLOW. Verify the obstacle recedes; the camera exits after 5 m clearance.
4. Return to PARK after forward travel; repeat to see a new parking scene.
5. On an isolated demo target, exercise existing CPU/RAM faults and loss of
   Sensors/Controller/router, observing the Root journals independently:
   `journalctl -f -u engine.service -u controller.service -u sensors.service`.
   Do not assume the real timing of fault detection is guaranteed by this model.

`parking-assistant-test` runs real pure Controller, Engine, range and camera
logic together with 200 ms motion updates, 50 ms supervision, and configurable
range/command delays. It covers twelve combinations of delays, repeated
Reverse/HALT/forward/new parking, loss of range or controller at different
approach times, frame stability and front headlights, protocol checks and
sequence freshness. The harness is not a vSomeIP integration or scheduler test.
See [PROTOCOLS.md](PROTOCOLS.md) for ATD1 (24 bytes), ATV1 (36 bytes), PAR1 and
PAS1. All components must be rebuilt/deployed together; older payload lengths
are deliberately rejected. Existing CAM1, CST1 and ULT1 layouts are unchanged.

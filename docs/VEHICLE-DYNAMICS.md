# Functional drive Guardian and physical vehicle dynamics

The Auto Apps vehicle is a demo model, not an actual actuator controller or
qualified safety system. The application roles are deliberately separated:

```mermaid
flowchart TD
  subgraph QM
    UI[Multimedia client: journey and manual intent]
    MM[Multimedia service]
  end
  subgraph Root
    CG[Controller: Drive Guardian + Parking Assistant + Resource Guard]
    E[Engine: simulated traction and brake + local watchdog]
    S[Sensors]
  end
  UI -->|ATD1 intent / admission ACK| CG
  CG -->|ATD1 authorized mode and reverse ceiling / Engine ACK| E
  E -->|ATV1 motion 5 Hz| CG
  E -->|ATV1 motion 5 Hz| UI
  E -->|ATV1 speed and legacy mode| MM
  E -->|ATV1 pose and motion| S
  S -->|PAR1 rear clearance| CG
  CG -->|PAS1 assist state| UI
  S -->|CAM1 / ULT1 / CST1| UI
```

All logical SOME/IP paths still use the common QM routing infrastructure.
The Guardian is always active, not controlled by the resource tuning PIN,
resource auto-adjustment or saved profiles. Engine accepts only Controller's
configured sender identity. This is a demo identity check, not an authenticated
safety channel; the existing deployment does not establish a non-bypassable
security boundary against malicious QM processes. There is no E2E safety
protocol, bounded timing proof or cryptographic sender/replay protection.

## Startup and departure

Engine initializes its vehicle model in PARK at 0 km/h, with no active
lease. Its synthetic CPU worker still runs. Starting the QM container,
opening `radio` or switching on playback leaves the vehicle stationary.
The UI can request movement through a manual key, an automatic journey or
a script. In the bundled presentation, the first departure is `DRIVE:SLOW`
at 73 s. The supervised driving-only client has its own explicit SLOW cue.

![Drive intent, admission and loss of renewals](diagrams/11-drive-supervision.svg)

[Edit the supervision diagram in draw.io](diagrams/11-drive-supervision.drawio)

## Physical model

`vehicle-dynamics.hpp` implements signed longitudinal velocity and position on a flat road.
The model integrates force/mass using monotonic elapsed time, with substeps of
at most 20 ms. Traction accelerates toward the selected target, braking acts
against the actual velocity when reducing speed, and rolling and quadratic
air resistance oppose motion. At the target, traction compensates resistance.
Braking clamps to its target without overshoot or reversing direction.
Emergency braking reaches zero before PARK; the emergency latch remains until
a regular Park command at standstill. An opposite-direction command during
motion is locally rejected even if the Guardian has made a mistake.

| Mode | Target (km/h) | Meaning |
| --- | ---: | --- |
| PARK | 0 | Hold at exact simulated standstill |
| REV | up to -10 | Reverse motion, speed ceiling from Controller |
| HALT | 0 | Service braking; no change of direction before stop |
| SLOW | 20 | Forward traction or service braking to 20 |
| FAST | 50 | Forward traction to 50 |

| Parameter (`VehicleConfig`) | Default |
| --- | ---: |
| Mass | 1500 kg |
| Traction force / mass | 1.5 m/s² |
| Service brake force / mass | 2.5 m/s² |
| Emergency brake force / mass | 5.0 m/s² |
| Rolling coefficient | 0.015 |
| Air drag coefficient | 0.4 N/(m/s)² |
| Nominal control interval | 20 ms |
| Motion telemetry | 200 ms |

These rates are actuator contributions; passive resistance reduces net
acceleration and increases net deceleration. The parameters are compile-time
demo defaults in the pure model, not new runtime tuning or profile values.
The old half/full CPU budget by applied mode, RAM worker and deliberate
mutex interference remain independent of vehicle dynamics. The Engine logs
motion every second, plus elapsed simulation intervals exceeding 100 ms.
After a delayed wake, time up to an expired lease is integrated under the
old command and time after expiry under emergency braking. This models
elapsed simulated motion; it cannot guarantee timely physical execution on
an overloaded scheduler or while the synthetic mutex holds the control lock.

## Guardian transitions

The Controller tracks the current desired mode, the accepted client lease,
and fresh Engine motion. It emits independent authorized commands in a
nominal 50 ms supervision loop, separate from the 1 Hz resource status loop.
The Engine's response confirms command handling; ATV1 confirms actual mode,
velocity and standstill. A Controller admission ACK is never a speed update.

| Request / observation | Guardian behavior |
| --- | --- |
| PARK → REV / SLOW | Start only after confirmed standstill and fresh feedback; Reverse also requires fresh range |
| SLOW ↔ FAST | Allow adjacent forward modes |
| FAST/SLOW → REV, REV → FAST, PARK → FAST | Reject illegal jump |
| REV → SLOW | Authorize HALT, wait for exact standstill, then SLOW |
| HALT → REV / SLOW while moving | Continue HALT until confirmed zero |
| Rear obstacle approaches minimum clearance | Gradually limit Reverse; HALT and latch reverse inhibit; release only with forward clearance |
| Moving → PARK | Service brake through HALT, then PARK |
| Emergency Park | Emergency brake, then PARK; supersede outstanding motion |
| Client renewal missing / stale Engine feedback / Engine ACK failure | Cancel intent and request emergency braking |
| Controller or routing unavailable | Engine lease expires independently; brake to PARK |
| Reconnect / restart | Cancel old intent; new explicit departure only after fresh confirmed PARK |

The Guardian requires two increasing fresh ATV1 samples after connection/gap.
Its 3 s client intent watchdog is renewed by the UI at 1 Hz. Engine commands
are refreshed at 500 ms while non-Park, except Reverse at 150 ms, with a 1 s ACK timeout. Engine motion
is stale after 1 s (600 ms for matched rear range). The independent Engine lease is 5 s, or 600 ms for Reverse; regular Park does
not require renewal. The watchdogs are measured from last valid receipt,
not the instant a process is killed. Actual execution can be delayed by
scheduling, IPC and the deliberate mutex experiments. All motion values and
mode confirmation come from Engine; the controller does not estimate speed.

## Client and target experiments

The ncurses status shows applied mode and signed km/h (`BRAKE` during emergency
braking, `-- km/h` for stale motion). The compact `CL:C`, `CL:M`, `CL:CM` flags
identify local injected CPU, RAM or both, and `!` marks load errors. Detailed
local metrics remain available. The rear camera stays active through Reverse, protective HALT and forward
departure until rear clearance reaches 5 m. See [Parking assistant](PARKING-ASSISTANT.md).
Both Multimedia processes use the magnitude of the signed ATV1 speed.
At 8,333 mm/s video is allowed. At 8,334 mm/s the 30 km/h threshold has
been crossed. Both values display as 30 km/h after rounding. FAST can
therefore show video during acceleration and SLOW can still show the warning
during braking. A stale sample retains the last speed decision.

On an isolated AutoSD target with effective QM limits, observe the Engine
and Controller journals on Root while driving with `radio`. From PARK, select
REV, then HALT and SLOW. Verify that speed reaches zero before changing sign.
Advance to FAST, then SLOW and HALT; speed should decay rather than jump.
Use Shift+S to brake urgently and verify PARK only after zero speed. Use `C`
for the automatic departure; a confirmed parking-assist stop ends the Reverse phase early and the UI waits for the mediated direction change.
Check the supplied demo runner's timeline with the new transition waits.

For loss-of-client behavior, increase Shift+Up CPU demand or Ctrl+Up RAM growth
as described in [CLIENT-LOAD.md](CLIENT-LOAD.md). Observe the drive lease,
not just the terminal disappearing. Use an independent Root console and do
not conduct intentional memory exhaustion on an unrestricted production host.
The actual OOM victim is not predetermined. If the router dies too, the
independent Engine lease must be the fallback. Inspect the logs:

```sh
journalctl -u controller.service -f
journalctl -u engine.service -f
```

`vehicle-drive-test` uses a deterministic closed-loop model for acceleration,
reverse mediation, service/emergency braking, watchdogs, feedback validation,
UI staleness and command supersession. `drive-runner-test` checks protocol and
existing keyboard/runner contracts. The target CI's read-only controller probe
additionally requires successive ATV1 Park/zero-speed samples. Destructive OOM
and runtime transition tests on AutoSD are separate from these unit tests.

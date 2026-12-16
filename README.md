![Mixed-Criticality Demo: ROOT and QM on a shared High Performance Compute Platform](docs/images/mixed-criticality-demo.png)

# Auto Apps multimedia demo — 0.9

Auto Apps demonstrates automotive SOME/IP applications, synthetic resource
interference and runtime resource controls on AutoSD 10 with qmc/Podman.
It is a demonstration, not a certified functional-safety platform.

## Documentation

- [Demo overview, usage and build](docs/README.md)
- [Driving controls and timed Demo Runner](docs/DEMO-RUNNER.md)
- [English live presentation (v4)](docs/presentation/presentation.md) and [scene timing](docs/presentation/scene-timing.md)
- [Controller drive Guardian and physical vehicle model](docs/VEHICLE-DYNAMICS.md)
- [Architecture and editable UML diagrams](docs/ARCHITECTURE.md)
- [Controller and resource diagnostics](docs/CONTROLLER.md)
- [Communication protocols and wire layouts](docs/PROTOCOLS.md)
- [Shared mutex interference experiment](docs/SHARED-MUTEX.md)
- [Uncontrolled client CPU and memory load](docs/CLIENT-LOAD.md)
- [Configuration and profiles](docs/CONFIGURATION.md)
- [Animation library](docs/ANIMATIONS.md)
- [SELinux packaging](docs/SELINUX-PACKAGING.md)
- [Tekton CI/CD and target validation](docs/TEKTON.md)

## Quick start on the deployed image

Run `radio` on Root. The interactive client runs in its own QM Quadlet.
The radio starts off. Press Escape to turn it on. Fast leaves volume unchanged.
Video pauses at 30 km/h and resumes below that speed. Use `?` for keyboard help, Right/Left to step
through the driving modes, `C` to start the automatic journey from Park,
`s` for a normal stop, or `S` (Shift+s) / `sss` for emergency Park and local
monitor counter reset. The status shows applied mode and actual signed km/h;
Controller validates direction changes and Engine brakes to real simulated
standstill. `CL:C` / `CL:M` / `CL:CM` identify injected client load. To enable the timed presentation, run
`radio --demo presentation.md` for the client portion of the English presentation.
For the full sequence including deliberate QM shutdown on an isolated test instance,
use `radio --presentation presentation.md --allow-qm-stop` after
`radio --presentation presentation.md --check`. The full presentation starts and
continues automatically (including both PIN challenges and Root actions).
After the parked handoff, tmux shows the live Root process tree alongside
QM inspection and termination of a disposable test process.
For [standalone Root tests](docs/DEMO-RUNNER.md#standalone-root-tests),
use `radio --presentation-host --inspect` to leave QM running or
`radio --presentation-host --fault --allow-qm-stop` to show the radio,
Engine journal and supervised shutdown together. The latter stops QM.
Restore it with `systemctl start qm.service` before repeating the test.

Edit the [presentation source](docs/presentation/presentation-source.md) and run
`python3 tools/generate-presentation.py` from the repository root.
Run `python3 tools/generate-presentation.py --check` to detect stale copies.
The [editing guide](docs/presentation/audio-chapters.md#editing-the-presentation)
explains chapters, stage directions and the seven-second pause for measurement A.
Use the [external slides](docs/presentation/external-slides.html) and [audio preparation guide](docs/presentation/audio-chapters.md). After preparing the clips, run
`python3 tools/auto-apps-presentation presentation.md --remote root@TARGET --audio-dir ./prepared-audio --allow-qm-stop`.
`D` starts a client-only `--demo`; `--demo-guided` or full `--guided` explicitly
enables manual gates. Any key during an automatic run cancels and requests Park;
Ctrl-C cancels the Root supervisor. See the [presentation instructions](docs/DEMO-RUNNER.md). Open the Controller with `O`, authenticate, then use
`T` to unlock tuning with a second authentication. `U` toggles automatic
Multimedia CPU adjustment; the factory default is OFF. `W` saves a profile,
`L` loads one; saving as `defaults` selects the next boot settings. The
factory Engine peak CPU budget is 80 ms per 100 ms period.

For a process-local interference experiment, `Shift+Up/Down` changes the
client CPU demand in 25%-of-one-CPU steps. `Ctrl+Up/Down` changes the
client RAM growth/release rate in 16 MiB/s steps. A positive RAM rate grows
without a total allocation ceiling and may trigger an actual OOM kill.
Use only on an isolated demo system with effective resource limits; see
[client load](docs/CLIENT-LOAD.md). These keys do not require or unlock tuning.

The [parking assistant](docs/PARKING-ASSISTANT.md) closes the loop between
simulated rear clearance and Controller-authorized reverse speed. It keeps
the rear camera visible through the protective stop and forward departure.

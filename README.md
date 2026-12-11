![Mixed-Criticality Demo: ROOT and QM on a shared High Performance Compute Platform](docs/images/mixed-criticality-demo.png)

# Auto Apps multimedia demo — 0.9

Auto Apps demonstrates automotive SOME/IP applications, synthetic resource
interference and runtime resource controls on AutoSD 10 with qmc/Podman.
It is a demonstration, not a certified functional-safety platform.

## Documentation

- [Demo overview, usage and build](docs/README.md)
- [Driving controls and timed Demo Runner](docs/DEMO-RUNNER.md)
- [Architecture and editable UML diagrams](docs/ARCHITECTURE.md)
- [Controller and resource diagnostics](docs/CONTROLLER.md)
- [Communication protocols and wire layouts](docs/PROTOCOLS.md)
- [Shared mutex interference experiment](docs/SHARED-MUTEX.md)
- [Configuration and profiles](docs/CONFIGURATION.md)
- [Animation library](docs/ANIMATIONS.md)
- [SELinux packaging](docs/SELINUX-PACKAGING.md)
- [Tekton CI/CD and target validation](docs/TEKTON.md)

## Quick start on the deployed image

Run `radio` on Root. Use `S` for the automatic journey, `0` Park, `1` Reverse,
`2` Slow, `3` Fast, `4` Halt; `F6` starts/pauses the timed presentation and
`F7` aborts and requests Park. Open the Controller with `C`, authenticate, then use
`T` to unlock tuning with a second authentication. `A` toggles automatic
Multimedia CPU adjustment; the factory default is OFF. `W` saves a profile,
`L` loads one; saving as `defaults` selects the next boot settings. The
factory Engine peak CPU budget is 80 ms per 100 ms period.

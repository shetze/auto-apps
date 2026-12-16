# Illustrations for the Auto Apps presentation

For the engineering walkthrough, see the editable [drive supervision](../VEHICLE-DYNAMICS.md#startup-and-departure)
and [measurement A](../PRESENTATION-AUDIO-TIMING.md) diagrams. These are
documentation figures and have no scripted slide cue.

All ten 16:9 SVGs are editable vector illustrations under `docs/images/`.
They describe the architecture or experiment design; none invents measured
CPU shares, timing results or certification evidence. The Multimedia service renders the terminal views from JSON in `slides/`
(not an external SVG viewer or compiled slide header).
Use the [external deck](external-slides.html) for the agenda, project architecture, summary, agent example, pipeline and invitation. The Root supervisor retains its terminal architecture and summary views. Regenerate the conceptual SVGs with
`python3 tools/create-presentation-slides.py`.

| Illustration | Moment | What it explains |
|---|---|---|
| [Architecture](../images/presentation-architecture.svg) | Introduction, Root / external | Root, QM and shared Linux/hardware resources |
| [Parking](../images/presentation-parking.svg) | Scene 3, before reversing | Request, range, Controller limit, local Engine execution |
| [Timing](../images/presentation-timing.svg) | Scene 5 | CPU work vs elapsed time, release and deadline metrics |
| [Guardian](../images/presentation-guardian.svg) | Scene 6 | Asymmetric control and independent fallback |
| [Resources](../images/presentation-resources.svg) | Scene 6 | Workload knobs vs real platform resource rules |
| [CPU experiments](../images/presentation-cpu.svg) | Scene 8 | Three controlled A/B/C configurations, without invented results |
| [Mutex](../images/presentation-mutex.svg) | Scene 12 | Shared lock despite isolated CPU cores |
| [Deployment](../images/presentation-deployment.svg) | Scene 15 | Root/QM containers, agents and shared IPC |
| [Fallback](../images/presentation-fallback.svg) | Scene 15 | QM loss, lease expiry and local braking |
| [Summary](../images/presentation-summary.svg) | Conclusion, Root / external | Function, platform and engineering evidence |

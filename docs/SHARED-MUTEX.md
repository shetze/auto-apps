# Shared mutex: demonstrating cross-partition temporal interference

This experiment extends [the demo architecture](ARCHITECTURE.md#42-cross-partition-synchronization-shared-mutex). It is deliberately **not** a production safety architecture or a claim that a process-shared lock is permitted in a safety-qualified RHIVOS deployment.

## Why a second mutex?

The existing local mutex (`main_mutex`) protects application state inside a
single process. Holding it during synthetic CPU work delays other threads of
that application. Engine and Multimedia have distinct local locks; no cgroup
configuration makes them the same lock.

The shared mutex is different: two independent processes cooperate on one
`pthread_mutex_t` stored in a common writable mapping. If Multimedia owns it,
Engine's synthetic periodic CPU job cannot start until it obtains ownership,
even if Engine and Multimedia have completely separate CPU affinities. CPU
and RAM resource isolation alone therefore cannot establish temporal freedom
from interference when the application design introduces such a dependency.

![Cross-partition lock deployment](diagrams/08-shared-mutex-deployment.svg)

[Editable draw.io source](diagrams/08-shared-mutex-deployment.drawio)

## Deployment and lifecycle

- Root `auto-apps-config.service` stages the numeric profile, runs
  `auto-apps-profile-config init-shared-mutex`, and restores SELinux contexts
  before Engine and outer QM start. This host helper alone creates the native
  lock in a temporary file and publishes the initialized inode atomically.
- `/run/auto-apps-shared/mutex` is a root-owned 0660 regular file in a 0755
  directory, backed by the host runtime filesystem. qmc binds the dedicated
  directory. Engine and the Multimedia server bind that file read/write. Both
  use `mmap(PROT_READ | PROT_WRITE, MAP_SHARED)` on the same inode. It is not
  enough to use identically named private `/dev/shm` files.
- `auto_apps_mutex_t` is the dedicated SELinux file type. Controller, Sensors,
  the multimedia client and the resource agents do not receive an explicit file mount. The outer
  QM environment sees the directory, and application access remains subject
  to actual DAC/SELinux policy. See [policy details](SELINUX-PACKAGING.md#shared-memory-lock).
- The file contains a magic/layout marker and one native robust,
  process-shared POSIX mutex, no vehicle state or messages. Deploy matching
  application images and native helpers. The native object is not compatible
  across arbitrary libc/architecture/ABI changes.
- Restarting a worker, QM, or the staging oneshot does not reset or replace
  the inode. System reboot recreates it. If the owner exits while holding
  it, the next owner uses `pthread_mutex_consistent()` after `EOWNERDEAD`.
  This is valid for this particular experiment because no application data
  need repairing. Never delete or recreate a live mapped mutex file to
  recover a lock. A corrupted/unrecoverable lock requires stopping all
  participants and a controlled reboot.

## Modes and timing

Both workers have independent persistent modes (`engine.shared_mutex`,
`multimedia.shared_mutex`):

| Mode | Value | Behavior |
| --- | ---: | --- |
| OFF | 0 | No shared lock acquisition; local mutex behavior unchanged. |
| BLOCKING | 1 | Wait without an application deadline, using short monotonic timed waits (20 ms nominal slices) to observe shutdown or a changed mode. |
| TIMED | 2 | A nominal 50 ms monotonic acquisition budget; on timeout the worker skips the release and records timeout/skipped-release counters. |

The fixed wait budget is a demo choice, not a configured safety deadline.
Thread scheduling can delay observation of a timeout or cancellation; even
TIMED does not prove a wall-clock bound on the entire job. A successful lock
acquisition does not limit how long its owner can hold it. An in-progress job
finishes normally; a pending wait observes mode changes on a retry or after
acquisition. `OFF` does not forcibly unlock a mutex owned by another thread.

The lock is held for the worker's synthetic thread-CPU-time budget (plus
associated wall-time delays). With Local mutex HELD, the worker takes its own
local mutex only after obtaining the shared lock; no worker waits for the
shared lock with its local mutex held. In this experiment actual Engine mode
transitions, parking control and SOME/IP callbacks do not directly acquire
the shared lock. They may still be affected by resource contention and the
separately enabled local mutex. The purpose is to model interference in a
periodic function without making control/tuning depend on the lock being free.

![Sequence showing contention and timeout](diagrams/09-shared-mutex-sequence.svg)

[Editable draw.io source](diagrams/09-shared-mutex-sequence.drawio)

## Operator procedure

Start `radio`; use `O` and authenticate, then `T` and authenticate again.
Keep automatic load adjustment OFF (`U` switches it if required), so the
Multimedia budget does not change during the comparison. Make sure both
shared-mutex settings are OFF, both local mutexes FREE, and Engine RT
priority is 0. Press Escape to start radio playback (or open an allowed moving-video view) so the
Multimedia CPU worker is active. Engine executes half its 80 ms peak budget
in Parking, full budget in Fast. Radio-only Multimedia executes half its peak.

On a two-vCPU target, in the Controller's resource view use the following
settings, confirm each with Enter, and wait for read-back. The masks require
that CPUs 0 and 1 are available in the respective parent cpusets.

| Setting | Engine | Multimedia | QM parent |
| --- | ---: | ---: | ---: |
| Allowed CPUs | `0x2` (CPU 1) | `0x1` (CPU 0) | `0x1` or `0x3` |
| Demo CPU ms (peak) | 80 | 100 (with 100 ms period) | — |
| Local mutex | FREE | FREE | — |
| Shared mutex, baseline | OFF | OFF | — |

Keep the vehicle mode and playback unchanged across measurements. Press `I`
for CPU diagnostics and again for shared-mutex diagnostics. Record the
baseline for several health windows. Then return to the resource view (`I`)
and set both shared-mutex modes to BLOCKING. Observe the shared-mutex wait,
contention and cycle diagnostics. With radio-only playback in Parking,
nominal requested lock-held work is 40 ms + 50 ms per common 100 ms period;
actual contention depends on release phase, scheduling and service startup.
For stronger contention, use active moving video (100 ms Multimedia work)
while the Engine is in Parking/Slow, or adjust workloads within their period
limits. One owner at a time serializes the two jobs even on distinct CPUs.
Do not expect a particular participant to win every acquisition.

Next set Engine to TIMED and keep Multimedia BLOCKING. If Multimedia owns
or repeatedly reacquires the lock long enough to exhaust Engine's wait
budget, Engine records timeouts and skipped releases. If no timeout occurs,
check the actual Multimedia workload and maximum hold times; the presence
of contention alone is not proof of a missed deadline. Set either participant
OFF and compare subsequent observations. This removes that participant's
shared-lock dependency, but not CPU/RAM contention or local locking.

To compare CPUWeight effects, hold other settings fixed and introduce actual
competition on the Multimedia CPU before reducing QM's weight. A reduced
owner CPU share can increase its wall-clock hold duration and hence Engine
wait. A weight setting does not cap a runnable process in the absence of
competition. Priority inversion is possible; this version does not implement
priority inheritance or a priority ceiling. Do not equate TIMED with an
FFI guarantee.

`W` and `L` save/load both modes together with other confirmed settings.
Only saving as `defaults` changes the next boot. Factory and migrated v1/v2
profiles keep both modes OFF. Restore both modes OFF and the factory resource
settings after experimentation if the coupling is not wanted at next boot.

## What the metrics mean

The second diagnostics page presents fresh provider metrics for Engine and
Multimedia only. `--` means unavailable or unmeasured, not zero. CPU/health
heartbeats are approximately 1 Hz, so short ownership transitions can occur
between samples. Durations are integer wall-clock milliseconds (sub-ms
waits may show zero). The latest/current values are not window totals.

| Metric | Definition |
| --- | --- |
| Mapping | Whether the service mapped the initialized shared inode at startup. |
| Worker state | IDLE, WAITING, HELD at observation time. |
| Wait ms / max wait ms | Latest completed or ongoing acquisition wait, including scheduler delay; maximum observed since service start. |
| Hold ms / max hold ms | Latest completed or ongoing hold, including off-CPU time while owning the lock; maximum since service start. |
| Contentions | Acquisitions that initially found the lock busy, counted once each. |
| Timeouts | TIMED acquisitions whose budget expired; distinct from cancellation. |
| Owner recoveries | Successful recovery after owner death. |
| Lock errors | Mapping/acquisition/recovery/unlock errors encountered by the worker. |

These provider-lifetime counters reset when the service restarts, not when
`R` resets the existing local monitor overrun counters. Counters saturate
rather than wrapping. A timed-out job is counted as a skipped release, not
a fabricated completed CPU sample. Cycle overrun and release lateness for
completed jobs include shared-lock waiting; CPU work-off and work-overrun
metrics exclude the acquisition interval. The automatic CPU regulator uses
work-only overrun evidence, not the shared mutex counters alone.

## Verification and diagnosis

On the target, with SELinux enforcing, inspect the boot unit and the actual
mount identity:

```sh
systemctl status auto-apps-config.service
ls -lZ /run/auto-apps-shared/mutex
stat -Lc '%d:%i' /run/auto-apps-shared/mutex
podman exec systemd-engine stat -Lc '%d:%i' /run/auto-apps-shared/mutex
qmc exec podman exec systemd-multimedia stat -Lc '%d:%i' /run/auto-apps-shared/mutex
journalctl -u engine.service -b --no-pager
qmc exec journalctl -u multimedia.service -b --no-pager
ausearch -m AVC -ts boot
```

All three `stat` results must identify the same backing inode. Mapping
failure is logged; an enabled boot profile fails application startup rather
than silently running a different experiment. OFF remains usable with no
mapping, but runtime enable is rejected with OFFLINE. Correct the mount or
SELinux issue and restart the affected service; it maps once at startup.
Do not weaken the policy or bypass the partition architecture.

`tests/demo-shared-mutex-test.cpp` exercises the real POSIX mechanism across
separately mapped Linux processes, including timeout, cancellable waiting,
owner death, inode stability and wire telemetry. The CI target checks mount
identity, live SELinux rules, telemetry and configured initial modes under
Enforcing without changing the boot configuration. The interactive A/B
experiment above is still required to characterize the deployed system;
unit tests are not evidence of target scheduling or a safety qualification.

The shared-mutex metrics are carried in the fixed `ATH1` health payload and
the `ATS1` Controller status snapshot. See [PROTOCOLS.md](PROTOCOLS.md) for
the field order, units and validity rules.

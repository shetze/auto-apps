# Demo configuration and tuning profiles

## Profile lifecycle

The Root OS owns `/etc/auto-apps`. In the repository, packaged profiles live
in `config/profiles/` (`defaults`, `bare-metal`, and future named profiles).
The SPEC enumerates every regular profile with a valid name, generates its
RPM file-list entry and installs it directly under `/etc/auto-apps/` (mode
0600, Root-owned, `%config(noreplace)`). No SPEC change is needed when a valid
profile is added. Invalid names, directories and symlinks are rejected. The
private deployed directory (0700) and runtime snapshot paths are unchanged;
existing administrator-modified profiles are preserved by RPM. Named profiles are
ordinary files in that directory, without a filename extension. The profile
format is `key=unsigned_decimal_integer`, not a shell script. All version-3 fields are
required; duplicate, missing, unknown or out-of-range keys are rejected.
Version-1 and version-2 profiles remain readable. For v1, `controller.auto_load_enabled`
is implicitly 0; for both v1 and v2, `engine.shared_mutex` and
`multimedia.shared_mutex` are implicitly 0 (OFF). All writes serialize version 3.
Blank lines and `#` comments are permitted. Demo configuration is file-based;
there are no environment-variable overrides for demo workloads, cgroups,
controller permissions, camera settings or the local client configuration.
SOME/IP, terminal and systemd activation environment variables retain their
framework-defined purposes.

At boot the native systemd generator reads the Root defaults and emits
unit-specific resource drop-ins. The Root staging service freezes the parsed
profile in `/run/auto-apps-config/defaults`, labelled `auto_apps_config_t`.
Root clients start after staging, independently of QM. The outer QM launcher
and application Quadlets mount only this snapshot read-only. The QM-local
generator sets the Multimedia server cgroup parameters using the same snapshot.
The `multimedia.*` profile entries target `multimedia.service`. The client
has its own `multimedia-client.service` unit and shares the QM parent limits.
Its interactive load settings disappear on exit.
Native helpers and application processes consume it for their local startup
settings. The packaged application RPM is also present in native QM and all
application containers; its local defaults are for standalone execution.
In the AIB deployment the shared snapshot takes precedence.

Saving a new profile named `defaults` updates the persistent file, not the
running boot snapshot. The next complete system boot applies the file. A
systemd daemon reload or individual service restart retains the boot snapshot
and any applicable runtime systemd overrides. The Root profile directory must
be writable for saving, and both CPUs 0 and 1 must be online for the factory
contention profile. Choose CPU masks supported by the target before boot.

## Interactive profiles

Run `radio` on Root. Open the hidden Controller shortcut `O`, authenticate
with the local demo PIN, then press `T` and confirm the same PIN to unlock
tuning. Both grants last for the client process. The `O` status indicator is
green after view authentication, yellow after tuning authentication, and red
(`O*`) for confirmed unsaved client changes. A successful save or complete
load clears the unsaved indicator; failed or incomplete operations do not.

- `U`: toggle automatic Multimedia CPU adjustment ON/OFF. This is a live
  parameter, not the server-wide tuning permission. It requires the authenticated
  tuning session, fresh status and no pending CPU SET. OFF stops new automatic
  actions without restoring the last budget; save the chosen setting with `W`.
- `W`: enter a name, then Enter to save/replace. Save uses confirmed current
  values for all 24 resource/workload knobs, the independent automatic-load
  switch, and the active boot-only settings. Stale or
  unknown values and a pending tuning operation prevent a save.
- `L`: browse valid profiles using Up/Down; Enter loads the selected profile.
  The full profile and its CPU-mask constraints are checked before issuing
  the first command. Live load uses one acknowledged SET at a time; it stops
  on denial, read-back mismatch, timeout or lost connectivity. It does not
  roll back already confirmed changes; an in-flight command may still finish.
  If a startup-only value differs, live load is rejected before any SET.
  Copy the file to `defaults` as Root and reboot to apply those settings.
- `R`: reset the local monitor overrun measurement for services with fresh
  telemetry. This is not a profile setting and does not clear source counters.
- `Esc`: cancel a dialog or stop further profile commands.

Names use 1–48 ASCII letters/digits, underscores and hyphens; the first
character is alphanumeric. `defaults` is reserved for boot and `qm-partition`
is an internal marker, not a profile name. Up to 64 valid profiles are listed.
The Root native resource helper checks ownership, permissions, file type and
schema, uses `openat`/no-follow access and atomically replaces files. No raw
paths, arbitrary file contents, password verifier or executable commands can
be supplied through the profile protocol. The existing demo client-ID and
local PIN controls are not cryptographic network authentication.

The automatic Multimedia CPU regulator defaults to OFF. `controller.tuning_enabled`
is a startup-only master permission; `controller.auto_load_enabled` is an
independent live setting. Regulation runs only if both are enabled. A saved
`defaults` with `controller.auto_load_enabled=1` opts in at the next boot (unless
tuning is disabled); unsaved changes and saved named profiles do not change the
boot snapshot. Save records the confirmed current Multimedia CPU budget,
including any automatic reduction. Loading sets the saved budget as its recovery
baseline. A profile stores settings, not live Engine state, health counters,
playback position, passwords or automatic-policy transient state.

### Upgrade from older releases

RPM deliberately preserves locally modified `/etc/auto-apps/defaults` through
`%config(noreplace)`. Version-1 profiles continue to work and default to automatic
load OFF; existing explicit CPU budgets (including 50 ms) are preserved.
For the new 80 ms factory setting on an upgraded customized system, adjust
`engine.cpu_ms` to 80 (provided its configured period permits it), or select the
new packaged defaults after reviewing any `.rpmnew`. Saving a profile in the
0.9 UI writes the complete version-3 format. Coordinate Root and QM/container
upgrades before booting a version-3 profile: older executables cannot read it.


## Complete version-3 schema

The file contains `version=3`. For the table below `0` in a service memory
limit means unlimited, `0` in CPU weight means idle, and `0` in affinity
means inherit the parent mask. Affinity is a decimal 32-bit bitmask: 1=CPU 0,
2=CPU 1, 3=both. Saved profiles capture effective masks and normalized default
CPU weight 100. A service memory limit is in MiB; QM uses percent of host RAM.

| Key suffix | QM | Engine | Multimedia | Sensors | Range |
| --- | ---: | ---: | ---: | ---: | --- |
| `memory_max` | 40 | 0 | 0 | 0 | QM 20–40%; others 0 or 64–4096 MiB |
| `cpu_weight` | 0 | 100 | 100 | 100 | QM 0–100; others 0–10000 |
| `affinity` | 0 | 2 | 2 | 0 | 0–4294967295, within effective parent cpuset |
| `cpu_ms` | — | 80 | 25 | 0 | Engine/MM 0–period; Sensors 0–300 ms |
| `ram_mib` | — | 10 | 256 | 0 | 0–1024 MiB |
| `mutex` | — | 0 | 0 | 0 | Local mutex: 0 FREE, 1 HELD |
| `shared_mutex` | — | 0 | 0 | — | 0 OFF, 1 BLOCKING, 2 TIMED (50 ms wait budget) |
| `rt_priority` | — | 0 | 0 | 0 | Engine 0–5, nonzero requires authorization; MM/Sensors 0 |

Prefix the suffix with `qm.`, `engine.`, `multimedia.` or `sensors.`. These
are the live tuning knobs; QM has only the three cgroup settings. Engine and
Multimedia peak CPU values refer to one periodic synthetic worker. Sensors
has a separate synthetic workload model. Engine, Multimedia and Sensors
memory limits are cgroup limits, distinct from synthetic RAM allocations.

The shared-mutex setting belongs only to Engine and Multimedia. Each worker
can opt in independently. Both must opt in and execute CPU work to contend;
setting either worker OFF removes its dependency for subsequent releases.
The setting is acknowledged through the normal Controller tuning protocol,
participates in unsaved-change tracking, and is included in `W`/`L` profile
operations. Factory defaults remain OFF, but saving an enabled profile as
`defaults` deliberately restores it on the next boot. Saving the mode never
persists lock ownership, counters or native mutex bytes. A new boot creates a
fresh lock; a service restart maps the existing one. See the
[shared-mutex experiment](SHARED-MUTEX.md).

| Live Controller key | Factory value | Range / meaning |
| --- | ---: | --- |
| `controller.auto_load_enabled` | 0 | 0 OFF, 1 ON (requires `controller.tuning_enabled=1`) |

| Startup-only key | Factory value | Range / meaning |
| --- | ---: | --- |
| `engine.period_ms` | 100 | 5–2000 ms |
| `engine.deadline_ms` | 100 | 1–period ms |
| `multimedia.period_ms` | 100 | 5–2000 ms |
| `multimedia.deadline_ms` | 100 | 1–period ms |
| `sensors.camera_width` | 100 | 100–240 columns |
| `sensors.camera_height` | 30 | 30–80 rows |
| `sensors.camera_fps` | 10 | 1–30 FPS |
| `controller.poll_seconds` | 15 | 5–300 seconds |
| `controller.tuning_enabled` | 1 | 0 read-only, 1 allow tuning and profile operations |
| `engine.allow_rt` | 1 | 0 deny RT, 1 allow RT (still requires CAP_SYS_NICE) |

QM affinity must include any explicitly configured Multimedia affinity.
The generator translates CPU masks to systemd CPU lists, QM memory to
`MemoryMax=<percent>%`, and service memory to `MemoryMax=<MiB>M` or infinity.
Engine and Multimedia deliberately compete for CPU 1 in the factory profile;
for isolation move Multimedia to CPU 0 with QM permitting that CPU.

## Administration

As Root, inspect the persistent and active profile separately:

```sh
cat /etc/auto-apps/defaults
cat /run/auto-apps-config/defaults
systemctl status auto-apps-config.service
systemctl show qm.service engine.service sensors.service -p CPUWeight -p MemoryMax -p AllowedCPUs
qmc exec systemctl show multimedia.service multimedia-client.service -p CPUWeight -p MemoryMax -p AllowedCPUs
```

To select an existing profile for the next boot without using the UI, copy
only a trusted validated profile into the Root defaults file, preserving
ownership and permissions:

```sh
install -o root -g root -m 0600 /etc/auto-apps/bare-metal /etc/auto-apps/defaults
reboot
```

The UI local PIN verifier has its own lifecycle in the multimedia-client
container. See [CONTROLLER.md](CONTROLLER.md) for security and diagnostics,
[README.md](README.md) for vehicle modes and the radio, and [TEKTON.md](TEKTON.md)
for target acceptance. This is a demo, not a certified safety controller.

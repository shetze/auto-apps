# Uncontrolled multimedia-client resource consumption

This experiment models a faulty application in QM, not an authorized adjustment
of the Multimedia service's periodic workload. Use it only on an isolated
AutoSD demonstration/test system. Memory exhaustion is intentional: it may
terminate the interactive client, the service or other processes in the
resource domain. Verify the effective QM and client memory limits before
starting. Do not exercise the memory growth on an unrestricted production host.

## Controls

Run `radio` on Root. The client has its own QM container and resource group,
`systemd-multimedia-client`. Both loads are initially
off, and all injected memory is initially absent. There is no new config file,
PIN, tuning knob, server command, automatic policy or saved profile field.

| Physical key | Action |
| --- | --- |
| Shift+Up | Increase synthetic CPU demand by 25 percentage points of one logical CPU |
| Shift+Down | Decrease CPU demand by 25 percentage points (minimum zero) |
| Ctrl+Up | Increase signed RAM growth/release rate by 16 MiB/s |
| Ctrl+Down | Decrease signed RAM growth/release rate by 16 MiB/s |
| Q | Normal exit: stop the workers and release all injected memory |

For CPU, four increases request one continuously busy worker (100%). Further
increases use additional workers, up to 100% per logical CPU in the current
process affinity mask at the time of an increase. Ordinary Linux scheduling,
cpuset and quota restrictions still apply. The fractional worker uses a 40 ms
wall-time duty cycle; the full worker computes continuously. Under contention,
actual CPU time may be less than requested. Reducing the request to zero parks
the workers without burning CPU. No affinity or scheduling priority is changed.

For RAM, one Ctrl+Up starts continuous growth at approximately 16 MiB/s;
pressing it again raises the growth rate to 32 MiB/s. The signed rate is
limited to +/-128 MiB/s to keep the workload controllable, but there is **no
limit on the total injected RAM**. The worker maps 4 MiB blocks privately and
writes to every page, forcing real allocation rather than just reserving
virtual address space. The blocks remain mapped even if the UI is idle.

To stop further growth, press Ctrl+Down until the rate reaches zero. The
memory already allocated is retained. Another Ctrl+Down selects a negative
rate and unmaps blocks, returning the pages to the system; at zero remaining
RAM the release stops automatically. From the initial +16 MiB/s setting, two
Ctrl+Down presses therefore change growth to hold, then release. Ctrl+Up can
reduce a negative release rate or resume growth. A block already in flight
may finish after a rate change. Rates are best effort under scheduling and
memory pressure; the worker does not replay a backlog of allocations.

CPU and RAM can be active simultaneously. The modified arrows do not drive
the vehicle or select a normal menu item. They work in the main radio/monitor,
video/camera and Controller views outside dialogs, without unlocking tuning.
Close keyboard help, PIN or profile dialogs to adjust the injected load.
They are physical-only; they cannot be executed by a presentation script.
Pausing a script, stopping the car, emergency Park, changing views or closing
the Controller does not stop the independently running fault. A normal client
exit stops both workers; a new process always starts with no injected load.

The terminal must forward the modified arrow sequences. The client explicitly
recognizes xterm-compatible `ESC [ 1 ; 2 A/B` (Shift) and `ESC [ 1 ; 5 A/B`
(Ctrl), as well as ncurses shift/extended terminfo key names. A shortcut that
the terminal emulator or multiplexer intercepts cannot reach the client.

## Observing interference

Press Escape to turn on radio playback before comparing decoder load.
Open the monitor with `M`. The local CLIENT line reports the requested CPU
load, measured total process CPU time per wall time (including ordinary UI and
middleware activity), the currently held injected memory and the signed RAM
rate. CPU values use 100% for one logical CPU; they can exceed 100% on a
multi-CPU mask. The RAM value is the injected, touched mapping size, not the
process's full RSS and not a guarantee that every page remains resident if
swap is enabled. The compact status marks `CL:C` (CPU), `CL:M` (RAM, including held memory)
or `CL:CM` (both); CPU is yellow, RAM and allocation/worker errors red.
A wide full-screen status can also show the detailed load figures. The Controller view also
shows a separate local status; nothing is sent to the Controller as a SET.

The service monitor continues to show independently reported Engine,
Multimedia and Sensors telemetry. In the default one-core Multimedia/Engine
contention profile, compare the Engine and Multimedia deadline/overrun metrics
at CPU requests of 0, 25, 50, 75 and 100%. Change cgroup affinity/weight via
the existing authorized Controller procedure only if the experiment calls for
it. The automatic Multimedia load regulator can change the service worker
budget but cannot change the rogue client's request.

For a memory experiment, first check the resource boundary on the Root
partition and inside QM:

```sh
systemctl show qm.service -p ControlGroup -p MemoryMax -p OOMPolicy
qmc exec systemctl show multimedia-client.service multimedia.service -p ControlGroup -p MemoryMax -p OOMPolicy
```

A value of `infinity` for the client does not imply an unlimited QM parent;
check the effective hierarchy. The default profile sets QM memory to 40% of
host RAM. Keep an independent Root console for observation/recovery and
verify the relevant cgroup paths and `memory.events` before starting.

```sh
cg=$(systemctl show qm.service -p ControlGroup --value)
cat "/sys/fs/cgroup${cg}/memory.events"
journalctl -k -b | grep -Ei 'oom|out of memory|killed process'
```

Observe changes in the cgroup's `oom`/`oom_kill` counters and kernel log
rather than inferring an OOM kill simply from a closed terminal. The client
intentionally does not consult the service worker's RAM headroom checks,
set `oom_score_adj`, force termination, or alter `memory.oom.group`. With
normal cgroup limits and Linux overcommit, growing touched mappings can
trigger real reclaim and an OOM kill. The exact victim is a kernel/runtime
policy decision. A limit on the server unit alone does not constrain the
client. If the parent QM limit is exhausted, other QM processes may also die.
If `mmap` or bookkeeping allocation fails without a kernel kill, the UI
reports `RAM ERR`, retains previously allocated blocks, and pauses growth
instead of pretending that an OOM kill occurred. Negative rates still
release the held blocks.

A lost client stops renewing its drive intent. The Controller watchdog
initiates emergency braking; if the Controller or routing is also lost,
Engine independently brakes when its five-second lease expires (600 ms in Reverse). Observe
`journalctl -u engine.service -f` and `journalctl -u controller.service -f`
from Root to verify speed, brake reaction and PARK after a client kill.
See [Vehicle model](VEHICLE-DYNAMICS.md); this is a best-effort demo fallback,
not an independently guaranteed safety mechanism.
An OOM SIGKILL prevents the client's graceful Park/cleanup path from running.
If the terminal does not restore after a kill, use `reset` in the shell.

## Tests

`mm-client-load-test` tests real CPU time and bounded simultaneous memory
growth, holding, release and shutdown; `mm-client-load-keys-test` feeds actual
modified and ordinary escape sequences through ncurses. Both are registered
with CTest. The tests deliberately do not exhaust system memory or assert a
particular OOM victim. Run the normal project CI on the AutoSD toolchain for
full client integration and perform the destructive memory experiment only
on the isolated target.

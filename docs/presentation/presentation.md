# Auto Apps — live presentation

<!--
PRESENTER NOTES (not spoken):
Version 4 replaces the audio-02 calibration. Times below are proposed absolute
seconds from D, at approximately 145 spoken words/minute. The new narration is
not yet recorded or audio-aligned; rehearse scene by scene before recording.
Show ../images/presentation-architecture.svg during the introduction. On the
isolated AutoSD Root host, check the factory profile and matching Root/QM scripts:
  radio --presentation presentation.md --check
  radio --presentation presentation.md --allow-qm-stop
Open a READY client (100x32 minimum) before the end of the introduction. Press D
at the first spoken sentence of scene 1. Pause the audio whenever the runner
pauses (PIN challenge or late cue); enter PIN manually, then resume D and audio
at the indicated cue. Do not pause a measurement window; interruption aborts it.
The final Root tail deliberately stops qm.service; it requires explicit opt-in,
confirmed PARK handoff and recent positive-speed telemetry. QM remains stopped.
A/Q/S or Ctrl-C abort as documented. Rehearse on an isolated instance only.
Narration contains no reverse volume-adjustment experiment. Existing application
volume behavior is unchanged. The SVGs are optional external slides; equivalent
terminal slides appear automatically during the client stage.
-->

## Introduction — external architecture illustration

![Mixed-criticality architecture](../images/presentation-architecture.svg)


Embedded systems are becoming powerful enough to run intelligent assistance and increasingly autonomous applications. At the same time, functions that once had dedicated control units are moving onto shared high-performance computing platforms.

This changes the engineering problem. We want close cooperation between functions, but we cannot allow one function to interfere with another in a way that compromises its requirements. In a software-defined vehicle, infotainment and driving functions need access to the same computing platform, yet their timing and failure requirements can be very different.

Auto Apps is a small, deliberately observable model of that problem. Root contains the Engine, Sensors and Controller; QM contains infotainment and the common SOME/IP router. Both domains share a Linux kernel and hardware. The platform is AutoSD from the CentOS Automotive SIG. We will explore cooperation, resource interference, and local fallback behavior. This is an engineering experiment, not a certified vehicle control system.

Let us start with the user's perspective.

## 1. Radio and CPU contention — 00:00

<!-- Nominal scene 00:00–01:10 from D; cue offsets are absolute. -->

```auto-apps-demo
# auto-apps-controls: 4
at 0 WAIT:READY
at 3 DRIVE:PARK
at 5 WAIT:PARK
at 6 CHECK:FACTORY
at 8 RADIO:ON
at 17 DRIVE:SLOW
at 19 WAIT:SLOW
at 31 DRIVE:FAST
at 33 WAIT:FAST
at 48 VIEW:MONITOR
at 64 DRIVE:SLOW
at 66 WAIT:SLOW
```

<!-- Speech cue 00:00 from D (approximate). -->

Here is the multimedia client, running on AutoSD 10. The radio is deliberately simple. The status bar shows actual driving mode, speed, the last input, and service health. The DemoRunner is executing the same kinds of requests we could issue manually.

<!-- Speech cue 00:17 from D (approximate). -->

We start moving forward. The Engine is not a real actuator; it is a physical model with acceleration, resistance and braking. The reported speed comes from that model, not from the keyboard command.

<!-- Speech cue 00:30 from D (approximate). -->

Now we accelerate. In FAST mode the synthetic Engine worker needs twice as much CPU time as at low speed. On this factory configuration, Engine and Multimedia use the same CPU core. The title may become garbled when the simulated radio decoder exceeds its timing threshold.

<!-- Speech cue 00:48 from D (approximate). -->

The Interference Monitor lets us distinguish that effect from a failed service or broken communication. Look at availability, CPU health and work overruns. A service can remain available while missing a timing requirement. When we slow down, the requested Engine workload falls again.

## 2. Video, mode-dependent behavior — 01:10

<!-- Nominal scene 01:10–02:16 from D; cue offsets are absolute. -->

```auto-apps-demo
at 70 VIEW:VIDEO
at 72 WAIT:VIDEO_CATALOG
at 73 HOLD:6
at 81 ENTER
at 83 WAIT:VIDEO_FRAME
at 106 DRIVE:FAST
at 108 WAIT:FAST
at 109 HOLD:6
at 121 DRIVE:SLOW
at 125 WAIT:VIDEO_FRAME
at 134 VIEW:RADIO
```

<!-- Speech cue 01:10 from D (approximate). -->

The client can also play ASCII video. Here is the animation catalog supplied by the Multimedia service. I will select a clip.

<!-- Speech cue 01:21 from D (approximate). -->

The Multimedia service decodes the animation and publishes frames via SOME/IP. The client renders the received frames using ncurses. Video production shares the Multimedia CPU worker with synthetic work. We will examine interference in a controlled experiment rather than infer a timing guarantee from playback alone.

<!-- Speech cue 01:45 from D (approximate). -->

Watch what happens when I accelerate. In FAST mode the client replaces the video with a warning. This is a simple application rule based on the actual Engine state.

<!-- Speech cue 02:01 from D (approximate). -->

When the vehicle returns to SLOW, playback resumes. The infotainment application reacts to telemetry, rather than controlling the vehicle. Next, let us see a more interesting form of cooperation.

## 3. Parking Assistant: roles before motion — 02:16

<!-- Nominal scene 02:16–02:54 from D; cue offsets are absolute. -->

```auto-apps-demo
at 136 DRIVE:HALT
at 141 WAIT:HALT
at 143 DRIVE:PARK
at 145 WAIT:PARK
at 148 SLIDE:PARKING
at 150 HOLD:6
at 172 VIEW:MONITOR
```

<!-- Speech cue 02:16 from D (approximate). -->

I stop and park, establishing a new virtual parking scene. This gives us a fixed obstacle behind the vehicle, rather than a prerecorded animation.

<!-- Speech cue 02:28 from D (approximate). -->

The diagram shows three roles. The QM client requests a driving mode and displays the camera. Sensors in Root provide rear clearance. The Root Controller, not infotainment, decides how much reverse motion is permitted; Engine enforces the commanded ceiling and publishes actual speed. This is the distinction between an application request and authority over a physical process.

## 4. Parking Assistant: approach, latch, departure — 02:54

<!-- Nominal scene 02:54–03:52 from D; cue offsets are absolute. -->

```auto-apps-demo
at 174 DRIVE:REVERSE
at 176 WAIT:CAMERA
at 188 WAIT:PA_STOP
at 190 HOLD:6
at 198 LEFT
at 200 WAIT:PA_STOP
at 201 HOLD:6
at 211 DRIVE:HALT
at 214 WAIT:HALT
at 216 DRIVE:SLOW
at 218 WAIT:SLOW
at 223 WAIT:CAMERA_CLEAR
```

<!-- Speech cue 02:54 from D (approximate). -->

I now request reverse. The rear camera appears with four simulated ultrasonic distances. Watch the speed and the clearance as the vehicle approaches the obstacle. The Controller progressively limits the reverse speed, and the Engine integrates the resulting motion.

<!-- Speech cue 03:10 from D (approximate). -->

The protective stop is now latched. The vehicle has stopped with clearance remaining. The next reverse request cannot restart motion.

<!-- Speech cue 03:18 from D (approximate). -->

I am trying to reverse again. The camera and PA STOP indication remain visible. Neither the repeated input nor a new reverse lease may clear this protection.

<!-- Speech cue 03:31 from D (approximate). -->

I acknowledge standstill and request forward motion. As we move away, the inhibit releases with sufficient forward clearance. The camera remains visible until the vehicle has moved far enough away, then returns to the monitor. This is a simplified simulation of a parking assistant, not a verified stopping-distance guarantee.

## 5. Timing: what the monitor actually measures — 03:52

<!-- Nominal scene 03:52–04:54 from D; cue offsets are absolute. -->

```auto-apps-demo
at 232 DRIVE:FAST
at 234 WAIT:FAST
at 247 SLIDE:TIMING
at 249 HOLD:6
at 274 VIEW:CPU
at 276 HOLD:6
```

<!-- Speech cue 03:52 from D (approximate). -->

Back to the systems engineer's perspective. The monitor distinguishes CPU and memory health, communication, and service availability. These are different dimensions. A nominally healthy communication path does not prove that a periodic function met its deadline.

<!-- Speech cue 04:07 from D (approximate). -->

Consider a periodic job that requires forty milliseconds of actual CPU time. The elapsed time can be larger because the worker was not scheduled, was blocked, or waited for a resource. Even the release of the job can be late. We must distinguish a work threshold overrun from missing the complete cycle deadline or skipping a job. These are worker-level measurements, not end-to-end parking response times.

<!-- Speech cue 04:34 from D (approximate). -->

Here is the detailed Controller CPU view. We can inspect job windows, CPU share, off-CPU time, runqueue data where supported, work misses and cycle misses. Missing data are not displayed as zero. Sensors provide worker CPU data, but do not implement the synthetic periodic job experiment.

## 6. Why asymmetric control matters — 04:54

<!-- Nominal scene 04:54–05:49 from D; cue offsets are absolute. -->

```auto-apps-demo
at 294 SLIDE:GUARDIAN
at 296 HOLD:6
at 325 SLIDE:RESOURCES
at 327 HOLD:6
```

<!-- Speech cue 04:54 from D (approximate). -->

The parking example illustrates a more general architectural idea. As applications become more autonomous, their decisions can introduce new risks. We want an independent control authority to observe their behavior and constrain their actions. Root can monitor and restrict QM, but the control authority must itself be protected from interference. A partition boundary alone does not establish that protection. In this example, the Engine also has a local lease watchdog that does not depend on continued communication.

<!-- Speech cue 05:25 from D (approximate). -->

That brings us to the Resource Guard. There are two different kinds of configuration: the synthetic demand of an application, such as its work budget, and the actual platform rules, such as CPU weight, CPU affinity and memory limits. The Controller exposes both. The distinction matters because a requested workload is not an allocation.

## 7. Authorized configuration and experimental setup — 05:49

<!-- Nominal scene 05:49–06:44 from D; cue offsets are absolute. -->

```auto-apps-demo
at 349 VIEW:RESOURCE
at 351 HOLD:6
at 361 TUNE
at 363 HOLD:6
at 373 SAVE:presentation-baseline
at 374 HOLD:6
at 386 SET:MULTIMEDIA:CPU_MS:50
at 387 HOLD:6
```

<!-- Speech cue 05:49 from D (approximate). -->

The Resource Guard initially provides a read-only observation interface. The Controller view requires local authentication. Changing settings requires a separate tuning grant.

<!-- Speech cue 06:01 from D (approximate). -->

I now unlock tuning. The local PIN protects interactive operation; it is not server-side authentication for SOME/IP. The indicator also distinguishes a granted session from confirmed unsaved changes.

<!-- Speech cue 06:13 from D (approximate). -->

First I save the current configuration as the presentation baseline. The profile stores settings, not measured counters or vehicle state. We will restore it later to demonstrate reproducibility.

<!-- Speech cue 06:26 from D (approximate). -->

I raise the Multimedia peak CPU budget to fifty milliseconds. With radio-only playback its nominal work is twenty-five milliseconds per period. Engine in FAST mode requests eighty. Together that is one hundred and five milliseconds per hundred-millisecond period on one CPU, before overhead.

## 8. CPU experiment: controlled comparison — 06:44

<!-- Nominal scene 06:44–07:14 from D; cue offsets are absolute. -->

```auto-apps-demo
at 404 SLIDE:CPU
at 406 HOLD:6
```

<!-- Speech cue 06:44 from D (approximate). -->

Here is the design of the experiment. A uses the original QM idle scheduling mode on a shared core. B changes only the outer QM CPU weight to thirty-one. C keeps that weight but moves Multimedia to CPU zero; Engine remains on CPU one. In all three cases, driving mode and synthetic work budgets remain the same. We will capture separate thirty-second windows and retain the results. Actual interference depends on scheduling and the implementation; we will not assume a particular improvement.

## 9. A: baseline window — 07:14

<!-- Nominal scene 07:14–08:02 from D; cue offsets are absolute. -->

```auto-apps-demo
at 434 VIEW:MONITOR
at 436 RESET
at 439 MEASURE:A
at 470 WAIT:MEASURE_A
at 473 VIEW:COMPARE
at 474 HOLD:6
```

<!-- Speech cue 07:14 from D (approximate). -->

The live monitor is back. We reset the local counters and begin the first measurement with the QM partition in idle scheduling mode.

<!-- Speech cue 07:24 from D (approximate). -->

Idle is a scheduling mode, not a fixed percentage. The Engine and Multimedia jobs compete for the same CPU. In a mixed-criticality system, the scheduling configuration can influence which work is delayed. Observe the reported CPU health and work overruns as the counters accumulate. The experiment also records actual worker CPU samples and cumulative work and cycle miss deltas. A service may still deliver events even while a timing threshold is being exceeded.

<!-- Speech cue 07:53 from D (approximate). -->

Here is the captured baseline. These are observations from this run, not reference values. The next windows will fill in the remaining columns.

## 10. B: change scheduling weight without leaving the monitor — 08:02

<!-- Nominal scene 08:02–09:05 from D; cue offsets are absolute. -->

```auto-apps-demo
at 482 VIEW:MONITOR
at 485 BG:SET:QM:CPU_WEIGHT:31
at 486 HOLD:6
at 496 RESET
at 499 MEASURE:B
at 530 WAIT:MEASURE_B
at 533 VIEW:COMPARE
at 534 HOLD:6
```

<!-- Speech cue 08:02 from D (approximate). -->

I now change QM CPUWeight to thirty-one without leaving the monitor. Look at the requested setting, followed by its confirmed readback.

<!-- Speech cue 08:13 from D (approximate). -->

Thirty-one is a relative scheduling weight, not a CPU share of thirty-one percent. The actual CPU time depends on other runnable tasks and the cgroup hierarchy.

<!-- Speech cue 08:26 from D (approximate). -->

The second window holds the workload and driving state fixed. Watch whether the distribution of misses changes. Giving QM more opportunities to run may improve Multimedia's timing, but it can also reduce the time available to Engine. If there is little change, that is an observation too. A scheduling weight alone does not create contention. Our aim is to observe what the platform actually does under a defined workload, not to promise a predetermined result.

<!-- Speech cue 08:53 from D (approximate). -->

The comparison now preserves both measurements. We can compare work misses, cycle misses and the measured CPU shares without relying on memory or a screen that has already disappeared.

## 11. C: separate the CPU cores — 09:05

<!-- Nominal scene 09:05–10:10 from D; cue offsets are absolute. -->

```auto-apps-demo
at 545 VIEW:MONITOR
at 548 BG:SET:MULTIMEDIA:AFFINITY:1
at 549 HOLD:6
at 559 RESET
at 562 MEASURE:C
at 593 WAIT:MEASURE_C
at 596 VIEW:COMPARE
at 597 HOLD:8
```

<!-- Speech cue 09:05 from D (approximate). -->

For the third experiment I change the CPU affinity of Multimedia. A bitmask of one selects CPU zero. Engine remains on CPU one, represented by mask two. Again, wait for the confirmed value.

<!-- Speech cue 09:19 from D (approximate). -->

The workload stays the same. Direct competition for a single logical CPU is reduced. The third measurement is running while we discuss the architecture.

<!-- Speech cue 09:32 from D (approximate). -->

Containers alone do not provide temporal isolation. CPU placement can reduce direct scheduling contention, but shared caches, memory, kernel paths and explicit application dependencies remain. CPUWeight and affinity are real platform mechanisms; the right choice depends on the system requirements. In a safety concept, the permissible configurations and their effects must be assessed, not merely assumed.

<!-- Speech cue 09:56 from D (approximate). -->

Now we can compare all three captured windows. Look at the actual deltas, including cycle misses and skipped jobs. The comparison is evidence from this execution only; it is not a worst-case timing analysis.

## 12. Shared dependency despite CPU isolation — 10:10

<!-- Nominal scene 10:10–10:53 from D; cue offsets are absolute. -->

```auto-apps-demo
at 610 DRIVE:SLOW
at 613 WAIT:SLOW
at 615 DRIVE:HALT
at 621 WAIT:HALT
at 623 DRIVE:PARK
at 625 WAIT:PARK
at 627 SLIDE:MUTEX
at 629 BG:SET:MULTIMEDIA:CPU_MS:100
at 630 HOLD:6
```

<!-- Speech cue 10:10 from D (approximate). -->

I slow down and park while keeping the isolated CPU placement. Have we achieved freedom from interference just by assigning separate CPU cores? Not necessarily.

<!-- Speech cue 10:27 from D (approximate). -->

Imagine two people with separate computers who both need the same tool. If one holds it, the other must wait. In Auto Apps we model that with a shared mutex across the partitions. I raise the Multimedia peak budget to one hundred milliseconds. In PARK the synthetic Engine worker requests forty milliseconds and Multimedia requests fifty in radio-only operation. We will introduce a lock dependency without changing CPU placement.

## 13. Mutex modes: off, blocking, timed — 10:53

<!-- Nominal scene 10:53–12:10 from D; cue offsets are absolute. -->

```auto-apps-demo
at 653 VIEW:MUTEX
at 654 HOLD:6
at 664 BG:SET:ENGINE:SHARED_MUTEX:1
at 667 BG:SET:MULTIMEDIA:SHARED_MUTEX:1
at 668 HOLD:6
at 689 BG:SET:ENGINE:SHARED_MUTEX:2
at 690 HOLD:6
at 713 BG:SET:ENGINE:SHARED_MUTEX:0
at 716 BG:SET:MULTIMEDIA:SHARED_MUTEX:0
at 719 BG:SET:MULTIMEDIA:CPU_MS:50
at 720 HOLD:6
```

<!-- Speech cue 10:53 from D (approximate). -->

The Shared Mutex view shows the effective configured modes and the worker states. Both are currently off; the mapping can exist without being used.

<!-- Speech cue 11:04 from D (approximate). -->

Now both workers use the same lock in blocking mode. The CPU cores remain separate. Look at current and maximum wait times, ownership and contention counters. A shared application resource can cause interference even without direct competition for CPU time. These counters are source lifetime totals; they are not reset by the local monitor reset.

<!-- Speech cue 11:29 from D (approximate). -->

I switch only Engine to timed mode. The configured acquisition budget is fifty milliseconds. If Engine cannot obtain the mutex within that time, it abandons the attempt and skips the synthetic job. Multimedia remains blocking. A bounded wait or a skipped job does not automatically mean that the function has safely met its requirement. The actual Guardian and motion control do not directly use this experimental lock.

<!-- Speech cue 11:53 from D (approximate). -->

I remove both lock dependencies and restore Multimedia's earlier budget. CPU placement did not change. Freedom from interference requires looking at both the platform resource architecture and the application dependencies.

## 14. Save, restore and reload profiles — 12:10

<!-- Nominal scene 12:10–13:10 from D; cue offsets are absolute. -->

```auto-apps-demo
at 730 VIEW:RESOURCE
at 733 SAVE:presentation-isolated
at 734 HOLD:6
at 748 LOAD:presentation-baseline
at 749 HOLD:6
at 769 LOAD:presentation-isolated
at 770 HOLD:6
```

<!-- Speech cue 12:10 from D (approximate). -->

The resource settings are confirmed. I save the isolated configuration under a new profile name. The result remains visible after the operation is acknowledged.

<!-- Speech cue 12:28 from D (approximate). -->

Now I reload the original baseline. The Controller applies the configuration through the resource agents and confirms the individual changes. A profile reproduces a test setup, not its measurement results. The vehicle remains parked.

<!-- Speech cue 12:49 from D (approximate). -->

Finally I reload the isolated profile. On Root these profiles are text files under /etc/auto-apps. They can be maintained with the application source, packaged into an image and reused in integration tests. The boot defaults are not overwritten by this presentation.

## 15. Deployment and local fallback — 13:10

<!-- Nominal scene 13:10–14:08 from D; cue offsets are absolute. -->

```auto-apps-demo
at 790 SLIDE:DEPLOYMENT
at 792 HOLD:6
at 822 SLIDE:FALLBACK
at 824 HOLD:6
at 845 VIEW:RADIO
at 847 WAIT:PARK
```

<!-- Speech cue 13:10 from D (approximate). -->

Under the hood, the Engine, Sensors and Controller run in Root containers. QM has its own systemd instance under qmc and crun; the multimedia application and the vSomeIP router run there. The services use local Unix-domain sockets across the partition boundary. Resource tuning is delegated to restricted native agents in Root and QM, rather than exposing the host systemd bus to the application container. File permissions and SELinux contribute to protection; the effective authorization boundary must be verified.

<!-- Speech cue 13:42 from D (approximate). -->

One dependency deserves particular attention: the common routing manager is in QM. Root processes can continue locally when QM is lost, but their SOME/IP path through that router disappears. Engine expects a regularly renewed drive lease. Its local watchdog is designed to brake to standstill and PARK when valid renewal stops. We will test this behavior on the isolated target.

## 16. Root handoff: inspect the deployment — 14:08

<!-- Nominal scene 14:08–14:46 from D; cue offsets are absolute. -->

```auto-apps-demo
at 848 HOST:ROOT
at 863 HOST:QM
```

<!-- Speech cue 14:08 from D (approximate). -->

Here are the containers running in Root. Notice that Engine, Sensors and Controller are separate processes. The list shows what is actually deployed on this target.

<!-- Speech cue 14:23 from D (approximate). -->

And here are the containers inside QM, including the multimedia service and routing manager. The two native resource agents mediate allowed systemd operations. They enforce target and value restrictions. This is a configurable deployment; the next experiment tests a particular failure, rather than claiming that every possible failure is covered.

## 17. Isolated fault injection and observed fallback — 14:46

<!-- Nominal scene 14:46–15:46 from D; cue offsets are absolute. -->

```auto-apps-demo
at 886 HOST:DRIVE
at 909 HOST:STOP_QM
at 927 HOST:JOURNAL
```

<!-- Speech cue 14:46 from D (approximate). -->

We launch a fresh driving-only client from confirmed PARK. The supervisor must observe a recent positive speed in the Root journal before permitting the fault. The vehicle is now moving under a renewed lease.

<!-- Speech cue 15:09 from D (approximate). -->

I deliberately stop the QM partition on this isolated demo system. The multimedia client disappears, and the shared SOME/IP route is lost. Engine continues locally. Without valid renewal the lease expires, and the model initiates emergency braking.

<!-- Speech cue 15:27 from D (approximate). -->

The Root journal now supplies the evidence: the lease-expiry message, subsequent stationary PARK telemetry and a still active Engine service. This does not establish worst-case reaction times. It demonstrates the intended local response to this specific loss of communication.

## Conclusion — 15:46 (after Root evidence)

![Summary](../images/presentation-summary.svg)

We have seen three related aspects of functional safety engineering: a control authority can constrain the requests of another function; platform configuration and application dependencies can affect timely execution; and an appropriate local fallback must remain available when communication fails.

The practical aim of Auto Apps is to make these dependencies observable, to capture comparable evidence, and to turn experimental configurations into repeatable integration profiles. We can use these mechanisms to investigate the capabilities and limits of a software-defined platform. They do not replace a safety concept, verified requirements, or qualification of the complete system. Thank you.


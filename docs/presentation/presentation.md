# Auto Apps — live presentation

<!--
PRESENTER NOTES (not spoken):
Version 4 replaces the audio-02 calibration. Times below are proposed absolute
seconds from D, at approximately 145 spoken words/minute. The new narration is
reviewed against the silent recording of 2026-12-14 (15:31); narration pauses
are estimates at 145 words/minute, not measured speech alignment. See
[narration timing notes](narration-timing.md). Rehearse scene by scene before recording.
Show ../images/presentation-architecture.svg during the introduction. On the
isolated AutoSD Root host, check the factory profile and matching Root/QM scripts:
  radio --presentation presentation.md --check
Open a READY client (100x32 minimum) before the end of the introduction. Use
  radio --presentation presentation.md --allow-qm-stop --guided
for narrated playback. Do not play a single uninterrupted audio file. Prepare
named audio segments following audio-chapters.md. At CLIENT_START start the
first client segment together with D. At a named client SYNC stop audio;
start the indicated next segment together with D (enter and confirm PIN first
when requested). The runner freezes at the nominal cue, not at a fixed delay.
During a measurement, do not pause; interruption invalidates the experiment.
For an unexpected DEMO:PAUSE LATE, use the displayed action/nominal seconds
to locate the next anchor, or abort and rehearse; do not blindly resume audio.
At ROOT_HANDOFF finish the current audio, press D only, then use Root Enter
prompts for ROOT, QM and DRIVE. EVIDENCE requires no key. No D during the driving-only phase;
any key there cancels. Start the success narration only after PRESENTATION:PASS.
The supplied second recording is byte-identical to the first, ends before
HOST:STOP_QM and has no usable speech. Timing is not word-aligned to audio.
The Root tail requires explicit opt-in, confirmed PARK handoff and recent
positive-speed telemetry. It leaves QM stopped; restart from Root after the
presentation. A/Q/S or Ctrl-C abort as documented. Isolated demo instance only.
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

<!-- Speech cue 00:00 from D (provisional; after required resync). -->

<!-- SYNC (not spoken): CLIENT_START: at DEMO:READY, press D and start audio CLIENT_START together. -->

Here is the multimedia client on AutoSD 10. The radio is deliberately simple. The status bar shows driving mode, actual speed, the last input, and service health. The DemoRunner issues the same requests we could enter manually.

<!-- Speech cue 00:17 from D (provisional; after required resync). -->

We start moving forward. Engine is a physical model with acceleration, resistance and braking, not a real actuator. Its reported speed comes from the model, not the keyboard command.

<!-- Speech cue 00:30 from D (provisional; after required resync). -->

Now we accelerate. In FAST mode the synthetic Engine worker needs twice as much CPU time as at low speed. Engine and Multimedia share one CPU core. The title may become garbled when the simulated radio decoder exceeds its timing threshold.

<!-- Speech cue 00:48 from D (provisional; after required resync). -->

The Interference Monitor distinguishes this effect from failed services or broken communication. Look at availability, CPU health and work overruns. A service can remain available while missing a timing requirement. When we slow down, Engine requests less CPU time.

<!-- PAUSE 5s (provisional, not spoken). -->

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

<!-- Speech cue 01:10 from D (provisional; after required resync). -->

The client can also play ASCII video. Here is the animation catalog supplied by the Multimedia service. I select a clip.

<!-- Speech cue 01:21 from D (provisional; after required resync). -->

Multimedia decodes the animation and publishes frames via SOME/IP. The client renders the received frames using ncurses. Video production shares the Multimedia CPU worker with synthetic work. Later, we will examine interference in a controlled experiment, rather than infer a timing guarantee from playback alone.

<!-- PAUSE 4s (provisional, not spoken). -->

<!-- Speech cue 01:45 from D (provisional; after required resync). -->

Watch what happens when I accelerate. In FAST mode the client replaces the video with a warning. This application rule follows the actual Engine state.

<!-- PAUSE 4s (provisional, not spoken). -->

<!-- Speech cue 02:01 from D (provisional; after required resync). -->

When the vehicle returns to SLOW, playback resumes. Infotainment reacts to telemetry rather than controlling the vehicle. Next, let us see a more interesting form of cooperation.

<!-- PAUSE 3s (provisional, not spoken). -->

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

<!-- Speech cue 02:16 from D (provisional; after required resync). -->

I stop and park, establishing a new virtual parking scene. The model now has a fixed obstacle behind the vehicle, rather than a prerecorded animation.

<!-- Speech cue 02:28 from D (provisional; after required resync). -->

The diagram shows three roles. The QM client requests a driving mode and displays the camera. Root Sensors provide four rear clearance measurements. The Root Controller limits reverse speed; Engine enforces that limit. When we reverse, watch speed and distance fall. This is the distinction between an application request and authority over motion.

<!-- PAUSE 3s (provisional, not spoken). -->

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

<!-- Speech cue 02:54 from D (provisional; after required resync). -->

I request reverse. Watch the speed and the clearance.

<!-- PAUSE 2s (provisional, not spoken). -->

<!-- Speech cue 03:01 from D (provisional; after required resync). -->

The Controller limits reverse speed; Engine integrates motion. Look at the protective stop and remaining clearance.

<!-- Speech cue 03:10 from D (provisional; after required resync). -->

PA STOP is latched. The vehicle is stationary. Another reverse request must not restart motion.

<!-- Speech cue 03:18 from D (provisional; after required resync). -->

I am trying to reverse again. The camera and PA STOP indication remain visible. Neither the repeated input nor a new reverse lease may clear this protection.

<!-- Speech cue 03:31 from D (provisional; after required resync). -->

I acknowledge standstill, then request forward motion.

<!-- Speech cue 03:36 from D (provisional; after required resync). -->

As we move away, the inhibit releases with sufficient forward clearance. The camera stays visible until the clearance increases, then returns to the monitor. This is a simplified simulation, not a verified stopping-distance guarantee.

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

<!-- Speech cue 03:52 from D (provisional; after required resync). -->

Back to the systems engineer’s perspective. The monitor separates CPU and memory health, communication, and service availability. These are different dimensions. Healthy communication does not prove that a periodic job met its deadline.

<!-- Speech cue 04:07 from D (provisional; after required resync). -->

Consider a periodic job requiring forty milliseconds of actual CPU time. Elapsed time can be longer because the worker was not scheduled, was blocked, or waited for a resource. Even job release can be late. Work threshold overruns, cycle deadline misses and skipped jobs are distinct worker-level measurements, not end-to-end parking response times.

<!-- Speech cue 04:30 from D (provisional; after required resync). -->

Opening the Controller requires local authentication.

<!-- Speech cue 04:34 from D (provisional; after required resync). -->

<!-- SYNC (not spoken): CONTROLLER_PIN: pause audio when the PIN dialog appears. Enter PIN and confirm; when CPU diagnostics show SYNC CONTROLLER_PIN, start audio CONTROLLER_PIN together with D. -->

Here is the detailed Controller CPU view. We can inspect job windows, CPU share, off-CPU time, runqueue data where supported, work misses and cycle misses. Missing data are not zero. Sensors report worker CPU but do not implement synthetic periodic jobs.

<!-- PAUSE 2s (provisional, not spoken). -->

## 6. Why asymmetric control matters — 04:54

<!-- Nominal scene 04:54–05:49 from D; cue offsets are absolute. -->

```auto-apps-demo
at 294 SLIDE:GUARDIAN
at 296 HOLD:6
at 325 SLIDE:RESOURCES
at 327 HOLD:6
```

<!-- Speech cue 04:54 from D (provisional; after required resync). -->

The parking example illustrates a more general architectural idea. As applications become more autonomous, their decisions can introduce new risks. We want an independent control authority to observe their behavior and constrain their actions. Root can monitor and restrict QM, but the control authority must itself be protected from interference. A partition boundary alone does not establish that protection. Engine also has a local lease watchdog that does not depend on continued communication.

<!-- Speech cue 05:25 from D (provisional; after required resync). -->

That brings us to the Resource Guard. There are two kinds of configuration: synthetic application demand, such as a work budget, and actual platform rules, such as CPU weight, CPU affinity and memory limits. The Controller exposes both. A requested workload is not an allocation.

<!-- PAUSE 4s (provisional, not spoken). -->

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

<!-- Speech cue 05:49 from D (provisional; after required resync). -->

The Resource Guard is initially read-only. We already authenticated to inspect it. Changing settings requires a separate tuning grant.

<!-- PAUSE 3s (provisional, not spoken). -->

<!-- Speech cue 06:01 from D (provisional; after required resync). -->

<!-- SYNC (not spoken): TUNING_PIN: pause audio at the tuning PIN dialog. Enter PIN and confirm; wait for TUNING UNLOCKED, then start audio TUNING_PIN together with D. -->

Tuning is now unlocked. The local PIN protects interactive operation; it is not server-side authentication for SOME/IP. The indicator also distinguishes a granted session from unsaved changes.

<!-- Speech cue 06:13 from D (provisional; after required resync). -->

First I save the current configuration as the presentation baseline. The profile stores settings, not measured counters or vehicle state. We will restore it later.

<!-- Speech cue 06:26 from D (provisional; after required resync). -->

I raise Multimedia’s peak CPU budget to fifty milliseconds. With radio-only playback its nominal work is twenty-five milliseconds per period. Engine in FAST mode requests eighty. Together that is one hundred and five milliseconds per hundred-millisecond period, before overhead.

## 8. CPU experiment: controlled comparison — 06:44

<!-- Nominal scene 06:44–07:14 from D; cue offsets are absolute. -->

```auto-apps-demo
at 404 SYNC:CPU
at 404 SLIDE:CPU
at 406 HOLD:6
```

<!-- Speech cue 06:44 from D (provisional; after required resync). -->

<!-- SYNC (not spoken): CPU: wait for SYNC CPU; start audio CPU together with D. -->

Here is the experiment. A uses QM idle scheduling on a shared core. B changes only QM CPU weight to thirty-one. C keeps that weight but moves Multimedia to CPU zero; Engine stays on CPU one. Driving mode and work budgets remain the same. We capture three thirty-second windows. The results are observations, not predetermined targets.

<!-- PAUSE 6s (provisional, not spoken). -->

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

<!-- Speech cue 07:14 from D (provisional; after required resync). -->

The live monitor is back. We reset the local counters and begin the first measurement with QM in idle scheduling mode.

<!-- Speech cue 07:24 from D (provisional; after required resync). -->

Idle is a scheduling mode, not a fixed percentage. The Engine and Multimedia jobs compete for the same CPU. Scheduling can influence which work is delayed. Observe CPU health and work overruns as the counters accumulate. The experiment records actual worker CPU samples and deltas of cumulative work and cycle miss counters. Services may still deliver events while exceeding a timing threshold.

<!-- PAUSE 2s (provisional, not spoken). -->

<!-- Speech cue 07:53 from D (provisional; after required resync). -->

Here is the captured baseline. Compare the two worker columns.

<!-- PAUSE 4s (provisional, not spoken). -->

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

<!-- Speech cue 08:02 from D (provisional; after required resync). -->

I change QM CPU weight to thirty-one without leaving the monitor. Look at the request and its confirmed readback.

<!-- PAUSE 2s (provisional, not spoken). -->

<!-- Speech cue 08:13 from D (provisional; after required resync). -->

Thirty-one is a relative scheduling weight, not a CPU share of thirty-one percent. Actual CPU time depends on other runnable tasks and the cgroup hierarchy.

<!-- Speech cue 08:26 from D (provisional; after required resync). -->

The second window holds workload and driving state fixed. Watch whether the distribution of misses changes. Giving QM more opportunities may improve Multimedia’s timing, but can reduce the time available to Engine. Increased CPU time does not necessarily mean fewer deadline misses. A scheduling weight alone cannot remove contention. We observe the platform rather than promise a particular result.

<!-- Speech cue 08:53 from D (provisional; after required resync). -->

Compare CPU share, work misses and cycle misses. More CPU time alone does not guarantee timely execution.

<!-- PAUSE 4s (provisional, not spoken). -->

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

<!-- Speech cue 09:05 from D (provisional; after required resync). -->

For the third experiment I change Multimedia’s CPU affinity. A bitmask of one selects CPU zero. Engine remains on CPU one, represented by mask two. Look for the confirmed value.

<!-- Speech cue 09:19 from D (provisional; after required resync). -->

The workload stays the same. Direct competition for a single logical CPU is reduced. The third measurement is running while we discuss the architecture.

<!-- PAUSE 2s (provisional, not spoken). -->

<!-- Speech cue 09:32 from D (provisional; after required resync). -->

Containers alone do not provide temporal isolation. CPU placement can reduce direct scheduling contention, but shared caches, memory, kernel paths and explicit application dependencies remain. CPU weight and affinity are real platform mechanisms. In a safety concept, the permissible configurations and their effects must be assessed, not merely assumed.

<!-- PAUSE 2s (provisional, not spoken). -->

<!-- Speech cue 09:56 from D (provisional; after required resync). -->

Compare all three windows: work misses, cycle misses and skipped jobs. These observations are evidence from this execution, not worst-case guarantees.

<!-- PAUSE 4s (provisional, not spoken). -->

## 12. Shared dependency despite CPU isolation — 10:10

<!-- Nominal scene 10:10–10:53 from D; cue offsets are absolute. -->

```auto-apps-demo
at 610 SYNC:MUTEX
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

<!-- Speech cue 10:10 from D (provisional; after required resync). -->

<!-- SYNC (not spoken): MUTEX: wait for SYNC MUTEX; start audio MUTEX together with D. -->

I slow down and park while keeping the isolated CPU placement. Notice the actual speed as the model returns to standstill. Have we achieved freedom from interference just by assigning separate cores? Not necessarily.

<!-- PAUSE 2s (provisional, not spoken). -->

<!-- Speech cue 10:27 from D (provisional; after required resync). -->

Imagine two people with separate computers who need the same tool. If one holds it, the other waits. Here we model that with a cross-partition mutex. Multimedia’s peak budget increases to one hundred milliseconds. In PARK, Engine requests forty milliseconds and radio-only Multimedia fifty. We introduce a lock dependency without changing CPU placement.

<!-- PAUSE 3s (provisional, not spoken). -->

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

<!-- Speech cue 10:53 from D (provisional; after required resync). -->

The Shared Mutex view shows configured modes and worker states. Both modes are off; the mapping can exist without being used.

<!-- Speech cue 11:04 from D (provisional; after required resync). -->

I enable blocking mode for both workers while the CPU cores remain separate. Look at the configured modes, current and maximum wait times, ownership and contention counters. A shared application resource can cause interference without CPU competition. Whether contention occurs depends on when the workers acquire the lock. The counters are source lifetime totals, not local monitor counters.

<!-- Speech cue 11:29 from D (provisional; after required resync). -->

I switch Engine to timed mode with a fifty-millisecond wait budget. Multimedia stays blocking. If acquisition times out, Engine abandons the attempt and skips the synthetic job. Timeouts need not occur in every run. A bounded wait does not prove safe timing. The Guardian and motion control do not use this experimental lock directly.

<!-- Speech cue 11:53 from D (provisional; after required resync). -->

I remove both lock dependencies and restore Multimedia’s earlier budget. CPU placement did not change. Freedom from interference requires looking at platform resources as well as application dependencies.

<!-- PAUSE 4s (provisional, not spoken). -->

## 14. Save, restore and reload profiles — 12:10

<!-- Nominal scene 12:10–13:18 from D; cue offsets are absolute. -->

```auto-apps-demo
at 730 SYNC:PROFILES
at 730 VIEW:RESOURCE
at 733 SAVE:presentation-isolated
at 734 HOLD:6
at 748 LOAD:presentation-baseline
at 749 HOLD:6
at 769 LOAD:presentation-isolated
at 770 HOLD:6
```

<!-- Speech cue 12:10 from D (provisional; after required resync). -->

<!-- SYNC (not spoken): PROFILES: wait for SYNC PROFILES; start audio PROFILES together with D. -->

Both mutex modes are off and the earlier workload is restored. I save the isolated configuration as presentation isolated. Look for confirmation. The original baseline stays separate, so both setups remain reproducible.

<!-- Speech cue 12:28 from D (provisional; after required resync). -->

I reload the original baseline. The Controller applies the configuration through resource agents and confirms the individual changes. Observe how the requested settings and the effective values return to the original configuration. A profile reproduces a test setup, not its measurements. The vehicle remains parked.

<!-- Speech cue 12:49 from D (provisional; after required resync). -->

Finally I reload the isolated profile. Wait for the confirmed readback. On Root these profiles are text files under /etc/auto-apps. They can be maintained with the application source, packaged into an image and reused in integration tests. The boot defaults are not overwritten.

<!-- PAUSE 8s (provisional, not spoken). -->

## 15. Deployment and local fallback — 13:18

<!-- Nominal scene 13:18–14:16 from D; cue offsets are absolute. -->

```auto-apps-demo
at 798 SYNC:DEPLOYMENT
at 798 SLIDE:DEPLOYMENT
at 800 HOLD:6
at 830 SLIDE:FALLBACK
at 832 HOLD:6
at 853 VIEW:RADIO
at 855 WAIT:PARK
```

<!-- Speech cue 13:18 from D (provisional; after required resync). -->

<!-- SYNC (not spoken): DEPLOYMENT: wait for SYNC DEPLOYMENT; start audio DEPLOYMENT together with D. -->

Under the hood, Engine, Sensors and Controller run in Root containers. QM has its own systemd instance under qmc and crun; the multimedia application and vSomeIP router run there. Services use local Unix-domain sockets across the partition boundary. Resource tuning is delegated to restricted native agents in Root and QM, rather than exposing the host systemd bus. File permissions and SELinux contribute to protection; the effective authorization boundary must be verified.

<!-- Speech cue 13:50 from D (provisional; after required resync). -->

One dependency deserves particular attention: the common routing manager is in QM. Root processes can continue locally when QM is lost, but their SOME/IP route through that router disappears. Engine expects regularly renewed drive leases. Its local watchdog is designed to brake to standstill and PARK when valid renewal stops. We will test this on the isolated target.

## 16. Root handoff: inspect the deployment — 14:16

<!-- Nominal scene 14:16–14:52 from D; cue offsets are absolute. -->

```auto-apps-demo
at 856 SYNC:ROOT_HANDOFF
at 856 HOST:ROOT
at 871 HOST:QM
```

<!-- Speech cue 14:16 from D (provisional; after required resync). -->

<!-- SYNC (not spoken): ROOT_HANDOFF: finish DEPLOYMENT audio; when SYNC ROOT_HANDOFF appears, press D with audio stopped. Wait for the Root list and [SYNC ROOT]; start ROOT audio and press Enter. At [SYNC QM] start QM audio and press Enter. -->

Here are the containers running in Root. Notice that Engine, Sensors and Controller are separate processes. The list shows what is deployed on this target.

<!-- PAUSE 3s (provisional, not spoken). -->

<!-- Speech cue 14:31 from D (provisional; after required resync). -->

<!-- SYNC (not spoken): QM: wait for [SYNC QM] on Root; start audio QM together with Enter. -->

Here are the containers inside QM, including Multimedia and the routing manager. Two native resource agents mediate allowed systemd operations and enforce target and value restrictions. The next experiment tests one particular failure, not every possible failure.

## 17. Isolated fault injection and observed fallback — 14:52

<!-- Nominal drive start 14:52; stop at 15:08 or later; evidence at 15:18 or later, after verification. -->

```auto-apps-demo
at 892 HOST:DRIVE
at 908 HOST:STOP_QM
at 918 HOST:JOURNAL
```

<!-- Speech cue 14:52 from D (provisional; after required resync). -->

<!-- SYNC (not spoken): DRIVE: wait for [SYNC DRIVE] on Root; start audio DRIVE together with Enter. -->

We request slow forward motion. After confirming movement, the supervisor stops QM on this isolated target. Without renewed drive leases, Engine should brake locally. Watch the speed.

<!-- PAUSE 2s (provisional, not spoken). -->

<!-- SYNC (not spoken): DRIVE audio ends here. Wait silently during the automatic QM stop and verification. Do not press D or other keys in the driving client. Only continue at PRESENTATION:PASS. -->

<!-- Speech cue 15:18 from D (provisional; after required resync). -->

<!-- SYNC (not spoken): EVIDENCE: start this audio only at PRESENTATION:PASS and [SYNC EVIDENCE]. If PRESENTATION:NOT VERIFIED, omit this and use the alternative conclusion. -->

The Root journal now supplies the evidence. Before the fault, Engine was moving. QM is inactive. The drive lease expired, Engine initiated emergency braking, and a later sample confirms PARK at zero kilometres per hour. The Engine service remains active. This is the observed local response to this specific communication loss, not a worst-case reaction time.

<!-- PAUSE 2s (provisional, not spoken). -->

## Conclusion — after verified Root evidence

<!-- SYNC (not spoken): SUMMARY: after EVIDENCE finishes, show the summary illustration and start SUMMARY. If not verified, use the alternative conclusion. -->

![Summary](../images/presentation-summary.svg)

We have seen three related aspects of functional safety engineering: a control authority can constrain the requests of another function; platform configuration and application dependencies can affect timely execution; and an appropriate local fallback must remain available when communication fails.

The practical aim of Auto Apps is to make these dependencies observable, to capture comparable evidence, and to turn experimental configurations into repeatable integration profiles. We can use these mechanisms to investigate the capabilities and limits of a software-defined platform. They do not replace a safety concept, verified requirements, or qualification of the complete system. Thank you.


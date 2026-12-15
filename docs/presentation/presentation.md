# Auto Apps — live presentation

<!--
PRESENTER NOTES (not spoken):
Version 4, calibrated against 2026-12-14 20-04-06.mp4 (18:53). The
prepared chapter audio uses the recorded narration and removes operator
waits and the obsolete pre-verification fault paragraph. See audio-chapters.md,
narration-timing.md and audio-chapters/recording-cuts.json.
On an isolated AutoSD target from Root, use matching Root/QM files:
  radio --presentation presentation.md --check
  radio --presentation presentation.md --allow-qm-stop --guided
Show the intro slides; start CLIENT_START together with D at DEMO:READY.
Disable automatic playback of the next clip. At a named client gate wait for
the displayed state (automatic demo PIN verification if needed), start the named clip and press D.
At ROOT_HANDOFF press D without audio. At Root gates start the indicated clip
and press Enter. Do not press any key during driving/fault injection. The
EVIDENCE clip is permitted only after PRESENTATION:PASS; otherwise use the
NOT_VERIFIED alternative. The final two clips are manually advanced.
Unexpected LATE is not a chapter boundary: stop the current clip, align to the
shown nominal time and resume, or abort. Never pause a measurement to catch up.
The live vehicle and watchdog do not stop with the presentation clock.
All time offsets are relative to D and exclude operator gates. Prepared clips
have calibrated slot lengths; paragraph markers are approximate, not SSML or
extra pauses. Do not speak them. The Root phase leaves QM stopped; restore it
from Root after the presentation. No safety certification is claimed.
-->

## Introduction — external architecture illustration

![Mixed-criticality architecture](../images/presentation-architecture.svg)


<!-- Event-triggered INTRO +0.27s. -->

Embedded systems are becoming powerful enough to run intelligent assistance and increasingly autonomous applications. At the same time, functions that once had dedicated control units are moving onto shared high-performance computing platforms.

<!-- Event-triggered INTRO +16.28s. -->

This changes the engineering problem. We want close cooperation between functions, but we cannot allow one function to interfere with another in a way that compromises its requirements. In a software-defined vehicle, infotainment and driving functions need access to the same computing platform, yet their timing and failure requirements can be very different.

<!-- Event-triggered INTRO +39.35s. -->

Auto Apps is a small, deliberately observable model of that problem. Root contains the Engine, Sensors and Controller; QM contains infotainment and the common SOME/IP router. Both domains share a Linux kernel and hardware. The platform is AutoSD from the CentOS Automotive SIG. We will explore cooperation, resource interference, and local fallback behavior. This is an engineering experiment, not a certified vehicle control system.

<!-- Event-triggered INTRO +71.46s. -->

Let us start with the user's perspective.

## 1. Radio and CPU contention — 00:00

<!-- Nominal scene 00:00–01:11 from D. -->

```auto-apps-demo
# auto-apps-controls: 4
at 0 WAIT:READY
at 3 DRIVE:PARK
at 5 WAIT:PARK
at 6 CHECK:FACTORY
at 8 RADIO:ON
at 15 DRIVE:SLOW
at 17 WAIT:SLOW
at 29 DRIVE:FAST
at 31 WAIT:FAST
at 46 VIEW:MONITOR
at 64 DRIVE:SLOW
at 66 WAIT:SLOW
```

<!-- SYNC (not spoken): CLIENT_START: At DEMO:READY, start CLIENT_START and press D together. -->

<!-- Approx. speech anchor D+0.46s; CLIENT_START +0.46s. -->

Here is the multimedia client on AutoSD 10. The radio is deliberately simple. The status bar shows driving mode, actual speed, the last input, and service health. The DemoRunner issues the same requests we could enter manually.

<!-- Approx. speech anchor D+16.48s; CLIENT_START +16.48s. -->

We start moving forward. Engine is a physical model with acceleration, resistance and braking, not a real actuator. Its reported speed comes from the model, not the keyboard command.

<!-- Approx. speech anchor D+29.97s; CLIENT_START +29.97s. -->

Now we accelerate. In FAST mode the synthetic Engine worker needs twice as much CPU time as at low speed. Engine and Multimedia share one CPU core. The title may become garbled when the simulated radio decoder exceeds its timing threshold.

<!-- Approx. speech anchor D+47.31s; CLIENT_START +47.31s. -->

The Interference Monitor distinguishes this effect from failed services or broken communication. Look at availability, CPU health and work overruns. A service can remain available while missing a timing requirement. When we slow down, Engine requests less CPU time.

<!-- PAUSE ~5.7s (already included in prepared audio; not spoken). -->

## 2. Video, mode-dependent behavior — 01:11

<!-- Nominal scene 01:11–02:18 from D. -->

```auto-apps-demo
at 71 VIEW:VIDEO
at 73 WAIT:VIDEO_CATALOG
at 74 HOLD:6
at 80 ENTER
at 82 WAIT:VIDEO_FRAME
at 107 DRIVE:FAST
at 109 WAIT:FAST
at 110 HOLD:6
at 121 DRIVE:SLOW
at 125 WAIT:VIDEO_FRAME
at 136 VIEW:RADIO
```

<!-- Approx. speech anchor D+71.68s; CLIENT_START +71.68s. -->

The client can also play ASCII video. Here is the animation catalog supplied by the Multimedia service. I select a clip.

<!-- Approx. speech anchor D+81.08s; CLIENT_START +81.08s. -->

Multimedia decodes the animation and publishes frames via SOME/IP. The client renders the received frames using ncurses. Video production shares the Multimedia CPU worker with synthetic work. Later, we will examine interference in a controlled experiment, rather than infer a timing guarantee from playback alone.

<!-- PAUSE ~4.7s (already included in prepared audio; not spoken). -->

<!-- Approx. speech anchor D+107.84s; CLIENT_START +107.84s. -->

Watch what happens when I accelerate. In FAST mode the client replaces the video with a warning. This application rule follows the actual Engine state.

<!-- PAUSE ~4.6s (already included in prepared audio; not spoken). -->

<!-- Approx. speech anchor D+121.77s; CLIENT_START +121.77s. -->

When the vehicle returns to SLOW, playback resumes. Infotainment reacts to telemetry rather than controlling the vehicle. Next, let us see a more interesting form of cooperation.

<!-- PAUSE ~4.8s (already included in prepared audio; not spoken). -->

## 3. Parking Assistant: roles before motion — 02:18

<!-- Nominal scene 02:18–02:56 from D. -->

```auto-apps-demo
at 138 DRIVE:HALT
at 143 WAIT:HALT
at 145 DRIVE:PARK
at 147 WAIT:PARK
at 148 PREFETCH:SLIDE:parking
at 149 SLIDE:parking
at 151 HOLD:6
at 174 VIEW:MONITOR
```

<!-- Approx. speech anchor D+138.55s; CLIENT_START +138.55s. -->

I stop and park, establishing a new virtual parking scene. The model now has a fixed obstacle behind the vehicle, rather than a prerecorded animation.

<!-- Approx. speech anchor D+149.51s; CLIENT_START +149.51s. -->

The diagram shows three roles. The QM client requests a driving mode and displays the camera. Root Sensors provide four rear clearance measurements. The Root Controller limits reverse speed; Engine enforces that limit. When we reverse, watch speed and distance fall. This is the distinction between an application request and authority over motion.

<!-- PAUSE ~3.6s (already included in prepared audio; not spoken). -->

## 4. Parking Assistant: approach, latch, departure — 02:56

<!-- Nominal scene 02:56–03:52 from D. -->

```auto-apps-demo
at 176 DRIVE:REVERSE
at 178 WAIT:CAMERA
at 187 WAIT:PA_STOP
at 188 HOLD:6
at 199 LEFT
at 201 WAIT:PA_STOP
at 202 HOLD:6
at 210 DRIVE:HALT
at 213 WAIT:HALT
at 215 DRIVE:SLOW
at 217 WAIT:SLOW
at 222 WAIT:CAMERA_CLEAR
```

<!-- Approx. speech anchor D+176.69s; CLIENT_START +176.69s. -->

I request reverse. Watch the speed and the clearance.

<!-- PAUSE ~2.9s (already included in prepared audio; not spoken). -->

<!-- Approx. speech anchor D+183.31s; CLIENT_START +183.31s. -->

The Controller limits reverse speed; Engine integrates motion. Look at the protective stop and remaining clearance.

<!-- Approx. speech anchor D+191.52s; CLIENT_START +191.52s. -->

PA STOP is latched. The vehicle is stationary. Another reverse request must not restart motion.

<!-- Approx. speech anchor D+199.81s; CLIENT_START +199.81s. -->

I am trying to reverse again. The camera and PA STOP indication remain visible. Neither the repeated input nor a new reverse lease may clear this protection.

<!-- Approx. speech anchor D+211.07s; CLIENT_START +211.07s. -->

I acknowledge standstill, then request forward motion.

<!-- Approx. speech anchor D+215.62s; CLIENT_START +215.62s. -->

As we move away, the inhibit releases with sufficient forward clearance. The camera stays visible until the clearance increases, then returns to the monitor. This is a simplified simulation, not a verified stopping-distance guarantee.

## 5. Timing: what the monitor actually measures — 03:52

<!-- Nominal scene 03:52–05:01 from D. -->

```auto-apps-demo
at 232 DRIVE:FAST
at 234 WAIT:FAST
at 242 PREFETCH:SLIDE:timing
at 247 SLIDE:timing
at 249 HOLD:6
at 278 VIEW:CPU
at 278 SYNC:CONTROLLER_PIN
at 280 HOLD:6
```

<!-- Approx. speech anchor D+232.15s; CLIENT_START +232.15s. -->

Back to the systems engineer’s perspective. The monitor separates CPU and memory health, communication, and service availability. These are different dimensions. Healthy communication does not prove that a periodic job met its deadline.

<!-- Approx. speech anchor D+248.39s; CLIENT_START +248.39s. -->

Consider a periodic job requiring forty milliseconds of actual CPU time. Elapsed time can be longer because the worker was not scheduled, was blocked, or waited for a resource. Even job release can be late. Work threshold overruns, cycle deadline misses and skipped jobs are distinct worker-level measurements, not end-to-end parking response times.

<!-- Approx. speech anchor D+273.01s; CLIENT_START +273.01s. -->

Opening the Controller requires local authentication.

<!-- PAUSE ~1.9s (already included in prepared audio; not spoken). -->

<!-- SYNC (not spoken): CONTROLLER_PIN: At SYNC CONTROLLER_PIN, wait for automatic demo PIN verification; when the CPU view is visible, start CONTROLLER_PIN and press D. -->

<!-- Approx. speech anchor D+278.44s; CONTROLLER_PIN +0.44s. -->

Here is the detailed Controller CPU view. We can inspect job windows, CPU share, off-CPU time, runqueue data where supported, work misses and cycle misses. Missing data are not zero. Sensors report worker CPU but do not implement synthetic periodic jobs.

<!-- PAUSE ~2.7s (already included in prepared audio; not spoken). -->

## 6. Why asymmetric control matters — 05:01

<!-- Nominal scene 05:01–06:00 from D. -->

```auto-apps-demo
at 296 PREFETCH:SLIDE:guardian
at 301 SLIDE:guardian
at 303 HOLD:6
at 331 PREFETCH:SLIDE:resources
at 336 SLIDE:resources
at 338 HOLD:6
```

<!-- Approx. speech anchor D+301.19s; CONTROLLER_PIN +23.19s. -->

The parking example illustrates a more general architectural idea. As applications become more autonomous, their decisions can introduce new risks. We want an independent control authority to observe their behavior and constrain their actions. Root can monitor and restrict QM, but the control authority must itself be protected from interference. A partition boundary alone does not establish that protection. Engine also has a local lease watchdog that does not depend on continued communication.

<!-- Approx. speech anchor D+336.71s; CONTROLLER_PIN +58.71s. -->

That brings us to the Resource Guard. There are two kinds of configuration: synthetic application demand, such as a work budget, and actual platform rules, such as CPU weight, CPU affinity and memory limits. The Controller exposes both. A requested workload is not an allocation.

<!-- PAUSE ~4.7s (already included in prepared audio; not spoken). -->

## 7. Authorized configuration and experimental setup — 06:00

<!-- Nominal scene 06:00–07:01 from D. -->

```auto-apps-demo
at 360 VIEW:RESOURCE
at 362 HOLD:6
at 375 TUNE
at 375 SYNC:TUNING_PIN
at 377 HOLD:6
at 389 SAVE:presentation-baseline
at 390 HOLD:6
at 401 SET:MULTIMEDIA:CPU_MS:50
at 402 HOLD:6
```

<!-- Approx. speech anchor D+361.91s; CONTROLLER_PIN +83.91s. -->

The Resource Guard is initially read-only. We already authenticated to inspect it. Changing settings requires a separate tuning grant.

<!-- PAUSE ~2.9s (already included in prepared audio; not spoken). -->

<!-- SYNC (not spoken): TUNING_PIN: At SYNC TUNING_PIN, wait for automatic demo PIN verification; when tuning is unlocked, start TUNING_PIN and press D. -->

<!-- Approx. speech anchor D+375.41s; TUNING_PIN +0.41s. -->

Tuning is now unlocked. The local PIN protects interactive operation; it is not server-side authentication for SOME/IP. The indicator also distinguishes a granted session from unsaved changes.

<!-- Approx. speech anchor D+389.53s; TUNING_PIN +14.53s. -->

First I save the current configuration as the presentation baseline. The profile stores settings, not measured counters or vehicle state. We will restore it later.

<!-- Approx. speech anchor D+400.84s; TUNING_PIN +25.84s. -->

I raise Multimedia’s peak CPU budget to fifty milliseconds. With radio-only playback its nominal work is twenty-five milliseconds per period. Engine in FAST mode requests eighty. Together that is one hundred and five milliseconds per hundred-millisecond period, before overhead.

<!-- PAUSE ~2.3s (already included in prepared audio; not spoken). -->

## 8. CPU experiment: controlled comparison — 07:01

<!-- Nominal scene 07:01–07:29 from D. -->

```auto-apps-demo
at 421 SYNC:CPU
at 421 SLIDE:cpu
at 423 HOLD:6
```

<!-- SYNC (not spoken): CPU: At SYNC CPU, start CPU and press D. No operator input during measurements. -->

<!-- Approx. speech anchor D+421.26s; CPU +0.26s. -->

Here is the experiment. A uses QM idle scheduling on a shared core. B changes only QM CPU weight to thirty-one. C keeps that weight but moves Multimedia to CPU zero; Engine stays on CPU one. Driving mode and work budgets remain the same. We capture three thirty-second windows. The results are observations, not predetermined targets.

## 9. A: baseline window — 07:29

<!-- Nominal scene 07:29–08:14 from D. -->

```auto-apps-demo
at 449 VIEW:MONITOR
at 450 RESET
at 451 MEASURE:0:30:A_Idle
at 483 WAIT:MEASURE:0
at 484 PREFETCH:SLIDE:cpu-comparison:0
at 485 SLIDE:cpu-comparison:0
at 486 HOLD:6
```

<!-- Approx. speech anchor D+449.20s; CPU +28.20s. -->

The live monitor is back. We reset the local counters and begin the first measurement with QM in idle scheduling mode.

<!-- Approx. speech anchor D+454.08s; CPU +33.08s. -->

Idle is a scheduling mode, not a fixed percentage. The Engine and Multimedia jobs compete for the same CPU. Scheduling can influence which work is delayed. Observe CPU health and work overruns as the counters accumulate. The experiment records actual worker CPU samples and deltas of cumulative work and cycle miss counters. Services may still deliver events while exceeding a timing threshold.

<!-- PAUSE ~2.5s (already included in prepared audio; not spoken). -->

<!-- Approx. speech anchor D+484.90s; CPU +63.90s. -->

Here is the captured baseline. Compare the two worker columns.

<!-- PAUSE ~5.0s (already included in prepared audio; not spoken). -->

## 10. B: change scheduling weight without leaving the monitor — 08:14

<!-- Nominal scene 08:14–09:19 from D. -->

```auto-apps-demo
at 494 VIEW:MONITOR
at 495 BG:SET:QM:CPU_WEIGHT:31
at 496 HOLD:6
at 504 MEASURE:1:30:B_Weight31
at 536 WAIT:MEASURE:1
at 539 PREFETCH:SLIDE:cpu-comparison:0,1
at 546 SLIDE:cpu-comparison:0,1
at 547 HOLD:6
```

<!-- Approx. speech anchor D+493.95s; CPU +72.95s. -->

I change QM CPU weight to thirty-one without leaving the monitor. Look at the request and its confirmed readback.

<!-- PAUSE ~2.9s (already included in prepared audio; not spoken). -->

<!-- Approx. speech anchor D+505.05s; CPU +84.05s. -->

Thirty-one is a relative scheduling weight, not a CPU share of thirty-one percent. Actual CPU time depends on other runnable tasks and the cgroup hierarchy.

<!-- Approx. speech anchor D+517.19s; CPU +96.19s. -->

The second window holds workload and driving state fixed. Watch whether the distribution of misses changes. Giving QM more opportunities may improve Multimedia’s timing, but can reduce the time available to Engine. Increased CPU time does not necessarily mean fewer deadline misses. A scheduling weight alone cannot remove contention. We observe the platform rather than promise a particular result.

<!-- Approx. speech anchor D+546.05s; CPU +125.05s. -->

Compare CPU share, work misses and cycle misses. More CPU time alone does not guarantee timely execution.

<!-- PAUSE ~4.7s (already included in prepared audio; not spoken). -->

## 11. C: separate the CPU cores — 09:19

<!-- Nominal scene 09:19–10:35 from D. -->

```auto-apps-demo
at 559 VIEW:MONITOR
at 560 BG:SET:MULTIMEDIA:AFFINITY:1
at 561 HOLD:6
at 572 MEASURE:2:30:C_Isolated
at 604 WAIT:MEASURE:2
at 608 PREFETCH:SLIDE:cpu-comparison:0,1,2
at 616 SLIDE:cpu-comparison:0,1,2
at 617 HOLD:8
```

<!-- Approx. speech anchor D+559.77s; CPU +138.77s. -->

For the third experiment I change Multimedia’s CPU affinity. A bitmask of one selects CPU zero. Engine remains on CPU one, represented by mask two. Look for the confirmed value.

<!-- Approx. speech anchor D+575.79s; CPU +154.79s. -->

The workload stays the same. Direct competition for a single logical CPU is reduced. The third measurement is running while we discuss the architecture.

<!-- PAUSE ~2.8s (already included in prepared audio; not spoken). -->

<!-- Approx. speech anchor D+588.59s; CPU +167.59s. -->

Containers alone do not provide temporal isolation. CPU placement can reduce direct scheduling contention, but shared caches, memory, kernel paths and explicit application dependencies remain. CPU weight and affinity are real platform mechanisms. In a safety concept, the permissible configurations and their effects must be assessed, not merely assumed.

<!-- PAUSE ~2.9s (already included in prepared audio; not spoken). -->

<!-- Approx. speech anchor D+616.91s; CPU +195.91s. -->

Compare all three windows: work misses, cycle misses and skipped jobs. These observations are evidence from this execution, not worst-case guarantees.

<!-- PAUSE ~7.3s (already included in prepared audio; not spoken). -->

## 12. Shared dependency despite CPU isolation — 10:35

<!-- Nominal scene 10:35–11:21 from D. -->

```auto-apps-demo
at 635 SYNC:MUTEX
at 635 DRIVE:SLOW
at 638 WAIT:SLOW
at 640 DRIVE:HALT
at 646 WAIT:HALT
at 648 DRIVE:PARK
at 650 WAIT:PARK
at 651 PREFETCH:SLIDE:mutex
at 652 SLIDE:mutex
at 654 BG:SET:MULTIMEDIA:CPU_MS:100
at 655 HOLD:6
```

<!-- SYNC (not spoken): MUTEX: At SYNC MUTEX, start MUTEX and press D. -->

<!-- Approx. speech anchor D+635.48s; MUTEX +0.48s. -->

I slow down and park while keeping the isolated CPU placement. Notice the actual speed as the model returns to standstill. Have we achieved freedom from interference just by assigning separate cores? Not necessarily.

<!-- PAUSE ~3.0s (already included in prepared audio; not spoken). -->

<!-- Approx. speech anchor D+653.85s; MUTEX +18.85s. -->

Imagine two people with separate computers who need the same tool. If one holds it, the other waits. Here we model that with a cross-partition mutex. Multimedia’s peak budget increases to one hundred milliseconds. In PARK, Engine requests forty milliseconds and radio-only Multimedia fifty. We introduce a lock dependency without changing CPU placement.

<!-- PAUSE ~3.7s (already included in prepared audio; not spoken). -->

## 13. Mutex modes: off, blocking, timed — 11:21

<!-- Nominal scene 11:21–12:44 from D. -->

```auto-apps-demo
at 681 VIEW:MUTEX
at 682 HOLD:6
at 691 BG:SET:ENGINE:SHARED_MUTEX:1
at 694 BG:SET:MULTIMEDIA:SHARED_MUTEX:1
at 695 HOLD:6
at 719 BG:SET:ENGINE:SHARED_MUTEX:2
at 720 HOLD:6
at 744 BG:SET:ENGINE:SHARED_MUTEX:0
at 747 BG:SET:MULTIMEDIA:SHARED_MUTEX:0
at 750 BG:SET:MULTIMEDIA:CPU_MS:50
at 751 HOLD:6
```

<!-- Approx. speech anchor D+682.30s; MUTEX +47.30s. -->

The Shared Mutex view shows configured modes and worker states. Both modes are off; the mapping can exist without being used.

<!-- Approx. speech anchor D+691.80s; MUTEX +56.80s. -->

I enable blocking mode for both workers while the CPU cores remain separate. Look at the configured modes, current and maximum wait times, ownership and contention counters. A shared application resource can cause interference without CPU competition. Whether contention occurs depends on when the workers acquire the lock. The counters are source lifetime totals, not local monitor counters.

<!-- Approx. speech anchor D+719.31s; MUTEX +84.31s. -->

I switch Engine to timed mode with a fifty-millisecond wait budget. Multimedia stays blocking. If acquisition times out, Engine abandons the attempt and skips the synthetic job. Timeouts need not occur in every run. A bounded wait does not prove safe timing. The Guardian and motion control do not use this experimental lock directly.

<!-- Approx. speech anchor D+742.85s; MUTEX +107.85s. -->

I remove both lock dependencies and restore Multimedia’s earlier budget. CPU placement did not change. Freedom from interference requires looking at platform resources as well as application dependencies.

<!-- PAUSE ~6.7s (already included in prepared audio; not spoken). -->

## 14. Save, restore and reload profiles — 12:44

<!-- Nominal scene 12:44–13:50 from D. -->

```auto-apps-demo
at 764 SYNC:PROFILES
at 764 VIEW:RESOURCE
at 767 SAVE:presentation-isolated
at 768 HOLD:6
at 781 LOAD:presentation-baseline
at 782 HOLD:6
at 803 LOAD:presentation-isolated
at 804 HOLD:6
```

<!-- SYNC (not spoken): PROFILES: At SYNC PROFILES, start PROFILES and press D. -->

<!-- Approx. speech anchor D+764.33s; PROFILES +0.33s. -->

The resource settings are confirmed. I save the isolated configuration under a new profile name, presentation isolated. Look for the confirmation. The original baseline is retained separately, so we can reproduce both setups without manually entering each setting again.

<!-- Approx. speech anchor D+781.80s; PROFILES +17.80s. -->

I reload the original baseline. The Controller applies the configuration through resource agents and confirms the individual changes. Observe how the requested settings and the effective values return to the original configuration. A profile reproduces a test setup, not its measurements. The vehicle remains parked.

<!-- Approx. speech anchor D+803.33s; PROFILES +39.33s. -->

Finally I reload the isolated profile. On Root these profiles are text files under /etc/auto-apps. They can be maintained with the application source, packaged into an image and reused in integration tests. The boot defaults are not overwritten.

<!-- PAUSE ~6.9s (already included in prepared audio; not spoken). -->

## 15. Deployment and local fallback — 13:50

<!-- Nominal scene 13:50–14:55 from D. -->

```auto-apps-demo
at 830 SYNC:DEPLOYMENT
at 830 SLIDE:deployment
at 832 HOLD:6
at 860 PREFETCH:SLIDE:fallback
at 865 SLIDE:fallback
at 867 HOLD:6
at 894 WAIT:PARK
```

<!-- SYNC (not spoken): DEPLOYMENT: At SYNC DEPLOYMENT, start DEPLOYMENT and press D. -->

<!-- Approx. speech anchor D+830.40s; DEPLOYMENT +0.40s. -->

Under the hood, Engine, Sensors and Controller run in Root containers. QM has its own systemd instance under qmc and crun; the multimedia application and vSomeIP router run there. Services use local Unix-domain sockets across the partition boundary. Resource tuning is delegated to restricted native agents in Root and QM, rather than exposing the host systemd bus. File permissions and SELinux contribute to protection; the effective authorization boundary must be verified.

<!-- Approx. speech anchor D+865.52s; DEPLOYMENT +35.52s. -->

One dependency deserves particular attention: the common routing manager is in QM. Root processes can continue locally when QM is lost, but their SOME/IP route through that router disappears. Engine expects regularly renewed drive leases. Its local watchdog is designed to brake to standstill and PARK when valid renewal stops. We will test this on the isolated target.

<!-- PAUSE ~2.6s (already included in prepared audio; not spoken). -->

## 16. Root handoff: inspect the deployment — 14:55

<!-- Nominal scene 14:55–15:34 from D. -->

```auto-apps-demo
at 895 SYNC:ROOT_HANDOFF
at 895 HOST:ROOT
at 909 HOST:QM
```

<!-- SYNC (not spoken): ROOT: At SYNC ROOT_HANDOFF, finish DEPLOYMENT and press D without audio. At [SYNC ROOT] with the Root list visible, start ROOT and press Enter. -->

<!-- Approx. speech anchor D+895.44s; ROOT +0.44s. -->

Here are the containers running in Root. Notice that Engine, Sensors and Controller are separate processes. The list shows what is deployed on this target.

<!-- PAUSE ~3.4s (already included in prepared audio; not spoken). -->

<!-- SYNC (not spoken): QM: At [SYNC QM] with QM list visible, start QM and press Enter. -->

<!-- Approx. speech anchor D+909.42s; QM +0.42s. -->

And here are the containers inside QM, including the multimedia service and routing manager. The two native resource agents mediate allowed systemd operations and enforce target and value restrictions. This is a configurable deployment. The next experiment tests a particular failure, rather than claiming that every possible failure is covered.

<!-- PAUSE ~2.6s (already included in prepared audio; not spoken). -->

## 17. Isolated fault injection and observed fallback — 15:34

<!-- Nominal scene 15:34–15:57 from D. -->

```auto-apps-demo
at 934 HOST:DRIVE
at 956 HOST:STOP_QM
at 957 HOST:JOURNAL
```

<!-- SYNC (not spoken): DRIVE: At [SYNC DRIVE], start DRIVE and press Enter. After that, no terminal input. Wait silently after the clip; QM stop follows automatically. -->

<!-- Approx. speech anchor D+934.51s; DRIVE +0.51s. -->

We launch a fresh driving-only client from confirmed PARK. The supervisor must observe a recent positive speed in the Root journal before permitting the fault. It must not stop QM just because a timer has elapsed. Watch the actual speed and the confirmed driving state.

<!-- PAUSE ~3.8s (already included in prepared audio; not spoken). -->

<!-- SYNC (not spoken): EVIDENCE: Only when PRESENTATION:PASS and [SYNC EVIDENCE] appear, start EVIDENCE; no key. On failure or no result, use NOT_VERIFIED. -->

<!-- Event-triggered EVIDENCE +0.41s. -->

The Root journal now supplies the evidence. Look for the lease-expiry message, subsequent stationary PARK telemetry and a still active Engine service. This demonstrates the observed local response to this specific communication loss, not a worst-case reaction time.

## Conclusion — only after verified Root evidence

![Summary](../images/presentation-summary.svg)

<!-- SYNC (not spoken): SUMMARY: After EVIDENCE, show summary illustration and start SUMMARY. -->

<!-- Event-triggered SUMMARY +0.52s. -->

We have seen three related aspects of functional safety engineering: a control authority can constrain the requests of another function; platform configuration and application dependencies can affect timely execution; and an appropriate local fallback must remain available when communication fails.

<!-- Event-triggered SUMMARY +20.68s. -->

The practical aim of Auto Apps is to make these dependencies observable, to capture comparable evidence, and to turn experimental configurations into repeatable integration profiles. We can use these mechanisms to investigate the capabilities and limits of a software-defined platform. They do not replace a safety concept, verified requirements, or qualification of the complete system. Thank you.

## Alternative conclusion — NOT VERIFIED

The three CPU measurements show how platform configuration can change the distribution of timing interference. The parking example shows why an independent authority must constrain application requests. We have also examined a shared resource dependency. The intended local response to loss of QM is a separate experiment that has not been demonstrated in this run. These observations help investigate the platform, but they do not establish a complete safety argument or worst-case guarantees. Thank you.

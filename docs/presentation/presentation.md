# Auto Apps — Exploring a shared in-vehicle computing platform

> Open [the external deck](external-slides.html) on the presenter’s machine. Advance it on the spoken cues. Show the terminal throughout the live run. The embedded slides advance automatically. See [playback and rehearsal](audio-chapters.md).

> The times below follow v2-02. CLIENT_START, CONTROLLER_PIN and QM contain revised live commentary. The older recording differs in those chapters. Keep the seven-second pause before the first CPU table when reading live.

## Introduction

> External slide 1 · Agenda — User interface and communication / Controller and configuration / Deployment and failure / Applications and next steps

> **INTRO** · Event · 179.1 s · calibrated

Welcome to the Auto Apps demo session!

Embedded systems are now powerful enough to run intelligent assistance and increasingly autonomous applications. At the same time, functions that used to require dedicated control units are being shifted to shared, high-performance computing platforms.

This changes the technical challenges. We aim for close collaboration between functions, but must not allow one function to interfere with another to the point that its requirements are no longer met. In a software-defined vehicle, infotainment and driving functions require access to the same computing platform, yet their requirements regarding timing and reliability can vary greatly.

“Auto Apps” is a small-scale model for the practical investigation of this problem.

We have divided the presentation of Auto Apps into four parts:

First, I will demonstrate the user interface and the Interference Monitor. We’ll also learn about the communication and command flows between the components.

In the second part, I’ll introduce the controller, which can be used to examine and modify the details of the system configuration. I’ll conduct three experiments that illustrate how these configuration settings interact.

In the third part, I’ll highlight a few details at the system level and conduct one final radical experiment.

Finally, I’ll place the Auto Apps demo in a broader context and provide an outlook on possible next steps.

Next slide, please.

> External slide 2 · docs/images/mixed-criticality-demo.png

Before we begin the program, I’d like to briefly introduce the architecture of our Auto Apps demo.

The platform on which the Auto Apps demo runs is AutoSD from the CentOS Automotive SIG. AutoSD is the upstream project for the Red Hat In-Vehicle Operating System. Built on Red Hat Enterprise Linux, the In-Vehicle Operating System is certified as a Safety Element out of Context under ISO 26262 to support ASIL B applications on specified hardware. That certification does not extend to our AutoSD demo.

To separate safety-critical and non-critical applications, the system is divided into two partitions.

“Root,” shown in red on the left, contains the engine, sensors, and control systems. “QM,” shown in blue on the right, encompasses the infotainment system and the shared SOME/IP router. Both domains share a Linux kernel and the hardware. We will examine cooperation, resource conflicts, and local fallback behavior. This is a technical experiment, not a certified vehicle control system.

I’ll now switch to the live demo.

## 1 · The user interface and communication between components

### Radio and the Interference Monitor

> Live · multimedia client, radio, monitor

> **CLIENT_START** · 00:00 · 424.8 s · calibrated

The Root supervisor now launches the multimedia client in QM. The demo starts automatically.

For most of this session, I’ll be navigating within the user interface of this multimedia client. We deliberately chose not to include a polished graphical user interface. This demo is about technology, not aesthetics.

Some of you will recognize the look and feel of this simple radio simulation. It comes from Alexander Larsson’s demo for vSomeIP communication between Root and QM. The Auto Apps demo is a further development of that original idea.

Below the station, title and volume is the status bar. On the far left we see the driving mode and actual speed. I can request slow or fast forward motion, halt, park, or reverse. The Engine calculates the speed using a physical model. Next comes the command. Normally I enter it on the keyboard. Today the commands come from a script. You can follow its progress on the right. In between, we see the status of the Engine, Sensors and radio.

I start with the vehicle parked and drive off in SLOW mode. Watch the speed increase as the vehicle accelerates.

Now I switch to FAST mode. The Engine worker requires twice as much processor time. It shares a core with the Multimedia worker. If the simulated radio decoder takes too long, the letters in the song title start to get jumbled.

Using the Interference Monitor, we can check what happened. This monitor is the first major extension of the simple radio application. For now, let’s focus on the first column, Engine, and the last column, Multimedia.

Look at CPU share in the fifth data row and Overrun events in the seventh. Near the bottom you’ll find CPUWeight, Allowed CPUs and Memory max.

In FAST mode, the Engine requests eighty milliseconds of CPU time every hundred milliseconds. Compare that with the measured CPU share.

If decoding takes too long, the radio may show garbled characters and a CPU warning. Let’s slow down. The Engine now requests forty milliseconds per period. Watch whether the radio recovers.

### Video and the Parking Assistant

> Live · Video catalog and playback

I’ve also implemented video playback in the Auto Apps multimedia system. Here’s the catalog. I’ll select a clip.

What at first glance appears to be a superfluous gimmick proves to be a valuable architectural decision as our demo progresses. The video frames are generated individually in the multimedia server and transmitted to the client via vSomeIP. The client handles input and displays the frames. The server does the decoding.

With the radio, we saw how the load on one component can affect another. Now I’d like to show you two examples where we deliberately want one component to influence the behavior of another. In each case, pay attention to who supplies the information and who makes the decision.

Watch what happens when I accelerate. FAST appears first. The client replaces the video with a warning when we reach thirty kilometers per hour.

When the speed drops below thirty, playback resumes. Infotainment reacts to telemetry rather than controlling the vehicle. Next, let us see a more interesting form of cooperation.

I stop and park, establishing a new virtual parking scene. The model now has a fixed obstacle behind the vehicle.

Let’s look at a slide showing who controls the next move.

> Embedded · parking

The diagram shows three roles. The QM client requests a driving mode and displays the camera. Root Sensors provide four rear clearance measurements. The Root Controller limits reverse speed; Engine enforces that limit. When we reverse, watch speed and distance fall. This is the distinction between an application request and authority over motion.

The video frames came from Multimedia. The rear camera images come from Sensors. We can display both in the same client. But would you want the car’s ability to stop to depend on that client displaying the next frame?

Let’s return to the demo.

> Live · Reverse, protective stop, repeated request and forward clearance

I request reverse. Watch the speed and the clearance.

The Controller limits reverse speed. The Engine calculates the motion. Look at the remaining clearance.

PA STOP is latched. The vehicle is stationary. Another reverse request must not restart motion.

I am trying to reverse again. The camera and PA STOP indication remain visible. Neither the repeated input nor a new reverse lease may clear this protection.

I acknowledge standstill, then request forward motion.

As we move away, the inhibit releases with sufficient forward clearance. The camera stays visible until the clearance increases, then returns to the monitor. This is a simplified simulation, not a verified stopping-distance guarantee.

That concludes the first part. In the video example, the Engine tells the client what the vehicle is doing, and the client decides what to display. In the parking example, the client tells the Controller what I’d like the vehicle to do. The Controller can refuse that request. And the speed we see on the display tells us what the Engine actually did.

## 2 · The Controller and system configuration

### What can we measure and change?

The parking example leaves us with a question. Even if the Controller makes the right decision, what if it makes that decision too late? In the second part, I’d like to examine what our platform can tell us about timing and what we can do about it.

Back to the systems engineer’s perspective. The monitor separates CPU and memory health, communication, and service availability. These are different dimensions. Healthy communication does not prove that a periodic job met its deadline.

Let’s look at a slide that explains why we need several different timing measurements.

> Embedded · timing

Consider a periodic job requiring forty milliseconds of actual CPU time. Elapsed time can be longer because the worker was not scheduled, was blocked, or waited for a resource. Even job release can be late. Work threshold overruns, cycle deadline misses and skipped jobs are distinct worker-level measurements, not end-to-end parking response times.

Let’s return to the demo and see which of these measurements are available.

The demo now authenticates automatically to open the Controller.

> Live · Wait for the Controller CPU view.

> **CONTROLLER_PIN** · 07:04.8 · 105.2 s · calibrated

Here is the detailed Controller CPU view. Compare Engine and Multimedia. You’ll recognize CPU share from the Interference Monitor. Just below it, Work misses count jobs that ran too long. Cycle misses count missed deadlines. In both rows, read the latest window first, then the total since service startup.

Let’s look at a slide that brings us back to the Parking Assistant. Which of these components do we particularly need to protect?

> Embedded · guardian

The parking example illustrates a more general architectural idea. As applications become more autonomous, their decisions can introduce new risks. We want an independent control authority to observe their behavior and constrain their actions. Root can monitor and restrict QM, but the control authority must itself be protected from interference. A partition boundary alone does not establish that protection. Engine also has a local lease watchdog that does not depend on continued communication.

Next slide, please. Let’s see which settings we can use to investigate that problem.

> Embedded · resources

That brings us to the Resource Guard. There are two kinds of configuration: synthetic application demand, such as a work budget, and actual platform rules, such as CPU weight, CPU affinity and memory limits. The Controller exposes both. A requested workload is not an allocation.

Let’s return to the demo and take a look at those settings.

> Live · Resource Guard, then tuning

The Resource Guard is initially read-only. Changing settings requires a separate tuning grant. The demo handles this second authentication automatically.

> **TUNING_PIN** · 08:50 · 63.8 s · calibrated

Tuning is now unlocked. The local PIN protects interactive operation; it is not server-side authentication for SOME/IP. The indicator also distinguishes a granted session from unsaved changes.

So we can vary the workload and the platform settings independently. I’ll start by saving our original configuration.

### Three CPU experiments · Scheduling and processor placement

This is our presentation baseline. The profile stores settings, not measured counters or vehicle state. We will restore it later.

I raise Multimedia’s peak CPU budget to fifty milliseconds. With radio-only playback its nominal work is twenty-five milliseconds per period. Engine in FAST mode requests eighty. Together that is one hundred and five milliseconds per hundred-millisecond period, before overhead.

We’re five milliseconds short in every period. What can we achieve by changing the scheduling policy, and when do we need another core?

Let’s put the three configurations on a slide.

> Embedded · cpu

> **CPU** · 09:53.8 · 215 s · calibrated

Here is the experiment. A uses QM idle scheduling on a shared core. B changes only QM CPU weight to thirty-one. C keeps that weight but moves Multimedia to CPU zero; Engine stays on CPU one. Driving mode and work budgets remain the same. We capture three thirty-second windows. The results are observations, not predetermined targets.

Let’s return to the demo for the first measurement.

> Live · A

The live monitor is back. We reset the local counters and begin the first measurement with QM in idle scheduling mode.

Idle is a scheduling mode. It gives the radio no fixed percentage of the CPU. The two workers compete for the same core. Watch the overrun counters while we collect thirty seconds of samples. Both services may still be delivering events as the counters rise.

<!-- PAUSE 7s additional time for measurement A -->

Let’s see the figures on a slide.

> Embedded · cpu-comparison A

Here’s our baseline. Look at the work misses for Engine and Multimedia.

Back to the demo.

> Live · B

In the monitor, I change QM CPU weight to thirty-one. Look at the request and its confirmed readback.

Thirty-one is a relative scheduling weight. Actual CPU time depends on other runnable tasks and the cgroup hierarchy.

The second window holds workload and driving state fixed. Watch whether the distribution of misses changes. Giving QM more opportunities may improve Multimedia’s timing, but can reduce the time available to Engine. A scheduling weight alone cannot remove contention.

Let’s compare the two runs on the next slide.

> Embedded · cpu-comparison A and B

Compare CPU share, work misses and cycle misses. More CPU time alone does not guarantee timely execution.

Let’s return to the demo and change the processor assignment.

> Live · C

For the third experiment I change Multimedia’s CPU affinity. A bitmask of one selects CPU zero. Engine remains on CPU one, represented by mask two. Look for the confirmed value.

The workload stays the same. Direct competition for a single logical CPU is reduced. Let’s watch the third measurement.

Containers alone do not provide temporal isolation. CPU placement can reduce direct scheduling contention, but shared caches, memory, kernel paths and explicit application dependencies remain. CPU weight and affinity are real platform mechanisms. In a safety concept, the permissible configurations and their effects must be assessed, not merely assumed.

Let’s look at the results of all three experiments on one slide.

> Embedded · cpu-comparison A, B and C

Compare all three windows: work misses, cycle misses and skipped jobs. These observations are evidence from this execution, not worst-case guarantees.

The comparison between A and B tells us how the two workers shared a scarce resource. From B to C, we changed the amount of processing capacity they could use simultaneously. That’s why it matters which two columns we compare.

Let’s return to the demo.

### A shared lock on separate cores

> **MUTEX** · 13:28.8 · 141.2 s · calibrated

We slow down and park with the workers still on separate cores. Have we achieved freedom from interference just by assigning separate cores?

Let’s look at a slide showing why one worker might still have to wait.

> Embedded · mutex

Imagine two people with separate computers who need the same tool. If one holds it, the other waits. Here we model that with a cross-partition mutex. Multimedia’s peak budget increases to one hundred milliseconds. In PARK, Engine requests forty milliseconds and radio-only Multimedia fifty. We introduce a lock dependency without changing CPU placement.

Let’s return to the demo and look at the waiting times.

> Live · Shared Mutex

Here’s the Shared Mutex view. Both modes are off. The lock is available to both workers.

I enable blocking mode for both workers while the CPU cores remain separate. Look at the configured modes, current and maximum wait times, ownership and contention counters. A shared application resource can cause interference without CPU competition. Whether contention occurs depends on when the workers acquire the lock. The counters are source lifetime totals, not local monitor counters.

I switch Engine to timed mode with a fifty-millisecond wait budget. Multimedia stays blocking. If acquisition times out, Engine abandons the attempt and skips the synthetic job. Timeouts need not occur in every run. A bounded wait does not prove safe timing. The Guardian and motion control do not use this experimental lock directly.

I remove both lock dependencies and restore Multimedia’s earlier budget. CPU placement did not change. Freedom from interference requires looking at platform resources as well as application dependencies.

Think back to the off-CPU time in the Controller. If the Engine was waiting for this lock, giving it a higher scheduling priority wouldn’t release the lock. We need to know what it was waiting for before we decide which setting to change.

### Saving and restoring a configuration

If a colleague wanted to reproduce what we’ve just seen, what would I need to send them? Let’s go back to the Resource Guard.

> Live · Save the isolated profile, load the baseline, reload the isolated profile.

> **PROFILES** · 15:50 · 94 s · calibrated

The resource settings are confirmed. I save the isolated configuration under a new profile name, presentation isolated. Look for the confirmation. The original baseline is retained separately, so we can reproduce both setups without manually entering each setting again.

I reload the original baseline. The Controller applies the configuration through resource agents and confirms the individual changes. Observe how the requested settings and the effective values return to the original configuration. A profile reproduces a test setup, not its measurements. The vehicle remains parked.

Finally I reload the isolated profile. On Root these profiles are text files under /etc/auto-apps. They can be maintained with the application source, packaged into an image and reused in integration tests. The boot defaults are not overwritten.

That concludes the second part. We started with a garbled song title. We now have a way to investigate the timing of the workers, distinguish competition for a processor from waiting for a shared resource, and give a colleague the configuration needed to repeat a measurement. We’ll come back to those profiles in the final part.

## 3 · Deployment and loss of communication

### What runs where?

For the third part I’d like to look at the system the client is running on. How would we know what the Engine was doing if the client disappeared?

Let’s look at a slide showing where the individual services run.

> Embedded · deployment

> **DEPLOYMENT** · 17:24 · 75 s · calibrated

Under the hood, Engine, Sensors and Controller run in Root containers. QM has its own systemd instance under qmc and crun; the multimedia application and vSomeIP router run there. Services use local Unix-domain sockets across the partition boundary. Resource tuning is delegated to restricted native agents in Root and QM, rather than exposing the host systemd bus. File permissions and SELinux contribute to protection; the effective authorization boundary must be verified.

Next slide, please. What happens to the command path if one partition disappears?

> Embedded · fallback

One dependency deserves particular attention: the common routing manager is in QM. Root processes can continue locally when QM is lost, but their SOME/IP route through that router disappears. Engine expects regularly renewed drive leases. Its local watchdog is designed to brake to standstill and PARK when valid renewal stops. We will test this on the isolated target.

Let’s return to the demo. This time we’ll look at the system from the Root shell.

> Live · Root container list

> **ROOT** · 18:39 · 12 s · calibrated

Here are the containers running in Root. Notice that Engine, Sensors and Controller are separate processes. The list shows what is deployed on this target.

> Live · QM containers, process labels, open descriptors and SIGTERM in tmux

> **QM** · 18:51 · 41.5 s · calibrated

And here are the containers inside QM. The client and server have separate containers. The client has exited. Above, Root can still see the server process and its security label. Below, we can inspect the files and sockets the server has open. Now I’ll start a temporary process inside QM. Watch for sleep in the process tree.

From Root, I can target just that process. Watch its entry in the upper pane as I send the termination signal. It disappears. The router and multimedia server keep running.

### What happens if we lose QM while driving?

So what happens if I completely shut down the QM partition while driving?

> Live · Isolated demo target only. Wait for the supervised drive and fault sequence. Leave the terminal untouched during the test.

> **DRIVE** · 19:32.5 · 17 s · calibrated

We start a fresh driving client from confirmed PARK. The supervisor must observe a recent positive speed in the Root journal before it can stop QM.

Watch the speed. When the client disappears, we’ll check the Engine’s own account of what happened.

> Wait for PRESENTATION:PASS and verified journal evidence. On failure skip both EVIDENCE and SUMMARY. Use the separate alternative ending below.

> **EVIDENCE** · Event · 41.4 s · calibrated

The Root journal now supplies the evidence. Look for the lease-expiry message, subsequent stationary PARK telemetry and a still active Engine service. This demonstrates the observed local response to this specific communication loss, not a worst-case reaction time.

That concludes the third part. The vehicle was moving when communication stopped. If the last driving command had remained valid indefinitely, the client would have had no way to change it through the failed route. Putting an expiry time on the command lets the Engine act locally.

## 4 · Applications and next steps

### From a parking request to an AI agent

Let’s bring the three parts of the demo together on one slide.

> External slide 3 · Summary. The terminal also displays the summary after verified evidence.

> **SUMMARY** · Event · 340.436 s · calibrated

We have seen three related aspects of functional safety engineering: a control authority can constrain the requests of another function; platform configuration and application dependencies can affect timely execution; and an appropriate local fallback must remain available when communication fails.

The practical aim of Auto Apps is to make these dependencies observable, to capture comparable evidence, and to turn experimental configurations into repeatable integration profiles. We can use these mechanisms to investigate the capabilities and limits of a software-defined platform. They do not replace a safety concept, verified requirements, or qualification of the complete system.

Next slide, please. Which of these ideas would still be useful if we took the car out of the picture?

> External slide 4 · AI agent requesting a move, independent controller checking aisle occupancy, warehouse robot reporting motion

Consider, for example, AI-supported assistance systems or autonomously operating agents. Here, the risk can stem not only from a controlled mechanical machine but also from the agent’s decisions and the actions it derives from them.

Imagine an AI agent organizing the transport of goods in a warehouse. It assigns a robot to pick up a pallet. On the way, the robot stops because someone has stepped into the aisle. From the agent’s point of view, a task is overdue. It may well issue the same instruction again.

Does that sound familiar? That’s exactly what I did when I asked the car to reverse a second time.

For the robot, I’d want a controller with access to the actual sensor readings to decide when the aisle is clear. I’d also want to see whether it can still make that decision in time while the AI agent is recalculating routes for the entire fleet.

You can ask similar questions about a building management system controlling ventilation, an energy management system switching loads, or an industrial robot working alongside people. In each case we have to decide which actions an agent may request, how we can independently check their consequences, and what should happen when information is missing.

That’s where I see an opportunity for supervising AI agents. We can start with one concrete action, identify who has the authority to carry it out, and test whether the limits we’ve set still hold when the agent repeats a request, consumes too many resources, or stops responding.

### From an observation to an integration test

Next slide, please. I’d like to show you where the two profiles we saved earlier fit into our development process.

> External slide 5 · Development environment, Tekton on OpenShift, Automotive Image Builder, Jumpstarter and test results

Imagine that tomorrow we change the video decoder. How would we find out whether that change affected the timing of the Engine? We could check out both versions, run the same video with the same driving sequence and the same resource profile, and compare the measurements.

The project includes application source code, unit tests and a Tekton pipeline with integration tests. On OpenShift, we can build the applications, assemble the system image with Automotive Image Builder, then deploy and validate it on a test target through Jumpstarter.

Earlier, I derived a configuration from the interactive experiments and saved it as a profile. The next step is to version such configurations and develop appropriate tests based on them. Full automation of all the Freedom-from-Interference experiments shown today is not yet part of the pipeline. However, it illustrates very well the direction in which the project can evolve.

In our second demo, we’ll open the development environment and follow a change through that process, from the source code to the test results on the target.

The useful outcome of today’s experiment is a question we can ask again with every new version of the software, together with a configuration that tells us how to run the test.

### Try Auto Apps

Next slide, please. Let me finish with an invitation.

> External slide 6 · [github.com/shetze/auto-apps](https://github.com/shetze/auto-apps)

With these examples, I’ve shown you only a small fraction of the possibilities offered by Auto Apps. The purpose of this demo is to explore the architecture of the Red Hat In-Vehicle Operating System and to provide a hands-on experience of its capabilities and limitations.

Because practical experience and collaborative development are important to us, we have released Auto Apps as open source. You can find it on GitHub at shetze slash auto-apps.

For example, you can also have the multimedia client—as a runaway process—consume CPU and RAM resources. You can investigate further combinations of resource parameters, compare different load profiles, and provoke the failure of individual services. From an observed disruption, you can thus derive a specific question for the development and integration of an application.

Here’s where I’d start. Leave the Engine and Multimedia on separate cores. Now increase the load in the client itself. If the picture starts to break up, can you tell from the monitor whether the server was late producing the frames or the client was late displaying them? What else would you need to measure?

Try Auto Apps for yourself. Pick a question from your own application, change one setting, and see what happens. I think that’s the best way to get a feel for the possibilities and the limits of the architecture of our Red Hat In-Vehicle Operating System.

Thank you.

## Alternative ending if the final test is unverified

The three CPU measurements show how platform configuration can change the distribution of timing interference. The parking example shows why an independent authority must constrain application requests. We have also examined a shared resource dependency. The intended local response to loss of QM is a separate experiment that has not been demonstrated in this run. These observations help investigate the platform, but they do not establish a complete safety argument or worst-case guarantees. Thank you.

## Executable sequence

```auto-apps-demo
# auto-apps-controls: 4
at 0 WAIT:READY
at 3 DRIVE:PARK
at 5 WAIT:PARK
at 6 CHECK:FACTORY
at 8 RADIO:ON
at 73 DRIVE:SLOW
at 75 WAIT:SLOW
at 81 DRIVE:FAST
at 83 WAIT:FAST
at 95.6 VIEW:MONITOR
at 140 DRIVE:SLOW
at 142 WAIT:SLOW
at 146.8 VIEW:VIDEO
at 148 WAIT:VIDEO_CATALOG
at 148.5 HOLD:4
at 154 ENTER
at 155.5 WAIT:VIDEO_FRAME
at 196.6 DRIVE:FAST
at 198 WAIT:FAST
at 198.5 HOLD:5
at 205.2 DRIVE:SLOW
at 207 WAIT:VIDEO_FRAME
at 218.5 VIEW:RADIO
at 219 DRIVE:HALT
at 223 WAIT:HALT
at 224 DRIVE:PARK
at 225.5 WAIT:PARK
at 227 PREFETCH:SLIDE:parking
at 231 SLIDE:parking
at 232 HOLD:6
at 273 VIEW:MONITOR
at 275.6 DRIVE:REVERSE
at 277.6 WAIT:CAMERA
at 286 WAIT:PA_STOP
at 287 HOLD:6
at 296.2 LEFT
at 298 WAIT:PA_STOP
at 299 HOLD:6
at 308 DRIVE:HALT
at 310 WAIT:HALT
at 312 DRIVE:SLOW
at 314 WAIT:SLOW
at 318 WAIT:CAMERA_CLEAR
at 352 DRIVE:FAST
at 354 WAIT:FAST
at 385 PREFETCH:SLIDE:timing
at 390 SLIDE:timing
at 392 HOLD:6
at 424.8 VIEW:CPU
at 424.8 SYNC:CONTROLLER_PIN
at 426.8 HOLD:6
at 449 PREFETCH:SLIDE:guardian
at 453.8 SLIDE:guardian
at 455 HOLD:6
at 489 PREFETCH:SLIDE:resources
at 494.2 SLIDE:resources
at 496 HOLD:6
at 519.4 VIEW:RESOURCE
at 521 HOLD:6
at 530 TUNE
at 530 SYNC:TUNING_PIN
at 532 HOLD:6
at 551 SAVE:presentation-baseline
at 552.5 HOLD:6
at 562 SET:MULTIMEDIA:CPU_MS:50
at 563.5 HOLD:6
at 589.8 PREFETCH:SLIDE:cpu
at 593.8 SLIDE:cpu
at 593.8 SYNC:CPU
at 595.8 HOLD:6
at 625.5 VIEW:MONITOR
at 626 RESET
at 626.5 MEASURE:0:30:A_Idle
at 658.5 WAIT:MEASURE:0
at 659.5 PREFETCH:SLIDE:cpu-comparison:0
at 660.9 SLIDE:cpu-comparison:0
at 661.6 HOLD:5
at 668 VIEW:MONITOR
at 668.5 BG:SET:QM:CPU_WEIGHT:31
at 669.5 HOLD:3
at 673.4 MEASURE:1:30:B_Weight31
at 705.4 WAIT:MEASURE:1
at 706.4 PREFETCH:SLIDE:cpu-comparison:0,1
at 708 SLIDE:cpu-comparison:0,1
at 709 HOLD:6
at 722.6 VIEW:MONITOR
at 723.2 BG:SET:MULTIMEDIA:AFFINITY:1
at 724.5 HOLD:6
at 736 MEASURE:2:30:C_Isolated
at 768 WAIT:MEASURE:2
at 771 PREFETCH:SLIDE:cpu-comparison:0,1,2
at 778 SLIDE:cpu-comparison:0,1,2
at 779 HOLD:8
at 808.1 VIEW:MONITOR
at 808.8 SYNC:MUTEX
at 808.8 DRIVE:SLOW
at 812 WAIT:SLOW
at 813.5 DRIVE:HALT
at 817 WAIT:HALT
at 819 DRIVE:PARK
at 820 WAIT:PARK
at 822 PREFETCH:SLIDE:mutex
at 824 SLIDE:mutex
at 826 BG:SET:MULTIMEDIA:CPU_MS:100
at 827.5 HOLD:6
at 853.8 VIEW:MUTEX
at 854.8 HOLD:5
at 861.5 BG:SET:ENGINE:SHARED_MUTEX:1
at 864 BG:SET:MULTIMEDIA:SHARED_MUTEX:1
at 865.5 HOLD:6
at 888.1 BG:SET:ENGINE:SHARED_MUTEX:2
at 889.5 HOLD:6
at 913 BG:SET:ENGINE:SHARED_MUTEX:0
at 916 BG:SET:MULTIMEDIA:SHARED_MUTEX:0
at 919 BG:SET:MULTIMEDIA:CPU_MS:50
at 920.5 HOLD:6
at 950 VIEW:RESOURCE
at 950 SYNC:PROFILES
at 952.5 SAVE:presentation-isolated
at 954 HOLD:6
at 967.5 LOAD:presentation-baseline
at 969 HOLD:6
at 989.5 LOAD:presentation-isolated
at 991 HOLD:6
at 1040 PREFETCH:SLIDE:deployment
at 1044 SLIDE:deployment
at 1044 SYNC:DEPLOYMENT
at 1046 HOLD:6
at 1081 PREFETCH:SLIDE:fallback
at 1086 SLIDE:fallback
at 1088 HOLD:6
at 1116 WAIT:PARK
at 1119 SYNC:ROOT_HANDOFF
at 1119 HOST:ROOT
at 1131 HOST:QM
at 1172.5 HOST:DRIVE
at 1189.5 HOST:STOP_QM
at 1190.5 HOST:JOURNAL
```

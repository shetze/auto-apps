<!--
Auto Apps full English presentation.
Non-spoken: Start on an isolated AutoSD Root host with the factory experiment settings,
working radio, at least two CPUs (0/1), fresh services and a video animation.
Run `radio --presentation presentation.md --allow-qm-stop` at the radio introduction.
Prepare the client in READY before the recording reaches its first [PAUSE].
Press D at audio 00:03:25.936 (the start of that pause). Cues are calibrated to
ElevenLabs_Auto_Apps_Demo-02.mp3 (duration 00:41:32.735), rounded to 0.1 s.
[PAUSE] is an observation/operation interval, not spoken text. The revised
recording provides 28 measured silence windows (5.1–25.7 s). This timing is
nominal: existing WAIT/ACK/PIN handling freezes the client timeline while
independent audio playback does not. Use supervised playback and resynchronize
when needed; see docs/PRESENTATION-AUDIO-TIMING.md. Do not assume a continuous
recording will remain in sync automatically.
PIN challenges pause the clock; authenticate manually, then press D.
Use D to correct pacing, A to abort the client part; Ctrl-C aborts the Root tail.
HOST cues only run in the explicit Root supervisor. QM is left stopped at the end.
Profiles presentation-baseline and presentation-isolated are intentionally reused.
-->

The enormous increase in computing power in end devices now enables an entirely new class of applications. Where devices once mainly measured, controlled, and regulated physical processes, they now increasingly provide intelligent assistance or operate autonomously.

This applies to our homes, industrial robots and equipment, the energy sector, medicine, defense, and, of course, the automotive industry. Alongside cybersecurity, functional safety is playing an increasingly important role.

At the same time, the architecture of these systems is undergoing a fundamental transformation. Functions that in the past each required their own control units with dedicated hardware resources are increasingly being integrated as software on a shared high-performance computing platform.

This presents an interesting challenge for manufacturers. On the one hand, these functions should be able to cooperate as closely as possible. On the other hand, they must not interfere with one another in ways that compromise their requirements.

It is precisely this tension that I would like to explore with you today using the Auto Apps demo. The example shows a fictional use case from the automotive industry. However, the fundamental principles can be applied to many other domains.

As end users, we want convenience, modern features, and performance. Safety is the foundation of our trust in the manufacturer.

Let’s imagine we’re getting into a modern, software-defined vehicle. We turn on the radio, put the car in reverse, and drive off. What could possibly go wrong?

From the system architect’s perspective, things aren’t quite that simple. On one hand, there are the powertrain, sensors, and functions whose reliable and timely behavior is critical to the vehicle’s safety. On the other hand, there are the radio, video, and other applications that we can do without in a pinch, but which are very important for comfort and purchasing decisions. And they’re all supposed to share the same high-performance computing platform.

This diagram illustrates the architecture of the Auto Apps demo. On the left, we see the drivetrain and sensor domain in Root; on the right, the comfort and infotainment domain in QM. Not all vehicle functions shown here are standalone applications in the demo. Drivetrain and braking, for example, are part of a simplified vehicle model; the transmission is not simulated as a standalone mechanical system. Heating and navigation are representative of other comfort functions.

The technical foundation of the demo is AutoSD from the CentOS Automotive SIG, along with a number of other open-source technologies. Auto Apps is designed to investigate platform mechanisms, application architecture, and observable interference. It is not a certified vehicle control system.

So much for the theory. Now I’d like to show you how it all works.

Here you can see an OpenShift Dev Spaces workspace with a terminal through which I’m accessing an AutoSD 10 instance. Auto Apps is running there. First, I’ll start the radio client.

[PAUSE]

```auto-apps-demo
# auto-apps-controls: 3
# D starts the timeline; verify the experiment baseline before driving
at 0.0 WAIT:READY
at 0.0 DRIVE:PARK
at 0.0 WAIT:PARK
at 0.0 CHECK:FACTORY
at 0.0 RADIO:ON
```

Those of you familiar with Alexander Larsson’s original demo will recognize this radio. A very minimalist infotainment system. But it offers everything you need for a drive: station selection, volume control, and a status bar that shows the system’s status at a glance.

The vehicle is in park mode. First, I set the volume to a comfortable level. Then I start driving. As you’d expect, I shift into reverse first.

[PAUSE]

```auto-apps-demo
# Reverse and automatic volume reduction
at 34.5 VOLUME:60
at 34.5 WAIT:VOLUME_60
at 34.5 DRIVE:REVERSE
at 34.5 WAIT:REVERSE
at 34.5 WAIT:VOLUME_30
```

Watch the status bar: when the Engine service reports REVERSE, the radio automatically reduces its volume to 30 percent. This is not a client-side trick. The Engine service publishes its operating state via SOME/IP, and the Multimedia service reacts to it.

The radio doesn’t need to know how the transmission works, nor does it need direct access to the sensors. It’s enough that the two components share a common communication interface and a common understanding of the information.

After reversing, I let the vehicle come to a stop and then drive forward. As soon as the vehicle leaves Reverse, the radio returns to the previously selected volume.

[PAUSE]

```auto-apps-demo
# Confirmed standstill before moving forward
at 83.4 DRIVE:HALT
at 83.4 WAIT:HALT
at 83.4 DRIVE:SLOW
at 83.4 WAIT:SLOW
at 83.4 WAIT:VOLUME_60
```

Now I’m accelerating. At higher speeds, the synthetic computational load of the drivetrain doubles in this model. The radio also requires CPU time. Both workers are currently using the same CPU core.

[PAUSE]

```auto-apps-demo
# Fast radio-only load
at 110.3 DRIVE:FAST
at 110.3 WAIT:FAST
```

When resources get tight, the radio’s display can become increasingly cryptic. This is not a transmission error. The strange characters indicate that the time available for the simulated radio decoder to execute is no longer sufficient. In this way, the demo makes interference visible—first, the impact of the powertrain on the radio.

I’ll now reduce the speed again.

[PAUSE]

```auto-apps-demo
# Return to slow driving
at 139.6 DRIVE:SLOW
at 139.6 WAIT:SLOW
```

This reduces the powertrain’s computational requirements. In the best-case scenario, the display recovers. If not, there’s already competition for resources even at low speeds. This, too, is an interesting result, the cause of which we can investigate in a moment.

Of course, the infotainment system can also play video. After all, we live in the age of the software-defined vehicle.

[PAUSE]

```auto-apps-demo
# Select and confirm server-side video stream
at 170.6 VIEW:VIDEO
at 170.6 WAIT:VIDEO_CATALOG
at 170.6 ENTER
at 170.6 WAIT:VIDEO_FRAME
```

What’s playing here is actually a small video stream. The animation is decoded in the multimedia service, and individual frames are transmitted to the client as SOME/IP events. The client renders them using ncurses.

Video playback places an additional computational load on the system. This raises an interesting question: Could the influence work in the opposite direction as well? Can multimedia, in turn, interfere with the execution of the powertrain functions?

Before I explore this question, I’d like to show you another reaction of the infotainment system. I’ll accelerate again.

[PAUSE]

```auto-apps-demo
# Fast-mode video warning
at 219.9 DRIVE:FAST
at 219.9 WAIT:FAST
```

In FAST mode, the video is suppressed and a warning message is displayed instead. The demo thus illustrates a simple mode-dependent application rule. The components react to the vehicle state reported by the Engine.

When I slow down again, playback resumes.

[PAUSE]

```auto-apps-demo
# Confirm video resumes on leaving FAST
at 242.4 DRIVE:SLOW
at 242.4 WAIT:SLOW
at 242.4 WAIT:VIDEO_FRAME
```

Now I’ll stop briefly, park in a new virtual parking scene, and prepare to reverse again.

[PAUSE]

```auto-apps-demo
# New stationary parking scene; keep video intent
at 255.1 DRIVE:HALT
at 255.1 WAIT:HALT
at 255.1 DRIVE:PARK
at 255.1 WAIT:PARK
```

As soon as I begin reversing, the rear-view camera will take over the display. It comes from an independent Sensors service in Root, which also simulates four ultrasonic sensors. The camera shows the front of the vehicle behind us. The displayed distances and the image follow the simulated movement of our car.

The demo features a simple physical vehicle model. Acceleration, braking, speed, and position are calculated. So the speed doesn’t simply jump to a new value when a driving mode is selected.

Now I’m going to do something you probably wouldn’t want to try with your own car. I’ll back up directly toward the vehicle behind me. Pay attention to the speed, the distance, and the status information from the Parking Assistant.

[PAUSE]

```auto-apps-demo
# Observe camera and protective stop
at 314.5 DRIVE:REVERSE
at 314.5 WAIT:CAMERA
at 314.5 WAIT:PA_STOP
```

Although I wanted to continue backing up, the Controller progressively limited the permissible reverse speed. Eventually, it commanded a stop. In this simulation, the vehicle came to a stop with clearance remaining between it and the obstacle.

And now I’ll simply try to keep backing up.

[PAUSE]

```auto-apps-demo
# Attempt to reverse against the latched protective stop
at 351.5 LEFT
at 351.5 WAIT:PA_STOP
```

That doesn’t work. The client indicates the protective stop, and the Guardian also rejects renewed attempts to reverse while the inhibit is latched. That’s exactly the point here.

The multimedia client merely formulates my driving intent. Located in the Root partition is the Drive Guardian, a component of the controller. The controller evaluates the driving intents. The Parking Assistant processes the distance measurements from the sensors, calculates a permissible reverse speed, and can prevent further reverse movement. The engine translates the approved commands into simulated acceleration and braking.

The controller still needs the distance measurements even if I don’t display the camera at all. The display for the driver and the evaluation for the control function are separate from one another.

This brings us to another class of applications: functions that monitor other functions and, if necessary, intervene in their execution. In this example, the monitoring function can override the driving request. Its safety-related significance stems from its task, not from the fact that a particular service has simply been labeled “Safety.”

By the way, I’m allowed to drive forward again.

[PAUSE]

```auto-apps-demo
# Confirmed forward departure and release of camera
at 431.9 DRIVE:HALT
at 431.9 WAIT:HALT
at 431.9 DRIVE:SLOW
at 431.9 WAIT:SLOW
at 431.9 WAIT:CAMERA_CLEAR
at 431.9 VIEW:RADIO
```

So far, we’ve seen three things: Vehicle functions can cooperate across service boundaries. They can monitor and limit the behavior of other functions. And their execution depends on shared resources.

What happens, then, if—of all things—such a monitoring function fails to execute in time? What good is the correct calculation of the necessary braking distance if the result isn’t available until after the vehicle has reached the obstacle?

I’d now like to look at the demo from a different perspective. Until just now, I was the driver. Let’s now put ourselves in the shoes of the systems engineer responsible for ensuring these applications function reliably.

For the end user, system safety is a given. For the systems engineers working on it, it’s a property that must be ensured through proper development and validation.

From this perspective, the radio’s behavior under high computational load in the drive system was an initial warning sign. What actually went wrong? Did the service fail? Did communication break down? Or did it simply lack the time to execute?

To investigate such questions, we built an Interference Monitor into Auto Apps during development. I’ll call it up now.

[PAUSE]

```auto-apps-demo
# Interference Monitor
at 522.6 VIEW:MONITOR
```

The Interference Monitor distinguishes precisely between these aspects. A service can be available and continue to deliver messages yet still fail to meet a timing requirement. So a green service indicator is not necessarily proof that everything is functioning on time.

In the factory profile, the engine requires 40 milliseconds of CPU time per 100-millisecond period when stationary and during slow driving. In FAST mode, it’s 80 milliseconds. The radio requires 12.5 milliseconds for its synthetic worker in basic operation and 25 milliseconds when video or camera display is active. Added to this are the actual communication, frame production, the work of the Linux kernel, and other processes.

In FAST mode with radio-only playback, the two synthetic workers thus nominally request 92.5 milliseconds of CPU time per 100-millisecond period on a shared CPU core. That doesn’t leave much headroom. These values are intentionally configurable work budgets. They allow us to examine different load profiles and the resulting interference scenarios.

In the “Overrun” row, we see a measured timing overrun. “Overrun Events” counts instances where the Engine and Multimedia workers exceed a defined work-interference threshold, whereas for Sensors it counts frame deadline violations. Exceeding such a threshold does not necessarily mean that the actual cycle deadline was missed.

For the systems engineer, it’s not just CPU utilization and memory consumption that are of interest. What matters is what these metrics mean for the timely execution of a function.

There’s also a more detailed view that I’d like to show you.

[PAUSE]

```auto-apps-demo
# Detailed timing view; first PIN challenge if necessary
at 640.8 VIEW:CPU
```

For example, a worker may receive the required 40 milliseconds of CPU time but still take significantly longer in the real world. The additional time is caused by scheduling, blocking, or other wait times. Not all of this time is automatically pure CPU contention.

The diagnostic tool therefore distinguishes between actual CPU work, time overruns during that work, delayed releases, missed cycle deadlines, and skipped jobs. If the guest provides scheduling statistics, we also see the time spent waiting on the run queue. If a measurement is unavailable, it is not simply displayed as zero.

The difference is crucial: functional safety is concerned not only with whether an application can perform calculations, but also with whether it finishes on time.

These worker measurements do not yet constitute a measurement of the Parking Assistant’s complete response chain. For such an analysis, factors such as the aging of sensor information, the decision-making time, communication, and the response of the simulated drivetrain would need to be considered together. Auto Apps is designed to enable precisely these kinds of in-depth investigations.

Before I move on to the actual resource experiments, I’d like to explain in more detail an aspect of the architecture that, in my view, is particularly interesting for the next generation of software-defined systems.

With the Red Hat In-Vehicle Operating System, we at Red Hat are taking a different approach to integrating applications of varying criticality than many traditional safety architectures.

In those architectures, the goal is often to separate applications of different criticality as much as possible, for example using a hypervisor. Even then, however, interference via shared hardware resources must still be investigated.

Some of the new use cases also give rise to a different requirement: the safety application should know as much as possible about the process it is monitoring and be able to intervene in its execution as precisely as possible.

Consider, for example, AI-supported assistance systems or autonomously operating agents. Here, the risk can stem not only from a controlled mechanical machine but also from the agent’s decisions and the actions it derives from them.

As users and as a society, we want to take advantage of the possibilities offered by this complex software. At the same time, we expect limits to be set on its actions and for compliance with these limits to be reliably monitored. For the system architect, this means providing a control authority that operates as independently as possible.

Remember the Parking Assistant. My driving request was transmitted by the multimedia client, but the controller was allowed to limit it. Control over the simulated vehicle movement remained with the drive system and its monitoring authority. This principle can be applied to other applications, even though Auto Apps have not yet implemented an AI safety architecture.

The architecture of the Red Hat In-Vehicle Operating System opens up interesting possibilities for realizing such an asymmetric relationship between applications. From Root, QM applications can be monitored, and their resources and scope of action can be limited. At the same time, it must be ensured that the monitored applications cannot unduly influence the control function.

This is not a guarantee that automatically follows from partitioning. The effective access restrictions, resource dependencies, and behavior in the event of errors must be examined for the specific architecture. An additional challenge is that the platform mechanisms are configurable. This provides the system integrator with flexibility in integration and runtime control. However, the permissible configurations and changes must also be taken into account in a safety concept.

The flexibility of this architecture is thus both its potential and a challenge for safety verification.

And that is precisely why, when developing Auto Apps, we integrated another function into the controller in addition to the Drive Guardian: the Resource Guard.

I’d now like to show you the options this gives the system integrator for influencing how the applications interact.

The controller initially provides a read-only observation interface. Anyone who wants to change settings must explicitly unlock tuning with a second authentication step. I’ll do that now.

[PAUSE]

```auto-apps-demo
# Explicit tuning grant; second PIN challenge if necessary
at 944.6 VIEW:RESOURCE
at 944.6 TUNE
```

The small color indicator displays the status of the user interface: monitoring, tuning mode enabled, or changes that have been confirmed but not yet saved. The PIN serves to protect interactive operation here. It is not server-side authentication for SOME/IP commands.

There are two categories of control parameters. On the one hand, I can modify the synthetic requirements of the applications—their CPU usage, memory allocation, and mutex dependencies. On the other hand, I can modify the platform’s actual resource rules: CPUWeight, AllowedCPUs, and MemoryMax.

One refers to the load that an application requests. The other refers to the conditions under which this load may be executed.

I would like to demonstrate this using two experiments that build on one another.

The outer QM partition initially runs with CPUWeight set to “idle.” When the drive requires computing time, the less important application should take a back seat. “idle” is a scheduling mode, not a fixed percentage.

The hypothesis for the first experiment is: By changing the scheduling policy, it is possible to influence which application experiences time overruns when competing for CPU time.

To make the competition more visible, I’ll first save the original configuration as a baseline and then raise Multimedia’s peak CPU budget to 50 milliseconds. With radio-only playback, this means 25 milliseconds of synthetic CPU work per period, alongside the Engine’s 80 milliseconds in FAST mode. The nominal demand on the shared CPU core is now 105 milliseconds per 100-millisecond period, before any additional overhead. I’ll keep this driving state and workload constant during both measurements. First, I’ll observe the system with the existing scheduling rules.

[PAUSE]

```auto-apps-demo
# Baseline observation window; save original first
at 1079.1 VIEW:RESOURCE
at 1079.1 SAVE:presentation-baseline
at 1079.1 SET:MULTIMEDIA:CPU_MS:50
at 1079.1 DRIVE:FAST
at 1079.1 WAIT:FAST
at 1079.1 RESET
at 1079.1 VIEW:MONITOR
```

Right now, QM is supposed to take a back seat when there’s competition. Now I’m changing QM’s scheduling weight and increasing the value to 31.

[PAUSE]

```auto-apps-demo
# Confirmed QM scheduling weight (not a percentage)
at 1109.1 VIEW:RESOURCE
at 1109.1 SET:QM:CPU_WEIGHT:31
```

If you look closely, you may notice that the user interface does not immediately report the requested value as effective. The request is sent to the Controller, processed there, passed on to systemd via the Resource Agent, and the effective value is reported back.

I have thus given QM a relative weight, not an allocation of 31 percent of the CPU. The actual computing time QM receives depends on the competing tasks and the entire cgroup hierarchy.

I’m now starting a new measurement period of the same nominal duration, under otherwise identical conditions.

[PAUSE]

```auto-apps-demo
# Observation window after weight change
at 1156.3 RESET
at 1156.3 VIEW:MONITOR
```

Now we can compare how the disruptions are distributed. If multimedia is given more opportunities to run when there is competition, its situation may improve. At the same time, the engine worker may also fail to meet a time requirement. We can see from the monitor whether and to what extent this actually happens on this system.

Even if the change does not yet have a noticeable effect, this is still an insight. A higher CPUWeight does not in itself create CPU contention. In a separate experiment, the load can be increased, and the effect of the scheduling policy can then be compared.

The radio and the engine run in different containers—but they share a scheduler and, in this configuration, a single CPU core. Containers alone do not provide temporal isolation.

For the second experiment, I’m changing a fundamental property of the initial configuration. The drive unit does not necessarily have to share its CPU with the multimedia server.

For the demo, this shared allocation was deliberately chosen to demonstrate the effects of contention. In a realistic scenario, the system integrator would, after analyzing the requirements, sensibly separate the critical workload more effectively from the non-critical applications.

What if the competing workers were assigned different CPU cores? The hypothesis is that this would reduce direct CPU contention and the associated disruptions.

I leave the Engine on CPU 1 and move Multimedia to CPU 0. To do this, I don’t have to change a single byte of application code. I simply change the CPU affinity through the platform. Then I start a new measurement period.

[PAUSE]

```auto-apps-demo
# Separate CPU cores; repeat observation window
at 1282.6 VIEW:RESOURCE
at 1282.6 SET:MULTIMEDIA:AFFINITY:1
at 1282.6 RESET
at 1282.6 VIEW:MONITOR
```

If direct CPU contention was the dominant cause, we should now see fewer disruptions. If the improvement is smaller than expected, the diagnostics and the remaining system overhead will provide clues to other causes.

This provides the system integrator with a practical mechanism for reducing interference, but it does not yet guarantee temporal isolation. Interrupts, kernel work, memory bandwidth, cache, and, if applicable, the test system’s hypervisor remain shared resources.

The existence of this controller highlights yet another distinctive feature of the system architecture: resource rules can be adapted to the respective load profile at runtime. This requires neither rebuilding the applications nor restarting the operating system.

In Auto Apps, a simple automatic control loop is even implemented. It monitors work overruns of the engine and can reduce the synthetic CPU budget of the multimedia service and gradually increase it again once recovery is sufficient. In the current implementation, it does not automatically change CPUWeight, affinity, or RAM limits.

For now, this is just one example of the possibilities a coordinating entity has in such a platform. In future applications, for example, functions that are temporarily not needed could free up resources for other tasks. For a safety-related application, the limits and consequences of such adjustments would need to be defined and evaluated in advance.

I have now distributed the two applications across different CPU cores, thereby reducing direct competition between them. Have we achieved “Freedom from Interference” with this?

Imagine two people who can work independently of one another. Each has their own desk and their own computer. Wonderful. But for a specific step in their work, both must use the same tool—and there is exactly one of them.

That’s exactly what we recreated in the demo using a shared mutex. When Multimedia holds the mutex, the Engine must wait for it to be released—even if it could actually work undisturbed on its own CPU core.

I’m now setting up an experiment with this shared mutex. I park the vehicle, keep the radio playing, and raise Multimedia’s peak CPU budget to 100 milliseconds for this experiment. In PARK, Engine requests 40 milliseconds and radio-only Multimedia requests 50 milliseconds of synthetic CPU work per period. First, I’ll let both workers run on their respective CPU cores without a shared lock dependency.

[PAUSE]

```auto-apps-demo
# Stationary radio-only shared-mutex baseline
at 1463.2 DRIVE:SLOW
at 1463.2 WAIT:SLOW
at 1463.2 DRIVE:HALT
at 1463.2 WAIT:HALT
at 1463.2 DRIVE:PARK
at 1463.2 WAIT:PARK
at 1463.2 VIEW:RESOURCE
at 1463.2 SET:MULTIMEDIA:CPU_MS:100
at 1463.2 VIEW:MUTEX
```

Now I’m introducing a single additional dependency between the applications. Both workers use the same mutex. The assignment to the CPU cores remains unchanged.

[PAUSE]

```auto-apps-demo
# Both workers BLOCKING; observe lock contention
at 1489.8 VIEW:RESOURCE
at 1489.8 SET:ENGINE:SHARED_MUTEX:1
at 1489.8 SET:MULTIMEDIA:SHARED_MUTEX:1
at 1489.8 VIEW:MUTEX
```

With both workers using the mutex, competition for the shared resource can once again lead to delays. In the diagnostics, we see the wait times and how often the lock was already occupied when accessed. Depending on the timing of the jobs, cycle deadlines may also be missed. The amount of contention is an observation, not a predetermined outcome.

Direct competition for CPU time is reduced, but at the same time, a dependency has arisen at the application level.

In the demo, the shared mutex affects the synthetic periodic workers. The Drive Guardian and the actual vehicle control system do not use this lock directly. A potential source of interference from a periodically executed function is intentionally modeled here.

The nature of this dependency can also be modified. For example, I can switch Engine to TIMED mode, with a nominal acquisition budget of 50 milliseconds, while Multimedia remains in BLOCKING mode. If Engine cannot acquire the lock within that budget, it abandons the attempt and skips the job in question.

[PAUSE]

```auto-apps-demo
# Engine TIMED, Multimedia BLOCKING
at 1569.3 VIEW:RESOURCE
at 1569.3 SET:ENGINE:SHARED_MUTEX:2
at 1569.3 VIEW:MUTEX
```

However, a limited wait time does not necessarily mean that the job will finish on time. And a skipped job is not automatically a safely executed job. That depends on what function this job fulfills and how the overall system handles the skip.

I’ll now remove the additional mutex dependency and restore the previous 50-millisecond Multimedia peak budget.

[PAUSE]

```auto-apps-demo
# Remove lock dependency and restore experiment budget
at 1604.3 VIEW:RESOURCE
at 1604.3 SET:ENGINE:SHARED_MUTEX:0
at 1604.3 SET:MULTIMEDIA:SHARED_MUTEX:0
at 1604.3 SET:MULTIMEDIA:CPU_MS:50
at 1604.3 VIEW:MUTEX
```

This is a central point of “Freedom from Interference”: The platform’s resource architecture and the applications’ dependencies must be considered together.

What I’ve just demonstrated here is, in principle, the experimental work of a system integrator. Starting with a specific application architecture, the integrator generates defined load scenarios, observes the system’s behavior, and uses this to develop a more suitable platform configuration.

The currently confirmed settings can be saved under a name and reloaded later. I’ll now save the configuration in which the two workers run on different CPU cores. Then I’ll reload the original baseline configuration and, after that, the isolated profile I just saved.

[PAUSE]

```auto-apps-demo
# Save isolated profile, restore original, reload isolated; wait for confirmation
at 1664.4 VIEW:RESOURCE
at 1664.4 SAVE:presentation-isolated
at 1669.4 LOAD:presentation-baseline
at 1674.4 LOAD:presentation-isolated
```

The profile is a simple text file located in the /etc/auto-apps/ directory on the Root system. It can be copied out of the demo instance and versioned along with the software in a Git repository.

A profile contains the platform and workload settings, not the current vehicle state or the overrun counters. A profile can be used to restore test setups, but not the measured values from a previous experiment.

The saved files survive normal service restarts. However, when reinstalling the image-based demo instance, they may need to be redeployed from the repository. The configuration for the next full system boot can also be specified under the name “defaults.” I’ll leave this setting unchanged for now.

In this way, insights gained experimentally can be incorporated into an automated development and integration process. I’ll come back to that at the end.

The vehicle is now in park mode. Time to take a look under the hood. I’ll show you how the architecture is actually implemented on the system.

```auto-apps-demo
# Finish client stage in normal PARK
at 1757.1 VIEW:RADIO
at 1757.1 WAIT:PARK
```

[PAUSE]

```auto-apps-demo
# Confirmed PARK handoff; inspect Root and QM containers
at 1757.1 HOST:ROOT
at 1760.1 HOST:QM
```

In Root, the engine, sensors, and controller run as separate Podman containers. The image manifest also specifies DLT logging there. In QM, multimedia, the vSomeIP routing manager, the Controller-QM agent, and logging are running. We can see which containers are actually running right now here on the system.

Root and QM share the same Linux kernel. QM forms its own resource domain, launched by qmc and crun, with its own systemd instance. The applications within it are again run using Podman.

Vehicle functions communicate via SOME/IP. The client sends its driving requests to the controller. The controller decides which driving commands may be passed on to the Engine. The Engine publishes the actual state that is being executed. Multimedia responds to this, Sensors provides its measurement values, and during maneuvering, it supplies the camera images. The services also provide their health telemetry; the Controller aggregates it.

In this installation, communication takes place via local Unix domain sockets, not via an external Ethernet bus. The shared IPC infrastructure is intentionally designed to enable precisely this cooperation across partition boundaries.

The sole vSomeIP routing manager is located in QM. This highlights an important architectural decision: Root applications can continue to run locally regardless of the startup or failure of the QM partition; however, a failure of the router interrupts SOME/IP communication via this path. Process availability is not the same as communication availability. For a real-world safety concept, such dependencies must be evaluated separately.

And how can the controller modify systemd settings from within a container?

When developing Auto Apps, we deliberately chose not to simply mount the host’s systemd D-Bus into the container. Instead, there are two native resource agents—one in Root and one in QM—with restricted Unix sockets. The Root agent is only allowed to modify the permitted properties of QM, Engine, and Sensors. The QM agent is responsible for multimedia; it is accessed via a SOME/IP proxy. Both check the destination, values, and peer permissions. File permissions and the SELinux policy protect the IPC paths.

These are real platform mechanisms whose effective protective effect must be verified in the specific installation. The local PIN and the configured SOME/IP client IDs do not, on their own, constitute a proven, non-bypassable authorization barrier.

To conclude the practical experiments, I’d like to return once more to the Parking Assistant and the monitoring architecture. So far, we’ve seen how different applications can cooperate with one another and influence each other in the process.

However, one question remains unanswered: What happens if a function is no longer available at all?

To address this, I’ll set off once more.

```auto-apps-demo
# Start fresh driving-only client from PARK; confirm positive speed in Root journal
at 1971.6 HOST:DRIVE
```

[PAUSE]

All user interaction takes place in QM. So what happens if I completely shut down the QM partition while driving?

[PAUSE]

```auto-apps-demo
# Explicit Root fault injection; fresh moving Engine sample required
at 1992.5 HOST:STOP_QM
```

QM has now been shut down, and the radio and its client are no longer available. This also interrupts SOME/IP communication through the shared routing manager.

The powertrain simulation, however, continues to run in Root. It expects valid driving commands to be renewed at regular intervals. If renewal stops, its local lease expires. Engine is implemented to initiate simulated emergency braking and transition to PARK once stationary. In the Root journal, we can observe whether Engine actually reports lease expiry and returns to PARK in this situation.

[PAUSE]

```auto-apps-demo
# Verify and display Root lease expiry and confirmed PARK
at 2043.3 HOST:JOURNAL
```

This highlights another important aspect of functional safety. A manufacturer does not necessarily have to ensure that all functions remain available under all conditions. Rather, the manufacturer must ensure that the overall system exhibits appropriate behavior even when functions fail.

In this model, coming to a stop is an intended response to the loss of valid driving commands. Local monitoring ensures that the response to this error does not depend solely on the availability of the client or the controller. The specified monitoring intervals vary depending on the operating mode; thus, the actual response under all conceivable load and error conditions has not been verified.

This brings us full circle. Using the Parking Assistant as an example, we’ve seen how a monitoring function can limit the driving requests of another application. The resource experiments have shown under which conditions the timely execution of functions can be compromised. And the final experiment illustrates why additional, suitable local fallback mechanisms are required.

With these examples, I’ve shown you only a small fraction of the possibilities offered by Auto Apps. The purpose of this demo is to explore the architecture of the Red Hat In-Vehicle Operating System and to provide a hands-on experience of its capabilities and limitations.

For example, you can also have the multimedia client—as a runaway process—consume CPU and RAM resources. You can investigate further combinations of resource parameters, compare different load profiles, and provoke the failure of individual services. From an observed disruption, you can thus derive a specific question for the development and integration of an application.

My goal with this demo is not to provide proof of functional safety. However, you have seen how relevant relationships can be made visible, causes analyzed, and various countermeasures investigated.

In my view, the true strength of this architecture lies in the combination of integration, observability, and controlled intervention. These are capabilities to explore for the next generation of software-defined systems.

Auto Apps is therefore not simply an infotainment demo. It is an open experimental platform for the development of mixed-criticality systems.

Because practical experience and collaborative development are important to us, we have released Auto Apps as open source. You can find it on GitHub at shetze/auto-apps.

The project doesn’t just contain the source code with unit tests for the applications. It also includes a Tekton pipeline with integration tests. On a properly configured OpenShift cluster, the demo can be built automatically, assembled into a system image using Automotive Image Builder, launched on a test target via Jumpstarter, and validated there.

Earlier, I derived a configuration from the interactive experiments and saved it as a profile. The next step is to version such configurations and develop appropriate tests based on them. Full automation of all the Freedom-from-Interference experiments shown today is not yet part of the pipeline. However, it illustrates very well the direction in which the project can evolve.

The development and integration process surrounding Auto Apps is the topic of another demo session. I’ll leave it at that for today. I hope I’ve been able to give you an idea of the possibilities the Red Hat In-Vehicle Operating System opens up for new high-performance computing applications, and I hope you enjoy experimenting on your own.

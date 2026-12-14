# Presentation narration — recording review, 2026-12-14

Basis: `2026-12-14 17-36-38.mp4` (931.243 s) and the existing v4 presentation manuscript and cue script from snapshot `20261214-160419`. Video inspected at approximately five-second intervals; timestamps are sampled observations, not frame-accurate transition times. The recorded audio track contains almost no signal above -40 dBFS (a few short signals at about 01:10 and 01:18–01:19, otherwise silence at that threshold); no usable narration was identified. The new voice timing is therefore a **provisional** plan at about 145 spoken words/minute, not a measured speech-to-video alignment.

## Usage

- `presentation-narration.txt` contains the revised English voice text with nonspoken `[PAUSE Ns]` and `[SYNC — ...]` instructions. Remove markers before submitting text to a speech synthesizer; insert the indicated silences into the generated audio, or use the provider's supported pause controls. Do not allow the marker text to be spoken. For reliable alignment, synthesize at least scene by scene, preferably at the anchors below; then measure each generated segment and pad to its target duration rather than blindly adding the proposed pause. If a segment is too long, shorten it or adjust the voice speed/cue plan. Values exclude any natural pauses already produced by the synthesizer.
- D=00:00 is the first line of scene 1, **not** the beginning of the opening narration. Start the audio segment and DemoRunner together. The introduction and conclusion are outside the scheduled sequence.
- At PIN challenges stop audio, enter the PIN manually and continue after D. Do not encode a fixed PIN-entry silence. Do not pause a measurement window; the demo treats this as an invalid experiment. At any unexpected DEMO:PAUSE, pause narration and re-align it to the indicated cue, rather than continuing through stale audio. The live motion/lease logic continues during a pause.
- After the root handoff re-anchor at HOST:ROOT. The host tail advances on its own clock; audio must follow actual host actions and evidence. Do not claim a successful fault test if guards fail or the evidence is absent. The recording ends during the driving-only continuation, before the scheduled QM stop and journal; those portions are proposed only.
- The executable cue fences in `presentation.md` are unchanged. `presentation.demo` needs no changes for this narration review. The pause comments do not execute actions.

## Sampled observations (MP4 time, approximate)

| Video time | Observed view / event | Narration decision |
|---|---|---|
| 00:00 | PARK, DEMO RUN | Start scene 1; intro external |
| 00:20 / 00:35 / 00:50 | SLOW / FAST / interference monitor | Keep action cues and describe effect during observation |
| 01:10 / 01:20 / 01:45 / 02:00 | Catalog / playback / FAST warning / playback resumes | Keep visual order; short viewing gaps |
| 02:30 | Parking architecture slide | Explain the four distances, limit, and stop before motion |
| 02:55–03:00 | REV with PA:LIM, then HALT at 60 cm and PA:STOP | Short motion cue, speak about latch after the stop |
| 03:20 / 03:35 / 03:40 | LEFT with motion still stopped / forward request / camera cleared | Align the retry and departure with actual states |
| 04:10 | Timing slide | Explain measurements before CPU view |
| 04:35–05:00 | First Controller PIN, then CPU view DEMO:PAUSE until D | Manual sync at D=04:34; no fixed pause |
| 05:20 / 05:50 | Guardian / resources slide | After resumption, runner about 25 s behind unpaused nominal clock |
| 06:15 / 06:25–06:35 | Read-only Resource Guard / tuning PIN and resume | Manual sync at D=06:01 |
| 06:45 / 07:00 / 07:20 | Save baseline / confirmed 50 ms / experiment slide | Keep distinct actions |
| 07:50–08:25 | A measurement then A comparison | Describe live observation, then look at snapshot |
| 08:35–09:25 | B intervention and measurement, A/B comparison | More CPU time is not necessarily fewer misses |
| 09:40–10:30 | C intervention and measurement, A/B/C comparison | Short comparison viewing pause; no hardcoded result |
| 11:00 / 11:25 | Mutex slide / diagnostic view | Explain shared resource before observation |
| 12:00 / 12:10 / 12:25 | BLOCKING/BLOCKING, TIMED/BLOCKING, Engine OFF | Discuss actual modes, not guaranteed contention or timeout |
| 12:45–13:40 | Resource view; save, load baseline, load isolated | Pause for confirmed readbacks; preserve operation order |
| 13:45 / 14:15 | Deployment / fallback slide | Keep conceptual explanation |
| 14:40 / 14:55 | Root / QM container lists | Re-anchor host clock |
| 15:20–15:31 | Driving-only client, SLOW, DEMO:DONE 2/2 | End of evidence; stop and journal not captured |

### Observed A/B/C comparison (~10:35)

| Metric | A: Idle | B: Weight 31 | C: Isolated |
|---|---:|---:|---:|
| Window (s) | 30.2 | 30.1 | 30.2 |
| CPU mask Engine / Multimedia | 2 / 2 | 2 / 2 | 2 / 1 |
| Engine CPU mean (%) | 80.0 | 76.2 | 80.0 |
| Multimedia CPU mean (%) | 17.8 | 22.9 | 25.0 |
| Engine work misses | 0 | 277 | 0 |
| Multimedia work misses | 221 | 278 | 0 |
| Engine cycle misses | 0 | 286 | 0 |
| Multimedia cycle misses | 221 | 260 | 0 |
| Engine / Multimedia skipped | 0 / 90 | 15 / 24 | 0 / 0 |

At the sampled TIMED view (~12:10), Engine's wait budget is 50 ms, its observed maximum wait is 2 ms and timeouts are zero; this does not demonstrate a timeout. The reusable narration describes the dependency and the meaning of the modes without promising a particular observation. If a reliably visible timeout is required, design a controlled overlapping lock-hold/acquisition experiment separately instead of lengthening narration or manufacturing evidence.

## Nominal spoken anchors (runner-relative, not MP4 wall-clock)

Estimated speech length uses whitespace word count at 145 words/minute and is not a voice measurement; numbers, abbreviations and natural phrasing can change it. The proposed explicit pauses allow roughly one second for natural phrasing and omit residual gaps shorter than two seconds. They round remaining slot budgets to seconds. The target slot is authoritative; pad the actual rendered speech to it. Manual sync durations are **not included**. The host-tail rows are provisional because the supplied recording does not cover the fault test.

| From D | Next anchor | Slot (s) | Est. speech (s) | Suggested pause (s) | First words / sync |
|---|---|---:|---:|---:|---|
| 00:00 | 00:17 | 17 | 15.3 | 0 | Here is the multimedia client on AutoSD 10.… **SYNC** |
| 00:17 | 00:30 | 13 | 12.0 | 0 | We start moving forward. Engine is a physical… |
| 00:30 | 00:48 | 18 | 17.0 | 0 | Now we accelerate. In FAST mode the synthetic… |
| 00:48 | 01:10 | 22 | 16.1 | 5 | The Interference Monitor distinguishes this effect from failed… |
| 01:10 | 01:21 | 11 | 8.7 | 0 | The client can also play ASCII video. Here… |
| 01:21 | 01:45 | 24 | 18.6 | 4 | Multimedia decodes the animation and publishes frames via… |
| 01:45 | 02:01 | 16 | 10.3 | 4 | Watch what happens when I accelerate. In FAST… |
| 02:01 | 02:16 | 15 | 11.2 | 3 | When the vehicle returns to SLOW, playback resumes.… |
| 02:16 | 02:28 | 12 | 10.3 | 0 | I stop and park, establishing a new virtual… |
| 02:28 | 02:54 | 26 | 21.9 | 3 | The diagram shows three roles. The QM client… |
| 02:54 | 03:01 | 7 | 3.7 | 2 | I request reverse. Watch the speed and the… |
| 03:01 | 03:10 | 9 | 6.6 | 0 | The Controller limits reverse speed; Engine integrates motion.… |
| 03:10 | 03:18 | 8 | 6.2 | 0 | PA STOP is latched. The vehicle is stationary.… |
| 03:18 | 03:31 | 13 | 11.2 | 0 | I am trying to reverse again. The camera… |
| 03:31 | 03:36 | 5 | 2.9 | 0 | I acknowledge standstill, then request forward motion.… |
| 03:36 | 03:52 | 16 | 14.1 | 0 | As we move away, the inhibit releases with… |
| 03:52 | 04:07 | 15 | 13.7 | 0 | Back to the systems engineer’s perspective. The monitor… |
| 04:07 | 04:30 | 23 | 21.9 | 0 | Consider a periodic job requiring forty milliseconds of… |
| 04:30 | 04:34 | 4 | 2.5 | 0 | Opening the Controller requires local authentication.… |
| 04:34 | 04:54 | 20 | 17.0 | 2 | Here is the detailed Controller CPU view. We… **SYNC** |
| 04:54 | 05:25 | 31 | 30.2 | 0 | The parking example illustrates a more general architectural… |
| 05:25 | 05:49 | 24 | 18.6 | 4 | That brings us to the Resource Guard. There… |
| 05:49 | 06:01 | 12 | 7.9 | 3 | The Resource Guard is initially read-only. We already… |
| 06:01 | 06:13 | 12 | 11.2 | 0 | Tuning is now unlocked. The local PIN protects… **SYNC** |
| 06:13 | 06:26 | 13 | 10.3 | 0 | First I save the current configuration as the… |
| 06:26 | 06:44 | 18 | 16.1 | 0 | I raise Multimedia’s peak CPU budget to fifty… |
| 06:44 | 07:14 | 30 | 23.2 | 6 | Here is the experiment. A uses QM idle… |
| 07:14 | 07:24 | 10 | 8.7 | 0 | The live monitor is back. We reset the… |
| 07:24 | 07:53 | 29 | 25.7 | 2 | Idle is a scheduling mode, not a fixed… |
| 07:53 | 08:02 | 9 | 4.1 | 4 | Here is the captured baseline. Compare the two… |
| 08:02 | 08:13 | 11 | 7.9 | 2 | I change QM CPU weight to thirty-one without… |
| 08:13 | 08:26 | 13 | 10.3 | 0 | Thirty-one is a relative scheduling weight, not a… |
| 08:26 | 08:53 | 27 | 24.4 | 0 | The second window holds workload and driving state… |
| 08:53 | 09:05 | 12 | 7.0 | 4 | Compare CPU share, work misses and cycle misses.… |
| 09:05 | 09:19 | 14 | 12.4 | 0 | For the third experiment I change Multimedia’s CPU… |
| 09:19 | 09:32 | 13 | 9.9 | 2 | The workload stays the same. Direct competition for… |
| 09:32 | 09:56 | 24 | 20.3 | 2 | Containers alone do not provide temporal isolation. CPU… |
| 09:56 | 10:10 | 14 | 8.7 | 4 | Compare all three windows: work misses, cycle misses… |
| 10:10 | 10:27 | 17 | 14.1 | 2 | I slow down and park while keeping the… |
| 10:27 | 10:53 | 26 | 21.9 | 3 | Imagine two people with separate computers who need… |
| 10:53 | 11:04 | 11 | 8.7 | 0 | The Shared Mutex view shows configured modes and… |
| 11:04 | 11:29 | 25 | 24.0 | 0 | I enable blocking mode for both workers while… |
| 11:29 | 11:53 | 24 | 22.3 | 0 | I switch Engine to timed mode with a… |
| 11:53 | 12:10 | 17 | 11.6 | 4 | I remove both lock dependencies and restore Multimedia’s… |
| 12:10 | 12:28 | 18 | 16.1 | 0 | The resource settings are confirmed. I save the… |
| 12:28 | 12:49 | 21 | 18.6 | 0 | I reload the original baseline. The Controller applies… |
| 12:49 | 13:10 | 21 | 15.7 | 4 | Finally I reload the isolated profile. On Root… |
| 13:10 | 13:42 | 32 | 29.4 | 0 | Under the hood, Engine, Sensors and Controller run… |
| 13:42 | 14:08 | 26 | 24.0 | 0 | One dependency deserves particular attention: the common routing… |
| 14:08 | 14:23 | 15 | 10.3 | 3 | Here are the containers running in Root. Notice… **SYNC** |
| 14:23 | 14:46 | 23 | 20.7 | 0 | And here are the containers inside QM, including… |
| 14:46 | 15:09 | 23 | 18.6 | 3 | We launch a fresh driving-only client from confirmed… |
| 15:09 | 15:27 | 18 | 16.6 | 0 | I deliberately stop the QM partition on this… **SYNC** |
| 15:27 | 15:46 | 19 | 15.7 | 2 | The Root journal now supplies the evidence. Look… **SYNC** |

Total nominal scheduled interval: 946 s (15:46), excluding introduction, conclusion, PIN/resynchronization and host execution delays. Estimated narration in the interval: 786.4 s; proposed explicit pauses: 77 s. Integer rounding and natural speech timing mean the estimates do not constitute an exact audio edit list.

## Alternative conclusion if the Root fault experiment is not completed

> The three CPU measurements show how platform configuration can change the distribution of timing interference. The parking example shows why an independent authority must constrain application requests. We have also examined a shared resource dependency. The intended local response to loss of QM is a separate experiment that has not been demonstrated in this run. These observations help investigate the platform, but they do not establish a complete safety argument or worst-case guarantees. Thank you.

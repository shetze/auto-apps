# Presentation narration — recording review, 2026-12-14

Basis: snapshot `20261214-192925` and `2026-12-14 17-36-38(1).mp4` (931.243 s). Both supplied recordings are byte-identical (SHA-256 `1ed7c923b3a56e166d46d6d307fde3de2ee653c7ea03836e6d3d163e999687ab`). There is no usable continuous narration in the AAC track. The timing below is based on sampled screen transitions and manuscript estimates, **not measured audio alignment**. The recording ends before the QM stop and Root evidence.

## Usage

Follow [audio-chapters.md](audio-chapters.md) for precise operator steps. Clean per-chapter speech inputs and a paragraph-level pause/anchor manifest are in `audio-chapters/`. The `presentation-narration.txt` file is the annotated master. Do not speak PAUSE/SYNC markers. Render paragraphs or chapters, measure actual durations, then pad/adjust to the anchors in the cue sheet. Do not simply add the recommended silences to natural TTS pauses. All timings below exclude operator gate durations; no fixed audio delay can replace a PIN or evidence gate. The updated executable cues in `presentation.md` and `presentation.demo` must be deployed together.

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

## Proposed chapter timing

| Chapter | Nominal D time | Slot (s) | Words | Est. speech (s) | Explicit pauses (s) |
|---|---:|---:|---:|---:|---:|
| INTRO | event | variable | 156 | 64.6 | 0 |
| CLIENT_START | 00:00 | 274 | 542 | 224.3 | 21 |
| CONTROLLER_PIN | 04:34 | 87 | 178 | 73.7 | 9 |
| TUNING_PIN | 06:01 | 43 | 91 | 37.7 | 0 |
| CPU | 06:44 | 206 | 393 | 162.6 | 26 |
| MUTEX | 10:10 | 120 | 248 | 102.6 | 9 |
| PROFILES | 12:10 | 68 | 120 | 49.7 | 8 |
| DEPLOYMENT | 13:18 | 58 | 129 | 53.4 | 0 |
| ROOT | 14:16 | 15 | 25 | 10.3 | 3 |
| QM | 14:31 | 21 | 37 | 15.3 | 0 |
| DRIVE | 14:52 | 16 | 27 | 11.2 | 2 |
| EVIDENCE | 15:18 | variable | 56 | 23.2 | 2 |
| SUMMARY | event | variable | 97 | 40.1 | 0 |
| NOT_VERIFIED | event | variable | 75 | 31.0 | 0 |

EVIDENCE is released only after `PRESENTATION:PASS`; 15:18 is an earliest nominal anchor, not a deadline. Use NOT_VERIFIED instead of EVIDENCE and SUMMARY after a failed/incomplete fault experiment. The chapter manifest provides individual paragraph offsets, not measured word boundaries.

## Alternative conclusion if the Root fault experiment is not completed

> The three CPU measurements show how platform configuration can change the distribution of timing interference. The parking example shows why an independent authority must constrain application requests. We have also examined a shared resource dependency. The intended local response to loss of QM is a separate experiment that has not been demonstrated in this run. These observations help investigate the platform, but they do not establish a complete safety argument or worst-case guarantees. Thank you.

# Review of the corrected narrated recording

Basis: snapshot `20261214-192925`, earlier synchronization/QM-lifecycle delta, and the corrected `2026-12-14 20-04-06.mp4` (1133.312 s, SHA256 `00f274fc7322c3768957fda9214ad10d3d88d40088f10b092fdb5c5038c3b647`). This is **not** the prior silent recording. The AAC track has continuous English narration. Offline speech recognition (local PocketSphinx), ordered alignment to the manuscript, silence detection, and sampled frames (2–10 s) were used. Word timestamps are approximate; clip boundaries and durations are sample-defined. No new narration was synthesized. This recording predates the new named chapter gates and strict PASS check.

> Historical recording review: the D/Enter recommendations below describe the previous guided design. The current [automatic run card](audio-chapters.md) supersedes them.

## Observed synchronization

All times below are MP4 wall-clock times, not runner offsets. Values are approximate; sampled display times may be a few seconds after the actual transition.

| MP4 time | Spoken anchor | Visible state / discrepancy | Change |
|---|---|---|---|
| 01:20.7 | Here is the multimedia client | READY; D is between 01:24 and 01:26 | Start clip 01 and D together. |
| 02:31.9 | Client can play ASCII video | Catalog near 02:30–02:40 | Small timing adjustment; keep six-second catalog hold. |
| 04:16.9 | I request reverse | Protective stop reached around 04:20 | Explain architecture before motion; retry and departure remain spaced. |
| 05:53.2 | Opening the Controller requires local authentication | PIN/CPU view transition; audio pauses mid CPU paragraph for 13.08 s (05:59.94–06:13.02) | Explicit named gate at 04:38 from D; remove the recorded operator gap. |
| 07:58.4 | Tuning is now unlocked | Another operator gap (07:43.53–07:58.36; 14.83 s) | Cut between chapters; always pause at TUNING_PIN, even if granted. |
| 08:42.3 | Here is the experiment | CPU overview | Use chapter-local anchor. |
| 09:45.9 | Here is the captured baseline | A comparison at approximately 09:46 | Schedule A compare just before speech; keep six-second hold. |
| 09:55 | Change weight to 31 | B setting shown shortly after | Keep ACK/hold; preserve 30 s windows. |
| 10:47–10:56 | Compare A/B | B comparison around 10:50 | Earlier comparison, during the spoken explanation. |
| 11:58–12:09 | Compare all three | C comparison already visible by 11:50 and remains through 12:10 | Align C comparison to start of the paragraph, retain eight-second minimum hold. |
| 13:37 | Switch Engine to TIMED | Mutex diagnostics visible; configuration changes around this point | Align command and persistent confirmed mode. |
| 14:19.7 | Save isolated profile | Resource view already visible | Explicit profile chapter, readbacks and adequate holds. |
| 15:23.6 | Under the hood | Deployment slide visible | Align deployment and fallback slides to the two paragraphs. |
| 15:58–16:26 | Local fallback explanation | Radio/Root list replaces fallback slide around 15:58–16:02, while the explanation continues | Keep fallback slide until the ROOT_HANDOFF gate at end of clip. |
| 16:26.6 | Here are Root containers | Root list already appeared roughly 25 s earlier | Root gate holds the list; do not start its clip until visible. |
| 16:40.4 | And here are QM containers | QM list already visible; by 16:38–16:40 the driving client starts | Give QM its own 25 s audio slot and Enter gate. |
| 17:03.4 | We launch a fresh driving-only client | Driving already underway, QM shutdown underway or complete | Wait for DRIVE gate; schedule stop after 22 s clip plus state guards. |
| 17:24.8 | I deliberately stop QM | QM has disappeared, stale radio and runtime error remain; old stop confirmation visible around 17:06 | Do not play this obsolete fault paragraph. Explain intent before injection; clear stale screen only after clean QM stop. |
| 17:43.5 | Root journal supplies evidence | Root evidence appears around 17:24–17:30 | Play evidence only after strict PASS; show actual motion and lease expiry. |
| 18:04.4 | Summary | Root evidence remains visible | Show summary illustration and advance manually. |

The original recording demonstrates the expected local behavior: `Slow 20 km/h`, `drive lease expired; emergency braking`, `Halt 17 km/h ... emergency`, then repeated `Parking 0 km/h ... emergency`; the old supervisor reported Engine remained active. It does **not** independently establish a clean systemd stop result, unchanged invocation ID or worst-case response time. The stricter PASS gates from the preceding delta remain essential. The runtime error about a vanished container is consistent with the deliberate loss of QM; it is not itself evidence of a successful shutdown. The updated wrapper preserves the child exit status in the Root trace and presents a clean evidence screen only after checking systemd and the journal.

## New time base

See [operator cue sheet](audio-chapters.md) for all clip and gate names. The seven client chapter slots are 278 / 97 / 46 / 214 / 129 / 66 / 65 s; the Root/QM/DRIVE slots are 14 / 25 / 22 s. Intro and success clips are event-driven. The earliest nominal evidence cue is 957 s from D, but it is never a deadline. The source audio between 1041.4 and 1063.05 s is excluded to avoid describing an unverified fault as a completed fact. DRIVE finishes before injection and EVIDENCE only plays after verification.

`audio-chapters/recording-cuts.json` binds source intervals, hash and output durations. `audio-chapters/cue-sheet.json` records approximate speech anchors after removal of the operator gap and sample-defined padding. `tools/prepare-presentation-audio.py` reconstructs the audio clips locally. No original MP4 or generated audio is embedded in the code delta. The existing CI lifecycle changes from the preceding delta are preserved, not re-diagnosed from this recording.

A live rehearsal with the new RPM and prepared clips remains necessary: acknowledgements, telemetry, SSH/audio startup and qmc teardown latency vary. The current orchestrator controls chapter playback automatically. Do not hide failures or turn a missing verification into a success. The fallback shown in this video is an observation, not a safety certification.

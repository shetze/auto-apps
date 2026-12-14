# Audio timing calibration — Auto Apps presentation (revision 02)

Source: `ElevenLabs_Auto_Apps_Demo-02.mp3`, 2492.734694 s (00:41:32.735), SHA-256 `2273cda25a08b768fc41460016305782f00aaf9e749a70e14732f12ce04608c7`.

## Result

The revised recording contains 28 deliberate silence windows of 5.06–25.66 s (median 11.07 s). Their combined duration is 325.01 s, compared with 107.01 s in the preceding recording. Total audio duration increased by 218.02 s. The first marked pause remains at 00:03:25.936; the final cue moves by 211.0 s relative to the preceding calibration.

The 28 intervals were detected with FFmpeg `silencedetect=noise=-42dB:d=1.5`; intervals shorter than 3 s were excluded (including the natural opening silence of approximately 1.94 s). The speech gaps between successive deliberate pauses match the preceding recording to within 0.009 s at the detector's boundaries. This supports a one-to-one mapping of pause groups, not a new word-level transcription. All 94 actions, their order, and the intra-group spacing (5/10 s for profile changes; 3 s between container listings) are preserved; only nominal timestamps and calibration metadata changed. The spoken text is unchanged.

## Use

1. Apply this timing-only delta on top of the existing English presentation/version-3 runner changes. Install matching configuration files in Root and QM.
2. On the isolated test system, check the installed cue streams: `radio --presentation presentation.md --check`.
3. Prepare the required baseline and a READY client using `radio --presentation presentation.md --allow-qm-stop`. The full presentation explicitly stops QM; this mode is only for the isolated demo target.
4. Play `ElevenLabs_Auto_Apps_Demo-02.mp3` on the presentation computer, outside QM. Press `D` when audio reaches 00:03:25.936 (03:25.936). The opening narration is not part of the runner timeline.
5. Supervise playback against the cue sheet below. Authentication remains manual. Pause the audio during PIN entry and resume it with `D` after authentication. More generally, compensate for actual runner-clock pauses/WAIT shifts, or resynchronize at the next cue. Do not pause the driver lease renewals. Stop/resume playback as needed; do not bypass acknowledgements, telemetry predicates or motion checks for the sake of timing.
6. At the confirmed PARK handoff the Root supervisor anchors its own clock to `HOST:ROOT`; any handoff delay must also be compensated in the audio. The Root tail is unchanged in behavior. When required after the run, restore QM with `systemctl start qm.service`.

## Interpretation and remaining limitations

- The revised acoustic pauses now meet or exceed 27 of the 28 previously suggested total budgets. Only the initial pause (6.59 s versus a suggested 8 s) falls short. If services and baseline have been checked before `D`, this is reasonable for a supervised run; do not start an unready client just to match the recording. The estimates are not measured operation runtimes.
- The version-3 runner still freezes/reanchors its internal clock on deferred cues and explicit pauses. **Longer audio silence does not automatically absorb such delays**: a separately playing MP3 advances while the runner's logical clock is stopped. Pausing playback by the amount of the actual accumulated shift (including manual pauses), or synchronizing to the next cue, is necessary for reliable alignment. The longer silence windows make this easier; they do not implement event-driven audio synchronization.
- The 18.75 s parking window, 25.66 s profile window (LOAD cues nominally 5 and 10 s after the start), 13.10 s drive-launch window and 12.75 s QM-stop window provide much more observation time. No target execution-time guarantee is implied. All original interlocks, timeouts and host fault checks remain unchanged. Actual behavior under CPU pressure and during QM teardown still requires a general rehearsal.
- The baseline experiment now has about 30.0 s nominal between the setup/reset group and the weight-change group; the post-weight reset group is about 126.3 s before the affinity-change group. These are unequal, and actual reset times depend on acknowledgements. Compare rates or explicitly equal observation windows, not the total cumulative counts across those intervals. Fixed measurement windows and result snapshots are not implemented by this timing-only change.
- The recording is left untouched. All source code, PIN handling and actual platform behavior are unchanged. Static parser/regression checks do not replace a real AutoSD run.

## Cue sheet

Offsets are seconds from D. The "previous" column is the previous audio-calibrated timeline, not the original words-per-minute estimate. Actions at the same cue execute in order and wait on the existing preconditions.

| Pause | Audio start | Silence old (s) | Silence new (s) | Previous cue (s) | New cue (s) | Action group |
|---:|---:|---:|---:|---:|---:|---|
| 1 | 03:25.936 | 3.59 | 6.59 | 0.0 | 0.0 | Start / baseline check |
| 2 | 04:00.408 | 3.58 | 6.58 | 31.5 | 34.5 | Volume / Reverse |
| 3 | 04:49.305 | 3.60 | 12.60 | 77.4 | 83.4 | HALT, SLOW, volume |
| 4 | 05:16.206 | 3.61 | 5.61 | 95.3 | 110.3 | FAST (radio) |
| 5 | 05:45.514 | 3.92 | 5.93 | 122.6 | 139.6 | SLOW |
| 6 | 06:16.515 | 3.86 | 10.86 | 151.6 | 170.6 | Video catalogue / first frame |
| 7 | 07:05.850 | 3.73 | 5.73 | 193.9 | 219.9 | FAST / video warning |
| 8 | 07:28.354 | 4.04 | 7.04 | 214.4 | 242.4 | SLOW / video frame |
| 9 | 07:41.059 | 4.02 | 13.03 | 224.1 | 255.1 | HALT, PARK / new parking scene |
| 10 | 08:40.451 | 3.75 | 18.75 | 274.5 | 314.5 | REVERSE / camera / PA:STOP |
| 11 | 09:17.438 | 3.59 | 5.59 | 296.5 | 351.5 | Attempt to reverse again |
| 12 | 10:37.836 | 4.24 | 11.24 | 374.9 | 431.9 | HALT, SLOW / camera clear |
| 13 | 12:08.513 | 4.06 | 5.06 | 458.6 | 522.6 | Interference Monitor |
| 14 | 14:06.693 | 3.68 | 12.68 | 575.8 | 640.8 | CPU diagnostics / first PIN |
| 15 | 19:10.515 | 4.09 | 13.09 | 870.6 | 944.6 | Resource Guard / tuning PIN |
| 16 | 21:25.027 | 3.87 | 20.87 | 996.1 | 1079.1 | Save baseline, load, FAST, reset |
| 17 | 21:55.063 | 3.79 | 8.79 | 1009.1 | 1109.1 | Confirm CPUWeight=31 |
| 18 | 22:42.189 | 3.82 | 15.82 | 1051.3 | 1156.3 | Reset / observation window |
| 19 | 24:48.562 | 3.92 | 15.92 | 1165.6 | 1282.6 | CPU affinity / reset / monitor |
| 20 | 27:49.094 | 3.98 | 15.98 | 1334.2 | 1463.2 | SLOW, HALT, PARK / mutex baseline |
| 21 | 28:15.755 | 3.66 | 10.66 | 1348.8 | 1489.8 | BLOCKING for both workers |
| 22 | 29:35.267 | 3.88 | 10.88 | 1421.3 | 1569.3 | Engine TIMED / mutex diagnostics |
| 23 | 30:10.225 | 3.65 | 12.65 | 1449.3 | 1604.3 | Mutex OFF / restore CPU budget |
| 24 | 31:10.291 | 3.67 | 25.66 | 1500.3 | 1664.4 | SAVE / LOAD / LOAD profiles |
| 25 | 32:43.031 | 3.65 | 10.66 | 1571.1 | 1757.1 | PARK, handoff / container lists |
| 26 | 36:17.503 | 4.10 | 13.10 | 1778.6 | 1971.6 | Root: launch new driving client |
| 27 | 36:38.483 | 3.75 | 12.75 | 1790.5 | 1992.5 | Root: stop QM |
| 28 | 37:29.269 | 3.90 | 10.91 | 1832.3 | 2043.3 | Root: journal / PARK evidence |

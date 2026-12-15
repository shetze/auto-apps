# Four-part presentation · first rehearsal

Allow about 35:31 of programmed speech and pauses, plus automatic authentication, handoffs and live verification. All timings are estimates. The December 14 recording and its old chapter files no longer match.

## Before the session

Use the [setup instructions](../DEMO-RUNNER.md) on an isolated AutoSD test target with factory settings. Check for retained configuration files or `.rpmnew` after upgrades. Run `radio --presentation presentation.md --check` to compare Root and QM. This does not exercise the live services. A full run with `--allow-qm-stop` stops QM and leaves it stopped. Restore the demo target from Root after the session.

Open [the external slides](external-slides.html) from the source checkout on the presenter’s machine. Use a separate window or screen. Advance with right arrow or click. Number keys jump directly. Never send slide keys to the automatic client. Embedded views switch automatically.

1. Begin on slide 1. Advance to slide 2 on “Next slide, please.” Switch to the terminal when the speaker announces the live demo.
2. Keep the terminal visible until the journal check. The client starts and authenticates automatically. The three measurement windows last 30 seconds each. No manual pause belongs inside a window.
3. Only on verified success, play EVIDENCE and switch to slide 3 on the spoken summary cue. Advance to slides 4, 5 and 6 on the three “Next slide” cues. The terminal also has a built-in summary.
4. If the run aborts, stop playback. For an unverified final test after the CPU and parking demonstrations, use the separate [alternative ending](audio-chapters/13-NOT_VERIFIED.txt).

## Narration

The [annotated text](presentation-narration.txt) contains silent chapter, wait and pause instructions. The numbered TXT files under `audio-chapters/` contain speech alone. For an initial live reading use [the manuscript](presentation.md) and [paragraph timings](narration-timing.md). For synthesis, choose either format for each chapter.

- Export a timed WAV such as `voice/00-INTRO.wav` with its internal pauses already included. Shorter files receive silence at the end. Check internal cue alignment yourself.
- For automatic paragraph alignment, export one WAV per paragraph in chapter order, for example `voice/00-INTRO/001.wav`, `voice/00-INTRO/002.wav`. Numbering starts at 001 in each chapter. Use the first 13 chapter files only.
Do not synthesize markers or add trailing silence.

From the repository root, run `python3 tools/prepare-presentation-audio.py voice prepared-audio` with FFmpeg installed. This places each paragraph at its planned offset, pads unused time and rejects overruns without clipping. Rehearse the resulting clips, especially the first acceleration, reverse stop and comparison tables. The JSON durations are targets until actual audio has been checked. Use the [automatic playback command](../DEMO-RUNNER.md) with those clips. Do not add pauses a second time.

| Clip | Start from client | Slot |
|---|---|---|
| 00-INTRO.txt | event | 03:17 |
| 01-CLIENT_START.txt | 00:00 | 08:54 |
| 02-CONTROLLER_PIN.txt | 08:54 | 02:00 |
| 03-TUNING_PIN.txt | 10:54 | 01:15 |
| 04-CPU.txt | 12:09 | 04:23 |
| 05-MUTEX.txt | 16:32 | 02:57 |
| 06-PROFILES.txt | 19:29 | 01:56 |
| 07-DEPLOYMENT.txt | 21:25 | 01:18 |
| 08-ROOT.txt | 22:43 | 00:16 |
| 09-QM.txt | 22:59 | 00:52 |
| 10-DRIVE.txt | 23:51 | 00:24 |
| 11-EVIDENCE.txt | event | 00:54 |
| 12-SUMMARY.txt | event | 07:05 |

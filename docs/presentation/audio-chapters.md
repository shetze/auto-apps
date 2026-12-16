# Four-part presentation · ElevenLabs v2-02

The voice recording determines the timing of the 138 cues. The 132 paragraph slots use the measured pacing of the v2-02 recording. There is one extra pause of seven seconds during measurement A. The 13 clips total 29:10.436. Runtime also includes authentication, chapter handoffs and live checks.

## Script and recording versions

The current speaker text updates five paragraphs in three chapters. The existing
MP3 describes the earlier FAST rule, CPU view and QM walkthrough. FFmpeg
can adjust gaps but cannot change those words. For the updated demonstration,
read the current script live or record the revised passages and recalibrate
their timing. Keep the 7 s pause in measurement A exactly once.

| Chapter | Current visual cue | Recording reference |
|---|---|---|
| CLIENT_START | Watch actual speed cross 30 km/h in both directions. | Two paragraphs about acceleration and resuming playback |
| CONTROLLER_PIN | Follow CPU share, Work misses and Cycle misses in the Engine and Multimedia columns. | First paragraph, 20.56 seconds in v2-02 |
| QM | Watch the temporary sleeper appear and disappear in the live pane. | First two paragraphs of the 41.5 s chapter |

In [cue-sheet.json](audio-chapters/cue-sheet.json), `text` is the current
script. Where it differs, `recorded_text` preserves the old wording. All
measured offsets refer to the original recording. A new recording needs its
own digest and cut points. Do not reuse the original manifest with new audio.

## Before the session

Use the [setup instructions](../DEMO-RUNNER.md) on an isolated AutoSD test target with factory settings. Check for retained configuration files or `.rpmnew` after upgrades. Run `radio --presentation presentation.md --check` to compare Root and QM. This does not exercise the live services. A full run with `--allow-qm-stop` stops QM and leaves it stopped. Restore the demo target from Root after the session.

Open [the external slides](external-slides.html) from the source checkout on the presenter’s machine. Use a separate window or screen. Advance with right arrow or click. Number keys jump directly. Never send slide keys to the automatic client. Embedded views switch automatically.

1. Begin on slide 1. Advance to slide 2 on “Next slide, please.” Switch to the terminal when the speaker announces the live demo.
2. Keep the terminal visible until the journal check. The client starts and authenticates automatically. The three measurement windows last 30 seconds each. No manual pause belongs inside a window.
3. Only on verified success, play EVIDENCE and switch to slide 3 on the spoken summary cue. Advance to slides 4, 5 and 6 on the three “Next slide” cues. The terminal also has a built-in summary.
4. If the run aborts, stop playback. For an unverified final test after the CPU and parking demonstrations, use the separate [alternative ending](audio-chapters/13-NOT_VERIFIED.txt).

## Rebuild the audio

Use the original MP3 and FFmpeg on the workstation. The script checks the SHA-256 digest, decodes once and places complete speech intervals at the offsets in `recording-cuts.json`. Use a new destination directory. The command produces 13 M4A files. The source recording is separate from the repository.

```sh
python3 tools/prepare-presentation-audio.py ElevenLabs_Auto_Apps_Demo_v2-02.mp3 prepared-audio
```

[Narration](presentation-narration.txt) contains speech and a single additional pause. All original gaps are already in the MP3. The prepared files also contain the added silence. Never insert it again. The original source includes an accidentally spoken instruction between DRIVE and EVIDENCE. The audio cuts exclude 22:41.600–22:51.100. Chapter names, presenter instructions and the evidence gate belong in the manuscript and player, outside the spoken text.

## Measurement timing

Each measurement still requests 30 seconds. The controller needs fresh telemetry to finish a window. The client must then obtain the result and render the comparison. The first run starts at 10:26.5 on the client clock. Without the added pause, the first results paragraph would begin at 10:54.29, just 27.79 seconds later. The extra seven seconds move it to 11:01.29. The slide opens at 11:00.9, with 34.4 seconds available from the start of the measurement.

| Run | Start | Wait for result | Table appears | Spoken comparison begins |
|---|---:|---:|---:|---:|
| A · Idle | 10:26.5 | 10:58.5 | 11:00.9 | 11:01.29 |
| B · Weight 31 | 11:13.4 | 11:45.4 | 11:48.0 | 11:48.43 |
| C · Separate CPUs | 12:16.0 | 12:48.0 | 12:58.0 | 12:58.58 |

B starts during the explanation of the relative weight, after the requested configuration is confirmed. C starts during the explanation of CPU placement. All result waits and readbacks remain active. Timings are planned offsets, subject to the live responses of the target.

The previous OBS capture used a different script. Use a fresh run for this schedule. [Paragraph offsets](narration-timing.md) are measured from the MP3 and include the edited timing for each chapter. [Runner cues](scene-timing.md) start after the external introduction.

## Live playback

| Clip | Start from client | Slot |
|---|---|---|
| 00-INTRO.m4a | Event | 02:59.1 |
| 01-CLIENT_START.m4a | 00:00 | 07:04.8 |
| 02-CONTROLLER_PIN.m4a | 07:04.8 | 01:45.2 |
| 03-TUNING_PIN.m4a | 08:50 | 01:03.8 |
| 04-CPU.m4a | 09:53.8 | 03:35 |
| 05-MUTEX.m4a | 13:28.8 | 02:21.2 |
| 06-PROFILES.m4a | 15:50 | 01:34 |
| 07-DEPLOYMENT.m4a | 17:24 | 01:15 |
| 08-ROOT.m4a | 18:39 | 00:12 |
| 09-QM.m4a | 18:51 | 00:41.5 |
| 10-DRIVE.m4a | 19:32.5 | 00:17 |
| 11-EVIDENCE.m4a | Event | 00:41.4 |
| 12-SUMMARY.m4a | Event | 05:40.436 |

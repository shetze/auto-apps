# Four-part presentation · ElevenLabs v2-03

The 141 cues follow the v2-03 MP3. The 13 prepared clips cover the 133 spoken
paragraphs in order. Their combined duration is 29:49.603 with no added silence.
The client starts at 02:56.400 in the source and hands off at 22:05.500.
Live waits and verification can extend the session.

## Editing the presentation

Edit [presentation-source.md](presentation-source.md) once. Run these commands
from the repository root with Python 3 and its standard library.

```sh
python3 tools/generate-presentation.py
python3 tools/generate-presentation.py --check
```

The first command updates changed files. The second checks without writing
and returns a nonzero exit code for stale files. The packaging test runs
this check too. Commit the source and generated changes together.

- Separate blocks with a blank line. Plain paragraphs are spoken. A line
  break inside a paragraph becomes a space. Use plain text for speech.
- Start headings with `# ` and presenter directions with `> `. They appear
  only in the [manuscript](presentation.md).
- Keep each `[CHAPTER NAME]` on its own, in the existing order. Move a
  marker to change where a clip starts. The final `NOT_VERIFIED` block is
  a separate fallback. It stays out of both continuous speech exports.
- Use a separate `[PAUSE 7s]` block for additional silence after a paragraph.
  Decimal seconds are supported. The current recording needs no extra pause.

The [narration](presentation-narration.txt) retains pause markers.
[ElevenLabs input](presentation-elevenlabs.txt) and the numbered chapter
texts in [audio-chapters](audio-chapters/) contain speech only. Plan added
silence separately when producing new audio. For changes to runner actions,
edit [presentation.demo](presentation.demo) and regenerate the manuscript
and [scene timing](scene-timing.md) with the same command.

## Script and recording versions

The generator lists chapters that differ from the recording in text or pauses.
Use the live script or record those passages again and check synchronization.
The [cue sheet](audio-chapters/cue-sheet.json) preserves the v2-03 transcript
and measured gaps. It supplies the [recording offsets](narration-timing.md).
Editing speech leaves the recording, cut points and runner clock unchanged.
A new recording needs its own digest, cuts and measured timings.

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
python3 tools/prepare-presentation-audio.py ElevenLabs_Auto_Apps_Demo_v2-03.mp3 prepared-audio
```

[Narration](presentation-narration.txt) contains no extra pause markers for v2-03.
The MP3 already includes its speech gaps. Rebuilding the speech from plain
text can change those gaps. Use the existing recording for this calibration.
The [previous cuts](audio-chapters/v2-02-cuts.json) apply only to the old MP3.

## Measurement timing

All windows still request 30 seconds. The recording already leaves 3.62 s
before “Idle is a scheduling mode” and 3.67 s before “Let’s see the figures”.
The client returns to the monitor at 10:55.55. It resets the local counters
at 10:55.90, 11:43.35 and 12:46.35, just before each measurement.
The Controller must confirm a valid result before the corresponding table is
requested. The margins below assume normal service latency.

| Run | Start | Wait for result | Display cue | Spoken comparison | Margin |
|---|---:|---:|---:|---:|---:|
| A · Idle | 10:56.25 | 11:28.25 | 11:30.70 | 11:31.41 | 0.71 s |
| B · Weight 31 | 11:43.70 | 12:15.70 | 12:17.95 | 12:18.55 | 0.60 s |
| C · Separate CPUs | 12:46.70 | 13:18.70 | 13:28.05 | 13:28.70 | 0.65 s |

The December 17 recording supplied the visual transitions and the measured
shutdown delay. The separate MP3 supplied the speech timeline. Compare [paragraph offsets](narration-timing.md) with
[runner cues](scene-timing.md) after the next live run.

## Live playback

For the silent automatic `radio --presentation` launch with the bundled
script and an external recording, the client counts 1.8 seconds of startup
toward the initial parked interval. Later chapter renders keep the running
clock. With `--audio-dir`, each clip starts on the confirmed chapter event
and needs no startup adjustment.

The 26.7-second DRIVE clip fits in the supervised 27-second observation
slot. The EVIDENCE clip waits for confirmed success. In the automatic run
the original recording gaps are preserved inside every clip. The supervisor
can wait longer between clips for the live system. Use chapter playback
for the shutdown. In the December 17 recording the stop command alone took
about 13 seconds. A continuous MP3 cannot wait for this variable delay.
For manual playback, pause at 23:27.2 and resume only on PRESENTATION:PASS.

| Clip | Start from client | Recorded duration |
|---|---|---|
| 00-INTRO.m4a | Event | 02:56.4 |
| 01-CLIENT_START.m4a | 00:00 | 07:34.9 |
| 02-CONTROLLER_PIN.m4a | 07:34.9 | 01:48.1 |
| 03-TUNING_PIN.m4a | 09:23 | 01:00.9 |
| 04-CPU.m4a | 10:23.9 | 03:34.8 |
| 05-MUTEX.m4a | 13:58.7 | 02:21.4 |
| 06-PROFILES.m4a | 16:20.1 | 01:34.2 |
| 07-DEPLOYMENT.m4a | 17:54.3 | 01:14.8 |
| 08-ROOT.m4a | 19:09.1 | 00:12 |
| 09-QM.m4a | 19:21.1 | 00:43 |
| 10-DRIVE.m4a | 20:04.1 | 00:26.7 |
| 11-EVIDENCE.m4a | Event | 00:41.9 |
| 12-SUMMARY.m4a | Event | 05:40.503 |

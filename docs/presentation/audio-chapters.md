# Four-part presentation · December 15 recording

The MP3 has 132 speech groups including the opening welcome. The spoken production instruction before the journal paragraph has been removed. The 13 clips run for 34:18 in total. Runner commands and three 30-second measurement requests retain their original timing.

The revised CLIENT_START and QM scripts describe the measured 30 km/h
threshold and the live tmux inspection. The December 15 recording predates
these changes. The cue sheet retains its original timing slots. Re-record
these passages and check alignment before using the revised narration with audio.

## Before the session

Use the [setup instructions](../DEMO-RUNNER.md) on an isolated AutoSD test target with factory settings. Check for retained configuration files or `.rpmnew` after upgrades. Run `radio --presentation presentation.md --check` to compare Root and QM. This does not exercise the live services. A full run with `--allow-qm-stop` stops QM and leaves it stopped. Restore the demo target from Root after the session.

Open [the external slides](external-slides.html) from the source checkout on the presenter’s machine. Use a separate window or screen. Advance with right arrow or click. Number keys jump directly. Never send slide keys to the automatic client. Embedded views switch automatically.

1. Begin on slide 1. Advance to slide 2 on “Next slide, please.” Switch to the terminal when the speaker announces the live demo.
2. Keep the terminal visible until the journal check. The client starts and authenticates automatically. The three measurement windows last 30 seconds each. No manual pause belongs inside a window.
3. Only on verified success, play EVIDENCE and switch to slide 3 on the spoken summary cue. Advance to slides 4, 5 and 6 on the three “Next slide” cues. The terminal also has a built-in summary.
4. If the run aborts, stop playback. For an unverified final test after the CPU and parking demonstrations, use the separate [alternative ending](audio-chapters/13-NOT_VERIFIED.txt).

## Rebuild the audio

Use the original MP3 and FFmpeg on the workstation. The script checks the SHA-256 digest, decodes once and places complete speech intervals at the offsets in `recording-cuts.json`. Use a new destination directory. The supplied archive contains these same 13 M4A files.

```sh
python3 tools/prepare-presentation-audio.py ElevenLabs_Auto_Apps_Demo_v2-01.mp3 prepared-audio
```

[Annotated narration](presentation-narration.txt) shows edited pauses in seconds. Chapter, wait and pause markers are silent. All pauses and leading margins are already included in the prepared audio. Use [the paragraph table](narration-timing.md) for precise placement and the [runner setup](../DEMO-RUNNER.md) for playback. The clean chapter texts remain suitable for re-recording. New voice tracks need fresh calibration.

## Video alignment

Times below are relative to the original OBS file, before any opening slides. The video was sampled at half-second intervals. The client starts near 00:04.5. Controller and tuning become visible after automatic authentication. Offsets in the last column are chapter starts in the OBS timeline, not new runner commands.

| Chapter | Runner clock | OBS clock |
|---|---:|---:|
| CLIENT_START | 00:00 | 00:04.5 |
| CONTROLLER_PIN | 08:54 | 09:01.0 |
| TUNING_PIN | 10:54 | 11:03.5 |
| CPU | 12:09 | 12:19.0 |
| MUTEX | 16:32 | 16:42.0 |
| PROFILES | 19:29 | 19:39.0 |
| DEPLOYMENT | 21:25 | 21:35.0 |
| ROOT | 22:43 | 22:53.5 |
| QM | 22:59 | 23:10.0 |
| DRIVE | 23:51 | 24:02.5 |

The three result tables appear at 13:35, 14:41 and 16:03 in OBS. The narrated comparison starts about half a second after each table appears. The long pause at the end of the A measurement leaves the monitor visible until the result is available.

The recording ends with `PRESENTATION:NOT VERIFIED`. The client was moving and QM stopped cleanly, but the journal check did not establish the required event sequence. The edited video leaves the status visible and uses a separate results card. It omits both success paragraphs. The neutral transition and overview are editorial additions after the live run. The automatic supervisor still stops on failure and never emits a success clip then.

## Live playback

| Clip | Start from client | Slot |
|---|---|---|
| 00-INTRO.txt | event | 03:13 |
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
| 11-EVIDENCE.txt | event | 00:49 |
| 12-SUMMARY.txt | event | 06:01 |

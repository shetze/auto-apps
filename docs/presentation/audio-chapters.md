# Operator cue sheet — guided presentation

Run on an isolated AutoSD target from Root, with the installed scripts matching the new RPM:

```sh
radio --presentation presentation.md --check
radio --presentation presentation.md --allow-qm-stop --guided
```

Prepare the audio clips named in `audio-chapters/`. These are clean English input text files; the adjacent `cue-sheet.json` contains paragraph-level nominal offsets and suggested pauses. Synthesize each paragraph or chapter, insert/pad silence to the actual anchor times after measuring the rendered audio, and keep each chapter as a separate playable clip. A chapter slot is a **target duration** including pauses, not additional silence to insert after speech. If a clip is too long, shorten text or adjust speech rate. Do not speak any operator instructions. The separate player is not controlled by the runner.

Show the architecture SVG for INTRO. Open the READY client, then follow this table. At each named gate, stop playback of the previous clip (finish the sentence if necessary while the runner is frozen), select the next clip, and use the indicated key only when ready to start it. The named gate consumes no scheduled time. A standard audio player with an ordered playlist and auto-advance **disabled** is sufficient.

| Screen / event | Nominal D | Next audio | Operator action |
|---|---:|---|---|
| Architecture SVG | external | INTRO | Play introduction before D. |
| DEMO:READY | 00:00 | CLIENT_START | Start clip and press D. |
| Controller PIN; SYNC CONTROLLER_PIN | 04:34 | CONTROLLER_PIN | Pause player; enter PIN and confirm; when the CPU view is ready, start clip with D. |
| Tuning PIN; SYNC TUNING_PIN | 06:01 | TUNING_PIN | Pause player; enter PIN and confirm; when TUNING UNLOCKED appears, start clip with D. |
| SYNC CPU | 06:44 | CPU | Start clip with D. No pauses during the three measurement windows. |
| SYNC MUTEX | 10:10 | MUTEX | Start clip with D. |
| SYNC PROFILES | 12:10 | PROFILES | Start clip with D. |
| SYNC DEPLOYMENT | 13:18 | DEPLOYMENT | Start clip with D. |
| SYNC ROOT_HANDOFF | 14:16 | none | Finish DEPLOYMENT; press D with audio stopped. Wait for the Root list. |
| [SYNC ROOT] | 14:16 | ROOT | Start clip and press Enter on Root. |
| [SYNC QM] | 14:31 | QM | Start clip and press Enter on Root. |
| [SYNC DRIVE] | 14:52 | DRIVE | Start clip and press Enter. Thereafter no terminal input. |
| FAULT:DRIVING / QM stopping | ≥15:08 stop | none | Wait in silence. The driving client owns the terminal; any key cancels. |
| PRESENTATION:PASS / [SYNC EVIDENCE] | ≥15:18 | EVIDENCE | Start clip; **no terminal key**. |
| Summary SVG | event | SUMMARY | Start after EVIDENCE. |
| PRESENTATION:NOT VERIFIED, or missing result | event | NOT_VERIFIED | Skip EVIDENCE and SUMMARY. Explain that the fault result was not verified. |

Use a fresh interactive session (no pre-existing Controller/tuning grants) for narrated playback so the PIN gates occur. Unexpected `SYNC LATE … @…s` is not a chapter boundary: stop the audio, locate the matching paragraph offset in `cue-sheet.json`, resume D only when aligned, or abort and rehearse. Never interrupt a running measurement to catch up with audio. The live vehicle/watchdog do not pause with the presentation clock. Do not enter a key during the final driving-only phase. The Root phase is intentionally silent while stopping QM and checking the local watchdog evidence. It does not have a fixed duration. After PASS, restore QM with `systemctl start qm.service` from Root when the presentation is finished. Do not treat a failed or missing result as PASS.

The `--guided` flag enables the Root Enter prompts. Client chapter gates remain part of the authored cue sequence even without it. The independent audio player must follow these prompts; there is no automatic player integration. All chapter timing is provisional: the supplied repeat recording has no usable continuous speech.

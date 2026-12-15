# Operator cue sheet — calibrated, guided presentation

Run on an isolated AutoSD target from Root, with matching installed Root/QM files:

```sh
radio --presentation presentation.md --check
radio --presentation presentation.md --allow-qm-stop --guided
```

The 13 prepared M4A clips are cut from the corrected recording `2026-12-14 20-04-06.mp4`. They preserve the original voice and natural pauses, remove the two manual PIN wait gaps, and omit the former pre-verification fault paragraph. A separate audio archive is supplied; audio/video is **not** installed by the RPM. To regenerate it on a workstation with ffmpeg:

```sh
python3 tools/prepare-presentation-audio.py '2026-12-14 20-04-06.mp4' ./prepared-audio
```

The tool checks the original recording SHA256. Use a fresh output directory. `audio-chapters/cue-sheet.json` contains the approximate paragraph anchors and the exact clip lengths. The `.txt` files contain the corresponding spoken text (the operator notes and PAUSE markers in the annotated master are not spoken). No additional silence is needed in the prepared clips. If synthesizing new audio, align to the chapter/paragraph anchors instead of adding pauses twice. The original source includes an introductory welcome; the clip starts with the authored introduction. No recording of the failure alternative exists; read `13-NOT_VERIFIED.txt` live or synthesize it separately.

## Run card

Open the client with the command above. Load the clips in a local player, **turn off auto-advance and repeat**, and focus the terminal when pressing D or Enter. Wait for the named screen before playing its clip. At a gate, finish the previous clip if still playing; the runner clock is frozen. The two PIN gates occur even if a session grant is already present; if a PIN is not requested simply wait for the corresponding view. Use a fresh session to show both automatic PIN challenges. A changed PIN aborts the scripted presentation; normal manual access is unchanged.

| Screen / event | Nominal D | Clip | Operator action |
|---|---:|---|---|
| Introduction slides | external | `00-INTRO` (74.1 s) | Play introduction before D. |
| DEMO:READY | 00:00 | `01-CLIENT_START` (278 s) | Start clip and press **D together**. |
| SYNC CONTROLLER_PIN / CPU view | 04:38 | `02-CONTROLLER_PIN` (97 s) | Previous audio finished; wait for automatic demo PIN verification; once CPU view is visible, **D + clip**. |
| SYNC TUNING_PIN / TUNING UNLOCKED | 06:15 | `03-TUNING_PIN` (46 s) | wait for automatic demo PIN verification; once unlocked, **D + clip**. |
| SYNC CPU | 07:01 | `04-CPU` (214 s) | **D + clip**. Do not pause or enter keys during the three measurements. |
| SYNC MUTEX | 10:35 | `05-MUTEX` (129 s) | **D + clip**. |
| SYNC PROFILES | 12:44 | `06-PROFILES` (66 s) | **D + clip**. |
| SYNC DEPLOYMENT | 13:50 | `07-DEPLOYMENT` (65 s) | **D + clip**. |
| SYNC ROOT_HANDOFF | 14:55 | none | Audio OFF; **D only**. Wait for the Root list. |
| [SYNC ROOT] | 14:55 | `08-ROOT` (14 s) | **Enter + clip**. |
| [SYNC QM] | 15:09 | `09-QM` (25 s) | **Enter + clip**. |
| [SYNC DRIVE] | 15:34 | `10-DRIVE` (22 s) | **Enter + clip**. Thereafter no terminal input. |
| FAULT:DRIVING / QM stopping | ≥15:56 | none | Wait in silence. The driving client owns the terminal; any key cancels. |
| PRESENTATION:PASS / [SYNC EVIDENCE] | ≥15:57 | `11-EVIDENCE` (18.6 s) | Start clip; **no terminal key**. |
| Summary SVG | event | `12-SUMMARY` (47.2 s) | Show summary and play after EVIDENCE. |
| PRESENTATION:NOT VERIFIED, or missing result | event | `13-NOT_VERIFIED.txt` | Skip EVIDENCE and SUMMARY; use the alternative conclusion. |

## Unexpected pauses and final result

`SYNC LATE … @…s` is not a chapter boundary: stop the **current** audio, find the indicated offset from D in `cue-sheet.json`, align the current clip, and resume D only if safe; otherwise abort and rehearse. `OPERATOR`/`OPERATOR_AUTH` also resume the current clip. Do not advance to the next chapter at these pauses. Never pause a measurement to catch up with audio. The live vehicle/watchdog do not pause with the presentation clock.

At the last DRIVE gate the automatic fault is scheduled after the entire 22 s clip and requires fresh positive-speed evidence and at least eight seconds of confirmed motion. The runner clears stale child output only after QM is confirmed cleanly stopped and restores the terminal. It verifies lease expiry, subsequent fresh PARK and the same active Engine invocation. The EVIDENCE clip is event-triggered; if verification fails, the runner prints NOT VERIFIED and the success narration must not play. No fixed wait replaces the state evidence. After the experiment, restore QM from Root (`systemctl start qm.service`) when finished, and restore the factory configuration before a repeat. The `--guided` flag enables Root Enter prompts; the client chapter gates are always part of the script. There is no integrated audio player, and target latency can still require resynchronization.

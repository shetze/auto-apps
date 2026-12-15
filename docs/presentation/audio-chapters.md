# Automatic presentation — calibrated audio run card

Use an isolated AutoSD demo target, matching Root/QM RPMs and presentation files,
factory workload settings, a healthy system, and a terminal at least 100 x 32.
The full run deliberately stops QM; explicit `--allow-qm-stop` remains mandatory.

## One command from the presentation workstation

Extract the previously prepared M4A clips into `./prepared-audio` (the directory
containing `00-INTRO.m4a` through `12-SUMMARY.m4a`). Alternatively reconstruct
them locally from the corrected recording with ffmpeg:

```sh
python3 tools/prepare-presentation-audio.py '2026-12-14 20-04-06.mp4' ./prepared-audio
```

The tool verifies the recording hash. Use a fresh output directory. With SSH
key access to the isolated target (`root@TARGET`, or an SSH config alias),
ffplay and ffprobe installed on the workstation, run:

```sh
python3 tools/auto-apps-presentation presentation.md --remote root@TARGET --check
python3 tools/auto-apps-presentation presentation.md --remote root@TARGET \
    --audio-dir ./prepared-audio --allow-qm-stop
```

No manual D, Enter, PIN, clip selection or slide switching. The script owns the
terminal and local player, validates durations and plays clips in order using
run-specific chapter notifications from the target. Root runs the fixed host
sequence; the QM notifications only select known audio clips. The workstation
does not send synthesized keyboard input. Chapter anchors use rendered views
and actual authentication completion, not the time at which the command was sent.
Audio is not sample-clock locked: latency within chapters and SSH/player launch
can still cause small differences. Test on the actual presentation workstation.

For a silent automatic test directly on Root:

```sh
radio --presentation presentation.md --allow-qm-stop
```

Local audio playback on Root is also possible with `--audio-dir /path/to/clips`,
provided ffplay, ffprobe and an audio output are available there; workstation
playback is preferable to avoid extra load on the measured system. Audio and
video are not packaged in the RPM. `--guided` is an explicit manual debugging
alternative, not compatible with automatic audio. `--demo-automatic` runs only
the client portion.

## Automatic sequence

| Ready event / view | Nominal offset | Clip |
|---|---:|---|
| Root introduction slide | before start | `00-INTRO` (74.1 s) |
| CLIENT_START | 00:00 | `01-CLIENT_START` (278 s) |
| CONTROLLER_PIN / CPU view | 04:38 | `02-CONTROLLER_PIN` (97 s) |
| TUNING_PIN / unlocked Resource view | 06:15 | `03-TUNING_PIN` (46 s) |
| CPU overview slide | 07:01 | `04-CPU` (214 s) |
| MUTEX | 10:35 | `05-MUTEX` (129 s) |
| PROFILES / Resource view | 12:44 | `06-PROFILES` (66 s) |
| DEPLOYMENT slide | 13:50 | `07-DEPLOYMENT` (65 s) |
| ROOT_HANDOFF / confirmed PARK | 14:55 | none |
| ROOT containers | 14:55 | `08-ROOT` (14 s) |
| QM containers | 15:09 | `09-QM` (25 s) |
| DRIVE launch | 15:34 | `10-DRIVE` (22 s) |
| QM shutdown and evidence checks | >=15:56 | silence |
| PRESENTATION:PASS | >=15:57 | `11-EVIDENCE` (18.6 s) |
| Root summary slide | after EVIDENCE | `12-SUMMARY` (47.2 s) |
| PRESENTATION:COMPLETE | after summary | none |

The clip lengths and speech are unchanged; `audio-chapters/cue-sheet.json` has
approximate paragraph anchors. Do not add additional PAUSE/SYNC markers to the
spoken audio. The PIN challenges are visible and automatically verified, even
though a valid session grant can remove the need for a prompt. In that case the
chapter still starts at the same named view.

## Failure and restoration

No planned pause requires operator input. Ordinary delays consume available
slack, limited late cues re-anchor within a five-second chapter budget, and
larger delays or missing confirmations abort. A failed PIN does not unlock
anything. Any key during an active automatic client cancels and requests PARK;
Ctrl-C cancels the supervisor. Do not interact with the terminal during the
fault phase. The Root supervisor verifies fresh positive speed, at least eight
seconds of observed motion, clean QM stop, ordered lease expiry, fresh PARK and
unchanged Engine invocation. EVIDENCE and SUMMARY are never selected on a failed
verification. `13-NOT_VERIFIED.txt` is an optional failure conclusion, not an
audio clip. `PRESENTATION:PASS` is verified fallback; `PRESENTATION:COMPLETE`
marks completion of the full run including configured playback.

After the run, QM intentionally remains stopped. Restore QM from Root with
`systemctl start qm.service` when finished, and restore the original factory
configuration before another run. No guaranteed worst-case reaction time or
safety certification is claimed.

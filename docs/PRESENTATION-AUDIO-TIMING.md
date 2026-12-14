# Presentation audio timing — version 4

The new [English manuscript](presentation/presentation.md) replaces the old
`ElevenLabs_Auto_Apps_Demo-02.mp3` presentation (41:32.735). The old file had
325 s of intentional silence and its timings are **not compatible** with v4.
The reverse volume experiment is removed, and eight conceptual slide views,
three equal nominal CPU observation windows and persistent configuration
readback replace prolonged static monitor views.

## Recording-calibrated timeline

The [scene timing table](presentation/scene-timing.md) and [guided audio
chapter cue sheet](presentation/audio-chapters.md) use the corrected narrated
recording `2026-12-14 20-04-06.mp4` (18:53). The 17 scenes reach the earliest
nominal Root evidence cue at 15:57 from D; completion depends on observed state,
operator gates and host latency. There is no fixed final duration. The clean
chapter inputs, approximate speech anchors and exact source cuts are under
`presentation/audio-chapters/`. The supplied M4A clips are already padded to
these slots. Regenerate them locally with `tools/prepare-presentation-audio.py`
and the verified original MP4. Do not add more PAUSE silence or use auto-advance.
Run the full isolated test only with `--allow-qm-stop --guided`; PINs and named
client gates use D, safe Root gates use Enter, ROOT_HANDOFF uses D without
an audio clip, and verified evidence uses no key. Never claim success on an
absent or failed evidence gate.

## Timing semantics

Version 4 uses absolute offsets from D. Short waits consume slack without
automatically postponing every subsequent cue. A late not-yet-started cue
pauses at its own offset; the operator resynchronizes the independent audio
and resumes D. Minimum holds occur after effective confirmation and a rendered
view; if readiness is delayed, later cues may pause rather than flicker or
replay a backlog. Root host operations remain guarded by positive-speed and
stationary-PARK evidence; a slow host operation can shift its tail. No real-time
or audio-clock guarantee is claimed.

Trace lines are prefixed `PRESENTATION TRACE`. Retrieve the client trace from
`/tmp/multimedia-client-vsomeip.log` in the multimedia container; the Root
continuation writes `/run/auto-apps-presentation.trace`. Export the client log before tearing down or recreating its container; only the Root trace is guaranteed to remain accessible during the QM shutdown. The trace uses
monotonic milliseconds, not a shared media clock, and excludes private
keystrokes. See [Demo Runner](DEMO-RUNNER.md) for action syntax and limits.

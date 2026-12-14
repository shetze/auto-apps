# Presentation audio timing — version 4

The new [English manuscript](presentation/presentation.md) replaces the old
`ElevenLabs_Auto_Apps_Demo-02.mp3` presentation (41:32.735). The old file had
325 s of intentional silence and its timings are **not compatible** with v4.
The reverse volume experiment is removed, and eight conceptual slide views,
three equal nominal CPU observation windows and persistent configuration
readback replace prolonged static monitor views.

## New proposed timeline

The [scene timing table](presentation/scene-timing.md) is an estimate based on
the new spoken text, not an alignment against a new audio recording. The
17 scenes take 15:46 from D to the conclusion, plus about 1:45 for opening and
closing, at approximately 145 words/minute. Authentication, real target
latency and pauses can extend this. The target is a shorter, coherent live
presentation, not a guaranteed wall-clock duration.

1. Review the manuscript and generated illustrations. Use the architecture
   SVG for the opening; start D when scene 1 begins. Use the [narration-only
   file](presentation/presentation-narration.txt) for speech generation.
2. Rehearse on an isolated target with `radio --demo presentation.md` first.
   Let background actions execute during speech and pause audio at PIN
   challenges or `DEMO:PAUSE`. Do not interrupt a measurement. Inspect the
   confirmed readbacks, parking latch, video catalog, and actual view holds.
3. Record or synthesize the new narration **scene by scene**, using the
   non-spoken `Speech cue` comments in the manuscript as alignment anchors.
   Keep short natural transitions rather than adding a long silence for each
   action; adjust speech pace or cue offsets based on the actual run.
4. Align actual audio landmarks with the trace (planned and actual monotonic
   offsets, view renders, ACKs and captures). Shift or adjust individual cues
   to make confirmed results visible just before they are described. Keep
   `presentation.md` and `presentation.demo` identical in executable content.
5. Rehearse the full Root tail separately with `--check` and explicit
   `--allow-qm-stop`, only on an isolated test system. The handoff re-anchors
   the host timeline; adjust external narration at that transition.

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

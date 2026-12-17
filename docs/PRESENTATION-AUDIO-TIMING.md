# Presentation audio timing

The [speaker text](presentation/presentation-narration.txt) contains the
spoken paragraphs without added pauses. The v2-03 MP3 already includes
3.62 seconds between the measurement introduction and “Idle is a scheduling
mode” and 3.67 seconds before “Let’s see the figures”. Preserve these gaps.
The prepared clips reproduce the source timing. Recheck the schedule after
synthesizing new speech, since a plain text export cannot preserve these gaps.

![First measurement and audio alignment](diagrams/12-measurement-a.svg)

[Edit the measurement diagram in draw.io](diagrams/12-measurement-a.drawio)

## Which file controls what?

| File | Responsibility |
|---|---|
| [Editable source](presentation/presentation-source.md) | Edit speech, directions, chapter boundaries and pauses here. Run `python3 tools/generate-presentation.py` |
| [ElevenLabs](presentation/presentation-elevenlabs.txt) | Generated speech without control markers |
| [Narration](presentation/presentation-narration.txt) | Spoken text and additional pauses only |
| [Manuscript](presentation/presentation.md) | Presenter directions, chapter headings and embedded runner cues |
| [Runner script](presentation/presentation.demo) | The same 139 cues, including the five guarded Root actions |
| [Cue sheet](presentation/audio-chapters/cue-sheet.json) | Paragraph offsets, recorded gaps and added silence |
| [Audio cuts](presentation/audio-chapters/recording-cuts.json) | Source digest, intervals and target offsets for FFmpeg |
| [Scene timing](presentation/scene-timing.md) | Planned client clock for each action |

## Rehearsal

Use the [recording guide](presentation/audio-chapters.md) for v2-03 and
the procedure for checking revised wording. The [paragraph offsets](presentation/narration-timing.md)
exclude time spent waiting for chapter transitions. Compare the client
and Root traces with the planned offsets after each rehearsal.

For A, confirm that cell 0 is VALID and that the table is visible before
“Here’s our baseline”. The 710 ms margin is a plan, not a latency bound.
The client checks the cell generation and validity. The player follows
chapter events and does not wait on individual table rows. If the table
appears late, check the trace before adjusting the speech or cue times.

After the planned QM shutdown, wait for `PRESENTATION:PASS` before playing
EVIDENCE or SUMMARY. On failure use the [alternative ending](presentation/audio-chapters/13-NOT_VERIFIED.txt).

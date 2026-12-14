# Scene timing (provisional)

See [narration timing notes](narration-timing.md) for the revised, pause-marked English voice text and the 15:31 rehearsal review. Actual speech durations are not measured; the nominal runner offsets below remain unchanged. Two manual PIN pauses and the Root handoff require live synchronization. The word counts below refer to the original v4 manuscript; see the linked notes for updated block-level estimates.

Offsets are from D, excluding the opening and closing narration. Times assume supervised playback. Pause narration at authentication/resync; exact alignment requires the new recording.

| Scene | Start from D | Planned duration | Words | Nominal WPM |
|---|---:|---:|---:|---:|
| 1. Radio and CPU contention | 00:00 | 70 s | 163 | 140 |
| 2. Video, mode-dependent behavior | 01:10 | 66 s | 126 | 115 |
| 3. Parking Assistant: roles before motion | 02:16 | 38 s | 81 | 128 |
| 4. Parking Assistant: approach, latch, departure | 02:54 | 58 s | 135 | 140 |
| 5. Timing: what the monitor actually measures | 03:52 | 62 s | 148 | 143 |
| 6. Why asymmetric control matters | 04:54 | 55 s | 131 | 143 |
| 7. Authorized configuration and experimental setup | 05:49 | 55 s | 122 | 133 |
| 8. CPU experiment: controlled comparison | 06:44 | 30 s | 82 | 164 |
| 9. A: baseline window | 07:14 | 48 s | 119 | 149 |
| 10. B: change scheduling weight without leaving the monitor | 08:02 | 63 s | 151 | 144 |
| 11. C: separate the CPU cores | 09:05 | 65 s | 147 | 136 |
| 12. Shared dependency despite CPU isolation | 10:10 | 43 s | 94 | 131 |
| 13. Mutex modes: off, blocking, timed | 10:53 | 77 s | 176 | 137 |
| 14. Save, restore and reload profiles | 12:10 | 60 s | 100 | 100 |
| 15. Deployment and local fallback | 13:10 | 58 s | 139 | 144 |
| 16. Root handoff: inspect the deployment | 14:08 | 38 s | 76 | 120 |
| 17. Isolated fault injection and observed fallback | 14:46 | 60 s | 111 | 111 |

Planned D-to-conclusion: 15:46. Opening and conclusion add about 105 s at 145 WPM, before manual pauses.

Do not interpret these as measured timestamps. In particular, profile operations, motion and authorization can take longer. A missing measurement or confirmation aborts; a late cue pauses rather than replaying a backlog.

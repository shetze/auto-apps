# Scene timing (provisional)

See [audio chapters](audio-chapters.md) and [recording review](narration-timing.md). Times are nominal runner offsets, not MP4 wall-clock times. Introduction, manual gates, actual host latency and final evidence/summary narration are outside these budgets.

| Scene | Start from D | Planned slot |
|---|---:|---:|
| 1. Radio and CPU contention | 00:00 | 70 s |
| 2. Video, mode-dependent behavior | 01:10 | 66 s |
| 3. Parking Assistant: roles before motion | 02:16 | 38 s |
| 4. Parking Assistant: approach, latch, departure | 02:54 | 58 s |
| 5. Timing: what the monitor actually measures | 03:52 | 62 s |
| 6. Why asymmetric control matters | 04:54 | 55 s |
| 7. Authorized configuration and experimental setup | 05:49 | 55 s |
| 8. CPU experiment: controlled comparison | 06:44 | 30 s |
| 9. A: baseline window | 07:14 | 48 s |
| 10. B: change scheduling weight without leaving the monitor | 08:02 | 63 s |
| 11. C: separate the CPU cores | 09:05 | 65 s |
| 12. Shared dependency despite CPU isolation | 10:10 | 43 s |
| 13. Mutex modes: off, blocking, timed | 10:53 | 77 s |
| 14. Save, restore and reload profiles | 12:10 | 68 s |
| 15. Deployment and local fallback | 13:18 | 58 s |
| 16. Root handoff: inspect the deployment | 14:16 | 36 s |
| 17. Isolated fault injection and observed fallback | 14:52 | ≥26 s to evidence gate, then narration |

The QM stop is scheduled at 15:08 or later, only after fresh positive-speed evidence and at least eight seconds of confirmed motion. The evidence view is scheduled no earlier than 15:18. Do not assign a fixed completion time.

# Scene timing — recording-calibrated

Nominal offsets from CLIENT_START (formerly D) exclude automatic chapter transition latency, actual host latency and final evidence/summary audio. The Root evidence cue is an earliest anchor, not a deadline. See [audio chapters](audio-chapters.md).

| Scene | Start from D | Slot |
|---|---:|---:|
| 1. Radio and CPU contention | 00:00 | 71 s |
| 2. Video, mode-dependent behavior | 01:11 | 67 s |
| 3. Parking Assistant: roles before motion | 02:18 | 38 s |
| 4. Parking Assistant: approach, latch, departure | 02:56 | 56 s |
| 5. Timing: what the monitor actually measures | 03:52 | 69 s |
| 6. Why asymmetric control matters | 05:01 | 59 s |
| 7. Authorized configuration and experimental setup | 06:00 | 61 s |
| 8. CPU experiment: controlled comparison | 07:01 | 28 s |
| 9. A: baseline window | 07:29 | 45 s |
| 10. B: change scheduling weight without leaving the monitor | 08:14 | 65 s |
| 11. C: separate the CPU cores | 09:19 | 76 s |
| 12. Shared dependency despite CPU isolation | 10:35 | 46 s |
| 13. Mutex modes: off, blocking, timed | 11:21 | 83 s |
| 14. Save, restore and reload profiles | 12:44 | 66 s |
| 15. Deployment and local fallback | 13:50 | 65 s |
| 16. Root handoff: inspect the deployment | 14:55 | 39 s |
| 17. Isolated fault injection and observed fallback | 15:34 | 23 s to earliest evidence |

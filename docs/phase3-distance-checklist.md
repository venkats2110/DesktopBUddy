# Phase 3 step 3: distance test checklist

`deskbot` uploaded, Serial Monitor open:

```
~/.platformio/penv/bin/pio run -e deskbot -t upload
~/.platformio/penv/bin/pio device monitor -e deskbot
```

Type `tof` + Enter so every distance event prints one line with the numbers
behind it. `tlive` shows live readings (5 lines a second). Keep wires and hands
out of the space above each sensor's window unless a test says otherwise.

## Start-up
- [ ] The monitor lists `front OK at 0x30`, `cliff L OK at 0x31`, `cliff R OK at 0x29`, then `Motion sensor ready`.
- [ ] Face is neutral; touch and motion reactions still work (pat -> happy, lift -> excited).
- [ ] With nothing above any sensor for 30 s: no `Distance:` lines, face stays neutral.

## Front sensor
| # | Do this | Expect on screen | Expect in the monitor |
|---|---|---|---|
| 1 | Bring your hand to ~15 cm above the front sensor | curious | `Distance: hand near` |
| 2 | Take it away | back to neutral | `Distance: hand gone` |
| 3 | Bring a finger to ~3-5 cm ("boop") | happy for ~2 s | `hand near`, then `boop` |
| 4 | Leave an object (a mug, a book) ~10 cm above it | curious, then neutral after ~5 s | `hand near` once |
| 5 | Long-press the head pad (asleep), then bring a hand near | stays asleep | `hand near (asleep: ...)` |
| 6 | Still asleep: boop the front sensor | wakes up happy | `boop` |

## Cliff sensors (book = pretend desk)
| # | Do this | Expect on screen | Expect in the monitor |
|---|---|---|---|
| 7 | Hold a book ~4 cm above both cliff sensors for 2 s | nothing (edge checks switch on) | `cliff sensors see the desk` (with `tof` on) |
| 8 | Slide the book away | scared, and it stays scared | `Distance: edge` |
| 9 | Bring the book back over both | back to neutral | `Distance: edge clear` |
| 10 | Book over only one cliff sensor | scared | `edge` |
| 11 | Book back, then pick up the whole breadboard | excited (not scared) | `picked up`, `edge clear` |
| 12 | While scared, shake it | dizzy (equal priority replaces) | `shaken` |

## Loose-wire recovery
| # | Do this | Expect |
|---|---|---|
| 13 | Pull the front sensor's VIN wire for 2 s, then push it back | `front stopped answering`, then within ~3 s `restarting the distance sensors...` and all three `OK` again |

## If something is off
- `tlive` shows: front / cliff L / cliff R in mm (`----` = nothing, ` off` = not running), plus `near` / `boop`, `armed` (edge checks on) and `EDGE`.
- Thresholds are at the top of `src/distance.cpp`, each with the reading it came from:
  - curious from too far away: lower `NEAR_MM` (200) and `FAR_MM` (260)
  - boop too hard to trigger: raise `BOOP_MM` (80)
  - scared when the robot is still on the desk: raise `EDGE_MM` (80) or `EDGE_HOLD_MS` (150)
  - edge noticed too late: lower `EDGE_HOLD_MS`
  - scared flickers back to neutral after an edge: raise `DESK_COUNT` (8) or `CLEAR_HOLD_MS` (500)
- The cliff thresholds are for sensors ~4 cm above the desk. Re-check them once the sensors sit in the body (Phase 8).

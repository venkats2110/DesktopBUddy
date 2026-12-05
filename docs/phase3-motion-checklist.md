# Phase 3 step 2: motion test checklist

Board on the breadboard, `deskbot` uploaded, RST pressed, Serial Monitor open.
Type `motion` + Enter first, so every motion event prints one line with the
numbers behind it. Lift the breadboard flat from underneath; keep the USB
cable slack.

## Start-up
- [ ] Leave it still while it boots. The monitor says `Motion sensor ready (MPU6050 at 0x68).`
- [ ] The face shows neutral and stays neutral for 30 s with nobody touching anything (no false triggers).
- [ ] Walk around and type on the laptop near it: still neutral.

## Each trigger on its own
| # | Do this | Expect on screen | Expect in the monitor |
|---|---|---|---|
| 1 | Lift ~10 cm, hold 3 s | excited | `Motion: picked up` |
| 2 | Put it back down, hands off 2 s | back to neutral after excited ends | `Motion: put down` |
| 3 | Shake side to side ~2 s | dizzy, lasting ~3 s after you stop | `Motion: shaken` (once) |
| 4 | Tip it onto its side quickly and leave it | crying, and it stays crying | `Motion: tipped over` |
| 5 | Stand it upright again | happy for ~2 s, then neutral | `Motion: righted` |
| 6 | Give the breadboard a small sharp push | surprised for ~1.5 s | `Motion: nudged` |
| 7 | Knock the desk next to it with your fist | surprised (if the knock is felt) | `Motion: nudged` |
| 8 | Tilt it slowly to ~45 deg and back | nothing | nothing |
| 9 | Slide it slowly across the desk | nothing | nothing |

Drop (free fall) is not tested on the breadboard: it would shake the jumpers loose.
It gets tested once the robot is in its body (Phase 8), over a cushion.

## Touch and motion together
| # | Do this | Expect |
|---|---|---|
| 10 | Pat the head pad | happy, and no `nudged` line (motion ignores bumps while the pad is touched) |
| 11 | Long-press the pad 3 s (asleep), then nudge the desk | stays asleep (`nudged ... ignored`) |
| 12 | While asleep, pick it up | wakes up excited |
| 13 | Pat it (happy), then pick it up within 3 s | stays happy (`picked up ... ignored`) |
| 14 | Pick it up (excited), then pat it | happy (petting beats being held) |
| 15 | Tip it over (crying), then pat it | stays crying until you stand it up |
| 16 | Shake it while it's happy from a pat | dizzy (a shake always shows) |

## If something is off
- Type `mlive` to watch live values (5 lines a second): `|a|`, `up` (upward push in g),
  `gyro` (deg/s), `tilt` (degrees from upright) and the state (resting / held / shaking / tipped).
- Thresholds are at the top of `src/motion.cpp`, each with the reading it came from:
  - lift not noticed: lower `LIFT_SPEED` (0.12 m/s) or `LIFT_G` (0.07)
  - surprised too often: raise `NUDGE_G` (0.12) or `NUDGE_GYRO` (25)
  - nudge not noticed: lower `NUDGE_G` or `NUDGE_GYRO`
  - shake not noticed: lower `SHAKE_GYRO` (150), `SHAKE_ACC` (1.30) or `SHAKE_ON` (5)
  - tilting sets off dizzy: raise `SHAKE_ACC` or `SHAKE_GYRO`
  - tip not noticed: lower `TIP_GYRO` (300)
- Send me the `motion` and `mlive` lines from around the miss and I'll tune it.

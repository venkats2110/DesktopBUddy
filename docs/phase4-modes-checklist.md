# Phase 4 checklist: battery reading, charger detect and modes

The boost converter (MT3608) isn't needed for any of this. The ESP32 stays on the
Mac cable the whole time; the battery is only **measured**, never powering the board.

## Wiring (USB cable out of the ESP32, switch OFF)

Two voltage dividers, each two 100k resistors in series. The middle point goes to a GPIO.

| From | Through | To |
| --- | --- | --- |
| TP4056 **OUT+** (battery +, before the switch) | 100k | a free breadboard strip "B" |
| strip "B" | 100k | **common ground** (TP4056 OUT-) |
| strip "B" | 0.22 uF ceramic | common ground |
| strip "B" | jumper | ESP32 **GPIO 1** (side 2, 4th pin from the module end) |
| breakout **VBUS** | 100k | a free strip "U" |
| strip "U" | 100k | common ground |
| strip "U" | jumper | ESP32 **GPIO 2** (side 2, 5th pin from the module end) |
| common ground (TP4056 OUT-) | jumper | ESP32 **GND** |

Rules (from the 7 Dec notes):
- Breakout GND goes to TP4056 **IN-** only, never to the common ground.
- Nothing after the switch, and no wire from the battery side to the ESP32 3V3 or 5V pins.
- Never let the battery wire ends touch.

## Multimeter checks before plugging the Mac cable in

1. DC V 20, black probe on common ground, red on strip "B": about **half the battery** (3.9 V battery -> about 1.95 V).
2. Plug a phone charger into the breakout. Red probe on strip "U": about **2.5 V**. Unplug: about **0 V**.
3. Ω 2000 between strip "B" and ESP32 3V3 (Mac cable out): should **not** read near 0.

## Firmware tests (branch phase4)

Upload, open the monitor, type `batt` to see live readings.

| # | Do this | Expect |
| --- | --- | --- |
| 1 | Start up, charger out | `battery 3.9x V present`, roughly 60-75 %, `USB 0.00 V unplugged` |
| 2 | Compare with the meter on TP4056 OUT+ | within about 0.05 V |
| 3 | Plug the phone charger into the breakout | "Power: charger plugged in", happy for a moment, then the **charging** face with a battery icon, % and a bolt |
| 4 | Pat the head while charging | happy, then back to charging |
| 5 | Unplug the charger | surprised, then neutral; icon disappears |
| 6 | Type `fast`, then leave it alone | after 15 s **sleepy** + screen dims; after 30 s **asleep** + darker |
| 7 | While sleepy: wave a hand in front | wakes (curious), screen bright again |
| 8 | While asleep: wave a hand, nudge the desk | stays asleep ("ignored: asleep") |
| 9 | While asleep: pat / boop / pick up | wakes and reacts |
| 10 | Hold the head pad 3 s | goes straight to asleep |
| 11 | `fakebat 15` and wait 5 s | "battery low": sleepy face while awake, red battery icon flashing; still reacts |
| 12 | `fakebat 5` and wait 5 s | "battery critical": asleep and dim, ignores pats and boops |
| 13 | Plug the charger in (still fakebat 5) | wakes into recharge mode |
| 14 | `fakebat off`, `fast` again | back to normal timers (2 min / 5 min) |

## Tuning notes

- Battery % uses a typical Li-ion curve, so expect +/- 10 %. While charging, 0.15 V is taken off.
- If "battery NOT FOUND" shows with the divider wired, check the strip "B" voltage with the meter and the GPIO 1 jumper.
- If it flickers between plugged and unplugged, check the strip "U" wiring; plugged means above 4.0 V on VBUS, unplugged below 3.0 V.

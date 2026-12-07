// Power sensing (Phase 4): battery voltage and "USB charger plugged in".
//
//   battery: TP4056 OUT+ -> 100k -> GPIO 1 -> 100k -> GND (+ 0.22 uF across the lower 100k)
//   USB:     breakout VBUS -> 100k -> GPIO 2 -> 100k -> GND
//
// Both dividers halve the voltage, so the ADC sees at most 2.1 V (battery) and
// 2.5 V (USB). "Plugged in" means the charger on the robot's USB-C breakout,
// not the Mac cable in the ESP32 board.
//
// Battery % comes from a typical Li-ion voltage curve, so treat it as a rough
// guide (about +/- 10 %). While charging the voltage reads high, so 0.15 V is
// taken off before converting to %.
#pragma once
#include <Arduino.h>

namespace power {

enum class Event : uint8_t {
  None,
  Plugged,    // charger connected (also sent once at start-up if it already is)
  Unplugged,  // charger removed
  Low,        // below 20 % for 5 s, running on battery
  Critical,   // below 10 % for 5 s, running on battery
  Recovered,  // back above 25 %, or a charger was plugged in
};

void begin(uint8_t batteryPin, uint8_t usbPin);
void update();  // call every loop; samples every 50 ms

Event poll();
const char* name(Event e);

bool plugged();
bool batteryPresent();  // a steady 2.8-4.5 V on the battery divider
float batteryVolts();   // smoothed, 0 if no battery
float usbVolts();
int percent();          // 0-100, or -1 if no battery
bool low();             // low or critical, running on battery
bool critical();

// Testing aids: pretend the battery is at pct % (-1 = use the real reading).
void setFakePercent(int pct);
void setLive(bool on);  // one line a second with the readings

}  // namespace power

// Motion sensing with the GY-87's MPU6050 (I2C 0x68 on SDA 8 / SCL 9).
//
// A background task on core 0 reads the sensor 200 times a second and turns the
// raw numbers into events. The face code calls poll() from loop() to pick them up.
//
// Thresholds come from the breadboard readings of 5 Dec 2026 (see motion.cpp).
// Re-check them once the board is inside the body (Phase 8).
#pragma once
#include <Arduino.h>

namespace motion {

enum class Event : uint8_t {
  None,
  PickedUp,    // lifted off the desk
  PutDown,     // still again for a second after being held
  Shaken,      // shaking (repeats every 0.5 s while the shaking goes on)
  TippedOver,  // fell onto its side or back (fast roll, then lying > 60 deg)
  Righted,     // back upright after being tipped over
  Dropped,     // free fall (|a| near 0)
  Nudged,      // sudden bump while resting on the desk
};

// Starts the sensor and the background task. Keep the robot still for about
// 1 s while this runs (it learns the gyro offset). Returns false if the
// MPU6050 isn't answering; the rest of the robot keeps working without it.
bool begin(uint8_t sda, uint8_t scl);

Event poll();  // next event, or Event::None
const char* name(Event e);

bool ready();    // sensor found and running
bool held();     // in someone's hand
bool tipped();   // lying on its side / back
bool shaking();

void setDebug(bool on);  // one line per event with the numbers behind it
void setLive(bool on);   // live readings, 5 lines a second

}  // namespace motion

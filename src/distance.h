// Distance sensing with three VL53L0X time-of-flight sensors on the shared
// I2C bus (SDA 8 / SCL 9):
//   front   (purple GY-530, no XSHUT wire)  -> moved to 0x30
//   cliff L (TOF200C, SHUT on GPIO 15)      -> moved to 0x31
//   cliff R (TOF200C, SHUT on GPIO 21)      -> stays at 0x29
//
// The readings are collected by whichever task owns the I2C bus: the motion
// task calls service() every few ms (see motion.cpp). If the motion sensor is
// missing, call startTask() so distance gets its own task instead.
//
// Thresholds come from the breadboard readings of 7 Dec 2026 (see distance.cpp).
#pragma once
#include <Arduino.h>

namespace distance {

enum class Event : uint8_t {
  None,
  HandNear,   // something came within reach of the front sensor
  Boop,       // ...and very close, like a nose boop
  HandGone,   // front sensor clear again
  Edge,       // a cliff sensor lost the desk while the robot sits on it
  EdgeClear,  // both cliff sensors see the desk again (or the robot was picked up)
};

// Starts all sensors (holds the cliff sensors off while renaming the others).
// Call before motion::begin(). Prints which sensors started. Returns true if
// at least one sensor runs.
bool begin(uint8_t sda, uint8_t scl);

void service();    // non-blocking; call every few ms from the I2C task
void startTask();  // only if nothing else calls service()

Event poll();
const char* name(Event e);

bool edge();      // an edge is being reported right now
bool armed();     // cliff sensors have seen the desk, so edge reports are on
int frontMm();    // latest front reading in mm, -1 = nothing in range / not running

void setDebug(bool on);  // one line per event with the numbers behind it
void setLive(bool on);   // live readings, 5 lines a second

}  // namespace distance

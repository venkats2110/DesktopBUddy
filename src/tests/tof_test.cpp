// Phase 3, step 3 test: the three VL53L0X distance sensors on I2C (SDA 8 / SCL 9).
// No display needed. Works with 1, 2 or all 3 sensors wired, so you can add
// them one at a time.
//
// All three sensors start at address 0x29, so at start-up this program:
//   1. holds the two cliff sensors off (their XSHUT pins LOW: GPIO 15 left, 21 right)
//   2. sets up the front sensor (GY-530, no XSHUT wire) and moves it to 0x30
//   3. lets the left cliff sensor start, moves it to 0x31
//   4. lets the right cliff sensor start, leaves it at 0x29
// XSHUT is only ever driven LOW or left as an input (the module pulls it up).
//
// Then it prints the three distances in mm, 10 times a second.
// Build it with the "tof_test" environment. Upload, press RST, open the
// Serial Monitor. Type s + Enter to scan and set everything up again,
// 1 + Enter to retry on a slower 100 kHz bus, 4 + Enter for 400 kHz again,
// p (or f) + Enter for a step-by-step check of the front sensor's start-up,
// l / r + Enter for the same check of cliff L / cliff R on its own
// (type s first, so the front sensor has moved out of the way to 0x30).

#include <Arduino.h>
#include <VL53L0X.h>
#include <Wire.h>
#include "../pins.h"

struct Tof {
  const char* name;
  int xshut;         // -1 = no XSHUT wire
  uint8_t address;   // address it gets
  VL53L0X dev;
  bool ok = false;
};

Tof sensors[3] = {
    {"front", -1, 0x30},
    {"cliff L", pins::XSHUT_CLIFF_LEFT, 0x31},
    {"cliff R", pins::XSHUT_CLIFF_RIGHT, 0x29},
};

uint32_t busHz = 400000;

// Model ID register 0xC0: a real VL53L0X answers 0xEE.
int readModelId(uint8_t addr) {
  Wire.beginTransmission(addr);
  Wire.write(0xC0);
  if (Wire.endTransmission(false) != 0) return -1;
  if (Wire.requestFrom(addr, (uint8_t)1) != 1) return -1;
  return Wire.read();
}

void writeReg(uint8_t addr, uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(val);
  Wire.endTransmission();
}

bool present(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

void scanBus() {
  Serial.println("I2C devices:");
  for (uint8_t a = 1; a < 127; a++) {
    if (!present(a)) continue;
    const char* what = "";
    switch (a) {
      case 0x29: what = "VL53L0X (default address)"; break;
      case 0x30: what = "VL53L0X front"; break;
      case 0x31: what = "VL53L0X cliff L"; break;
      case 0x68: what = "MPU6050 (GY-87)"; break;
      case 0x77: what = "BMP180 (GY-87)"; break;
      case 0x2C: case 0x0D: case 0x1E: what = "compass (GY-87)"; break;
    }
    Serial.printf("  0x%02X  %s\n", a, what);
  }
}

// Start the sensor that is now sitting at 0x29 and move it to its own address.
bool startSensor(Tof& s) {
  // An ESP32 reset doesn't power-cycle the sensors, so one may still be at the
  // address we gave it last time: send it back to 0x29 first (register 0x8A).
  if (s.address != 0x29 && present(s.address)) {
    Wire.beginTransmission(s.address);
    Wire.write(0x8A);
    Wire.write(0x29);
    Wire.endTransmission();
    delay(5);
  }
  if (!present(0x29)) {
    Serial.printf("  %-8s not found\n", s.name);
    return false;
  }
  int id = readModelId(0x29);
  s.dev = VL53L0X();  // fresh object, talks to 0x29
  s.dev.setBus(&Wire);
  s.dev.setTimeout(500);
  if (!s.dev.init()) {
    Serial.printf("  %-8s found but would not start (model ID 0x%02X, should be 0xEE; I2C status %d)\n",
                  s.name, id & 0xFF, s.dev.last_status);
    if (id != 0xEE) {
      Serial.println("           -> wrong ID: two sensors may be answering at once (a SHUT wire not");
      Serial.println("              holding a cliff sensor off), or SDA/SCL is unreliable.");
    } else {
      Serial.println("           -> ID is right but start-up timed out: try the slower bus (type 1).");
    }
    return false;
  }
  if (s.address != 0x29) s.dev.setAddress(s.address);
  s.dev.startContinuous();
  Serial.printf("  %-8s OK at 0x%02X\n", s.name, s.address);
  return true;
}

// Step-by-step check of the sensor at 0x29, with both cliff sensors held off
// (so it's the front one). Mirrors what the library's start-up does, but
// reports which step stalls and how long each took.
bool waitFor(VL53L0X& d, uint8_t reg, uint8_t mask, bool wantNonZero, uint32_t& ms) {
  uint32_t t = millis();
  while (millis() - t < 1000) {
    uint8_t v = d.readReg(reg) & mask;
    if ((v != 0) == wantNonZero) { ms = millis() - t; return true; }
  }
  ms = 1000;
  return false;
}

void probe(int which) {
  Tof& t = sensors[which];
  Serial.printf("\n=== Step-by-step check of %s ===\n", t.name);
  for (Tof& s : sensors) {
    if (s.xshut >= 0) { pinMode(s.xshut, OUTPUT); digitalWrite(s.xshut, LOW); }
    s.ok = false;
  }
  delay(20);
  if (which == 0) {
    if (present(sensors[0].address)) {
      writeReg(sensors[0].address, 0x8A, 0x29);  // back to 0x29
      delay(5);
    }
  } else {
    // Both cliff sensors are held off now. The front one must be out of the way at 0x30.
    if (present(0x29)) {
      if (!present(0x30)) {
        Serial.println("The front sensor is still at 0x29. Type s first (it moves to 0x30), then try again.");
      } else {
        Serial.println("PROBLEM: a sensor answers at 0x29 even though both cliff SHUT pins are held LOW.");
        Serial.println("  -> a SHUT wire isn't reaching its sensor: check GPIO 15 -> cliff L SHUT");
        Serial.println("     and GPIO 21 -> cliff R SHUT (SHUT is the last pin, after INT).");
      }
      return;
    }
    Serial.printf("0. Both cliffs held off: nothing at 0x29 - SHUT wires are holding them off (good)\n");
    pinMode(t.xshut, INPUT);  // switch only this one on
    delay(20);
    if (!present(0x29)) {
      Serial.printf("PROBLEM: %s didn't appear when GPIO %d let it switch on.\n", t.name, t.xshut);
      Serial.println("  -> check its VIN (3.3 V?), GND, SDA and SCL wires, and that its SHUT wire");
      Serial.printf("     goes to GPIO %d (measure its SHUT pin now: should be about 3 V).\n", t.xshut);
      return;
    }
    Serial.printf("0b. %s switched on alone at 0x29 (good)\n", t.name);
  }
  if (!present(0x29)) { Serial.println("No sensor at 0x29 - nothing to check."); return; }
  VL53L0X d;
  d.setBus(&Wire);
  Serial.printf("1. Model ID: 0x%02X (should be 0xEE)\n", d.readReg(0xC0));

  // Data init (as in the library)
  d.writeReg(0x88, 0x00);
  d.writeReg(0x80, 0x01); d.writeReg(0xFF, 0x01); d.writeReg(0x00, 0x00);
  uint8_t stopVar = d.readReg(0x91);
  d.writeReg(0x00, 0x01); d.writeReg(0xFF, 0x00); d.writeReg(0x80, 0x00);
  Serial.printf("2. Factory value read: 0x%02X\n", stopVar);

  // SPAD info handshake (first place the library can time out)
  uint32_t ms;
  d.writeReg(0x80, 0x01); d.writeReg(0xFF, 0x01); d.writeReg(0x00, 0x00);
  d.writeReg(0xFF, 0x06); d.writeReg(0x83, d.readReg(0x83) | 0x04);
  d.writeReg(0xFF, 0x07); d.writeReg(0x81, 0x01); d.writeReg(0x80, 0x01);
  d.writeReg(0x94, 0x6b); d.writeReg(0x83, 0x00);
  bool spadOk = waitFor(d, 0x83, 0xFF, true, ms);
  d.writeReg(0x83, 0x01);
  uint8_t spad = d.readReg(0x92);
  d.writeReg(0x81, 0x00); d.writeReg(0xFF, 0x06);
  d.writeReg(0x83, d.readReg(0x83) & ~0x04);
  d.writeReg(0xFF, 0x01); d.writeReg(0x00, 0x01); d.writeReg(0xFF, 0x00); d.writeReg(0x80, 0x00);
  Serial.printf("3. Factory SPAD info: %s after %lu ms (value 0x%02X)\n",
                spadOk ? "OK" : "STALLED", (unsigned long)ms, spad);

  // One measurement with the laser (second place it can time out)
  d.writeReg(0x0A, 0x04);  // interrupt on "new sample ready"
  d.writeReg(0x0B, 0x01);  // clear
  d.writeReg(0x00, 0x01);  // start one measurement
  bool rangeOk = waitFor(d, 0x13, 0x07, true, ms);
  uint16_t mm = (uint16_t)d.readReg(0x1E) << 8 | d.readReg(0x1F);
  uint8_t status = d.readReg(0x14);
  d.writeReg(0x0B, 0x01);
  d.writeReg(0x00, 0x00);
  Serial.printf("4. One laser measurement: %s after %lu ms (raw %u mm, status 0x%02X)\n",
                rangeOk ? "OK" : "STALLED", (unsigned long)ms, mm, status);
  Serial.println("=== Send me these 4 lines. Type s to go back to the normal test. ===\n");
}

void setupSensors() {
  Wire.end();
  Wire.begin(pins::I2C_SDA, pins::I2C_SCL, busHz);
  Serial.printf("\nI2C bus at %lu kHz. Holding both cliff sensors off (XSHUT LOW)...\n",
                (unsigned long)(busHz / 1000));
  for (Tof& s : sensors) {
    s.ok = false;
    if (s.xshut >= 0) {
      pinMode(s.xshut, OUTPUT);
      digitalWrite(s.xshut, LOW);
    }
  }
  delay(20);
  scanBus();

  Serial.println("Starting sensors:");
  for (Tof& s : sensors) {
    if (s.xshut >= 0) {
      pinMode(s.xshut, INPUT);  // release: the module's pull-up turns it on
      delay(20);
    }
    s.ok = startSensor(s);
  }
  if (!sensors[0].ok && (sensors[1].ok || sensors[2].ok)) {
    Serial.println("  Note: if a cliff sensor's XSHUT wire isn't connected yet, it can't be");
    Serial.println("  held off, and it may show up as 'front'.");
  }
  scanBus();
  Serial.println("\nDistances in mm ('----' = nothing within range, '' = not running):\n");
}

void setup() {
  Serial.begin(115200);
  delay(2000);  // time for the Serial Monitor to connect after RST
  Serial.println("\nDistance test - VL53L0X x3");
  Wire.begin(pins::I2C_SDA, pins::I2C_SCL, 400000);
  setupSensors();
}

void loop() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 's') setupSensors();
    if (c == '1') { busHz = 100000; setupSensors(); }  // slower, more forgiving bus
    if (c == '4') { busHz = 400000; setupSensors(); }
    if (c == 'p' || c == 'f') probe(0);  // front
    if (c == 'l') probe(1);              // cliff L on its own
    if (c == 'r') probe(2);              // cliff R on its own
  }
  static uint32_t next = 0;
  if (millis() < next) return;
  next = millis() + 100;

  for (Tof& s : sensors) {
    if (!s.ok) {
      Serial.printf("%s %5s   ", s.name, "");
      continue;
    }
    uint16_t mm = s.dev.readRangeContinuousMillimeters();
    if (s.dev.timeoutOccurred()) Serial.printf("%s %5s   ", s.name, "t/o");
    else if (mm >= 8000) Serial.printf("%s %5s   ", s.name, "----");
    else Serial.printf("%s %5u   ", s.name, mm);
  }
  Serial.println();
}

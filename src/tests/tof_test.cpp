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
// 1 + Enter to retry on a slower 100 kHz bus, 4 + Enter for 400 kHz again.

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

// Software reset (register 0xBF), the same way ST's own driver does it:
// clears a sensor left half-started by an earlier failed attempt, which a
// press of RST can't do because the sensors stay powered.
bool softReset(uint8_t addr) {
  writeReg(addr, 0xBF, 0x00);
  uint32_t t = millis();
  while (readModelId(addr) != 0 && millis() - t < 100) delay(1);  // reads 0 while in reset
  writeReg(addr, 0xBF, 0x01);
  t = millis();
  while (readModelId(addr) != 0xEE && millis() - t < 200) delay(1);
  delay(5);
  return readModelId(addr) == 0xEE;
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
  if (!softReset(0x29)) Serial.printf("  %-8s did not come back after a reset\n", s.name);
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

// Phase 3, step 2 test: GY-87 motion sensor on I2C (SDA 8 / SCL 9). No display needed.
//
// 1. Scans the I2C bus and lists every device it finds.
// 2. Wakes the MPU6050 and prints motion 10 times a second:
//      acc   = acceleration on each axis, in g (1 g = gravity)
//      |a|   = total acceleration: about 1.00 when still, near 0 in free fall
//      min/max = lowest/highest |a| seen in the last 0.1 s (catches quick bumps)
//      gyro  = how fast it is turning, in degrees per second
//      up    = which axis points up right now
//
// Build it with the "motion_test" environment (see platformio.ini).
// Upload, press RST, open the Serial Monitor. Type s + Enter to scan again.

#include <Arduino.h>
#include <Wire.h>
#include "../pins.h"

constexpr uint8_t MPU = 0x68;

bool writeReg(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(MPU);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool readRegs(uint8_t reg, uint8_t* buf, uint8_t len) {
  Wire.beginTransmission(MPU);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(MPU, len) != len) return false;
  for (uint8_t i = 0; i < len; i++) buf[i] = Wire.read();
  return true;
}

const char* deviceName(uint8_t addr) {
  switch (addr) {
    case 0x68: return "MPU6050 (motion)  <- the one we need";
    case 0x77: return "BMP180 (air pressure / temperature)";
    case 0x1E: return "HMC5883L (compass)";
    case 0x0D: return "QMC5883L (compass, common on clones)";
    case 0x2C: return "QMC5883P (compass, newer clones - not used)";
    case 0x29: return "VL53L0X (distance)";
    default: return "unknown";
  }
}

// Checks the two I2C wires without using I2C at all. The GY-87 has its own
// pull-up resistors on SDA and SCL, so when a wire really reaches a powered
// module, that pin reads HIGH even against the ESP32's weak pull-down.
void wireCheck() {
  Wire.end();
  Serial.println("\nWire check (no I2C, just the pins):");
  const uint8_t sda = pins::I2C_SDA, scl = pins::I2C_SCL;

  pinMode(sda, INPUT_PULLDOWN);
  pinMode(scl, INPUT_PULLDOWN);
  delay(5);
  bool sdaHigh = digitalRead(sda), sclHigh = digitalRead(scl);
  Serial.printf("  GPIO %d (SDA): %s\n", sda,
                sdaHigh ? "HIGH - reaches the module (good)" : "LOW - wire not reaching a powered GY-87");
  Serial.printf("  GPIO %d (SCL): %s\n", scl,
                sclHigh ? "HIGH - reaches the module (good)" : "LOW - wire not reaching a powered GY-87");

  // Pull SDA low and see if SCL follows: if it does, the two are touching.
  if (sdaHigh && sclHigh) {
    pinMode(sda, OUTPUT);
    digitalWrite(sda, LOW);
    delay(2);
    bool sclFollows = !digitalRead(scl);
    pinMode(sda, INPUT_PULLDOWN);
    Serial.println(sclFollows ? "  SDA and SCL are SHORTED together (solder bridge or same breadboard row)"
                              : "  SDA and SCL are separate (good)");
  }
  Serial.println("  (LOW on both is also what you get if VCC_IN or GND isn't connected.)");
}

int scanWith(uint8_t sda, uint8_t scl, uint32_t hz, bool print) {
  Wire.end();
  Wire.begin(sda, scl, hz);
  int found = 0;
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      if (print) Serial.printf("  found 0x%02X  %s\n", addr, deviceName(addr));
      found++;
    }
  }
  return found;
}

void scanBus() {
  Serial.println("\nScanning I2C bus (SDA 8, SCL 9, 400 kHz)...");
  if (scanWith(pins::I2C_SDA, pins::I2C_SCL, 400000, true) > 0) return;

  Serial.println("  Nothing found. Trying a slower bus (100 kHz)...");
  if (scanWith(pins::I2C_SDA, pins::I2C_SCL, 100000, true) > 0) {
    Serial.println("  -> Works only when slow: wires too long or a weak contact. Shorten/push them in.");
    return;
  }
  Serial.println("  Still nothing. Trying with SDA and SCL swapped...");
  if (scanWith(pins::I2C_SCL, pins::I2C_SDA, 100000, true) > 0) {
    Serial.println("  -> SDA and SCL wires are SWAPPED. Swap the two wires on the GY-87 and press RST.");
    scanWith(pins::I2C_SDA, pins::I2C_SCL, 400000, false);  // back to the real pins
    return;
  }
  scanWith(pins::I2C_SDA, pins::I2C_SCL, 400000, false);
  wireCheck();
  Wire.begin(pins::I2C_SDA, pins::I2C_SCL, 400000);
}

bool mpuReady = false;

bool setupMpu() {
  uint8_t who = 0;
  if (!readRegs(0x75, &who, 1)) {
    Serial.println("MPU6050 is not answering at 0x68.");
    return false;
  }
  Serial.printf("MPU6050 WHO_AM_I = 0x%02X (0x68 is a genuine MPU6050; clones may say 0x70 or 0x98 and still work)\n",
                who);
  writeReg(0x6B, 0x01);  // wake up, use the gyro clock
  delay(50);
  writeReg(0x1A, 0x03);  // low-pass filter ~44 Hz (smooths vibration)
  writeReg(0x1B, 0x10);  // gyro range +/-1000 deg/s
  writeReg(0x1C, 0x10);  // accel range +/-8 g (shakes can go past 4 g)
  writeReg(0x37, 0x02);  // I2C bypass on, so the compass shows up in a scan
  writeReg(0x6A, 0x00);
  return true;
}

void setup() {
  Serial.begin(115200);
  delay(2000);  // time for the Serial Monitor to connect after RST
  Serial.println("\nMotion test - GY-87");
  Wire.begin(pins::I2C_SDA, pins::I2C_SCL, 400000);
  mpuReady = setupMpu();
  scanBus();
  Serial.println("\nKeep it still for a moment, then try: tilt, pick up, shake, nudge the desk.\n");
}

void loop() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 's') {
      scanBus();
      if (!mpuReady) mpuReady = setupMpu();
    } else if (c == 'l') {
      // Solder-joint check: the ESP32 pulls SDA and SCL hard to 0 V. Measure the
      // GY-87's SDA/SCL pins: ~0 V means the ESP32 pin really drives the wire;
      // ~3.3 V means the ESP32 header pin is not joined to the board (reflow it).
      Wire.end();
      pinMode(pins::I2C_SDA, OUTPUT);
      pinMode(pins::I2C_SCL, OUTPUT);
      digitalWrite(pins::I2C_SDA, LOW);
      digitalWrite(pins::I2C_SCL, LOW);
      mpuReady = false;
      Serial.println("\nHolding GPIO 8 (SDA) and GPIO 9 (SCL) at 0 V.");
      Serial.println("Measure the GY-87 SDA and SCL pins to GND now:");
      Serial.println("  ~0 V   -> that ESP32 pin is fine");
      Serial.println("  ~3.3 V -> that ESP32 header pin's solder joint is broken");
      Serial.println("Type s to release the pins and scan again.");
    }
  }
  if (!mpuReady) {
    delay(1000);
    return;
  }

  // Sample 20 times in 0.1 s, report the latest values plus the extremes.
  float ax = 0, ay = 0, az = 0, gx = 0, gy = 0, gz = 0;
  float aMin = 99, aMax = 0, gMax = 0;
  bool ok = false;
  for (int i = 0; i < 20; i++) {
    uint8_t b[14];
    if (readRegs(0x3B, b, 14)) {
      ok = true;
      ax = (int16_t)(b[0] << 8 | b[1]) / 4096.0f;  // 4096 counts per g at +/-8 g
      ay = (int16_t)(b[2] << 8 | b[3]) / 4096.0f;
      az = (int16_t)(b[4] << 8 | b[5]) / 4096.0f;
      gx = (int16_t)(b[8] << 8 | b[9]) / 32.8f;    // 32.8 counts per deg/s at +/-1000
      gy = (int16_t)(b[10] << 8 | b[11]) / 32.8f;
      gz = (int16_t)(b[12] << 8 | b[13]) / 32.8f;
      float a = sqrtf(ax * ax + ay * ay + az * az);
      float g = sqrtf(gx * gx + gy * gy + gz * gz);
      aMin = min(aMin, a);
      aMax = max(aMax, a);
      gMax = max(gMax, g);
    }
    delay(5);
  }
  if (!ok) {
    Serial.println("Read failed - loose wire on SDA/SCL? Type s to scan.");
    return;
  }

  const char* up = "?";
  float m = max(fabsf(ax), max(fabsf(ay), fabsf(az)));
  if (m == fabsf(ax)) up = ax > 0 ? "+X" : "-X";
  else if (m == fabsf(ay)) up = ay > 0 ? "+Y" : "-Y";
  else up = az > 0 ? "+Z" : "-Z";

  float a = sqrtf(ax * ax + ay * ay + az * az);
  Serial.printf("acc %+5.2f %+5.2f %+5.2f  |a| %4.2f  min %4.2f max %4.2f  gyro %+7.1f %+7.1f %+7.1f  max %6.1f  up %s\n",
                ax, ay, az, a, aMin, aMax, gx, gy, gz, gMax, up);
}

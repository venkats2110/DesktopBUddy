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
    case 0x29: return "VL53L0X (distance)";
    default: return "unknown";
  }
}

void scanBus() {
  Serial.println("\nScanning I2C bus (SDA 8, SCL 9)...");
  int found = 0;
  for (uint8_t addr = 1; addr < 127; addr++) {
    Wire.beginTransmission(addr);
    if (Wire.endTransmission() == 0) {
      Serial.printf("  found 0x%02X  %s\n", addr, deviceName(addr));
      found++;
    }
  }
  if (found == 0) {
    Serial.println("  Nothing found. Check: SDA on 8, SCL on 9, VCC_IN on 3V3, GND on GND,");
    Serial.println("  and that the GY-87 header pins are soldered.");
  }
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
    if (Serial.read() == 's') {
      scanBus();
      if (!mpuReady) mpuReady = setupMpu();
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

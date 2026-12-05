// Deskbot - Phase 3: senses
// Board  : 7Semi ESP32-S3-WROOM-1U-N16R8
// Display: DFRobot DFR0664 2.0" 320x240 ST7789 (SPI)
//
// Step 1 (touch): the head pad on GPIO 14 drives the face.
//   pat              -> happy
//   rapid taps       -> grumpy
//   long petting     -> love
//   3-second press   -> asleep (a pat wakes it up again)
//
// Serial Monitor (115200):
//   a face name (e.g. "grumpy") shows that face for a few seconds
//   list  - all face names
//   touch - turn touch logging on/off: one line per touch (for tuning)
//   raw   - turn live touch readings on/off (5 per second)
//   calibrate - guided: measures your pad and saves new touch thresholds to flash
//   thr       - show the touch thresholds; "thr 8 4" sets on/off by hand (saved)
//   cal       - re-learn the untouched value of the pad (hands off!)

#include <Arduino.h>
#include <algorithm>
#include <vector>
#include "display_config.h"
#include "face_engine.h"
#include "pins.h"
#include "touch_sensor.h"

LGFX tft;

constexpr uint32_t HOLD_FOREVER = 0;

int neutralFace = 0;
uint32_t faceUntil = 0;   // when to go back to neutral (0 = stay)
bool faceHeld = false;    // a reaction face is on screen
bool showTouch = false;   // print live touch readings
bool logTouches = false;  // print one line per touch

// Show a face by name and keep it for holdMs, then drift back to neutral.
void react(const char* faceName, uint32_t holdMs) {
  int i = face::find(faceName);
  if (i < 0) {
    Serial.printf("No face called '%s' in faces.h\n", faceName);
    return;
  }
  if (face::current() != i) face::show(i);
  faceHeld = true;
  faceUntil = holdMs == HOLD_FOREVER ? 0 : millis() + holdMs;
}

// Keep the face animating while we wait (used during calibration).
void waitMs(uint32_t ms) {
  uint32_t end = millis() + ms;
  while ((int32_t)(end - millis()) > 0) {
    face::update();
    delay(5);
  }
}

void printThresholds() {
  Serial.printf("Touch thresholds: on above %.1f%%, off below %.1f%%\n",
                touch::onThreshold(), touch::offThreshold());
}

// Guided calibration: measure the idle noise, then a few light taps, and set
// "on" to half the lightest taps and "off" to half of that, clear of the noise.
void calibrateTouch() {
  Serial.println("\n=== Touch calibration ===");
  Serial.println("1) Take your hands off the pad (and away from the wires)...");
  for (int i = 3; i > 0; i--) {
    Serial.printf("   %d\n", i);
    waitMs(1000);
  }
  touch::recalibrate();
  float idleMax = 0;
  for (uint32_t end = millis() + 2000; (int32_t)(end - millis()) > 0;) {
    idleMax = max(idleMax, fabsf(touch::readRisePct()));
    waitMs(20);
  }
  Serial.printf("   Idle noise: up to %.1f%%\n", idleMax);

  float startAt = idleMax * 3 + 2;  // a tap must clearly beat the noise
  float endAt = idleMax * 2 + 1;
  Serial.println("2) Now tap the pad LIGHTLY, about once a second, for 8 seconds. Go!");
  std::vector<float> peaks;
  bool inTap = false;
  float tapPeak = 0;
  for (uint32_t end = millis() + 8000; (int32_t)(end - millis()) > 0;) {
    float r = touch::readRisePct();
    if (!inTap && r > startAt) {
      inTap = true;
      tapPeak = r;
    } else if (inTap) {
      tapPeak = max(tapPeak, r);
      if (r < endAt) {
        inTap = false;
        peaks.push_back(tapPeak);
        Serial.printf("   tap %d: +%.0f%%\n", (int)peaks.size(), tapPeak);
      }
    }
    waitMs(20);
  }
  if (inTap) peaks.push_back(tapPeak);

  if (peaks.size() < 2) {
    Serial.println("   Saw fewer than 2 taps - nothing changed.");
    Serial.println("   Check the pad wiring, or try 'raw' to watch the readings.");
    printThresholds();
    touch::recalibrate();
    return;
  }

  std::sort(peaks.begin(), peaks.end());
  float light = peaks[peaks.size() / 4];  // one of the lightest taps
  float on = max(light * 0.5f, startAt);
  float off = max(on * 0.5f, endAt);
  if (off >= on) off = on * 0.7f;
  touch::setThresholds(on, off);

  Serial.printf("   Lightest taps: about +%.0f%%\n", light);
  printThresholds();
  if (on > light * 0.7f) {
    Serial.println("   Warning: weak signal - light touches are close to the noise.");
    Serial.println("   A thinner cover or a bigger pad will make it more reliable.");
  }
  Serial.println("   Saved. Hands off for a moment...");
  waitMs(1000);
  touch::recalibrate();
  Serial.println("=== Done ===\n");
}

void listFaces() {
  Serial.print("Faces:");
  for (int i = 0; i < FACE_COUNT; i++) Serial.printf(" %s", FACES[i].name);
  Serial.println();
}

void handleSerial() {
  static String line;
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch != '\n' && ch != '\r') {
      line += ch;
      continue;
    }
    line.trim();
    if (line == "list") {
      listFaces();
    } else if (line == "touch") {
      logTouches = !logTouches;
      touch::setDebug(logTouches);
      Serial.printf("Touch logging %s\n", logTouches ? "on" : "off");
    } else if (line == "raw") {
      showTouch = !showTouch;
    } else if (line == "calibrate") {
      calibrateTouch();
    } else if (line == "thr") {
      printThresholds();
    } else if (line.startsWith("thr ")) {
      float on = 0, off = 0;
      if (sscanf(line.c_str() + 4, "%f %f", &on, &off) == 2 && on > off && off > 0) {
        touch::setThresholds(on, off);
        printThresholds();
      } else {
        Serial.println("Usage: thr <on%> <off%>, e.g. thr 8 4 (on must be above off)");
      }
    } else if (line == "cal") {
      Serial.println("Re-learning the touch pad - hands off...");
      touch::recalibrate();
      Serial.printf("Untouched value: %lu\n", (unsigned long)touch::baseline());
    } else if (line.length()) {
      if (face::find(line.c_str()) >= 0) {
        react(line.c_str(), 4000);
        Serial.printf("Face: %s\n", line.c_str());
      } else {
        Serial.printf("Unknown command '%s'. ", line.c_str());
        listFaces();
      }
    }
    line = "";
  }
}

void handleTouch() {
  touch::Gesture g = touch::update();
  if (g != touch::Gesture::None) Serial.printf("Touch: %s\n", touch::name(g));

  switch (g) {
    case touch::Gesture::Pat:       react("happy", 3000); break;
    case touch::Gesture::RapidTaps: react("grumpy", 3000); break;
    case touch::Gesture::Petting:   react("love", 4000); break;
    case touch::Gesture::LongPress: react("asleep", HOLD_FOREVER); break;
    default: break;
  }

  static uint32_t nextPrint = 0;
  if (showTouch && millis() >= nextPrint) {
    nextPrint = millis() + 200;
    Serial.printf("touch raw %lu  base %lu  rise %+.1f%%  %s\n",
                  (unsigned long)touch::raw(), (unsigned long)touch::baseline(),
                  touch::risePct(), touch::touched() ? "TOUCHED" : "");
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);

  tft.init();
  tft.setRotation(1);       // landscape 320x240; use 3 if the face is upside down
  tft.setBrightness(200);   // 0-255
  tft.fillScreen(TFT_BLACK);

  if (!face::begin(tft)) {
    Serial.println("Frame buffer allocation failed - check the PSRAM build flags");
    tft.fillScreen(TFT_RED);
    while (true) delay(1000);
  }

  neutralFace = max(0, face::find("neutral"));
  face::show(neutralFace);

  touch::begin(pins::TOUCH_HEAD);  // hands off the pad while this runs

  Serial.printf("Deskbot Phase 3: %d faces, head pad on GPIO %d (untouched value %lu).\n",
                FACE_COUNT, pins::TOUCH_HEAD, (unsigned long)touch::baseline());
  printThresholds();
  Serial.println("Type 'calibrate' to tune the pad, or a face name, 'list', 'touch', 'raw', 'thr', 'cal'.");
}

void loop() {
  handleSerial();
  handleTouch();

  if (faceHeld && faceUntil != 0 && (int32_t)(millis() - faceUntil) >= 0) {
    faceHeld = false;
    face::show(neutralFace);
  }

  face::update();
}

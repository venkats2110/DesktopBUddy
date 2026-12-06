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
// Step 2 (motion): the GY-87 (MPU6050, I2C on 8/9) drives the face too.
//   picked up              -> excited
//   shaken                 -> dizzy
//   tipped over / dropped  -> crying (stays while it lies tipped; happy when set upright)
//   sudden nudge           -> surprised
//
// Step 3 (distance): three VL53L0X sensors (front 0x30, cliff L 0x31, cliff R 0x29).
//   hand near the front (within ~19 cm)  -> curious (at most 5 s, so a mug doesn't keep it curious)
//   very close "boop" (under ~8 cm)      -> happy
//   a cliff sensor loses the desk         -> scared until both see the desk again
//   (edge checks only start once both cliff sensors have seen a desk for 1 s, and
//    are off while the robot is held or tipped over)
//
// Who wins when several things happen (higher number wins; equal replaces):
//   4 crying (tipped / dropped)   3 dizzy (shaken), scared (edge)
//   2 touch faces (happy, grumpy, love), boop (happy)
//   1 excited (picked up), asleep, curious (hand near)   0 surprised (nudged)
//   So: a fall, a shake or an edge always shows; petting beats being held;
//   picking it up wakes it from sleep, a desk nudge or a passing hand doesn't
//   (a boop does). Nudges and lifts are ignored while the head pad is being
//   touched (and 0.6 s after), because touching the head jiggles the robot.
//
// Serial Monitor (115200):
//   a face name (e.g. "grumpy") shows that face for a few seconds
//   list  - all face names
//   touch - turn touch logging on/off: one line per touch (for tuning)
//   raw   - turn live touch readings on/off (5 per second)
//   calibrate - guided: measures your pad and saves new touch thresholds to flash
//   thr       - show the touch thresholds; "thr 8 4" sets on/off by hand (saved)
//   cal       - re-learn the untouched value of the pad (hands off!)
//   motion    - turn motion logging on/off: one line per motion event (for tuning)
//   mlive     - turn live motion readings on/off (5 per second)
//   tof       - turn distance logging on/off: one line per distance event
//   tlive     - turn live distance readings on/off (5 per second)

#include <Arduino.h>
#include <algorithm>
#include <vector>
#include "display_config.h"
#include "distance.h"
#include "face_engine.h"
#include "motion.h"
#include "pins.h"
#include "touch_sensor.h"

LGFX tft;

constexpr uint32_t HOLD_FOREVER = 0;

int neutralFace = 0;
uint32_t faceUntil = 0;   // when to go back to neutral (0 = stay)
bool faceHeld = false;    // a reaction face is on screen
int heldPrio = -1;        // priority of that face (see the table at the top)
uint32_t lastTouchMs = 0; // last time the head pad was touched
bool showTouch = false;   // print live touch readings
bool logTouches = false;  // print one line per touch

// Priorities (higher wins, equal replaces).
constexpr int PRIO_NUDGE = 0, PRIO_LIFT = 1, PRIO_SLEEP = 1, PRIO_HAND = 1, PRIO_TOUCH = 2,
              PRIO_SHAKE = 3, PRIO_EDGE = 3, PRIO_FALL = 4, PRIO_MANUAL = 9;
int heldFace = -1;  // index of the reaction face on screen

// Show a face by name and keep it for holdMs, then drift back to neutral.
// Ignored if a more important face is already showing.
bool react(const char* faceName, uint32_t holdMs, int prio) {
  if (faceHeld && prio < heldPrio) return false;
  int i = face::find(faceName);
  if (i < 0) {
    Serial.printf("No face called '%s' in faces.h\n", faceName);
    return false;
  }
  if (face::current() != i) face::show(i);
  faceHeld = true;
  heldPrio = prio;
  heldFace = i;
  faceUntil = holdMs == HOLD_FOREVER ? 0 : millis() + holdMs;
  return true;
}

bool showing(const char* faceName) { return faceHeld && heldFace == face::find(faceName); }

void releaseFace() {
  faceHeld = false;
  heldPrio = -1;
  heldFace = -1;
  face::show(neutralFace);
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
    } else if (line == "motion") {
      static bool on = false;
      on = !on;
      motion::setDebug(on);
      Serial.printf("Motion logging %s\n", on ? "on" : "off");
    } else if (line == "mlive") {
      static bool on = false;
      on = !on;
      motion::setLive(on);
    } else if (line == "tof") {
      static bool on = false;
      on = !on;
      distance::setDebug(on);
      Serial.printf("Distance logging %s\n", on ? "on" : "off");
    } else if (line == "tlive") {
      static bool on = false;
      on = !on;
      distance::setLive(on);
    } else if (line.length()) {
      if (face::find(line.c_str()) >= 0) {
        react(line.c_str(), 4000, PRIO_MANUAL);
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
    case touch::Gesture::Pat:       react("happy", 3000, PRIO_TOUCH); break;
    case touch::Gesture::RapidTaps: react("grumpy", 3000, PRIO_TOUCH); break;
    case touch::Gesture::Petting:   react("love", 4000, PRIO_TOUCH); break;
    case touch::Gesture::LongPress: react("asleep", HOLD_FOREVER, PRIO_SLEEP); break;
    default: break;
  }
  if (touch::touched() || g != touch::Gesture::None) lastTouchMs = millis();

  static uint32_t nextPrint = 0;
  if (showTouch && millis() >= nextPrint) {
    nextPrint = millis() + 200;
    Serial.printf("touch raw %lu  base %lu  rise %+.1f%%  %s\n",
                  (unsigned long)touch::raw(), (unsigned long)touch::baseline(),
                  touch::risePct(), touch::touched() ? "TOUCHED" : "");
  }
}

void handleMotion() {
  bool touchNear = millis() - lastTouchMs < 600;  // touching the head jiggles the robot
  for (motion::Event e = motion::poll(); e != motion::Event::None; e = motion::poll()) {
    bool wasDizzy = faceHeld && heldPrio == PRIO_SHAKE;
    bool shown = false;
    const char* note = "";
    switch (e) {
      case motion::Event::Dropped:
        shown = react("crying", motion::tipped() ? HOLD_FOREVER : 4000, PRIO_FALL);
        break;
      case motion::Event::TippedOver:
        shown = react("crying", HOLD_FOREVER, PRIO_FALL);  // until it's set upright
        break;
      case motion::Event::Righted:
        if (faceHeld && heldPrio == PRIO_FALL) releaseFace();
        shown = react("happy", 2000, PRIO_TOUCH);  // relieved
        break;
      case motion::Event::Shaken:
        // Repeats every 0.5 s while shaking, so dizzy lasts 3 s after it stops.
        shown = react("dizzy", 3000, PRIO_SHAKE);
        if (shown && wasDizzy) continue;  // already dizzy: don't log every repeat
        break;
      case motion::Event::PickedUp:
        if (touchNear) {
          note = " (ignored: head pad touched)";
        } else {
          if (showing("scared")) releaseFace();  // lifting it makes the cliffs see "no desk"
          shown = react("excited", 3000, PRIO_LIFT);
        }
        break;
      case motion::Event::Nudged:
        if (touchNear) note = " (ignored: head pad touched)";
        else shown = react("surprised", 1500, PRIO_NUDGE);
        break;
      default:
        shown = true;  // put down: no face of its own
        break;
    }
    if (!shown && !*note) note = " (ignored: a more important face is showing)";
    Serial.printf("Motion: %s%s\n", motion::name(e), note);
  }
}

void handleDistance() {
  for (distance::Event e = distance::poll(); e != distance::Event::None; e = distance::poll()) {
    bool shown = false;
    const char* note = "";
    switch (e) {
      case distance::Event::HandNear:
        if (showing("asleep")) note = " (asleep: only a boop or a pat wakes it)";
        else shown = react("curious", 5000, PRIO_HAND);
        break;
      case distance::Event::Boop:
        shown = react("happy", 2000, PRIO_TOUCH);
        break;
      case distance::Event::HandGone:
        if (showing("curious")) releaseFace();
        shown = true;
        break;
      case distance::Event::Edge:
        shown = react("scared", HOLD_FOREVER, PRIO_EDGE);  // until the desk is back
        break;
      case distance::Event::EdgeClear:
        if (showing("scared") && heldPrio == PRIO_EDGE) releaseFace();
        shown = true;
        break;
      default:
        shown = true;
        break;
    }
    if (!shown && !*note) note = " (ignored: a more important face is showing)";
    Serial.printf("Distance: %s%s\n", distance::name(e), note);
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

  // Distance sensors first: they need the I2C bus to themselves while they
  // are renamed, before the motion task starts using it.
  bool haveDistance = distance::begin(pins::I2C_SDA, pins::I2C_SCL);
  if (!haveDistance) Serial.println("No distance sensors running - check their wiring.");

  // Keep the robot still for a second while this learns the gyro offset.
  if (motion::begin(pins::I2C_SDA, pins::I2C_SCL)) {
    Serial.println("Motion sensor ready (MPU6050 at 0x68).");  // its task also reads distance
  } else {
    Serial.println("Motion sensor not found - check the GY-87 wiring. Running without it.");
    if (haveDistance) distance::startTask();
  }

  Serial.printf("Deskbot Phase 3: %d faces, head pad on GPIO %d (untouched value %lu).\n",
                FACE_COUNT, pins::TOUCH_HEAD, (unsigned long)touch::baseline());
  printThresholds();
  Serial.println("Type 'calibrate' to tune the pad, or a face name, 'list', 'touch', 'raw', 'thr', 'cal',");
  Serial.println("'motion' (log motion events), 'mlive' (live motion readings),");
  Serial.println("'tof' (log distance events), 'tlive' (live distance readings).");
}

void loop() {
  handleSerial();
  handleTouch();
  handleMotion();
  handleDistance();

  if (faceHeld && faceUntil != 0 && (int32_t)(millis() - faceUntil) >= 0) releaseFace();

  face::update();
}

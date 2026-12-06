// Motion sensing - see motion.h.
//
// Breadboard readings (5 Dec 2026, motion_test, 0.1 s windows) behind the numbers:
//   still      |a| 1.03-1.04 g, gyro 1.5 deg/s (offset), up = +Z
//   lift       Z rose to 1.12-1.19 g for ~0.3 s; held in hand: gyro 10-30 deg/s jitter
//   shake      gyro > 120 deg/s in almost every window, |a| up to 2.06 g
//   tip over   gyro spike 782-965 deg/s, then still lying ~90 deg (up +X)
//   slow tilt  at most ~56 deg, gyro peak 135 deg/s
//   nudge      |a| spike to 1.59-1.76 g from rest, quiet again within ~0.4 s
#include "motion.h"
#include <Wire.h>
#include "distance.h"
#include "pins.h"

namespace motion {
namespace {

// ---- Tuning (change these, rebuild, retest) --------------------------------
constexpr uint8_t MPU = 0x68;
constexpr uint32_t SAMPLE_MS = 5;  // 200 readings a second

// Which sensor axis points up when the robot stands normally: +Z (chip side up).
// If the GY-87 is mounted differently inside the body, change this.
constexpr int UP_AXIS = 2;    // 0 = X, 1 = Y, 2 = Z
constexpr float UP_SIGN = 1;  // +1 or -1

// "Quiet" = no motion at all: gyro below this and |a| within this of 1 g.
constexpr float QUIET_GYRO = 6.0f;   // deg/s (still: ~0.5 after offset removal)
constexpr float QUIET_ACC = 0.05f;   // g
constexpr uint32_t REST_MS = 1000;   // quiet this long = resting on the desk

// Picked up, starting from the desk, by either of:
//  - pushed upward (along gravity) by more than LIFT_G for LIFT_MS
//    (firm lifts measured +0.08 to +0.15 g for ~0.3 s), or
//  - moving upward faster than LIFT_SPEED for LIFT_SPEED_MS (catches slow,
//    gentle lifts: a 10 cm lift in 1 s barely pushes 0.04 g but reaches ~0.2 m/s).
// 5 Dec: firm-only rule missed gentle lifts ("only randomly").
constexpr float LIFT_G = 0.07f;
constexpr uint32_t LIFT_MS = 100;
constexpr float LIFT_SPEED = 0.12f;  // m/s
constexpr uint32_t LIFT_SPEED_MS = 80;

// Put down: quiet again for this long after being held (hands jitter 10-30 deg/s).
constexpr uint32_t PUTDOWN_MS = 1000;

// Shaken: at least SHAKE_ON of the last 10 windows (0.1 s each) were "shaky":
// gyro above SHAKE_GYRO AND a jolt above SHAKE_ACC. It stops when fewer than
// SHAKE_OFF are. Real shakes: 150-330 deg/s with |a| 1.35-2.06 g in most windows.
// Hand tilts can turn fast but never jolted above 1.21 g (5 Dec: a tilt alone
// set off the old gyro-only rule). A tip-over fills only 2-3 windows.
constexpr float SHAKE_GYRO = 150.0f;
constexpr float SHAKE_ACC = 1.30f;
constexpr int SHAKE_ON = 5;
constexpr int SHAKE_OFF = 2;

// Tipped over: a fast roll (gyro above TIP_GYRO in the 1.5 s before), then
// lying more than TIP_ANGLE from upright for TIP_MS. Slow tilts (56 deg max,
// 135 deg/s) never count. Righted: within RIGHT_ANGLE of upright for RIGHT_MS.
constexpr float TIP_GYRO = 300.0f;
constexpr float TIP_ANGLE = 60.0f;
constexpr uint32_t TIP_MS = 300;
constexpr float RIGHT_ANGLE = 30.0f;
constexpr uint32_t RIGHT_MS = 500;

// Dropped: |a| below this for this long (free fall reads ~0; a tip-over dipped
// to 0.40 for an instant, a shake to 0.64). A 10 cm drop falls for ~140 ms.
constexpr float FALL_G = 0.30f;
constexpr uint32_t FALL_MS = 40;

// Nudged: after resting quietly, a bump bigger than NUDGE_G (|a| away from 1 g)
// or a twitch faster than NUDGE_GYRO. Firm pushes measured +0.55 to +0.72 g and
// 42-88 deg/s; resting is ~0.01 g and ~0.5 deg/s. 5 Dec: 0.25 g alone needed a
// hard push.
constexpr float NUDGE_G = 0.12f;
constexpr float NUDGE_GYRO = 25.0f;
constexpr uint32_t NUDGE_QUIET_MS = 300;
constexpr uint32_t NUDGE_COOLDOWN_MS = 1500;
// ----------------------------------------------------------------------------

QueueHandle_t events = nullptr;
volatile bool isReady = false, isHeld = false, isTipped = false, isShaking = false;
volatile bool debug = false, live = false;

float gyroBias[3] = {0, 0, 0};
float gRef = 1.0f;  // |a| at rest (this sensor reads ~1.04)

bool writeReg(uint8_t reg, uint8_t value) {
  Wire.beginTransmission(MPU);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool readSample(float a[3], float g[3]) {
  Wire.beginTransmission(MPU);
  Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(MPU, (uint8_t)14) != 14) return false;
  uint8_t b[14];
  for (int i = 0; i < 14; i++) b[i] = Wire.read();
  for (int i = 0; i < 3; i++) {
    a[i] = (int16_t)(b[i * 2] << 8 | b[i * 2 + 1]) / 4096.0f;      // +/-8 g
    g[i] = (int16_t)(b[8 + i * 2] << 8 | b[9 + i * 2]) / 32.8f;    // +/-1000 deg/s
  }
  return true;
}

float mag(const float v[3]) { return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

void emit(Event e, const char* why) {
  if (debug) Serial.printf("[motion] %s  (%s)\n", name(e), why);
  xQueueSend(events, &e, 0);
}

void task(void*) {
  float grav[3] = {0, 0, gRef};   // slow average of acceleration = gravity direction
  float restGrav[3] = {0, 0, 1};  // gravity direction frozen while resting
  float liftF = 0;                // smoothed upward push
  float vUp = 0;                  // upward speed, m/s (leaky, reset when quiet)
  uint32_t speedSince = 0;
  uint32_t quietSince = millis(), liftSince = 0, tipSince = 0, rightSince = 0;
  uint32_t fallSince = 0, lastFastRoll = 0, lastNudge = 0, lastShakeEvt = 0, lastLive = 0;
  uint32_t prevQuietFor = 0;
  bool restLearned = false;
  bool resting = false, fallReported = false;
  float winMax = 0, winAccMax = 0;
  int shakyCount = 0;
  int winCount = 0, winIdx = 0;
  bool windows[10] = {false};
  int errors = 0;

  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(SAMPLE_MS));
    distance::service();  // this task owns the I2C bus, so it reads the distance sensors too
    float a[3], g[3];
    if (!readSample(a, g)) {
      if (++errors == 50) Serial.println("[motion] sensor stopped answering - loose SDA/SCL wire?");
      continue;
    }
    errors = 0;
    uint32_t now = millis();
    for (int i = 0; i < 3; i++) g[i] -= gyroBias[i];
    float am = mag(a), gm = mag(g);
    float dev = fabsf(am - gRef);

    // Gravity direction: follows slowly (~0.5 s), so short bumps don't move it.
    for (int i = 0; i < 3; i++) grav[i] += 0.01f * (a[i] - grav[i]);
    float gravM = mag(grav);
    float upCos = gravM > 0.3f ? UP_SIGN * grav[UP_AXIS] / gravM : 1;  // 1 = upright
    float tiltDeg = degrees(acosf(constrain(upCos, -1.0f, 1.0f)));

    // Quiet / resting
    bool quiet = gm < QUIET_GYRO && dev < QUIET_ACC;
    if (!quiet) quietSince = now;
    uint32_t quietFor = now - quietSince;
    // "resting" means "on the desk": it stays set through grabbing, wobbles and
    // slides, and only ends with a lift, shake, drop or tip-over. Each new quiet
    // second re-learns which way gravity points.
    if (quietFor < REST_MS) restLearned = false;
    if (quietFor >= REST_MS && !restLearned) {
      restLearned = true;
      resting = true;
      float m = gravM > 0.3f ? gravM : 1;
      for (int i = 0; i < 3; i++) restGrav[i] = grav[i] / m;
    }
    if (quiet && resting) {  // keep learning the offsets while it sits still
      gRef += 0.002f * (am - gRef);
      for (int i = 0; i < 3; i++) gyroBias[i] += 0.002f * g[i];
    }

    // Shake windows (0.1 s each)
    winMax = max(winMax, gm);
    winAccMax = max(winAccMax, am);
    if (++winCount >= 20) {
      windows[winIdx] = winMax > SHAKE_GYRO && winAccMax > SHAKE_ACC;
      winIdx = (winIdx + 1) % 10;
      winMax = 0;
      winAccMax = 0;
      winCount = 0;
      int fast = 0;
      for (bool w : windows) fast += w;
      shakyCount = fast;
      if (!isShaking && fast >= SHAKE_ON) {
        isShaking = true;
        isHeld = true;  // nobody shakes a robot that's sitting on the desk
        resting = false;
        lastShakeEvt = now;
        emit(Event::Shaken, "gyro fast in most of the last second");
      } else if (isShaking && fast < SHAKE_OFF) {
        isShaking = false;
      }
    }
    if (isShaking && now - lastShakeEvt >= 500) {
      lastShakeEvt = now;
      emit(Event::Shaken, "still shaking");
    }

    // Dropped (free fall)
    if (am < FALL_G) {
      if (!fallSince) fallSince = now;
      if (!fallReported && now - fallSince >= FALL_MS) {
        fallReported = true;
        resting = false;
        char why[48];
        snprintf(why, sizeof why, "|a| %.2f g for %lu ms", am, (unsigned long)(now - fallSince));
        emit(Event::Dropped, why);
      }
    } else {
      fallSince = 0;
      if (am > 0.8f) fallReported = false;
    }

    // Tipped over / righted
    if (gm > TIP_GYRO) lastFastRoll = now;
    if (!isTipped) {
      bool lying = tiltDeg > TIP_ANGLE;
      if (!lying) tipSince = 0;
      else if (!tipSince) tipSince = now;
      if (lying && now - tipSince >= TIP_MS && lastFastRoll && now - lastFastRoll < 1500) {
        isTipped = true;
        rightSince = 0;
        char why[48];
        snprintf(why, sizeof why, "lying %.0f deg after a fast roll", tiltDeg);
        emit(Event::TippedOver, why);
      }
    } else {
      bool upright = tiltDeg < RIGHT_ANGLE;
      if (!upright) rightSince = 0;
      else if (!rightSince) rightSince = now;
      if (upright && now - rightSince >= RIGHT_MS) {
        isTipped = false;
        emit(Event::Righted, "upright again");
      }
    }

    // Picked up: upward push along the resting gravity direction
    float up = a[0] * restGrav[0] + a[1] * restGrav[1] + a[2] * restGrav[2] - gRef;
    liftF += 0.15f * (up - liftF);  // ~30 ms smoothing
    if (quietFor > 50) vUp = 0;
    else vUp = vUp * (1 - SAMPLE_MS / 1000.0f) + up * 9.81f * (SAMPLE_MS / 1000.0f);  // leaks over ~1 s
    if (resting && !isHeld && !isTipped) {
      if (liftF > LIFT_G) {
        if (!liftSince) liftSince = now;
      } else {
        liftSince = 0;
      }
      if (vUp > LIFT_SPEED) {
        if (!speedSince) speedSince = now;
      } else {
        speedSince = 0;
      }
      bool pushed = liftSince && now - liftSince >= LIFT_MS;
      bool rising = speedSince && now - speedSince >= LIFT_SPEED_MS;
      if (pushed || rising) {
        isHeld = true;
        resting = false;
        liftSince = speedSince = 0;
        char why[64];
        snprintf(why, sizeof why, "%s: push %.2f g, speed %.2f m/s", pushed ? "pushed up" : "rising",
                 liftF, vUp);
        emit(Event::PickedUp, why);
      }
    }

    // Put down
    if (isHeld && !isShaking && quietFor >= PUTDOWN_MS) {
      isHeld = false;
      emit(Event::PutDown, "still for a second");
    }

    // Nudged: one sharp bump after a quiet spell on the desk. The bump itself
    // resets quietSince, so look at how long it was quiet up to the last sample.
    if (!isHeld && !isTipped && (dev > NUDGE_G || gm > NUDGE_GYRO) && prevQuietFor >= NUDGE_QUIET_MS &&
        now - lastNudge > NUDGE_COOLDOWN_MS) {
      lastNudge = now;
      char why[48];
      snprintf(why, sizeof why, "bump %.2f g, twitch %.0f deg/s after %lu ms quiet", dev, gm,
               (unsigned long)prevQuietFor);
      emit(Event::Nudged, why);
    }
    prevQuietFor = quietFor;

    if (live && now - lastLive >= 200) {
      lastLive = now;
      Serial.printf("[motion] |a| %.2f  up %+.2f  v %+.2f  gyro %6.1f  tilt %3.0f  shaky %d/10  quiet %4lu ms  %s%s%s%s\n",
                    am, liftF, vUp, gm, tiltDeg, shakyCount, (unsigned long)quietFor,
                    resting ? "resting " : "", isHeld ? "held " : "",
                    isShaking ? "shaking " : "", isTipped ? "tipped" : "");
    }
  }
}

}  // namespace

bool begin(uint8_t sda, uint8_t scl) {
  Wire.begin(sda, scl, pins::I2C_HZ);
  Wire.beginTransmission(MPU);
  if (Wire.endTransmission() != 0) return false;
  writeReg(0x6B, 0x01);  // wake up, gyro clock
  delay(50);
  writeReg(0x1A, 0x03);  // low-pass ~44 Hz
  writeReg(0x1B, 0x10);  // gyro +/-1000 deg/s
  writeReg(0x1C, 0x10);  // accel +/-8 g
  delay(50);

  // Learn the gyro offset and the resting |a| over ~1 s (robot should be still).
  float gs[3] = {0, 0, 0}, as = 0;
  int n = 0;
  for (int i = 0; i < 200; i++) {
    float a[3], g[3];
    if (readSample(a, g)) {
      for (int k = 0; k < 3; k++) gs[k] += g[k];
      as += mag(a);
      n++;
    }
    delay(5);
  }
  if (n < 100) return false;
  for (int k = 0; k < 3; k++) gyroBias[k] = gs[k] / n;
  gRef = as / n;
  if (fabsf(gRef - 1.0f) > 0.15f) gRef = 1.0f;  // moved during start-up: use 1 g
  if (mag(gyroBias) > 10) {                      // moved during start-up
    for (float& b : gyroBias) b = 0;
  }

  events = xQueueCreate(16, sizeof(Event));
  isReady = true;
  // Core 0, so drawing the face on core 1 never delays the readings.
  xTaskCreatePinnedToCore(task, "motion", 6144, nullptr, 2, nullptr, 0);  // also runs distance::service()
  return true;
}

Event poll() {
  Event e = Event::None;
  if (events) xQueueReceive(events, &e, 0);
  return e;
}

const char* name(Event e) {
  switch (e) {
    case Event::PickedUp: return "picked up";
    case Event::PutDown: return "put down";
    case Event::Shaken: return "shaken";
    case Event::TippedOver: return "tipped over";
    case Event::Righted: return "righted";
    case Event::Dropped: return "dropped";
    case Event::Nudged: return "nudged";
    default: return "none";
  }
}

bool ready() { return isReady; }
bool held() { return isHeld; }
bool tipped() { return isTipped; }
bool shaking() { return isShaking; }
void setDebug(bool on) { debug = on; }
void setLive(bool on) { live = on; }

}  // namespace motion

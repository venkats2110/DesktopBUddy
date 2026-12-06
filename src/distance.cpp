// Distance sensing - see distance.h.
//
// Breadboard readings (7 Dec 2026, tof_test, 10 lines/s) behind the numbers:
//   front, hand at ~5 / ~15 / ~30 cm       -> 60-65 / 185-200 / 340-400 mm, steady
//   cliffs under a book at ~4 cm ("desk")  -> 46-52 mm, very steady
//   book pulled away ("edge")              -> 70-110 for one reading, then nothing
//   cliffs in open air                     -> mostly nothing, odd strays of 37-240 mm
#include "distance.h"
#include <VL53L0X.h>
#include <Wire.h>
#include "motion.h"
#include "pins.h"

namespace distance {
namespace {

// ---- Tuning (change these, rebuild, retest) --------------------------------
constexpr uint16_t NO_TARGET = 2000;  // readings at or above this = nothing there

// Front sensor
constexpr uint16_t NEAR_MM = 200;       // hand at ~15 cm read 185-200
constexpr uint16_t FAR_MM = 260;        // back to "gone" above this (gap avoids flicker)
constexpr uint16_t BOOP_MM = 80;        // hand at ~5 cm read 60-65
constexpr uint16_t UNBOOP_MM = 110;
constexpr uint8_t NEAR_COUNT = 2;       // readings in a row (one reading = ~33 ms)
constexpr uint8_t GONE_COUNT = 3;

// Cliff sensors: the desk reads 46-52 mm; past an edge there is nothing
constexpr uint16_t EDGE_MM = 80;        // above this (or nothing) = no desk
constexpr uint8_t EDGE_COUNT = 2;       // readings in a row before a cliff says "edge"
// "Desk again" must be much harder to claim than "edge": in open air the
// cliffs give odd stray short readings (cliff L: 37-73 mm, a few in a row),
// and with only 3 in a row the scared face flickered back to neutral (7 Dec).
constexpr uint8_t DESK_COUNT = 8;       // readings in a row (~0.27 s) before it says "desk"
constexpr uint32_t CLEAR_HOLD_MS = 500; // and both cliffs must keep seeing it this long
constexpr uint32_t EDGE_HOLD_MS = 150;  // and the edge must last this long
constexpr uint32_t ARM_MS = 1000;       // both cliffs see the desk this long -> edge checks on

// Recovery: a sensor silent this long is treated as dropped out, and all
// sensors are restarted (at most once per RESTART_MS).
constexpr uint32_t SILENT_MS = 1000;
constexpr uint32_t RESTART_MS = 3000;
constexpr uint8_t MAX_RESTARTS = 3;  // failed restarts in a row before giving up
// ----------------------------------------------------------------------------

struct Sensor {
  const char* name;
  int xshut;        // -1 = no SHUT wire
  uint8_t address;  // address it gets
  VL53L0X dev;
  bool ok = false;
  uint32_t lastData = 0;
  uint16_t mm = 0;  // latest reading (NO_TARGET = nothing)
};

Sensor sensors[3] = {
    {"front", -1, 0x30},
    {"cliff L", pins::XSHUT_CLIFF_LEFT, 0x31},
    {"cliff R", pins::XSHUT_CLIFF_RIGHT, 0x29},
};
Sensor& front = sensors[0];
Sensor& cliffL = sensors[1];
Sensor& cliffR = sensors[2];

QueueHandle_t events = nullptr;
volatile bool debug = false, live = false;
volatile bool edgeOn = false, isArmed = false;
volatile int frontLatest = -1;
uint32_t lastRestart = 0;
bool wanted[3] = {false, false, false};  // sensors that started at boot
uint8_t failedRestarts = 0;

bool present(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

void emit(Event e, const char* why) {
  if (debug) Serial.printf("[distance] %s  (%s)\n", name(e), why);
  if (events) xQueueSend(events, &e, 0);
}

// Stop a sensor that is still measuring (a running sensor can fail to start
// again): switch it to single-shot mode and clear its "result ready" flag.
void stopRanging(uint8_t addr) {
  Wire.beginTransmission(addr);
  Wire.write(0x00);  // SYSRANGE_START
  Wire.write(0x01);
  Wire.endTransmission();
  delay(40);  // let a measurement in progress finish
  Wire.beginTransmission(addr);
  Wire.write(0x0B);  // SYSTEM_INTERRUPT_CLEAR
  Wire.write(0x01);
  Wire.endTransmission();
}

bool startOne(Sensor& s) {
  // An ESP32 reset (or a restart after a dropout) doesn't power-cycle the
  // sensors, so the front one may still sit at the address it got last time.
  // Start it right there instead of moving it back to 0x29: if it failed at
  // 0x29 it would block both cliff sensors.
  uint8_t at = 0;
  if (s.address != 0x29 && present(s.address)) at = s.address;
  else if (present(0x29)) at = 0x29;
  if (!at) {
    Serial.printf("  %-8s not found\n", s.name);
    return false;
  }
  if (at != 0x29) stopRanging(at);  // only a sensor kept from before can still be measuring
  s.dev = VL53L0X();
  s.dev.setBus(&Wire);
  if (at != 0x29) {
    if (present(0x29)) {  // something else is at 0x29: don't risk renaming it
      Serial.printf("  %-8s can't restart at 0x%02X: another sensor is at 0x29\n", s.name, at);
      return false;
    }
    s.dev.setAddress(at);  // 0x29 is empty, so this only tells the library where it is
  }
  s.dev.setTimeout(500);
  if (!s.dev.init()) {
    Serial.printf("  %-8s found but would not start\n", s.name);
    return false;
  }
  if (s.address != at) s.dev.setAddress(s.address);
  s.dev.startContinuous();
  s.lastData = millis();
  s.mm = NO_TARGET;
  Serial.printf("  %-8s OK at 0x%02X\n", s.name, s.address);
  return true;
}

int startAll() {
  // Hold both cliff sensors off (SHUT LOW) so only the front one sits at 0x29.
  // SHUT is only ever driven LOW or left as an input (the module pulls it up).
  for (Sensor& s : sensors) {
    s.ok = false;
    if (s.xshut >= 0) {
      pinMode(s.xshut, OUTPUT);
      digitalWrite(s.xshut, LOW);
    }
  }
  delay(20);
  int running = 0;
  for (Sensor& s : sensors) {
    if (s.xshut >= 0) {
      // A cliff sensor needs 0x29 to itself while it starts. If the front
      // sensor failed and is still sitting there, keep the cliffs off.
      if (present(0x29)) {
        Serial.printf("  %-8s skipped: 0x29 is still taken by a sensor that didn't start\n", s.name);
        continue;
      }
      pinMode(s.xshut, INPUT);  // let this one switch on
      delay(20);
    }
    s.ok = startOne(s);
    running += s.ok;
  }
  lastRestart = millis();
  return running;
}

// ---- Front sensor: hand near / boop / gone ----------------------------------
enum class Hand : uint8_t { Far, Near, Boop };
Hand hand = Hand::Far;
uint8_t nearRun = 0, boopRun = 0, unboopRun = 0, goneRun = 0;

void frontReading(uint16_t mm) {
  bool valid = mm < NO_TARGET;
  nearRun = valid && mm < NEAR_MM ? nearRun + 1 : 0;
  boopRun = valid && mm < BOOP_MM ? boopRun + 1 : 0;
  unboopRun = !valid || mm > UNBOOP_MM ? unboopRun + 1 : 0;
  goneRun = !valid || mm > FAR_MM ? goneRun + 1 : 0;
  char why[40];
  snprintf(why, sizeof why, "front %u mm", valid ? mm : 0);

  if (hand == Hand::Far && nearRun >= NEAR_COUNT) {
    hand = Hand::Near;
    emit(Event::HandNear, why);
  }
  if (hand != Hand::Boop && boopRun >= NEAR_COUNT) {
    if (hand == Hand::Far) emit(Event::HandNear, why);
    hand = Hand::Boop;
    emit(Event::Boop, why);
  } else if (hand == Hand::Boop && unboopRun >= NEAR_COUNT) {
    hand = Hand::Near;
  }
  if (hand != Hand::Far && goneRun >= GONE_COUNT) {
    hand = Hand::Far;
    emit(Event::HandGone, why);
  }
}

// ---- Cliff sensors: edge / clear ---------------------------------------------
struct Cliff {
  uint8_t edgeRun = 0, deskRun = 0;
  bool edge = false;  // this sensor currently sees no desk
  bool desk = false;  // this sensor currently sees the desk
};
Cliff cl, cr;
uint32_t bothDeskSince = 0, edgeSince = 0;

void cliffReading(Cliff& c, uint16_t mm) {
  bool sawDesk = mm < EDGE_MM;  // NO_TARGET is above EDGE_MM
  c.deskRun = sawDesk ? c.deskRun + 1 : 0;
  c.edgeRun = sawDesk ? 0 : c.edgeRun + 1;
  if (c.edgeRun >= EDGE_COUNT) { c.edge = true; c.desk = false; }
  if (c.deskRun >= DESK_COUNT) { c.desk = true; c.edge = false; }
}

void updateEdge(uint32_t now) {
  bool cliffsRunning = cliffL.ok || cliffR.ok;
  bool desk = (!cliffL.ok || cl.desk) && (!cliffR.ok || cr.desk) && cliffsRunning;
  if (desk) {
    if (!bothDeskSince) bothDeskSince = now;
    if (!isArmed && now - bothDeskSince >= ARM_MS) {
      isArmed = true;
      if (debug) Serial.println("[distance] cliff sensors see the desk: edge checks on");
    }
  } else {
    bothDeskSince = 0;
  }

  bool onDesk = !motion::held() && !motion::tipped();
  bool anyEdge = (cliffL.ok && cl.edge) || (cliffR.ok && cr.edge);
  if (!edgeOn) {
    if (isArmed && onDesk && anyEdge) {
      if (!edgeSince) edgeSince = now;
      if (now - edgeSince >= EDGE_HOLD_MS) {
        edgeOn = true;
        char why[48];
        snprintf(why, sizeof why, "cliff L %u, cliff R %u mm", cliffL.mm, cliffR.mm);
        emit(Event::Edge, why);
      }
    } else {
      edgeSince = 0;
    }
  } else if (!onDesk || (desk && now - bothDeskSince >= CLEAR_HOLD_MS)) {
    edgeOn = false;
    edgeSince = 0;
    emit(Event::EdgeClear, onDesk ? "both cliffs see the desk" : "picked up");
  }
}

void taskFn(void*) {
  for (;;) {
    service();
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

}  // namespace

bool begin(uint8_t sda, uint8_t scl) {
  Wire.begin(sda, scl, pins::I2C_HZ);
  if (!events) events = xQueueCreate(16, sizeof(Event));
  Serial.println("Distance sensors:");
  int running = startAll();
  for (int i = 0; i < 3; i++) wanted[i] = sensors[i].ok;
  return running > 0;
}

void service() {
  static uint32_t lastPoll = 0, lastLive = 0;
  static bool first = true;
  uint32_t now = millis();
  if (first) {  // start the "silent" clocks now, not at start-up (motion set-up takes ~1 s)
    first = false;
    for (Sensor& s : sensors) s.lastData = now;
  }
  if (now - lastPoll < 30) return;  // a new reading comes about every 33 ms
  lastPoll = now;

  bool lost = false;
  for (Sensor& s : sensors) {
    if (!s.ok) continue;
    // A new reading is ready when the interrupt status is set (non-blocking).
    if (s.dev.readReg(0x13) & 0x07) {
      uint16_t mm = s.dev.readReg16Bit(0x1E);  // RESULT_RANGE_STATUS + 10
      s.dev.writeReg(0x0B, 0x01);              // clear for the next one
      s.mm = mm >= NO_TARGET ? NO_TARGET : mm;
      s.lastData = now;
      if (&s == &front) {
        frontLatest = s.mm < NO_TARGET ? s.mm : -1;
        frontReading(s.mm);
      } else {
        cliffReading(&s == &cliffL ? cl : cr, s.mm);
      }
    } else if (now - s.lastData > SILENT_MS) {
      s.ok = false;
      lost = true;
      Serial.printf("[distance] %s went silent: %s\n", s.name,
                    present(s.address) ? "answers on I2C but no new readings"
                                       : "not answering on I2C (loose wire?)");
    }
  }
  updateEdge(now);

  // Restart everything if a sensor that was running dropped out: after a power
  // blip it comes back at 0x29 and would clash with cliff R, so a full restart
  // is needed. Sensors that never started at boot are left alone.
  bool anyDown = false;
  for (int i = 0; i < 3; i++) anyDown |= wanted[i] && !sensors[i].ok;
  (void)lost;
  if (anyDown && failedRestarts < MAX_RESTARTS && now - lastRestart >= RESTART_MS) {
    Serial.println("[distance] restarting the distance sensors...");
    startAll();
    cl = Cliff();
    cr = Cliff();
    bool allBack = true;
    for (int i = 0; i < 3; i++) allBack &= !wanted[i] || sensors[i].ok;
    failedRestarts = allBack ? 0 : failedRestarts + 1;
    if (failedRestarts >= MAX_RESTARTS) {
      Serial.println("[distance] giving up on restarts. Check the sensor wires, then unplug USB");
      Serial.println("           for 5 s (a full power-off) and plug it back in.");
    }
  }

  if (live && now - lastLive >= 200) {
    lastLive = now;
    auto show = [](const Sensor& s, char* buf) {
      if (!s.ok) strcpy(buf, " off");
      else if (s.mm >= NO_TARGET) strcpy(buf, "----");
      else snprintf(buf, 6, "%4u", s.mm);
    };
    char f[8], l[8], r[8];
    show(front, f);
    show(cliffL, l);
    show(cliffR, r);
    Serial.printf("[distance] front %s  cliff L %s  cliff R %s  %s%s%s\n", f, l, r,
                  hand == Hand::Boop ? "boop " : hand == Hand::Near ? "near " : "",
                  isArmed ? "armed " : "", edgeOn ? "EDGE" : "");
  }
}

void startTask() {
  xTaskCreatePinnedToCore(taskFn, "distance", 6144, nullptr, 2, nullptr, 0);
}

Event poll() {
  Event e = Event::None;
  if (events) xQueueReceive(events, &e, 0);
  return e;
}

const char* name(Event e) {
  switch (e) {
    case Event::HandNear: return "hand near";
    case Event::Boop: return "boop";
    case Event::HandGone: return "hand gone";
    case Event::Edge: return "edge";
    case Event::EdgeClear: return "edge clear";
    default: return "none";
  }
}

bool edge() { return edgeOn; }
bool armed() { return isArmed; }
int frontMm() { return frontLatest; }
void setDebug(bool on) { debug = on; }
void setLive(bool on) { live = on; }

}  // namespace distance

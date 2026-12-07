#include "power.h"

namespace power {
namespace {

constexpr uint32_t SAMPLE_MS = 50;
constexpr float DIVIDER = 2.0f;           // 100k / 100k
constexpr float PLUG_ON_V = 4.0f;         // USB above this = plugged
constexpr float PLUG_OFF_V = 3.0f;        // ...below this = unplugged
constexpr int PLUG_SAMPLES = 3;           // in a row, so a glitch doesn't count
constexpr float CHARGE_OFFSET_V = 0.15f;  // charger lifts the reading this much
constexpr int LOW_PCT = 20, CRITICAL_PCT = 10, RECOVER_PCT = 25;
constexpr uint32_t LOW_HOLD_MS = 5000;    // must stay low this long (ignores motor dips)

uint8_t batPin = 1, usbPin = 2;
uint32_t nextSample = 0;

float batV = 0, usbV = 0;
bool started = false;
float recent[20];
int recentN = 0, recentPos = 0;
bool present = false;

bool isPlugged = false;
int plugCount = 0;
bool firstPlugDecision = true;

enum class State : uint8_t { Ok, Low, Critical } state = State::Ok;
uint32_t belowLowSince = 0, belowCritSince = 0, aboveRecoverSince = 0;

int fakePct = -1;
bool live = false;
uint32_t nextPrint = 0;

Event queue[8];
int qHead = 0, qTail = 0;
void push(Event e) {
  int next = (qTail + 1) % 8;
  if (next != qHead) {
    queue[qTail] = e;
    qTail = next;
  }
}

// Typical Li-ion resting voltage -> % (rough).
const float CURVE_V[] = {3.30f, 3.40f, 3.50f, 3.60f, 3.65f, 3.70f, 3.75f, 3.80f, 3.90f, 4.00f, 4.10f, 4.20f};
const float CURVE_P[] = {0, 4, 8, 15, 22, 32, 42, 52, 66, 79, 90, 100};
constexpr int CURVE_N = sizeof(CURVE_V) / sizeof(CURVE_V[0]);

int voltsToPercent(float v) {
  if (v <= CURVE_V[0]) return 0;
  if (v >= CURVE_V[CURVE_N - 1]) return 100;
  for (int i = 1; i < CURVE_N; i++) {
    if (v <= CURVE_V[i]) {
      float t = (v - CURVE_V[i - 1]) / (CURVE_V[i] - CURVE_V[i - 1]);
      return (int)roundf(CURVE_P[i - 1] + t * (CURVE_P[i] - CURVE_P[i - 1]));
    }
  }
  return 100;
}

float readVolts(uint8_t pin) { return analogReadMilliVolts(pin) * DIVIDER / 1000.0f; }

void updatePresence(float v) {
  recent[recentPos] = v;
  recentPos = (recentPos + 1) % 20;
  if (recentN < 20) recentN++;
  float lo = recent[0], hi = recent[0];
  for (int i = 1; i < recentN; i++) {
    lo = fminf(lo, recent[i]);
    hi = fmaxf(hi, recent[i]);
  }
  // A floating (unwired) pin jumps around; a real battery is steady.
  present = recentN >= 10 && lo > 2.8f && hi < 4.5f && hi - lo < 0.15f;
}

void updatePlug() {
  bool want = isPlugged ? usbV > PLUG_OFF_V : usbV > PLUG_ON_V;
  if (want == isPlugged && !firstPlugDecision) {
    plugCount = 0;
    return;
  }
  if (++plugCount < PLUG_SAMPLES) return;
  plugCount = 0;
  bool changed = want != isPlugged;
  isPlugged = want;
  if (firstPlugDecision) {
    firstPlugDecision = false;
    if (isPlugged) push(Event::Plugged);
    return;
  }
  if (changed) push(isPlugged ? Event::Plugged : Event::Unplugged);
}

void updateLevel(uint32_t now) {
  int pct = percent();
  bool onBattery = !isPlugged && pct >= 0;

  if (!onBattery) {
    belowLowSince = belowCritSince = aboveRecoverSince = 0;
    if (state != State::Ok && isPlugged) {
      state = State::Ok;
      push(Event::Recovered);
    }
    return;
  }

  belowLowSince = pct < LOW_PCT ? (belowLowSince ? belowLowSince : now) : 0;
  belowCritSince = pct < CRITICAL_PCT ? (belowCritSince ? belowCritSince : now) : 0;
  aboveRecoverSince = pct >= RECOVER_PCT ? (aboveRecoverSince ? aboveRecoverSince : now) : 0;

  if (state != State::Critical && belowCritSince && now - belowCritSince >= LOW_HOLD_MS) {
    state = State::Critical;
    push(Event::Critical);
  } else if (state == State::Ok && belowLowSince && now - belowLowSince >= LOW_HOLD_MS) {
    state = State::Low;
    push(Event::Low);
  } else if (state != State::Ok && aboveRecoverSince && now - aboveRecoverSince >= LOW_HOLD_MS) {
    state = State::Ok;
    push(Event::Recovered);
  }
}

}  // namespace

void begin(uint8_t batteryPin, uint8_t usbDetectPin) {
  batPin = batteryPin;
  usbPin = usbDetectPin;
  analogSetPinAttenuation(batPin, ADC_11db);  // reads up to ~3.1 V
  analogSetPinAttenuation(usbPin, ADC_11db);
  nextSample = millis();
}

void update() {
  uint32_t now = millis();
  if ((int32_t)(now - nextSample) < 0) return;
  nextSample = now + SAMPLE_MS;

  float b = readVolts(batPin);
  float u = readVolts(usbPin);
  if (!started) {
    batV = b;
    usbV = u;
    started = true;
  } else {
    batV += (b - batV) * 0.05f;  // ~1 s smoothing
    usbV += (u - usbV) * 0.3f;
  }
  updatePresence(b);
  updatePlug();
  updateLevel(now);

  if (live && (int32_t)(now - nextPrint) >= 0) {
    nextPrint = now + 1000;
    const char* st = state == State::Critical ? "CRITICAL" : state == State::Low ? "LOW" : "ok";
    Serial.printf("power: battery %.2f V (now %.2f) %s %d%%%s | USB %.2f V %s | %s\n", batV, b,
                  present ? "present" : "NOT FOUND", percent(), fakePct >= 0 ? " (fake)" : "", usbV,
                  isPlugged ? "PLUGGED" : "unplugged", st);
  }
}

Event poll() {
  if (qHead == qTail) return Event::None;
  Event e = queue[qHead];
  qHead = (qHead + 1) % 8;
  return e;
}

const char* name(Event e) {
  switch (e) {
    case Event::Plugged: return "charger plugged in";
    case Event::Unplugged: return "charger unplugged";
    case Event::Low: return "battery low";
    case Event::Critical: return "battery critical";
    case Event::Recovered: return "battery ok again";
    default: return "none";
  }
}

bool plugged() { return isPlugged; }
bool batteryPresent() { return present || fakePct >= 0; }
float batteryVolts() { return present ? batV : 0; }
float usbVolts() { return usbV; }

int percent() {
  if (fakePct >= 0) return fakePct;
  if (!present) return -1;
  return voltsToPercent(isPlugged ? batV - CHARGE_OFFSET_V : batV);
}

bool low() { return state != State::Ok; }
bool critical() { return state == State::Critical; }

void setFakePercent(int pct) {
  fakePct = pct < 0 ? -1 : constrain(pct, 0, 100);
  belowLowSince = belowCritSince = aboveRecoverSince = 0;
}

void setLive(bool on) {
  live = on;
  nextPrint = millis();
}

}  // namespace power

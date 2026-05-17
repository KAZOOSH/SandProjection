/*
 * Simple LED Strobe Controller — WiFi / OSC Edition
 * --------------------------------------------------
 * Wemos D1 Mini (ESP8266)
 *
 * Drives 8 simple LEDs (one per pin D1–D8) as a synchronised strobe.
 * All LEDs toggle on/off together. Timing is handled by a 100 µs hardware
 * timer so WiFi latency never delays transitions.
 *
 * Dependencies (install via Library Manager):
 *   - ArduinoOSC  (by hideakitai)
 *
 * Wiring:
 *   LED anode → 330 Ω resistor → D1..D8
 *   LED cathode → GND
 *
 * WiFi:
 *   Edit WIFI_SSID and WIFI_PASS below.
 *   The D1 Mini prints its IP on boot — use that as strobe.ip in settings.json.
 *
 * OSC messages received on UDP port 8000:
 *   /strobe/state  <int onUs> <int offUs> <int syncPosUs> <int r> <int g> <int b> <int brightness> <int sync>
 *                  (r/g/b/brightness are accepted for protocol compatibility but ignored)
 *   /strobe/status (no args) — print current settings to Serial
 */

#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <ArduinoOSCWiFi.h>

// ── WiFi credentials ──────────────────────────────────────────────────────────
#define WIFI_SSID   "Kazoosh!-MIMIR"
#define WIFI_PASS   "ugabuga123"

// ── OSC ───────────────────────────────────────────────────────────────────────
#define OSC_PORT    8000

// ── LED pins (D1–D8 on Wemos D1 Mini → GPIO 5,4,0,2,14,12,13,15) ─────────────
const uint8_t LED_PINS[] = { 5, 4, 0, 2, 14, 12, 13, 15 };
const uint8_t NUM_PINS   = sizeof(LED_PINS) / sizeof(LED_PINS[0]);

// ── Strobe timing (µs) — volatile: written from main loop, read from ISR ──────
volatile unsigned long timeOnUs   = 10000;
volatile unsigned long timeOffUs  = 90000;
volatile unsigned long cycleStart = 0;

// ── Pending LED state (set by ISR, consumed by loop) ─────────────────────────
volatile bool pendingChange = false;
volatile bool pendingState  = false;
volatile bool ledState      = false;

uint8_t lastSyncMode = 1;

// ── Helper: set all LEDs ──────────────────────────────────────────────────────
inline void setLeds(bool on) {
  uint8_t val = on ? HIGH : LOW;
  for (uint8_t i = 0; i < NUM_PINS; i++)
    digitalWrite(LED_PINS[i], val);
}

// ── Timer1 ISR — fires every 100 µs ──────────────────────────────────────────
void IRAM_ATTR strobeISR() {
  unsigned long on     = timeOnUs;
  unsigned long off    = timeOffUs;
  unsigned long period = on + off;

  bool want;
  if (period == 0) {
    want = true;
  } else if (on == 0) {
    want = false;
  } else {
    unsigned long elapsed = (micros() - cycleStart) % period;
    want = (elapsed < on);
  }

  if (want != ledState) {
    ledState      = want;
    pendingState  = want;
    pendingChange = true;
  }
}

// ── Status print ─────────────────────────────────────────────────────────────
void printStatus() {
  unsigned long periodUs = timeOnUs + timeOffUs;
  Serial.println(F("---- Current Settings ----"));
  Serial.print(F("  IP       : ")); Serial.println(WiFi.localIP());
  Serial.print(F("  OSC port : ")); Serial.println(OSC_PORT);
  Serial.print(F("  timeOn   : ")); Serial.print(timeOnUs);  Serial.println(F(" us"));
  Serial.print(F("  timeOff  : ")); Serial.print(timeOffUs); Serial.println(F(" us"));
  Serial.print(F("  period   : ")); Serial.print(periodUs / 1000); Serial.println(F(" ms"));
  if (periodUs > 0) {
    Serial.print(F("  freq     : "));
    Serial.print(1000000.0f / (float)periodUs, 2);
    Serial.println(F(" Hz"));
    Serial.print(F("  duty     : "));
    Serial.print((float)timeOnUs / (float)periodUs * 100.0f, 1);
    Serial.println(F(" %"));
  }
  Serial.println(F("--------------------------"));
}

// ── OSC callbacks ─────────────────────────────────────────────────────────────
void oscState(OscMessage& msg) {
  if (msg.size() < 2) return;

  unsigned long newOnUs   = (unsigned long)max(0, msg.arg<int>(0));
  unsigned long newOffUs  = (unsigned long)max(0, msg.arg<int>(1));
  unsigned long syncPosUs = (msg.size() >= 3) ? (unsigned long)max(0, msg.arg<int>(2)) : 0;
  // args 3–6 (r,g,b,brightness) ignored for simple LEDs
  uint8_t syncMode = (msg.size() >= 8) ? (uint8_t)constrain(msg.arg<int>(7), 0, 2) : 1;

  bool doSync = (syncMode == 1) || (syncMode == 2 && lastSyncMode != 2);

  unsigned long oldPeriod = timeOnUs + timeOffUs;
  unsigned long newPeriod = newOnUs + newOffUs;

  timeOnUs  = newOnUs;
  timeOffUs = newOffUs;

  if (doSync) {
    cycleStart = micros() - (newPeriod > 0 ? syncPosUs % newPeriod : 0);
  } else if (newPeriod != oldPeriod && oldPeriod > 0 && newPeriod > 0) {
    unsigned long now     = micros();
    unsigned long elapsed = (now - cycleStart) % oldPeriod;
    cycleStart = now - (unsigned long)((uint64_t)elapsed * newPeriod / oldPeriod);
  }
  lastSyncMode = syncMode;
}

void oscStatus(OscMessage& msg) {
  (void)msg;
  printStatus();
}

// ── Setup ─────────────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println(F("Simple LED OSC Strobe Controller"));

  for (uint8_t i = 0; i < NUM_PINS; i++) {
    pinMode(LED_PINS[i], OUTPUT);
    digitalWrite(LED_PINS[i], LOW);
  }

  Serial.print(F("Connecting to ")); Serial.print(WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print('.');
  }
  Serial.println();
  Serial.print(F("Connected! IP: "));
  Serial.println(WiFi.localIP());

  OscWiFi.subscribe(OSC_PORT, "/strobe/state",  oscState);
  OscWiFi.subscribe(OSC_PORT, "/strobe/status", oscStatus);

  cycleStart = micros();

  // Timer1: TIM_DIV16 → 5 MHz tick → 500 ticks = 100 µs per interrupt
  timer1_attachInterrupt(strobeISR);
  timer1_enable(TIM_DIV16, TIM_EDGE, TIM_LOOP);
  timer1_write(500);

  printStatus();
}

// ── Loop ─────────────────────────────────────────────────────────────────────
void loop() {
  if (pendingChange) {
    bool state = pendingState;
    pendingChange = false;
    setLeds(state);
  }

  OscWiFi.update();
}

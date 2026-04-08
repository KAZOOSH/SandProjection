/*
 * WS2811 LED Strip Strobe Controller — WiFi / OSC Edition
 * --------------------------------------------------------
 * Wemos D1 Mini (ESP8266)
 *
 * Controls a WS2811 LED strip with configurable strobe parameters
 * received via OSC (Open Sound Control) over UDP/WiFi.
 *
 * Dependencies (install via Library Manager):
 *   - FastLED
 *   - ArduinoOSC  (by hideakitai)
 *
 * Wiring:
 *   - LED strip data pin -> D7 (GPIO13) on D1 Mini
 *   - LED strip power    -> 5V external supply
 *   - GND shared between D1 Mini and LED supply
 *
 * WiFi:
 *   Edit WIFI_SSID and WIFI_PASS below.
 *   The D1 Mini will print its IP on boot — send OSC packets to that IP.
 *
 * OSC address map  (all received on UDP port 8000):
 *   /strobe/state  <int onUs> <int offUs> <int syncPosUs> <int r> <int g> <int b> <int brightness> <int sync>
 *                   sync: 0=free-run  1=always sync  2=sync once on transition then free-run
 *                             - full state update, sent every 20 ms by host
 *   /strobe/status (no args)  - print settings to Serial
 *
 * Timing architecture:
 *   Timer1 fires every 100 µs and sets a pending-change flag when the strobe
 *   should transition.  loop() applies the change (FastLED.show) immediately,
 *   before processing any OSC packets, so WiFi latency never delays transitions.
 *
 * Phase explanation:
 *   cycleStart encodes the phase offset.  elapsed = (micros() - cycleStart) % period.
 *   LED is ON while elapsed < timeOnUs.
 */

#include <ESP8266WiFi.h>
#include <WiFiUdp.h>
#include <ArduinoOSCWiFi.h>
#include <FastLED.h>

// ── WiFi credentials ──────────────────────────────────────────────────────────
#define WIFI_SSID   "donnerkuppel"
#define WIFI_PASS   "k4z00sh!"

// ── OSC ───────────────────────────────────────────────────────────────────────
#define OSC_PORT    8000        // UDP port to listen on

// ── Hardware ──────────────────────────────────────────────────────────────────
#define DATA_PIN    13          // D7 on Wemos D1 Mini
#define NUM_LEDS    40
#define LED_OFFSET  0          // first LED index to use (skip this many from the start)
#define LED_TYPE    WS2812
#define COLOR_ORDER RGB

// ── Strobe parameters (all in µs) ────────────────────────────────────────────
// Written from main loop (OSC callback), read from ISR — use volatile.
volatile unsigned long timeOnUs  = 10000;
volatile unsigned long timeOffUs = 90000;
volatile unsigned long cycleStart = 0;   // micros() timestamp encoding phase

CRGB    strobeColor = CRGB::White;       // only read/written in main loop
uint8_t brightness  = 255;

// ── Pending LED change (set by ISR, consumed by loop) ────────────────────────
volatile bool pendingChange = false;
volatile bool pendingState  = false;
volatile bool ledState      = false;

uint8_t lastSyncMode = 1;  // tracks previous sync value for one-shot detection

// ── Timer1 ISR — fires every 100 µs ──────────────────────────────────────────
// Determines whether the strobe should be on or off and flags a change.
// Must NOT call FastLED or any Arduino library functions.
void IRAM_ATTR strobeISR() {
  unsigned long on  = timeOnUs;
  unsigned long off = timeOffUs;
  unsigned long period = on + off;

  bool want;
  if (period == 0) {
    want = true;               // period==0: always on
  } else if (on == 0) {
    want = false;              // duty==0: always off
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

// ─────────────────────────────────────────────────────────────────────────────
void printStatus() {
  unsigned long periodUs = timeOnUs + timeOffUs;
  Serial.println(F("---- Current Settings ----"));
  Serial.print(F("  IP       : ")); Serial.println(WiFi.localIP());
  Serial.print(F("  OSC port : ")); Serial.println(OSC_PORT);
  Serial.print(F("  LEDs     : ")); Serial.print(LED_OFFSET); Serial.print(F("..")); Serial.println(NUM_LEDS - 1);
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
  Serial.print(F("  color    : R:")); Serial.print(strobeColor.r);
  Serial.print(F(" G:")); Serial.print(strobeColor.g);
  Serial.print(F(" B:")); Serial.println(strobeColor.b);
  Serial.print(F("  brightness: ")); Serial.println(brightness);
  Serial.println(F("--------------------------"));
}

// ── OSC callbacks ─────────────────────────────────────────────────────────────

// /strobe/state  onUs offUs syncPosUs r g b brightness sync
void oscState(OscMessage& msg) {
  if (msg.size() < 7) return;

  unsigned long newOnUs   = (unsigned long)max(0, msg.arg<int>(0));
  unsigned long newOffUs  = (unsigned long)max(0, msg.arg<int>(1));
  unsigned long syncPosUs = (unsigned long)max(0, msg.arg<int>(2));
  int r = constrain(msg.arg<int>(3), 0, 255);
  int g = constrain(msg.arg<int>(4), 0, 255);
  int b = constrain(msg.arg<int>(5), 0, 255);
  uint8_t newBright = (uint8_t)constrain(msg.arg<int>(6), 0, 255);
  uint8_t syncMode  = (msg.size() < 8) ? 1 : (uint8_t)constrain(msg.arg<int>(7), 0, 2);

  // sync=1: always sync  sync=0: never sync  sync=2: handled by host (arrives as 0 or 1)
  bool doSync = (syncMode == 1) || (syncMode == 2 && lastSyncMode != 2);

  unsigned long oldPeriod = timeOnUs + timeOffUs;
  unsigned long newPeriod = newOnUs + newOffUs;

  // Update timing — ISR reads these, so write atomically where possible.
  // On ESP8266 32-bit writes are atomic; accept a one-cycle glitch on update.
  timeOnUs  = newOnUs;
  timeOffUs = newOffUs;

  if (doSync) {
    cycleStart = micros() - (newPeriod > 0 ? syncPosUs % newPeriod : 0);
  } else if (newPeriod != oldPeriod && oldPeriod > 0 && newPeriod > 0) {
    // Period changed without a sync command: preserve the current phase fraction
    // so the strobe continues smoothly at the new rate instead of restarting.
    unsigned long now     = micros();
    unsigned long elapsed = (now - cycleStart) % oldPeriod;
    cycleStart = now - (unsigned long)((uint64_t)elapsed * newPeriod / oldPeriod);
  }
  lastSyncMode = syncMode;

  strobeColor = CRGB(r, g, b);

  if (newBright != brightness) {
    brightness = newBright;
    FastLED.setBrightness(brightness);
  }
}

void oscStatus(OscMessage& msg) {
  (void)msg;
  printStatus();
}

CRGB leds[NUM_LEDS];

// ─────────────────────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println();
  Serial.println(F("WS2811 OSC Strobe Controller"));

  // Connect WiFi
  Serial.print(F("Connecting to ")); Serial.print(WIFI_SSID);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print('.');
  }
  Serial.println();
  Serial.print(F("Connected! IP: "));
  Serial.println(WiFi.localIP());

  // Register OSC handlers
  OscWiFi.subscribe(OSC_PORT, "/strobe/state",  oscState);
  OscWiFi.subscribe(OSC_PORT, "/strobe/status", oscStatus);

  // FastLED init
  FastLED.addLeds<LED_TYPE, DATA_PIN, COLOR_ORDER>(leds, NUM_LEDS);
  FastLED.setBrightness(brightness);
  FastLED.clear(true);

  cycleStart = micros();

  // Timer1: TIM_DIV16 → 80 MHz / 16 = 5 MHz tick (200 ns/tick)
  // 500 ticks × 200 ns = 100 µs per interrupt
  timer1_attachInterrupt(strobeISR);
  timer1_enable(TIM_DIV16, TIM_EDGE, TIM_LOOP);
  timer1_write(500);

  printStatus();
}

// ─────────────────────────────────────────────────────────────────────────────
void loop() {
  // Apply any pending LED state change immediately — before OSC processing
  // so WiFi latency never delays a strobe transition.
  if (pendingChange) {
    bool state = pendingState;   // snapshot volatile
    pendingChange = false;
    if (state) {
      fill_solid(leds + LED_OFFSET, NUM_LEDS - LED_OFFSET, strobeColor);
    } else {
      fill_solid(leds + LED_OFFSET, NUM_LEDS - LED_OFFSET, CRGB::Black);
    }
    FastLED.show();
  }

  // Handle incoming OSC packets (can take 1–5 ms; strobe timing is unaffected)
  OscWiFi.update();
}

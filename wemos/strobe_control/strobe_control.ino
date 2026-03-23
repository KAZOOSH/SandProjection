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
 *   /strobe/state  <int onMs> <int offMs> <int phaseMs> <int r> <int g> <int b> <int brightness>
 *                             - full state update, sent every 20 ms by host
 *   /strobe/status (no args)  - print settings to Serial
 *
 * Phase explanation:
 *   Cycle layout: [0..phase) = OFF | [phase..phase+timeOn) = ON | rest = OFF
 *   Period = timeOn + timeOff.  Phase is auto-clamped to < period.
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
#define NUM_LEDS    15
#define LED_TYPE    WS2811
#define COLOR_ORDER RGB

// ── Strobe parameters ─────────────────────────────────────────────────────────
unsigned long timeOn   = 10;      // ms  (display / OSC)
unsigned long timeOff  = 90;      // ms  (display / OSC)
unsigned long phaseUs  = 0;       // µs  (OSC arg 2)

// derived µs values used by the state machine
unsigned long timeOnUs  = 10000;
unsigned long timeOffUs = 90000;

CRGB    strobeColor = CRGB::White;
uint8_t brightness  = 255;

// ── Internal state ────────────────────────────────────────────────────────────
CRGB leds[NUM_LEDS];
unsigned long cycleStart = 0;     // micros() timestamp
bool          ledState   = false;

// ─────────────────────────────────────────────────────────────────────────────
void applyPhase() {
  unsigned long period = timeOnUs + timeOffUs;
  cycleStart = micros() - (period > 0 ? (phaseUs % period) : 0);
  ledState = false;
}

void printStatus() {
  unsigned long periodUs = timeOnUs + timeOffUs;
  Serial.println(F("---- Current Settings ----"));
  Serial.print(F("  IP       : ")); Serial.println(WiFi.localIP());
  Serial.print(F("  OSC port : ")); Serial.println(OSC_PORT);
  Serial.print(F("  timeOn   : ")); Serial.print(timeOn);  Serial.println(F(" ms"));
  Serial.print(F("  timeOff  : ")); Serial.print(timeOff); Serial.println(F(" ms"));
  Serial.print(F("  period   : ")); Serial.print(timeOn + timeOff); Serial.println(F(" ms"));
  if (periodUs > 0) {
    Serial.print(F("  freq     : "));
    Serial.print(1000000.0f / (float)periodUs, 2);
    Serial.println(F(" Hz"));
    Serial.print(F("  duty     : "));
    Serial.print((float)timeOnUs / (float)periodUs * 100.0f, 1);
    Serial.println(F(" %"));
  }
  Serial.print(F("  phase    : ")); Serial.print(phaseUs); Serial.println(F(" us"));
  Serial.print(F("  color    : R:")); Serial.print(strobeColor.r);
  Serial.print(F(" G:")); Serial.print(strobeColor.g);
  Serial.print(F(" B:")); Serial.println(strobeColor.b);
  Serial.print(F("  brightness: ")); Serial.println(brightness);
  Serial.println(F("--------------------------"));
}

// ── OSC callbacks ─────────────────────────────────────────────────────────────

// /strobe/state  onMs offMs phaseMs r g b brightness
void oscState(OscMessage& msg) {
  if (msg.size() < 7) return;

  unsigned long newOn    = (unsigned long)max(0, msg.arg<int>(0));
  unsigned long newOff   = (unsigned long)max(0, msg.arg<int>(1));
  unsigned long newPhaseUs = (unsigned long)max(0, msg.arg<int>(2));
  int r = constrain(msg.arg<int>(3), 0, 255);
  int g = constrain(msg.arg<int>(4), 0, 255);
  int b = constrain(msg.arg<int>(5), 0, 255);
  uint8_t newBright = (uint8_t)constrain(msg.arg<int>(6), 0, 255);
  bool timingChanged = (newOn != timeOn || newOff != timeOff || newPhaseUs != phaseUs);

  timeOn    = newOn;
  timeOff   = newOff;
  timeOnUs  = newOn  * 1000UL;
  timeOffUs = newOff * 1000UL;
  phaseUs   = newPhaseUs;

  strobeColor = CRGB(r, g, b);

  if (newBright != brightness) {
    brightness = newBright;
    FastLED.setBrightness(brightness);
  }

  if (timingChanged) applyPhase();
}

void oscStatus(OscMessage& msg) {
  (void)msg;
  printStatus();
}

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

  applyPhase();
  printStatus();
}

// ─────────────────────────────────────────────────────────────────────────────
void loop() {
  // Handle incoming OSC packets
  OscWiFi.update();

  // Strobe state machine — all timing in µs for 100 µs phase resolution
  unsigned long now    = micros();
  unsigned long period = timeOnUs + timeOffUs;

  if (period == 0) {
    fill_solid(leds, NUM_LEDS, strobeColor);
    FastLED.show();
    return;
  }

  unsigned long elapsed      = (now - cycleStart) % period;
  unsigned long clampedPhase = phaseUs % period;
  bool shouldBeOn;

  if (timeOnUs == 0) {
    shouldBeOn = false;
  } else if (clampedPhase + timeOnUs <= period) {
    shouldBeOn = (elapsed >= clampedPhase) && (elapsed < clampedPhase + timeOnUs);
  } else {
    unsigned long wrap = (clampedPhase + timeOnUs) - period;
    shouldBeOn = (elapsed >= clampedPhase) || (elapsed < wrap);
  }

  if (shouldBeOn != ledState) {
    ledState = shouldBeOn;
    if (ledState) {
      fill_solid(leds, NUM_LEDS, strobeColor);
    } else {
      FastLED.clear();
    }
    FastLED.show();
  }
}

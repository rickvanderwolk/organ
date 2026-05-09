// ============================================================================
// TRAIL-MATRIX-TEST - Matrix-only hardware test
// ============================================================================
//
// Diagnostic order (each step prints to Serial @ 9600 baud):
//   Step 1: light ONLY LED 0 in red       -> proves wiring + first LED + lib
//   Step 2: light ONLY LED 0 in green
//   Step 3: light ONLY LED 0 in blue
//   Step 4: all 64 LEDs red, then green, then blue
//   Step 5: sweep one white LED across indices 0..63
//
// If Step 1 fails (LED 0 stays dark): bedrading (DIN/GND/5V) of dode LED 0.
// If Step 1 works but Step 4 doesn't: voeding zakt in onder belasting.
// ============================================================================

#include <Adafruit_NeoPixel.h>

const int LED_PIN = 6;

const int MATRIX_WIDTH = 8;
const int MATRIX_HEIGHT = 8;
const int NUM_LEDS = MATRIX_WIDTH * MATRIX_HEIGHT;

const int BRIGHTNESS = 25;

Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);

void clearAll() {
  for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, 0);
  strip.show();
}

void fillAll(uint32_t color) {
  for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, color);
  strip.show();
}

void onlyOne(int index, uint32_t color) {
  for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, 0);
  strip.setPixelColor(index, color);
  strip.show();
}

void setup() {
  Serial.begin(9600);
  Serial.println(F("=== MATRIX TEST ==="));

  strip.begin();
  strip.setBrightness(BRIGHTNESS);
  clearAll();
  delay(500);

  // --- Step 1-3: only LED 0 ---
  Serial.println(F("Step 1: LED 0 = RED"));
  onlyOne(0, strip.Color(255, 0, 0));
  delay(2000);

  Serial.println(F("Step 2: LED 0 = GREEN"));
  onlyOne(0, strip.Color(0, 255, 0));
  delay(2000);

  Serial.println(F("Step 3: LED 0 = BLUE"));
  onlyOne(0, strip.Color(0, 0, 255));
  delay(2000);

  clearAll();
  delay(500);

  // --- Step 4: all LEDs ---
  Serial.println(F("Step 4a: ALL = RED"));
  fillAll(strip.Color(255, 0, 0));
  delay(1500);

  Serial.println(F("Step 4b: ALL = GREEN"));
  fillAll(strip.Color(0, 255, 0));
  delay(1500);

  Serial.println(F("Step 4c: ALL = BLUE"));
  fillAll(strip.Color(0, 0, 255));
  delay(1500);

  clearAll();
  delay(500);

  // --- Step 5: sweep ---
  Serial.println(F("Step 5: sweep LEDs 0..63"));
  for (int i = 0; i < NUM_LEDS; i++) {
    onlyOne(i, strip.Color(255, 255, 255));
    Serial.print(F("LED ")); Serial.println(i);
    delay(150);
  }
  clearAll();

  Serial.println(F("=== DONE - looping LED 0 red ==="));
}

void loop() {
  // Keep LED 0 blinking red so you can see the sketch is still alive.
  onlyOne(0, strip.Color(255, 0, 0));
  delay(500);
  clearAll();
  delay(500);
}

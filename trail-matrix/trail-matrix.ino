// ============================================================================
// TRAIL-MATRIX - Scrolling frequency visualizer for 8x8 RGB LED matrix
// ============================================================================
//
// How it works:
// 1. Microphone captures audio (64 samples)
// 2. FFT splits sound into 8 frequency bands
// 3. One edge of the matrix shows real-time bands (8 LEDs, one per band)
// 4. Every SCROLL_MS the pattern scrolls in the chosen direction
// 5. Older positions fade out
//
// SCROLL_DIRECTION options:
//   DOWN  - real-time bands on top row, history scrolls down
//   UP    - real-time bands on bottom row, history scrolls up
//   RIGHT - real-time bands on left column, history scrolls right
//   LEFT  - real-time bands on right column, history scrolls left
//
// ============================================================================

#include <Adafruit_NeoPixel.h>
#include <arduinoFFT.h>

// ============================================================================
// SETTINGS - Adjust to taste
// ============================================================================

// --- General ---
const int BRIGHTNESS = 80;            // LED brightness (0-255)
                                      // Keep <=100 to stay within 1.5A supply

// --- Direction ---
// 0 = DOWN  (bands top,    scroll down)
// 1 = UP    (bands bottom, scroll up)
// 2 = RIGHT (bands left,   scroll right)
// 3 = LEFT  (bands right,  scroll left)
const int SCROLL_DIRECTION = 2;

// --- Sensitivity ---
const float THRESHOLD = 0.40;         // Activation threshold (0.0-1.0)
const bool USE_INTENSITY = true;      // brightness varies with volume
const float MIN_INTENSITY = 0.40;     // floor for dim LEDs

// --- Scroll effect ---
const int SCROLL_MS = 40;             // Scroll speed in ms (lower = faster)
const float FADE_AMOUNT = 1.0;        // Fade per scroll step (lower = faster fade)

// ============================================================================
// MATRIX LAYOUT - Adjust for your matrix wiring
// ============================================================================

const int MATRIX_WIDTH = 8;
const int MATRIX_HEIGHT = 8;
const int NUM_LEDS = MATRIX_WIDTH * MATRIX_HEIGHT;

// SERPENTINE: most 8x8 NeoPixel matrices zigzag — odd rows go right-to-left.
// If your image looks mirrored on every other row, flip this.
const bool SERPENTINE = false;

// FIRST_LED_TOP_LEFT: where pixel 0 is physically located on the matrix.
// If the image appears upside down or mirrored, flip these.
const bool FIRST_LED_AT_TOP = true;   // true = pixel 0 is on top edge
const bool FIRST_LED_AT_LEFT = true;  // true = pixel 0 is on left edge

// ============================================================================
// FREQUENCY BANDS
// ============================================================================

const int NUM_BANDS = 8;

const int BAND_START[8] = {
  2,    // Band 0: ~156 Hz (sub-bass)
  3,    // Band 1: ~234 Hz (bass)
  5,    // Band 2: ~390 Hz (low-mid)
  7,    // Band 3: ~547 Hz (mid)
  10,   // Band 4: ~781 Hz (mid)
  14,   // Band 5: ~1094 Hz (high-mid)
  19,   // Band 6: ~1484 Hz (presence)
  25    // Band 7: ~1953 Hz (treble)
};
const int BAND_END = 32;

const float BAND_NOISE[8] = {
  200, 80, 80, 80, 80, 80, 80, 80
};

const bool BAND_ENABLED[8] = {
  true, true, true, true, true, true, true, true
};

// ============================================================================
// COLORS (0xRRGGBB)
// ============================================================================

const uint32_t COLORS[8] = {
  0x0044FF,  // Band 0: Deep blue
  0x2200FF,  // Band 1: Blue-purple
  0x6600FF,  // Band 2: Purple
  0x9900FF,  // Band 3: Violet
  0xCC00FF,  // Band 4: Magenta-purple
  0xFF00CC,  // Band 5: Magenta
  0xFF0088,  // Band 6: Hot pink
  0xFF0044   // Band 7: Pink-red
};

// ============================================================================
// HARDWARE
// ============================================================================

const int MIC_PIN = A0;
const int LED_PIN = 6;

// ============================================================================
// FFT CONFIGURATION
// ============================================================================

const uint16_t SAMPLES = 64;
const double SAMPLE_FREQ = 5000;

// ============================================================================
// INTERNAL
// ============================================================================

Adafruit_NeoPixel strip(NUM_LEDS, LED_PIN, NEO_GRB + NEO_KHZ800);

double vReal[SAMPLES];
double vImag[SAMPLES];
ArduinoFFT<double> FFT = ArduinoFFT<double>(vReal, vImag, SAMPLES, SAMPLE_FREQ);

float bands[NUM_BANDS];
float bandPeaks[NUM_BANDS];
float bandWindowPeak[NUM_BANDS];   // peak intensity during current scroll window

unsigned long lastScroll = 0;

// ============================================================================
// MATRIX HELPERS
// ============================================================================

// Map logical (x,y) — origin at top-left, y grows down — to physical LED index.
int xy(int x, int y) {
  if (x < 0 || x >= MATRIX_WIDTH || y < 0 || y >= MATRIX_HEIGHT) return 0;

  int physX = FIRST_LED_AT_LEFT ? x : (MATRIX_WIDTH - 1 - x);
  int physY = FIRST_LED_AT_TOP  ? y : (MATRIX_HEIGHT - 1 - y);

  if (SERPENTINE && (physY % 2 == 1)) {
    physX = MATRIX_WIDTH - 1 - physX;
  }
  return physY * MATRIX_WIDTH + physX;
}

// Map band index (0..7) to its (x,y) on the real-time edge.
// Convention: low frequencies left/bottom, high frequencies right/top.
void bandPos(int b, int &x, int &y) {
  switch (SCROLL_DIRECTION) {
    case 0: x = b; y = 0; break;                                       // DOWN  - top row,    laag links / hoog rechts
    case 1: x = b; y = MATRIX_HEIGHT - 1; break;                       // UP    - bottom row, laag links / hoog rechts
    case 2: x = 0; y = MATRIX_HEIGHT - 1 - b; break;                   // RIGHT - left col,   laag onder / hoog boven
    case 3: x = MATRIX_WIDTH - 1; y = MATRIX_HEIGHT - 1 - b; break;    // LEFT  - right col,  laag onder / hoog boven
    default: x = b; y = 0;
  }
}

uint32_t dimColor(uint32_t color, float intensity) {
  uint8_t r = ((color >> 16) & 0xFF) * intensity;
  uint8_t g = ((color >> 8) & 0xFF) * intensity;
  uint8_t b = (color & 0xFF) * intensity;
  return strip.Color(r, g, b);
}

uint32_t fadeColor(uint32_t color, float factor) {
  uint8_t r = ((color >> 16) & 0xFF) * factor;
  uint8_t g = ((color >> 8) & 0xFF) * factor;
  uint8_t b = (color & 0xFF) * factor;
  return strip.Color(r, g, b);
}

// ============================================================================
// SETUP / LOOP
// ============================================================================

void setup() {
  strip.begin();
  strip.setBrightness(BRIGHTNESS);

  for (int i = 0; i < NUM_LEDS; i++) {
    strip.setPixelColor(i, 0);
  }
  strip.show();

  for (int i = 0; i < NUM_BANDS; i++) {
    bandPeaks[i] = BAND_NOISE[i];
    bandWindowPeak[i] = 0;
  }
}

void loop() {
  sampleAudio();
  analyzeFFT();

  // Track peak intensity per band during the current scroll window.
  // The matrix isn't touched here — the leading edge is painted only at
  // scroll-time so every column moves together (no real-time flicker).
  for (int b = 0; b < NUM_BANDS; b++) {
    if (!BAND_ENABLED[b]) {
      bandWindowPeak[b] = 0;
      continue;
    }

    float currentIntensity = 0;
    bool active = (bands[b] > BAND_NOISE[b]) &&
                  (bands[b] > bandPeaks[b] * THRESHOLD);
    if (active) {
      if (USE_INTENSITY) {
        currentIntensity = (bands[b] - BAND_NOISE[b]) / (bandPeaks[b] - BAND_NOISE[b] + 1);
        currentIntensity = constrain(currentIntensity, MIN_INTENSITY, 1.0);
      } else {
        currentIntensity = 1.0;
      }
    }

    if (currentIntensity > bandWindowPeak[b]) {
      bandWindowPeak[b] = currentIntensity;
    }
  }

  // Scroll history
  unsigned long now = millis();
  if (now - lastScroll >= SCROLL_MS) {
    lastScroll = now;

    switch (SCROLL_DIRECTION) {
      case 0:  // DOWN: row N ← row N-1, process bottom-up
        for (int y = MATRIX_HEIGHT - 1; y >= 1; y--) {
          for (int x = 0; x < MATRIX_WIDTH; x++) {
            uint32_t c = strip.getPixelColor(xy(x, y - 1));
            strip.setPixelColor(xy(x, y), fadeColor(c, FADE_AMOUNT));
          }
        }
        break;
      case 1:  // UP: row N ← row N+1, process top-down
        for (int y = 0; y < MATRIX_HEIGHT - 1; y++) {
          for (int x = 0; x < MATRIX_WIDTH; x++) {
            uint32_t c = strip.getPixelColor(xy(x, y + 1));
            strip.setPixelColor(xy(x, y), fadeColor(c, FADE_AMOUNT));
          }
        }
        break;
      case 2:  // RIGHT: col N ← col N-1, process right-to-left
        for (int x = MATRIX_WIDTH - 1; x >= 1; x--) {
          for (int y = 0; y < MATRIX_HEIGHT; y++) {
            uint32_t c = strip.getPixelColor(xy(x - 1, y));
            strip.setPixelColor(xy(x, y), fadeColor(c, FADE_AMOUNT));
          }
        }
        break;
      case 3:  // LEFT: col N ← col N+1, process left-to-right
        for (int x = 0; x < MATRIX_WIDTH - 1; x++) {
          for (int y = 0; y < MATRIX_HEIGHT; y++) {
            uint32_t c = strip.getPixelColor(xy(x + 1, y));
            strip.setPixelColor(xy(x, y), fadeColor(c, FADE_AMOUNT));
          }
        }
        break;
    }

    // Paint the leading edge with the peaks captured during this window
    for (int b = 0; b < NUM_BANDS && b < 8; b++) {
      int rx, ry;
      bandPos(b, rx, ry);
      if (BAND_ENABLED[b] && bandWindowPeak[b] > 0) {
        strip.setPixelColor(xy(rx, ry), dimColor(COLORS[b], bandWindowPeak[b]));
      } else {
        strip.setPixelColor(xy(rx, ry), 0);
      }
    }

    // Reset for next window
    for (int b = 0; b < NUM_BANDS; b++) bandWindowPeak[b] = 0;
  }

  // Update peaks (auto-gain)
  for (int b = 0; b < NUM_BANDS; b++) {
    if (bands[b] > bandPeaks[b]) {
      bandPeaks[b] = bands[b];
    } else {
      bandPeaks[b] = bandPeaks[b] * 0.993 + BAND_NOISE[b] * 0.007;
    }
  }

  strip.show();
}

void sampleAudio() {
  unsigned long start = micros();
  for (int i = 0; i < SAMPLES; i++) {
    while (micros() - start < (i * (1000000.0 / SAMPLE_FREQ))) {}
    vReal[i] = analogRead(MIC_PIN);
    vImag[i] = 0;
  }
}

void analyzeFFT() {
  FFT.windowing(FFTWindow::Hamming, FFTDirection::Forward);
  FFT.compute(FFTDirection::Forward);
  FFT.complexToMagnitude();

  for (int b = 0; b < NUM_BANDS; b++) {
    bands[b] = 0;
    int count = 0;
    int endBin = (b < NUM_BANDS - 1) ? BAND_START[b + 1] : BAND_END;

    for (int i = BAND_START[b]; i < endBin; i++) {
      bands[b] += vReal[i];
      count++;
    }
    if (count > 0) bands[b] /= count;
  }
}

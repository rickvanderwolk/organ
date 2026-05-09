// ============================================================================
// SPECTRUM-MATRIX - Classic 8-band spectrum analyzer for 8x8 LED matrix
// ============================================================================
//
// How it works:
// 1. Microphone captures audio (64 samples)
// 2. FFT splits sound into 8 frequency bands
// 3. Each band is a column on the matrix (left = bass, right = treble)
// 4. Column height grows with band volume (1-8 LEDs lit, bottom-up)
// 5. A white "peak hold" dot above each column slowly falls back down
//
// Visual:
//   Col 0 = sub-bass (deep blue)    Col 4 = magenta-purple
//   Col 1 = bass (blue-purple)      Col 5 = magenta
//   Col 2 = low-mid (purple)        Col 6 = hot pink
//   Col 3 = mid (violet)            Col 7 = pink-red (treble)
//
// ============================================================================

#include <Adafruit_NeoPixel.h>
#include <arduinoFFT.h>

// ============================================================================
// SETTINGS
// ============================================================================

const int BRIGHTNESS = 80;            // 0-255 (keep <=100 on 1.5A supply)

const float SENSITIVITY = 1.3;        // Multiplier for bar height (higher = bars fuller)
const float MIN_BAR = 0.0;            // Minimum bar height in LEDs (0-8)
                                      // Set to 1.0 if you want at least one LED always lit per column

const bool SHOW_PEAKS = true;         // White peak-hold dots
const float PEAK_FALL = 0.05;         // How fast peak falls (LEDs per frame)
const int PEAK_HOLD_MS = 200;         // How long peak stays before falling

// ============================================================================
// MATRIX LAYOUT (match trail-matrix settings)
// ============================================================================

const int MATRIX_WIDTH = 8;
const int MATRIX_HEIGHT = 8;
const int NUM_LEDS = MATRIX_WIDTH * MATRIX_HEIGHT;

const bool SERPENTINE = false;
const bool FIRST_LED_AT_TOP = true;
const bool FIRST_LED_AT_LEFT = true;

// ============================================================================
// FREQUENCY BANDS
// ============================================================================

const int NUM_BANDS = 8;

const int BAND_START[8] = { 2, 3, 5, 7, 10, 14, 19, 25 };
const int BAND_END = 32;

const float BAND_NOISE[8] = {
  200, 80, 80, 80, 80, 80, 80, 80
};

// ============================================================================
// COLORS (0xRRGGBB)
// ============================================================================

const uint32_t COLORS[8] = {
  0x0044FF, 0x2200FF, 0x6600FF, 0x9900FF,
  0xCC00FF, 0xFF00CC, 0xFF0088, 0xFF0044
};

// ============================================================================
// HARDWARE
// ============================================================================

const int MIC_PIN = A0;
const int LED_PIN = 6;

// ============================================================================
// FFT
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
float bandPeaks[NUM_BANDS];      // auto-gain peaks (for normalization)
float barHeight[NUM_BANDS];      // smoothed bar height in LEDs (0-8)
float peakDot[NUM_BANDS];        // peak-hold dot height (0-8)
unsigned long peakHoldUntil[NUM_BANDS];

// ============================================================================
// HELPERS
// ============================================================================

int xy(int x, int y) {
  if (x < 0 || x >= MATRIX_WIDTH || y < 0 || y >= MATRIX_HEIGHT) return 0;
  int physX = FIRST_LED_AT_LEFT ? x : (MATRIX_WIDTH - 1 - x);
  int physY = FIRST_LED_AT_TOP  ? y : (MATRIX_HEIGHT - 1 - y);
  if (SERPENTINE && (physY % 2 == 1)) {
    physX = MATRIX_WIDTH - 1 - physX;
  }
  return physY * MATRIX_WIDTH + physX;
}

uint32_t dimColor(uint32_t color, float intensity) {
  intensity = constrain(intensity, 0.0, 1.0);
  uint8_t r = ((color >> 16) & 0xFF) * intensity;
  uint8_t g = ((color >> 8) & 0xFF) * intensity;
  uint8_t b = (color & 0xFF) * intensity;
  return strip.Color(r, g, b);
}

// ============================================================================
// SETUP / LOOP
// ============================================================================

void setup() {
  strip.begin();
  strip.setBrightness(BRIGHTNESS);
  for (int i = 0; i < NUM_LEDS; i++) strip.setPixelColor(i, 0);
  strip.show();

  for (int i = 0; i < NUM_BANDS; i++) {
    bandPeaks[i] = BAND_NOISE[i];
    barHeight[i] = 0;
    peakDot[i] = 0;
    peakHoldUntil[i] = 0;
  }
}

void loop() {
  sampleAudio();
  analyzeFFT();

  unsigned long now = millis();

  // Update bar heights with normalization + smoothing
  for (int b = 0; b < NUM_BANDS; b++) {
    float normalized = 0.0;
    if (bands[b] > BAND_NOISE[b]) {
      normalized = (bands[b] - BAND_NOISE[b]) / (bandPeaks[b] - BAND_NOISE[b] + 1);
      normalized = constrain(normalized, 0.0, 1.0);
    }

    float target = normalized * SENSITIVITY * MATRIX_HEIGHT;
    target = constrain(target, MIN_BAR, (float)MATRIX_HEIGHT);

    // Smooth: snap up, decay down
    if (target > barHeight[b]) {
      barHeight[b] = target;
    } else {
      barHeight[b] = barHeight[b] * 0.75 + target * 0.25;
    }

    // Peak hold logic
    if (barHeight[b] >= peakDot[b]) {
      peakDot[b] = barHeight[b];
      peakHoldUntil[b] = now + PEAK_HOLD_MS;
    } else if (now > peakHoldUntil[b]) {
      peakDot[b] -= PEAK_FALL;
      if (peakDot[b] < 0) peakDot[b] = 0;
    }
  }

  // Render
  for (int x = 0; x < MATRIX_WIDTH; x++) {
    int barH = (int)barHeight[x];
    int peakRow = (int)peakDot[x];

    for (int y = 0; y < MATRIX_HEIGHT; y++) {
      // Logical y=0 at top, but bars grow from BOTTOM up.
      // So row from bottom = MATRIX_HEIGHT - 1 - y
      int rowFromBottom = MATRIX_HEIGHT - 1 - y;

      uint32_t color = 0;
      if (rowFromBottom < barH) {
        // Solid bar with slight gradient (top of bar a bit brighter)
        float verticalIntensity = 0.55 + 0.45 * ((float)(rowFromBottom + 1) / MATRIX_HEIGHT);
        color = dimColor(COLORS[x], verticalIntensity);
      }
      if (SHOW_PEAKS && rowFromBottom == peakRow && peakDot[x] > 0.5 && rowFromBottom >= barH) {
        color = strip.Color(255, 255, 255);
      }
      strip.setPixelColor(xy(x, y), color);
    }
  }

  // Update auto-gain peaks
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

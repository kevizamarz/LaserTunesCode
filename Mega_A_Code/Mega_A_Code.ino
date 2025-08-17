#include <Adafruit_NeoPixel.h>
#include <SPI.h>
#include <SD.h>
#include <Adafruit_VS1053.h>

// --- VS1053 Pins ---
// (No longer used for playing audio on Mega A, kept for compatibility)
#define DREQ_PIN 2
#define VS_CS_PIN 6
#define VS_DCS_PIN 7
#define VS_RESET_PIN 8
#define SD_CS_PIN 9

// --- NeoPixel + Piezo config ---
#define NUM_STRIPS 2
#define NUM_LEDS 90
#define SEGMENTS_PER_STRIP 4
#define TOTAL_SEGMENTS (NUM_STRIPS * SEGMENTS_PER_STRIP)

const uint8_t LED_PINS[NUM_STRIPS] = {24, 26};
const uint8_t PIEZO_PINS[TOTAL_SEGMENTS] = {A7, A6, A5, A4, A3, A2, A1, A0};

Adafruit_NeoPixel strips[NUM_STRIPS] = {
  Adafruit_NeoPixel(NUM_LEDS, LED_PINS[0], NEO_GRB + NEO_KHZ800),
  Adafruit_NeoPixel(NUM_LEDS, LED_PINS[1], NEO_GRB + NEO_KHZ800)
};

const int THRESHOLD = 300;
const int HIT_WINDOW = 300;  // ±300ms hit window

// --- Game Modes ---
struct Mode {
  int BPM;
  int stepsPerMeasure;
  int pattern[6];
  uint32_t color;
  int patternLength;
};

Mode modes[6] = {
  {20, 4, {0,1,0,4, -1, -1}, 0xFFFF00, 4},
  {20, 4, {0,1,4,2, -1, -1}, 0xFF8000, 4},
  {20, 3, {0,1,4, -1, -1, -1}, 0x00FFFF, 3},
  {20, 3, {0,2,4, -1, -1, -1}, 0xFF00FF, 3},
  {20, 6, {0,2,4,3,5,1}, 0x00FF00, 6},
  {20, 6, {0,3,1,4,2,5}, 0xFF0000, 6}
};

int currentMode = -1;  // -1 means no game mode active
int currentStep = 0;
unsigned long lastStepTime = 0;
int expectedSegment = -1;
int score = 0;
int totalBeats = 0;
bool hitRegistered = false;
unsigned long stepHitWindowStart = 0;
unsigned long stepHitWindowEnd = 0;

bool gameMode = false;  // false = normal mode, true = game mode


unsigned long startTime = 0;
bool gameStarted = false;
bool gameEnded = false;

// --- Octapad Mode ---
bool octapadActive = false;
int octapadPack = 0; // 21 to 26 maps to 0..5 internally

// --- VS1053 instance ---
// Not used for playback on Mega A anymore
Adafruit_VS1053_FilePlayer musicPlayer = Adafruit_VS1053_FilePlayer(VS_CS_PIN, VS_DCS_PIN, DREQ_PIN, VS_RESET_PIN);

// --- Serial for Mega B communication ---
#define SERIAL_B Serial1
String incomingLine = "";

// --- Octapad piezo state ---
bool piezoTouched[TOTAL_SEGMENTS] = {false};

// --- Setup ---
void setup() {
  Serial.begin(9600);
  SERIAL_B.begin(9600);

  for (int i=0; i<NUM_STRIPS; i++) {
    strips[i].begin();
    strips[i].setBrightness(255);
    strips[i].show();
  }
  for (int i=0; i<TOTAL_SEGMENTS; i++) {
    pinMode(PIEZO_PINS[i], INPUT);
  }

  // Initialize VS1053 and SD card (optional on Mega A, kept for legacy)
  if (!musicPlayer.begin()) {
    Serial.println("VS1053B not found on Mega A! (expected, no sound here)");
  }
  if (!SD.begin(SD_CS_PIN)) {
    Serial.println("SD card initialization failed on Mega A! (expected, no sound here)");
  }

  Serial.println("Mega A ready. Waiting for mode selection from Mega B...");
}

// --- Loop ---
void loop() {
  // Read incoming serial from Mega B
  while (SERIAL_B.available() > 0) {
    char c = SERIAL_B.read();
    if (c == '\r' || c == '\n') {
      if (incomingLine.length() > 0) {
        int code = incomingLine.toInt();
        Serial.print("Received from Mega B: ");
        Serial.println(incomingLine);

        handleCodeFromMegaB(code);
        incomingLine = "";
      }
    } else {
      incomingLine += c;
    }
  }

  if (octapadActive) {
    runOctapad();
  } else if (gameStarted && !gameEnded) {
    runGame();
    runOctapad();
  } else {
    rainbowEffect();
  }
}

// --- Handle code from Mega B ---
void handleCodeFromMegaB(int code) {
  // Stop command
  if (code == 255) {
    endGame();
    octapadActive = false;
    Serial.println("Stop command received: Stopping all.");
    return;
  }

  // Game modes 0-5
  if (code >=0 && code <=5) {
    if (!gameStarted || currentMode != code) {
      startNewGame(code);
      octapadActive = false;
    }
    return;
  }

  // Octapad mode 21-26
  if (code >= 21 && code <= 26) {
    octapadActive = true;
    octapadPack = code - 21; // 0 to 5
    Serial.print("Octapad mode activated. Pack: ");
    Serial.println(octapadPack);
    // Stop any game mode playing
    if (gameStarted) endGame();
    return;
  }

  Serial.println("Unknown code received.");
}

// --- Game code ---
void runGame() {
  unsigned long now = millis();

  // Auto stop game after 60 seconds
  if (now - startTime >= 60000) {
    endGame();
    return;
  }

  int beatInterval = 60000 / modes[currentMode].BPM / modes[currentMode].stepsPerMeasure;

  if (now - lastStepTime >= beatInterval) {
    lastStepTime = now;
    updateBeatStep(currentStep);
    currentStep = (currentStep + 1) % modes[currentMode].stepsPerMeasure;

    stepHitWindowStart = now - HIT_WINDOW;
    stepHitWindowEnd = now + HIT_WINDOW;
    hitRegistered = false;
  }

  if (now >= stepHitWindowStart && now <= stepHitWindowEnd && !hitRegistered) {
    int val = analogRead(PIEZO_PINS[expectedSegment]);
    if (val > THRESHOLD) {
      score++;
      hitRegistered = true;
      Serial.print("Hit! Step: "); Serial.print(currentStep);
      Serial.print(" | Played: "); Serial.print(expectedSegment);
      Serial.print(" | Score: "); Serial.print(score); SERIAL_B.println(score);
      Serial.print(" / "); Serial.println(totalBeats);
    }
  }
}

void startNewGame(int modeIndex) {
  gameMode = true;
  currentMode = modeIndex;
  currentStep = 0;
  score = 0;
  totalBeats = 0;
  hitRegistered = false;
  startTime = millis();
  lastStepTime = 0;
  gameStarted = true;
  gameEnded = false;

  flashCountdown();
  Serial.print("Started Mode: "); Serial.println(currentMode);
}

void updateBeatStep(int step) {
  Mode m = modes[currentMode];
  expectedSegment = m.pattern[step];
  totalBeats++;

  for (int i=0; i<NUM_STRIPS; i++) strips[i].clear();

  if (expectedSegment != -1) {
    lightSegment(expectedSegment, m.color);
  }

  for (int i=0; i<NUM_STRIPS; i++) strips[i].show();
}

void lightSegment(int segmentIndex, uint32_t color) {
  if (segmentIndex >= TOTAL_SEGMENTS || segmentIndex < 0) return;

  int stripNum = segmentIndex / SEGMENTS_PER_STRIP;
  int localSegment = segmentIndex % SEGMENTS_PER_STRIP;

  int ledsPerSegment = NUM_LEDS / SEGMENTS_PER_STRIP;
  int startLED = localSegment * ledsPerSegment;
  int endLED = startLED + ledsPerSegment;

  for (int i = startLED; i < endLED; i++) {
    strips[stripNum].setPixelColor(i, color);
  }
  strips[stripNum].show();
}

void flashCountdown() {
  for (int i=0; i<3; i++) {
    lightAll(strips[0].Color(255,255,255));
    delay(500);
    lightAll(strips[0].Color(0,0,0));
    delay(500);
  }
  delay(1000);
}

void lightAll(uint32_t color) {
  for (int s=0; s<NUM_STRIPS; s++) {
    for (int i=0; i<NUM_LEDS; i++) {
      strips[s].setPixelColor(i, color);
    }
    strips[s].show();
  }
}

void endGame() {
  gameEnded = true;
  gameStarted = false;
  gameMode = false;
  lightAll(strips[0].Color(0,255,0));
  Serial.println("=== GAME OVER ===");
  Serial.print("Final Score: ");
  Serial.print(score); 
  SERIAL_B.print(score);
  SERIAL_B.print("/");
  SERIAL_B.println(totalBeats);
  Serial.print(" / ");
  Serial.println(totalBeats);
}

// --- Octapad code ---
void runOctapad() {
  bool anyPadTouched = false;

  for (int i=0; i<TOTAL_SEGMENTS; i++) {
    int val = analogRead(PIEZO_PINS[i]);
    if (val > THRESHOLD && !piezoTouched[i]) {
      piezoTouched[i] = true;
      anyPadTouched = true;
      Serial.print("Pad ");
      Serial.print(i);
      Serial.println(" struck!");

      // Send trigger command to Mega B to play sound:
      int fileNumber = octapadFileNumber(i);
      SERIAL_B.print("TRIG ");
      SERIAL_B.println(fileNumber);

    } else if (val < THRESHOLD) {
      piezoTouched[i] = false;
    }
  }

  // Lighting logic
if(!gameMode){
  lightAll(strips[0].Color(0,0,0)); // Clear all LEDs first
  for (int i=0; i<TOTAL_SEGMENTS; i++) {
    if (piezoTouched[i]) {
      lightSegment(i, strips[0].Color(255,0,0)); // Red for struck pads
    }
  }
 }
}

// Helper to compute file number for octapad sound files
int octapadFileNumber(int padIndex) {
  int packStart = 0;
  switch (octapadPack) {
    case 0: packStart = 1; break;
    case 1: packStart = 11; break;
    case 2: packStart = 21; break;
    case 3: packStart = 31; break;
    case 4: packStart = 41; break;
    case 5: packStart = 51; break;
    default: packStart = 1; break;
  }
  return packStart + padIndex; // 1-based file number
}

// --- Rainbow effect ---
void rainbowEffect() {
  static uint16_t j = 0;
  j++;
  for (int s=0; s<NUM_STRIPS; s++) {
    for (int i=0; i<NUM_LEDS; i++) {
      strips[s].setPixelColor(i, Wheel((i + j) & 255));
    }
    strips[s].show();
  }
  delay(10);
}

// Input a value 0 to 255 to get a color value.
// The colours are a transition r - g - b - back to r.
uint32_t Wheel(byte WheelPos) {
  WheelPos = 255 - WheelPos;
  if(WheelPos < 85) {
    return strips[0].Color(255 - WheelPos * 3, 0, WheelPos * 3);
  }
  if(WheelPos < 170) {
    WheelPos -= 85;
    return strips[0].Color(0, WheelPos * 3, 255 - WheelPos * 3);
  }
  WheelPos -= 170;
  return strips[0].Color(WheelPos * 3, 255 - WheelPos * 3, 0);
}
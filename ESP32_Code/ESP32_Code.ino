#include <SPI.h>
#include <WiFi.h>
#include <Adafruit_VS1053.h>
#include <SD.h>
#include <EEPROM.h>
#include "HardwareSerial.h"

WiFiClient activeClient;

// --- VS1053 (recorder) pins for ESP32 ---
#define VS_RESET   26
#define VS_CS      5
#define VS_DCS     27
#define VS_DREQ    4
#define SD_CS      22   // SD card CS (adjust if your wiring differs)

HardwareSerial mySerial(2);  // UART2 for Mega B communication

// --- FSR (record control) ---
#define FSR_PIN 34
#define PRESS_THRESHOLD 10
#define DEBOUNCE_MS 50
#define LONG_PRESS_MS 3000

// --- Battery ---
#define BAT_PIN 35   // battery sense pin
const float R1 = 10000.0;
const float R2 = 4700.0;
const float SCALE_CORRECTION = 1.0;
const float BAT_MIN = 6.0;
const float BAT_MAX = 8.4;

// Wi-Fi AP
const char *ssid = "ESP32_EXTERNAL";
WiFiServer server(80);

// --- Recording buffers ---
#define RECBUFFSIZE 128
#define RECORD_FLAG_ADDR 0  // EEPROM address for recording flag

Adafruit_VS1053_FilePlayer musicPlayer = Adafruit_VS1053_FilePlayer(VS_RESET, VS_CS, VS_DCS, VS_DREQ, SD_CS);

File recording;
uint8_t recording_buffer[RECBUFFSIZE];

bool isRecording = false;
unsigned long pressStartTime = 0;
bool pressInProgress = false;
bool longPressHandled = false;

// Last score received from Mega B (not used here but kept)
int lastScore = -1;

// --- Helper: Game modes (0-5) ---
int getGameModeFromCommand(const String &cmd) {
  if (cmd == "4x4 L1") return 0;
  if (cmd == "4x4 L2") return 1;
  if (cmd == "3x4 L1") return 2;
  if (cmd == "3x4 L2") return 3;
  if (cmd == "6x8 L1") return 4;
  if (cmd == "6x8 L2") return 5;
  return -1;
}

// --- Helper: Instrument modes (example: 6-8) ---
int getInstrumentModeFromCommand(const String &cmd) {
  if (cmd == "Piano Low") return 6;
  if (cmd == "Piano Middle") return 7;
  if (cmd == "Piano High") return 8;
  // Add more instruments here if needed
  if (cmd == "Guitar Low") return 9;
  if (cmd == "Guitar Middle") return 10;
  if (cmd == "Guitar High") return 11;

  if (cmd == "Harp Low") return 12;
  if (cmd == "Harp Middle") return 13;
  if (cmd == "Harp High") return 14;

  if (cmd == "Bass Low") return 15;
  if (cmd == "Bass Middle") return 16;
  if (cmd == "Violin High") return 17;

  if (cmd == "Flute Low") return 18;
  if (cmd == "Flute Middle") return 19;
  if (cmd == "Flute High") return 20;

  if (cmd == "Synthesizer Low") return 18;
  if (cmd == "Synthesizer Middle") return 19;
  if (cmd == "Synthesizee High") return 20;

  if (cmd == "Classic") return 21;
  if (cmd == "Bigroom") return 22;
  if (cmd == "Rock") return 23;
  if (cmd == "Seismic") return 24;
  if (cmd == "Electronic") return 25;
  if (cmd == "Heavy") return 26;
  if (cmd == "Back") return 255;

  return -1;
}

float readBatteryVoltage() {
  int raw = analogRead(BAT_PIN);
  float vAdc = (raw / 4095.0f) * 3.3f;
  float vBat = vAdc * ((R1 + R2) / R2) * SCALE_CORRECTION;
  return vBat;
}
int getBatteryPercent(float v) {
  int p = (int)(((v - BAT_MIN) / (BAT_MAX - BAT_MIN)) * 100.0f);
  return constrain(p, 0, 100);
}

// --- Recording functions ---
void startRecording() {
  Serial.println(F("Recording started. Press again to stop."));
  musicPlayer.sineTest(0x44, 200); // small tone
  isRecording = true;

  char filename[] = "/RECORD00.OGG";
  if (SD.exists(filename)) SD.remove(filename);

  recording = SD.open(filename, FILE_WRITE);
  if (!recording) {
    Serial.println(F("Could not open file to record."));
    while (1);
  }

  if (!musicPlayer.prepareRecordOgg((char *)"/v44k1q05.img")) {
    Serial.println(F("Couldn't load OGG plugin!"));
    while (1);
  }
  musicPlayer.startRecordOgg(true);
}

void stopRecording() {
  Serial.println(F("Recording stopped."));
  musicPlayer.stopRecordOgg();
  recording.close();
  isRecording = false;

  EEPROM.write(RECORD_FLAG_ADDR, 1);
  EEPROM.commit();
}

uint16_t saveRecordedData() {
  uint16_t written = 0;
  uint16_t wordswaiting = musicPlayer.recordedWordsWaiting();
  while (wordswaiting > 256) {
    for (int x = 0; x < 512 / RECBUFFSIZE; x++) {
      for (int addr = 0; addr < RECBUFFSIZE; addr += 2) {
        uint16_t t = musicPlayer.recordedReadWord();
        recording_buffer[addr] = t >> 8;
        recording_buffer[addr + 1] = t;
      }
      if (!recording.write(recording_buffer, RECBUFFSIZE)) {
        Serial.println(F("Write failed."));
        while (1);
      }
    }
    written += 256;
    wordswaiting -= 256;
  }
  return written;
}

void playRecordingLoop() {
  char filename[] = "/RECORD00.OGG";
  if (!SD.exists(filename)) {
    Serial.println(F("No recording found to play."));
    EEPROM.write(RECORD_FLAG_ADDR, 0);
    EEPROM.commit();
    return;
  }

  // Wait for release before starting
  while (analogRead(FSR_PIN) > PRESS_THRESHOLD) {
    delay(10);
  }

  // Reinit VS1053 for playback
  musicPlayer.stopPlaying();
  musicPlayer.reset();
  musicPlayer.begin();
  musicPlayer.setVolume(10, 10);

  Serial.println(F("Loop playback started. Short press to stop."));

  while (true) {
    // Start playback if nothing is playing
    if (!musicPlayer.playingMusic) {
      musicPlayer.startPlayingFile(filename);
    }

    // Keep feeding the buffer
    musicPlayer.feedBuffer();

    // Check for short press to stop loop
    if (analogRead(FSR_PIN) > PRESS_THRESHOLD) {
      unsigned long pressTime = millis();
      while (analogRead(FSR_PIN) > PRESS_THRESHOLD) {
        delay(5);
      }
      unsigned long pressDuration = millis() - pressTime;
      if (pressDuration >= DEBOUNCE_MS && pressDuration < LONG_PRESS_MS) {
        Serial.println(F("Stopping loop and rebooting..."));
        delay(500);
        esp_restart();
      }
    }
  }
}

// --- Process incoming lines from Mega B ---
String mb_incoming = "";

void processMegaBLine(const String &ln) {
  if (ln.length() == 0) return;

  // Send to TFT if connected
  if (activeClient && activeClient.connected()) {
    activeClient.println(ln);
  }

  Serial.print("ESP: MB -> ");
  Serial.println(ln);
}


// --- Handle commands from TFT client ---
void handleClientCommands(WiFiClient &client, const String &cmdLine) {
  String cmd = cmdLine;
  cmd.trim();

  // Strip trailing " touched"
  if (cmd.endsWith(" touched")) {
    cmd = cmd.substring(0, cmd.length() - 8);
  }

  Serial.print("TFT->ESP (cleaned): "); Serial.println(cmd);

  // Try game modes first
  int mode = getGameModeFromCommand(cmd);
  if (mode >= 0) {
    mySerial.println(mode);
    client.println("OK");
    return;
  }

  // Then instrument modes
  mode = getInstrumentModeFromCommand(cmd);
  if (mode >= 0) {
    mySerial.println(mode);
    client.println("OK");
    return;
  }

  // Handle laser commands
  if (cmd.startsWith("LASER")) {
    int a = -1, b = -1;
    int c1 = cmd.indexOf(',');
    if (c1 > 0) {
      int c2 = cmd.indexOf(',', c1 + 1);
      if (c2 > 0) {
        a = cmd.substring(c1 + 1, c2).toInt();
        b = cmd.substring(c2 + 1).toInt();
      }
    } else {
      char buf[64];
      cmd.toCharArray(buf, sizeof(buf));
      if (sscanf(buf, "LASER %d %d", &a, &b) < 2) {
        a = -1;
        b = -1;
      }
    }
    if (a >= 0 && b >= 0) {
      mySerial.print("LASER,");
      mySerial.print(a);
      mySerial.print(",");
      mySerial.println(b);
      client.println("OK");
      return;
    }
  }

  // Handle OCTAPAD commands
  if (cmd.startsWith("OCTAPAD")) {
    int p = -1;
    int comma = cmd.indexOf(',');
    if (comma > 0) p = cmd.substring(comma + 1).toInt();
    else {
      char buf[32];
      cmd.toCharArray(buf, sizeof(buf));
      sscanf(buf, "OCTAPAD %d", &p);
    }
    if (p >= 0) {
      mySerial.print("OCTAPAD,");
      mySerial.println(p);
      client.println("OK");
      return;
    }
  }

  if (cmd == "BACK" || cmd == "STOP") {
    mySerial.println("STOP");
    client.println("OK");
    return;
  }

  if (cmd == "GET_BATTERY") {
    float v = readBatteryVoltage();
    int pct = getBatteryPercent(v);
    client.println(String("BATTERY:") + String(pct));
    Serial.print("ESP: Sent battery ");
    Serial.println(pct);
    return;
  }

  client.println("UNKNOWN");
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println("ESP master starting...");

  // Serial2 to Mega B
  mySerial.begin(9600, SERIAL_8N1, 16, 17);
  delay(1000);

  // WiFi SoftAP
  WiFi.softAP(ssid);
  IPAddress IP = WiFi.softAPIP();
  Serial.print("AP IP: ");
  Serial.println(IP);
  server.begin();

  // Configure pins
  pinMode(FSR_PIN, INPUT);
  pinMode(BAT_PIN, INPUT);

  // Init SD & VS1053 recorder
  SPI.begin(18, 19, 23); // SCK, MISO, MOSI for SD/VS (match wiring)

  pinMode(SD_CS, OUTPUT);
  digitalWrite(SD_CS, HIGH);
  pinMode(VS_CS, OUTPUT);
  digitalWrite(VS_CS, HIGH);
  pinMode(VS_DCS, OUTPUT);
  digitalWrite(VS_DCS, HIGH);

  if (!musicPlayer.begin()) {
    Serial.println(F("VS1053 not found. Check wiring!"));
    while (1)
      ;
  }

  if (!SD.begin(SD_CS)) {
    Serial.println(F("SD failed, or not present"));
    while (1)
      ;
  }
  delay(500);

  musicPlayer.setVolume(10, 10);

  EEPROM.begin(512);

  byte recordedFlag = EEPROM.read(RECORD_FLAG_ADDR);
  if (recordedFlag == 1) {
    Serial.println(F("Recording exists. Short press to overwrite, long press to loop."));
  } else {
    Serial.println(F("No recording yet. Short press to record."));
  }
}

void loop() {
  // Handle clients (TFT)
  WiFiClient client = server.available();


  static String lineBuffer = "";

  if (client) {
    if (!activeClient || !activeClient.connected()) {
      activeClient = client;
      Serial.println("Client connected");
    } else {
      // Reject new client if one is active
      client.stop();
    }
  }

  if (activeClient && activeClient.connected()) {
    while (activeClient.available()) {
      char c = activeClient.read();
      if (c == '\n' || c == '\r') {
        if (lineBuffer.length() > 0) {
          handleClientCommands(activeClient, lineBuffer);
          lineBuffer = "";
        }
      } else {
        lineBuffer += c;
      }
    }
  } else if (activeClient) {
    activeClient.stop();
    Serial.println("Client disconnected");
    activeClient = WiFiClient(); // reset
  }

  // Handle local FSR short/long press (record control)
  int fsrValue = analogRead(FSR_PIN);
  bool pressed = fsrValue > PRESS_THRESHOLD;
  unsigned long now = millis();

  if (pressed && !pressInProgress) {
    pressInProgress = true;
    pressStartTime = now;
    longPressHandled = false;
  }

  if (pressed && pressInProgress && !longPressHandled && (now - pressStartTime >= LONG_PRESS_MS)) {
    // Long press: start loop playback
    if (SD.exists("/RECORD00.OGG")) {
      Serial.println(F("Long press detected. Starting loop playback..."));
      playRecordingLoop();
    } else {
      Serial.println(F("No recording to loop."));
    }
    longPressHandled = true;
  }

  if (!pressed && pressInProgress) {
    unsigned long pressDuration = now - pressStartTime;
    pressInProgress = false;
    if (!longPressHandled) {
      if (pressDuration >= DEBOUNCE_MS && pressDuration < LONG_PRESS_MS) {
        if (!isRecording) {
          startRecording();
        } else {
          stopRecording();
          Serial.println(F("Rebooting to playback..."));
          delay(500);
          esp_restart();
        }
      }
    }
  }

  if (isRecording) {
    saveRecordedData();
  }

  // Read from Mega B (Serial2) for SCORE or debug lines
  while (mySerial.available()) {
    char c = mySerial.read();
    if (c == '\n' || c == '\r') {
      if (mb_incoming.length() > 0) {
        processMegaBLine(mb_incoming);
        mb_incoming = "";
      }
    } else
      mb_incoming += c;
  }

  // Periodic battery print for debug
  static unsigned long lastBat = 0;
  if (millis() - lastBat >= 2000) {
    float v = readBatteryVoltage();
    Serial.print("BAT: ");
    Serial.print(v, 2);
    Serial.print("V  ");
    Serial.print(getBatteryPercent(v));
    Serial.println("%");
    lastBat = millis();
  }
}
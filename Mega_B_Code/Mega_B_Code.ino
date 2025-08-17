#include <SPI.h>
  #include <SD.h>
  #include <Adafruit_VS1053.h>

  #define ESP_SERIAL   Serial1    // ESP connected here (RX1/TX1)
  #define MEGA_A_SERIAL Serial2   // Mega A connected here (RX2/TX2)

  #define VS_DREQ_PIN 2
  #define VS_CS_PIN   6
  #define VS_DCS_PIN  7
  #define VS_RST_PIN  8
  #define SD_CS_PIN   9

  Adafruit_VS1053_FilePlayer musicPlayer = Adafruit_VS1053_FilePlayer(VS_CS_PIN, VS_DCS_PIN, VS_DREQ_PIN, VS_RST_PIN);

  const int LDR_PINS[12] = {A0, A1, A2, A3, A4, A5, A6, A7, A8, A9, A10, A11};
  const int LDR_THRESHOLD = 550;
  bool beamBroken[12];

  String in1 = ""; // buffer from ESP
  String in2 = ""; // buffer from Mega A

  String currentMode = ""; // "", "laser", "octapad", "game"
  int lastLaserCode = -1;  // remember last laser code

  // ---------- Playback helper ----------
  void playFileWithFallback(const char *path, const char *fallback) {
    if (musicPlayer.playingMusic) musicPlayer.stopPlaying();
    Serial.print("MB: try play "); Serial.println(path);
    if (!musicPlayer.startPlayingFile(path)) {
      Serial.print("MB: failed to play "); Serial.println(path);
      if (fallback && strlen(fallback)) {
        Serial.print("MB: fallback "); Serial.println(fallback);
        musicPlayer.startPlayingFile(fallback);
      }
    }
  }

  // ---------- Laser handling ----------
  void checkLasers(char prefix, int octave) {
    for (int i = 0; i < 12; i++) {
      int val = analogRead(LDR_PINS[i]);

      if (val > LDR_THRESHOLD && !beamBroken[i]) {
        beamBroken[i] = true;

        char filename[12];
        sprintf(filename, "%c%d_%d.mp3", prefix, octave, i + 1);

        Serial.print("Laser ");
        Serial.print(i + 1);
        Serial.print(" interrupted -> ");
        Serial.println(filename);

        if (musicPlayer.playingMusic) {
          musicPlayer.stopPlaying();
        }

        if (musicPlayer.startPlayingFile(filename)) {
          Serial.print("Playing: ");
          Serial.println(filename);
        } else {
          Serial.print("Error: ");
          Serial.print(filename);
          Serial.println(" not found!");
        }
      }

      if (val < LDR_THRESHOLD - 50) {
        beamBroken[i] = false;
      }
    }
  }

  // ---------- Numeric code handler ----------
  void handleNumericCode(int code) {
    Serial.print("MB: numeric code received: "); Serial.println(code);

    // Game mode codes 0-5 forwarded to Mega A
    if (code >= 0 && code <= 5) {
      MEGA_A_SERIAL.println(code);
      currentMode = "game";
      Serial.print("Forwarded Game mode to Mega A: "); Serial.println(code);
      lastLaserCode = -1;
      return;
    }

    // Stop command
    if (code == 255) {
      currentMode = "";
      MEGA_A_SERIAL.println(255);
      Serial.println("MB: STOP command (255) processed.");
      lastLaserCode = -1;
      return;
    }

    // Laser codes 6 to 20
    if (code >= 6 && code <= 20) {
      currentMode = "laser";
      lastLaserCode = code;
      Serial.print("MB: Laser mode set to code "); Serial.println(code);
      return;
    }

    // Octapad codes 21 to 26 -> forward directly
    if (code >= 21 && code <= 26) {
      currentMode = "octapad";
      lastLaserCode = -1;
      MEGA_A_SERIAL.println(code); // forward directly
      Serial.print("MB: Octapad code ");
      Serial.print(code);
      Serial.println(" sent to Mega A.");
      return;
    }

    Serial.println("MB: Unknown numeric code.");
  }

  // ---------- Setup ----------
  void setup() {
    Serial.begin(9600);
    ESP_SERIAL.begin(9600);
    MEGA_A_SERIAL.begin(9600);

    Serial.println("Mega B Bridge Started");

    SPI.begin();
    if (!musicPlayer.begin()) {
      Serial.println("MB: VS1053 not found!");
    }
    if (!SD.begin(SD_CS_PIN)) {
      Serial.println("MB: SD init failed");
    }

    for (int i = 0; i < 12; i++) beamBroken[i] = false;
  }

  // ---------- Main loop ----------
  void loop() {
    // Read from ESP (Serial1)
    while (ESP_SERIAL.available()) {
      char c = ESP_SERIAL.read();
      if (c == '\n' || c == '\r') {
        if (in1.length() > 0) {
          String t = in1;
          t.trim();
          bool isNum = true;
          for (unsigned int i=0; i<t.length(); i++) {
            if (!(isDigit(t[i]) || (i==0 && t[i]=='-'))) { isNum = false; break; }
          }
          if (isNum && t.length()>0) {
            int code = t.toInt();
            handleNumericCode(code);
          } else {
            Serial.print("MB received text from ESP: ");
            Serial.println(t);
          }
          in1 = "";
        }
      } else in1 += c;
    }

    // Read from Mega A (Serial2)
// Read from Mega A (Serial2)
while (MEGA_A_SERIAL.available()) {
  char c = MEGA_A_SERIAL.read();
  if (c == '\n' || c == '\r') {
    if (in2.length() > 0) {
      String line = in2;
      in2 = "";
      line.trim();

      if (line.startsWith("SCORE:")) {
        // e.g. "SCORE:31"
        ESP_SERIAL.println(line);              // forward to ESP
      } else if (line.startsWith("TRIG ")) {
        // e.g. "TRIG 17"
        int pad = line.substring(5).toInt();
        char fallback[12];
        sprintf(fallback, "O%d.mp3", pad);
        playFileWithFallback(fallback, "");
        // (optional) also forward: ESP_SERIAL.println(line);
      } else {
        // forward ANY other messages (e.g. "31" or "31/75")
        ESP_SERIAL.println(line);
      }
    }
  } else {
    in2 += c;
  }
}

    // Laser handling with switch on lastLaserCode
    if (currentMode == "laser" && lastLaserCode != -1) {
      switch(lastLaserCode) {
        case 6:  checkLasers('P', 0); break; // Piano low
        case 7:  checkLasers('P', 1); break; // Piano middle
        case 8:  checkLasers('P', 2); break; // Piano high
        case 9:  checkLasers('G', 0); break; // Guitar low
        case 10: checkLasers('G', 1); break; // Guitar middle
        case 11: checkLasers('G', 2); break; // Guitar high
        case 12: checkLasers('H', 0); break; // Synth low
        case 13: checkLasers('H', 1); break; // Synth middle
        case 14: checkLasers('H', 2); break; // Synth high
        case 15: checkLasers('B', 0); break; // Bass low
        case 16: checkLasers('B', 1); break; // Bass middle
        case 17: checkLasers('B', 2); break; // Bass high
        case 18: checkLasers('F', 0); break; // Lead low
        case 19: checkLasers('F', 1); break; // Lead middle
        case 20: checkLasers('F', 2); break; // Lead high
        default: break;
      }
    }

  }
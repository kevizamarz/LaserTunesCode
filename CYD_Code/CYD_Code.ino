#include <SPI.h>
#include <TFT_eSPI.h>
#include <XPT2046_Touchscreen.h>
#include <WiFi.h>

TFT_eSPI tft = TFT_eSPI();

#define TIRQ 36
#define TCS 33
#define TMOSI 32
#define TMISO 39
#define TCLK 25
#define LEVEL_SCREEN LEVEL_SCREEN_STATE

#define SCREEN_WIDTH 320
#define SCREEN_HEIGHT 240

int selectedLevel = 0; 
unsigned long lastElapsedMillis = 0;
unsigned long timingStart = 0;
unsigned long elapsedTime = 0;
bool timingRunning = false;
bool timingBoxExpanded = false;

SPIClass tsSPI = SPIClass(VSPI);
XPT2046_Touchscreen ts(TCS, TIRQ);

int brightnessLevel = 128;  // brightness from 0 to 255
bool darkMode = true;       // true = dark, false = light
bool showOctaveButtons = false;  // track octave control display in Laser instrument menu

// Colors used globally, updated on mode change
uint16_t bgColor;
uint16_t fgColor;
uint16_t buttonColor;
uint16_t buttonTextColor;
uint16_t darkBlue;

// Octave control state: 0=Low, 1=Middle, 2=High
int currentOctave = 1;

// Track if Laser mode is selected (to show octave control)
bool laserSelected = false;

// Variables required to fix compilation errors
int currentScore = 0;
bool gameOver = false;
int totalScore = 0; // Added to store denominator of final score (e.g., 100 in "75/100")

struct WiFiEntry {
  String ssid;
  int x, y, w, h;
};

WiFiEntry scannedNetworks[6]; // Adjusted to hold 6 networks
int scannedCount = 0;

int x, y, z;

// Screen state enum
enum MainScreenState { 
  MAIN_MENU=0, 
  MODE_MENU=1, 
  INSTRUMENT_MENU=2, 
  SETTINGS_SCREEN=5, 
  TIMING_SCREEN=6, 
  LEVEL_SCREEN_STATE=7, 
  SUBLEVEL_SCREEN_STATE=8, 
  WIFI_SCREEN=99,
  GAME_SCREEN=100 // Added to fix compilation error
};
MainScreenState screenState = MAIN_MENU;

// WiFi UI substate enum
enum WiFiSubState { WAIT_TOUCH_SCAN, SHOW_NETWORKS, CONNECTING, CONNECTED };
WiFiSubState wifiState = WAIT_TOUCH_SCAN;

String selectedSSID = "";

// WiFi client for TCP communication
WiFiClient client;

// Battery percentage variable
int batteryPercentage = 0; // Store received battery percentage

// Variable to track which button was touched
String touchedButton = "";

// Track currently selected instrument
String selectedInstrument = "";

// Helper to check if touch inside rectangle with expanded hitbox
bool touchOnRect(int tx, int ty, int rx, int ry, int rw, int rh) {
  int margin = 12; // Increased hitbox by 12 pixels for better sensitivity
  return (tx >= rx - margin && tx <= rx + rw + margin && ty >= ry - margin && ty <= ry + rh + margin);
}

// Draw WiFi symbol and battery bar with percentage in top-right corner
void drawWiFiSymbol() {
  // Clear the top-right area to avoid overlap
  tft.fillRect(SCREEN_WIDTH - 80, 5, 75, 20, bgColor);
  
  // Always draw WiFi symbol, even if disconnected
  int x = SCREEN_WIDTH - 70; // WiFi symbol position
  int y = 10;
  uint16_t wifiColor = (WiFi.status() == WL_CONNECTED) ? fgColor : TFT_RED; // Red if disconnected
  tft.fillCircle(x, y, 2, wifiColor); // Base dot
  tft.drawArc(x, y, 5, 7, 180, 360, wifiColor, bgColor, true); // First arc
  tft.drawArc(x, y, 8, 10, 180, 360, wifiColor, bgColor, true); // Second arc
  tft.drawArc(x, y, 11, 13, 180, 360, wifiColor, bgColor, true); // Third arc

  // Draw battery bar (to the right of WiFi symbol)
  int battX = SCREEN_WIDTH - 40; // Battery bar position
  int battY = 5;
  int battWidth = 15;
  int battHeight = 7;
  uint16_t battColor = batteryPercentage > 20 ? fgColor : TFT_RED; // Red if low battery
  tft.drawRect(battX, battY, battWidth, battHeight, fgColor); // Battery outline
  int fillWidth = (batteryPercentage * (battWidth - 2)) / 100; // Calculate fill based on percentage
  tft.fillRect(battX + 1, battY + 1, fillWidth, battHeight - 2, battColor); // Battery fill
  tft.fillRect(battX + battWidth, battY + 2, 2, battHeight - 4, fgColor); // Battery tip

  // Draw battery percentage text to the right of the battery bar
  tft.setTextColor(fgColor, bgColor);
  tft.setTextFont(1); // Use smaller font for compact display
  tft.setTextSize(1);
  tft.setTextDatum(TL_DATUM); // Top-left alignment for precise positioning
  tft.drawString(String(batteryPercentage) + "%", battX + battWidth + 5, battY);
}

// Draw back button top-left
void drawBackButton() {
  tft.fillRect(10, 10, 60, 30, TFT_RED);
  tft.setTextColor(touchedButton == "Back" ? TFT_BLUE : TFT_WHITE);
  tft.setTextFont(2);
  tft.setTextSize(1);
  tft.drawCentreString("Back", 40, 15, 2);      // Original
  tft.drawCentreString("Back", 41, 15, 2);      // Offset x+1
  tft.drawCentreString("Back", 40, 16, 2);      // Offset y+1
}

void updateColors() {
  if (darkMode) {
    bgColor = TFT_BLACK;
    fgColor = TFT_WHITE;
    buttonColor = tft.color565(0, 120, 100);
    buttonTextColor = TFT_WHITE;
    darkBlue = tft.color565(10, 20, 60);
  } else {
    bgColor = TFT_WHITE;
    fgColor = TFT_BLACK;
    buttonColor = tft.color565(0, 200, 150);
    buttonTextColor = TFT_BLACK;
    darkBlue = tft.color565(160, 190, 200);
  }
}

void showStartup() {
  tft.fillScreen(bgColor);
  tft.setTextDatum(MC_DATUM);
  tft.setTextFont(2);
  const uint16_t colors[] = {
    tft.color565(255, 0, 0), tft.color565(255, 165, 0), tft.color565(255, 255, 0),
    tft.color565(0, 255, 0), tft.color565(0, 255, 255), tft.color565(0, 0, 255),
    tft.color565(128, 0, 128),
  };
  const int numColors = sizeof(colors) / sizeof(colors[0]);
  for (int frame = 0; frame < 255; frame += 10) {
    tft.fillScreen(bgColor);
    uint8_t brightness = (frame <= 127) ? frame * 2 : (255 - frame) * 2;
    if (brightness > 255) brightness = 255;
    uint16_t textColor = tft.color565(brightness, brightness, brightness);
    tft.setTextFont(4);
    tft.setTextColor(textColor, bgColor);
    tft.drawString("LASER TUNE", 160, 110);
    struct {
      const char* symbol; int xBase, y, xShiftSpeed, colorIndexOffset;
    } notes[] = {
      {"\u266C", 40, 40, 2, 0}, {"\u266A", 280, 40, -3, 1}, {"\u266B", 60, 190, 1, 2},
      {"\U0001F3B5", 240, 190, -2, 3}, {"\U0001F3B6", 100, 70, 2, 4}, {"\u2669", 200, 150, -1, 5},
    };
    tft.setTextFont(2);
    for (int i = 0; i < 6; i++) {
      int xPos = notes[i].xBase + (frame * notes[i].xShiftSpeed);
      if (xPos < 0) xPos += 320;
      if (xPos > 320) xPos -= 320;
      uint16_t col = colors[((frame / 10) + notes[i].colorIndexOffset) % numColors];
      tft.setTextColor(col);
      tft.drawString(notes[i].symbol, xPos, notes[i].y);
    }
    int baseY = 150;
    for (int j = 0; j < 6; j++) {
      int barHeight = (sin(millis() / 300.0 + j) * 10) + 15;
      int barX = 130 + j * 20;
      uint16_t barColor = colors[((frame / 10) + j) % numColors];
      tft.fillRect(barX, baseY - barHeight, 10, barHeight, barColor);
    }
    delay(80);
  }
  delay(500);
}



void drawMainMenu() {
  laserSelected = false;  // reset Laser mode flag on main menu
  tft.fillScreen(bgColor);
  tft.setTextFont(2); // Use font 2 for all buttons
  tft.setTextSize(1);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(fgColor);
  // Draw WiFi button
  tft.fillRoundRect(50, 10, 220, 40, 8, buttonColor);
  tft.setTextColor(touchedButton == "WiFi" ? TFT_BLUE : buttonTextColor);
  tft.drawCentreString("WiFi", 160, 30, 2);      // Original
  tft.drawCentreString("WiFi", 161, 30, 2);      // Offset x+1
  tft.drawCentreString("WiFi", 160,  31, 2);      // Offset y+1

  // Select Mode button
  tft.fillRoundRect(50, 60, 220, 40, 8, buttonColor);
  tft.setTextColor(touchedButton == "Select Instrument" ? TFT_BLUE : buttonTextColor);
  tft.drawString("Select Instrument", 160, 80);      // Original
  tft.drawString("Select Instrument", 161, 80);      // Offset x+1
  tft.drawString("Select Instrument", 160, 81);      // Offset y+1

  // Game Mode button
  tft.fillRoundRect(50, 110, 220, 40, 8, buttonColor);
  tft.setTextColor(touchedButton == "Game Mode" ? TFT_BLUE : buttonTextColor);
  tft.drawString("Game Mode", 160, 130);       // Original
  tft.drawString("Game Mode", 161, 130);       // Offset x+1
  tft.drawString("Game Mode", 160, 131);       // Offset y+1

  // Settings button
  uint16_t settingsColor = tft.color565(80, 80, 80);
  tft.fillRoundRect(50, 160, 220, 40, 8, settingsColor);
  int gearX = 80;
  int gearY = 180;
  int gearRadius = 12;
  tft.fillCircle(gearX, gearY, gearRadius, fgColor);
  for (int angle = 0; angle < 360; angle += 45) {
    float rad = angle * 3.14159 / 180.0;
    int x1 = gearX + cos(rad) * (gearRadius + 3);
    int y1 = gearY + sin(rad) * (gearRadius + 3);
    int x2 = gearX + cos(rad) * (gearRadius + 7);
    int y2 = gearY + sin(rad) * (gearRadius + 7);
    tft.drawLine(x1, y1, x2, y2, fgColor);
  }
  tft.setTextColor(touchedButton == "Settings" ? TFT_BLUE : fgColor);
  tft.drawString("Settings", 180, 180);        // Original
  tft.drawString("Settings", 181, 180);        // Offset x+1
  tft.drawString("Settings", 180, 181);        // Offset y+1

  drawWiFiSymbol(); // Draw WiFi symbol and battery bar if connected

  screenState = MAIN_MENU;
}
void drawModeMenu() {
  tft.fillScreen(bgColor);
  uint16_t newModeColor = tft.color565(80, 0, 120);
  tft.fillRoundRect(60, 40, 200, 35, 6, newModeColor);
  tft.setTextColor(touchedButton == "Laser" ? TFT_BLUE : fgColor);
  tft.setTextFont(2);
  tft.setTextSize(1);
  tft.drawString("1. Laser", 160, 58);      // Original
  tft.drawString("1. Laser", 161, 58);      // Offset x+1
  tft.drawString("1. Laser", 160, 59);      // Offset y+1
  tft.fillRoundRect(60, 90, 200, 35, 6, newModeColor);
  tft.setTextColor(touchedButton == "Octapad" ? TFT_BLUE : fgColor);
  tft.drawString("2. Octapad", 160, 108);   // Original
  tft.drawString("2. Octapad", 161, 108);   // Offset x+1
  tft.drawString("2. Octapad", 160, 109);   // Offset y+1

  uint16_t backColor = tft.color565(139, 0, 0);
  tft.fillRoundRect(60, 190, 200, 35, 6, backColor);
  tft.setTextColor(touchedButton == "< Back" ? TFT_BLUE : fgColor);
  tft.drawString("< Back", 160, 208);       // Original
  tft.drawString("< Back", 161, 208);       // Offset x+1
  tft.drawString("< Back", 160, 209);       // Offset y+1

  drawWiFiSymbol(); // Draw WiFi symbol and battery bar if connected
  screenState = MODE_MENU;
}

void drawInstrumentMenu() {
  tft.fillScreen(bgColor);

  uint16_t instrumentColor = tft.color565(60, 179, 113);
  int btnHeight = 25, spacing = 5;

  // Left side instruments
  const char* leftInstruments[] = {laserSelected ? "Piano" : "Classic", laserSelected ? "Bass" : "Rock", laserSelected ? "Flute" : "Electronic"};
  int leftX = 30; // Adjusted for equal margins (320 - (120 + 20 + 120) = 60, so 30 each side)
  int yStart = 20;

  for (int i = 0; i < 3; i++) {
    int yPos = yStart + i * (btnHeight + spacing);
    tft.fillRoundRect(leftX, yPos, 120, btnHeight, 6, instrumentColor);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(touchedButton == leftInstruments[i] ? TFT_BLUE : fgColor);
    tft.setTextFont(2);
    tft.setTextSize(1);
    tft.drawString(leftInstruments[i], leftX + 60, yPos + btnHeight / 2);      // Original
    tft.drawString(leftInstruments[i], leftX + 61, yPos + btnHeight / 2);      // Offset x+1
    tft.drawString(leftInstruments[i], leftX + 60, yPos + btnHeight / 2 + 1);  // Offset y+1
  }

  // Right side instruments
  const char* rightInstruments[] = {laserSelected ? "Guitar" : "Bigroom", laserSelected ? "Halp" : "Seismic", laserSelected ? "Synth" : "Heavy"};
  int rightX = 170; // 30 + 120 + 20 = 170 for 20-pixel gap between buttons

  for (int i = 0; i < 3; i++) {
    int yPos = yStart + i * (btnHeight + spacing);
    tft.fillRoundRect(rightX, yPos, 120, btnHeight, 6, instrumentColor);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(touchedButton == rightInstruments[i] ? TFT_BLUE : fgColor);
    tft.setTextFont(2);
    tft.setTextSize(1);
    tft.drawString(rightInstruments[i], rightX + 60, yPos + btnHeight / 2);      // Original
    tft.drawString(rightInstruments[i], rightX + 61, yPos + btnHeight / 2);      // Offset x+1
    tft.drawString(rightInstruments[i], rightX + 60, yPos + btnHeight / 2 + 1);  // Offset y+1
  }

  // Draw octave buttons only if laserSelected and an instrument is selected
  if (laserSelected && selectedInstrument != "") {
    uint16_t octaveBtnColor = tft.color565(80, 0, 120);
    int octaveBtnWidth = 80;
    int octaveBtnHeight = 35;
    int octaveSpacing = 15;

    int totalOctaveWidth = 3 * octaveBtnWidth + 2 * octaveSpacing;
    int octaveStartX = (320 - totalOctaveWidth) / 2;
    int octaveY = 120;

    // High Octave (e.g., "Piano High")
    String highText = selectedInstrument + " High";
    tft.fillRoundRect(octaveStartX, octaveY, octaveBtnWidth, octaveBtnHeight, 6, octaveBtnColor);
    tft.setTextColor(touchedButton == highText ? TFT_BLUE : (currentOctave == 2 ? TFT_YELLOW : TFT_WHITE));
    tft.setTextFont(2);
    tft.setTextSize(1);
    tft.drawString(highText, octaveStartX + octaveBtnWidth / 2, octaveY + octaveBtnHeight / 2);      // Original
    tft.drawString(highText, octaveStartX + octaveBtnWidth / 2 + 1, octaveY + octaveBtnHeight / 2);  // Offset x+1
    tft.drawString(highText, octaveStartX + octaveBtnWidth / 2, octaveY + octaveBtnHeight / 2 + 1);  // Offset y+1

    // Middle Octave (e.g., "Piano Middle")
    String middleText = selectedInstrument + " Middle";
    int middleX = octaveStartX + octaveBtnWidth + octaveSpacing;
    tft.fillRoundRect(middleX, octaveY, octaveBtnWidth, octaveBtnHeight, 6, octaveBtnColor);
    tft.setTextColor(touchedButton == middleText ? TFT_BLUE : (currentOctave == 1 ? TFT_YELLOW : TFT_WHITE));
    tft.drawString(middleText, middleX + octaveBtnWidth / 2, octaveY + octaveBtnHeight / 2);      // Original
    tft.drawString(middleText, middleX + octaveBtnWidth / 2 + 1, octaveY + octaveBtnHeight / 2);  // Offset x+1
    tft.drawString(middleText, middleX + octaveBtnWidth / 2, octaveY + octaveBtnHeight / 2 + 1);  // Offset y+1

    // Low Octave (e.g., "Piano Low")
    String lowText = selectedInstrument + " Low";
    int lowX = middleX + octaveBtnWidth + octaveSpacing;
    tft.fillRoundRect(lowX, octaveY, octaveBtnWidth, octaveBtnHeight, 6, octaveBtnColor);
    tft.setTextColor(touchedButton == lowText ? TFT_BLUE : (currentOctave == 0 ? TFT_YELLOW : TFT_WHITE));
    tft.drawString(lowText, lowX + octaveBtnWidth / 2, octaveY + octaveBtnHeight / 2);      // Original
    tft.drawString(lowText, lowX + octaveBtnWidth / 2 + 1, octaveY + octaveBtnHeight / 2);  // Offset x+1
    tft.drawString(lowText, lowX + octaveBtnWidth / 2, octaveY + octaveBtnHeight / 2 + 1);  // Offset y+1

    // Back button below octave buttons
    uint16_t backBtnColor = tft.color565(205, 92, 0);
    int backBtnWidth = 200;
    int backBtnHeight = 40;
    int backBtnX = (320 - backBtnWidth) / 2;
    int backBtnY = 190;

    tft.fillRoundRect(backBtnX, backBtnY, backBtnWidth, backBtnHeight, 6, backBtnColor);
    tft.setTextColor(touchedButton == "Back" ? TFT_BLUE : TFT_WHITE);
    tft.setTextFont(2);
    tft.setTextSize(1);
    tft.drawString("Back", backBtnX + backBtnWidth / 2, backBtnY + backBtnHeight / 2);      // Original
    tft.drawString("Back", backBtnX + backBtnWidth / 2 + 1, backBtnY + backBtnHeight / 2);  // Offset x+1
    tft.drawString("Back", backBtnX + backBtnWidth / 2, backBtnY + backBtnHeight / 2 + 1);  // Offset y+1
  } else {
    // Octave buttons NOT shown, so show back button at bottom
    uint16_t backBtnColor = tft.color565(205, 92, 0);
    int backBtnWidth = 200;
    int backBtnHeight = 40;
    int backBtnX = (320 - backBtnWidth) / 2;
    int backBtnY = 190;

    tft.fillRoundRect(backBtnX, backBtnY, backBtnWidth, backBtnHeight, 6, backBtnColor);
    tft.setTextColor(touchedButton == "Back" ? TFT_BLUE : TFT_WHITE);
    tft.setTextFont(2);
    tft.setTextSize(1);
    tft.drawString("Back", backBtnX + backBtnWidth / 2, backBtnY + backBtnHeight / 2);      // Original
    tft.drawString("Back", backBtnX + backBtnWidth / 2 + 1, backBtnY + backBtnHeight / 2);  // Offset x+1
    tft.drawString("Back", backBtnX + backBtnWidth / 2, backBtnY + backBtnHeight / 2 + 1);  // Offset y+1
  }

  drawWiFiSymbol(); // Draw WiFi symbol and battery bar
  screenState = INSTRUMENT_MENU;
}


void drawGameModeWithLevels() {
  tft.fillScreen(bgColor);

  uint16_t btnColor = buttonColor; // Use same button color as Select Mode
  uint16_t backColor = tft.color565(139, 0, 0);

  tft.setTextDatum(MC_DATUM);
  tft.setTextFont(2); // Use font 2
  tft.setTextSize(1);
  tft.setTextColor(touchedButton == "4x4" ? TFT_BLUE : buttonTextColor);

  int btnHeight = 40; // Same height as Select Mode
  int btnWidth = 220; // Same width as Select Mode
  int spacing = 10;   // Adjusted spacing to fit
  int yPos = 20;      // Start a bit lower

  int xPos = (320 - btnWidth) / 2;

  // Level buttons
  tft.fillRoundRect(xPos, yPos, btnWidth, btnHeight, 8, btnColor);
  tft.drawString("4x4", xPos + btnWidth / 2, yPos + btnHeight / 2);      // Original
  tft.drawString("4x4", xPos + btnWidth / 2 + 1, yPos + btnHeight / 2);  // Offset x+1
  tft.drawString("4x4", xPos + btnWidth / 2, yPos + btnHeight / 2 + 1);  // Offset y+1

  yPos += btnHeight + spacing;
  tft.fillRoundRect(xPos, yPos, btnWidth, btnHeight, 8, btnColor);
  tft.setTextColor(touchedButton == "3x4" ? TFT_BLUE : buttonTextColor);
  tft.drawString("3x4", xPos + btnWidth / 2, yPos + btnHeight / 2);      // Original
  tft.drawString("3x4", xPos + btnWidth / 2 + 1, yPos + btnHeight / 2);  // Offset x+1
  tft.drawString("3x4", xPos + btnWidth / 2, yPos + btnHeight / 2 + 1);  // Offset y+1

  yPos += btnHeight + spacing;
  tft.fillRoundRect(xPos, yPos, btnWidth, btnHeight, 8, btnColor);
  tft.setTextColor(touchedButton == "6x8" ? TFT_BLUE : buttonTextColor);
  tft.drawString("6x8", xPos + btnWidth / 2, yPos + btnHeight / 2);      // Original
  tft.drawString("6x8", xPos + btnWidth / 2 + 1, yPos + btnHeight / 2);  // Offset x+1
  tft.drawString("6x8", xPos + btnWidth / 2, yPos + btnHeight / 2 + 1);  // Offset y+1

  tft.fillRoundRect(60, 170, 200, 35, 6, backColor);
  tft.setTextColor(touchedButton == "< Back" ? TFT_BLUE : fgColor);
  tft.drawString("< Back", 160, 188);      // Original
  tft.drawString("< Back", 161, 188);      // Offset x+1
  tft.drawString("< Back", 160, 189);      // Offset y+1

  drawWiFiSymbol(); // Draw WiFi symbol and battery bar if connected
  screenState = LEVEL_SCREEN_STATE;
}

void drawSubLevelScreen() {
  tft.fillScreen(bgColor);

  uint16_t btnColor = buttonColor; // Use same button color as Select Mode
  uint16_t backColor = tft.color565(139, 0, 0);

  tft.setTextDatum(MC_DATUM);
  tft.setTextFont(2); // Use font 2
  tft.setTextSize(1);
  tft.setTextColor(touchedButton == (selectedLevel == 1 ? "4x4 L1" : (selectedLevel == 2 ? "3x4 L1" : "6x8 L1")) ? TFT_BLUE : buttonTextColor);

  int btnHeight = 40;
  int btnWidth = 220;
  int spacing = 10;
  int yPos = 20;
  int xPos = (320 - btnWidth) / 2;

  // Level 1 button
  String levelText1 = (selectedLevel == 1) ? "4x4 L1" : (selectedLevel == 2) ? "3x4 L1" : "6x8 L1";
  tft.fillRoundRect(xPos, yPos, btnWidth, btnHeight, 8, btnColor);
  tft.drawString(levelText1, xPos + btnWidth / 2, yPos + btnHeight / 2);      // Original
  tft.drawString(levelText1, xPos + btnWidth / 2 + 1, yPos + btnHeight / 2);  // Offset x+1
  tft.drawString(levelText1, xPos + btnWidth / 2, yPos + btnHeight / 2 + 1);  // Offset y+1

  // Level 2 button
  String levelText2 = (selectedLevel == 1) ? "4x4 L2" : (selectedLevel == 2) ? "3x4 L2" : "6x8 L2";
  yPos += btnHeight + spacing;
  tft.fillRoundRect(xPos, yPos, btnWidth, btnHeight, 8, btnColor);
  tft.setTextColor(touchedButton == (selectedLevel == 1 ? "4x4 L2" : (selectedLevel == 2 ? "3x4 L2" : "6x8 L2")) ? TFT_BLUE : buttonTextColor);
  tft.drawString(levelText2, xPos + btnWidth / 2, yPos + btnHeight / 2);      // Original
  tft.drawString(levelText2, xPos + btnWidth / 2 + 1, yPos + btnHeight / 2);  // Offset x+1
  tft.drawString(levelText2, xPos + btnWidth / 2, yPos + btnHeight / 2 + 1);  // Offset y+1

  // Back button
  tft.fillRoundRect(60, 150, 200, 35, 6, backColor);
  tft.setTextColor(touchedButton == "< Back" ? TFT_BLUE : fgColor);
  tft.drawString("< Back", 160, 168);      // Original
  tft.drawString("< Back", 161, 168);      // Offset x+1
  tft.drawString("< Back", 160, 169);      // Offset y+1

  drawWiFiSymbol(); // Draw WiFi symbol and battery bar if connected
  screenState = SUBLEVEL_SCREEN_STATE;
}

void drawTimingScreen() {
  tft.fillScreen(bgColor);

  uint16_t btnColor = tft.color565(0, 191, 255);
  uint16_t backColor = tft.color565(139, 0, 0);

  tft.setTextDatum(MC_DATUM);
  tft.setTextFont(2);
  tft.setTextSize(1);
  tft.setTextColor(touchedButton == "Start time" ? TFT_BLUE : fgColor);

  int btnHeight = 40;
  int btnWidth = 90;  // smaller width to fit 3 buttons horizontally
  int spacing = 20;

  int totalWidth = btnWidth * 3 + spacing * 2;
  int startX = (320 - totalWidth) / 2;  // Center the group horizontally
  int yPos = 80;

  // Start Time button
  tft.fillRoundRect(startX, yPos, btnWidth, btnHeight, 6, btnColor);
  tft.drawString("Start time", startX + btnWidth / 2, yPos + btnHeight / 2);      // Original
  tft.drawString("Start time", startX + btnWidth / 2 + 1, yPos + btnHeight / 2);  // Offset x+1
  tft.drawString("Start time", startX + btnWidth / 2, yPos + btnHeight / 2 + 1);  // Offset y+1

  // Stop Time button
  int stopX = startX + btnWidth + spacing;
  tft.fillRoundRect(stopX, yPos, btnWidth, btnHeight, 6, btnColor);
  tft.setTextColor(touchedButton == "Stop time" ? TFT_BLUE : fgColor);
  tft.drawString("Stop time", stopX + btnWidth / 2, yPos + btnHeight / 2);       // Original
  tft.drawString("Stop time", stopX + btnWidth / 2 + 1, yPos + btnHeight / 2);   // Offset x+1
  tft.drawString("Stop time", stopX + btnWidth / 2, yPos + btnHeight / 2 + 1);   // Offset y+1

  // Reset Time button
  int resetX = stopX + btnWidth + spacing;
  tft.fillRoundRect(resetX, yPos, btnWidth, btnHeight, 6, btnColor);
  tft.setTextColor(touchedButton == "Reset" ? TFT_BLUE : fgColor);
  tft.drawString("Reset", resetX + btnWidth / 2, yPos + btnHeight / 2);          // Original
  tft.drawString("Reset", resetX + btnWidth / 2 + 1, yPos + btnHeight / 2);      // Offset x+1
  tft.drawString("Reset", resetX + btnWidth / 2, yPos + btnHeight / 2 + 1);      // Offset y+1

  // Timing box
  drawTimingBox();

  // Back button (below the horizontal buttons)
  int backBtnWidth = 200;
  int backBtnHeight = 40;
  int backBtnX = (320 - backBtnWidth) / 2;
  int backBtnY = yPos + btnHeight + spacing;
  tft.fillRoundRect(backBtnX, backBtnY, backBtnWidth, backBtnHeight, 6, backColor);
  tft.setTextColor(touchedButton == "< Back" ? TFT_BLUE : fgColor);
  tft.drawString("< Back", backBtnX + backBtnWidth / 2, backBtnY + backBtnHeight / 2);      // Original
  tft.drawString("< Back", backBtnX + backBtnWidth / 2 + 1, yPos + btnHeight + spacing);  // Offset x+1
  tft.drawString("< Back", backBtnX + backBtnWidth / 2, backBtnY + backBtnHeight / 2 + 1);  // Offset y+1

  drawWiFiSymbol(); // Draw WiFi symbol and battery bar if connected
  screenState = TIMING_SCREEN;
}

void drawSettingsScreen() {
  tft.fillScreen(bgColor);
  tft.setTextDatum(MC_DATUM);
  tft.setTextFont(2);
  tft.setTextSize(1);
  tft.setTextColor(fgColor);

  // Dark/Light mode toggle button
  uint16_t modeBtnColor = tft.color565(80, 0, 120);
  int modeBtnX = 100;
  int modeBtnY = 40;
  int modeBtnWidth = 120;
  int modeBtnHeight = 40;

  tft.fillRoundRect(modeBtnX, modeBtnY, modeBtnWidth, modeBtnHeight, 6, modeBtnColor);
  tft.setTextColor(touchedButton == (darkMode ? "Dark Mode" : "Light Mode") ? TFT_BLUE : TFT_WHITE);
  tft.drawString(darkMode ? "Dark Mode" : "Light Mode", modeBtnX + modeBtnWidth / 2, modeBtnY + modeBtnHeight / 2);      // Original
  tft.drawString(darkMode ? "Dark Mode" : "Light Mode", modeBtnX + modeBtnWidth / 2 + 1, modeBtnY + modeBtnHeight / 2);  // Offset x+1
  tft.drawString(darkMode ? "Dark Mode" : "Light Mode", modeBtnX + modeBtnWidth / 2, modeBtnY + modeBtnHeight / 2 + 1);  // Offset y+1

  // Timing button
  uint16_t timingBtnColor = tft.color565(0, 191, 255);
  int timingBtnX = 100;
  int timingBtnY = 90;
  int timingBtnWidth = 120;
  int timingBtnHeight = 40;

  tft.fillRoundRect(timingBtnX, timingBtnY, timingBtnWidth, timingBtnHeight, 6, timingBtnColor);
  tft.setTextColor(touchedButton == "Timing" ? TFT_BLUE : TFT_WHITE);
  tft.drawString("Timing", timingBtnX + timingBtnWidth / 2, timingBtnY + modeBtnHeight / 2);      // Original
  tft.drawString("Timing", timingBtnX + timingBtnWidth / 2 + 1, timingBtnY + modeBtnHeight / 2);  // Offset x+1
  tft.drawString("Timing", timingBtnX + timingBtnWidth / 2, timingBtnY + modeBtnHeight / 2 + 1);  // Offset y+1

  // Back button
  uint16_t backColor = tft.color565(139, 0, 0);
  int backBtnY = 140;
  int backBtnHeight = 40;
  int backBtnWidth = 200;
  int backBtnX = (320 - backBtnWidth) / 2;

  tft.fillRoundRect(backBtnX, backBtnY, backBtnWidth, backBtnHeight, 6, backColor);
  tft.setTextColor(touchedButton == "< Back" ? TFT_BLUE : TFT_WHITE);
  tft.drawString("< Back", backBtnX + backBtnWidth / 2, backBtnY + backBtnHeight / 2);      // Original
  tft.drawString("< Back", backBtnX + backBtnWidth / 2 + 1, backBtnY + backBtnHeight / 2);  // Offset x+1
  tft.drawString("< Back", backBtnX + backBtnWidth / 2, backBtnY + backBtnHeight / 2 + 1);  // Offset y+1


  drawWiFiSymbol(); // Draw WiFi symbol and battery bar if connected
  screenState = SETTINGS_SCREEN;
}

void drawScoreBox() {
  int boxWidth = 150; // Increased width to fit "Score: X/Y"
  int boxHeight = 40;
  int boxX = (SCREEN_WIDTH - boxWidth) / 2; // Center horizontally
  int boxY = 60; // Below the "Game: " text
  tft.fillRect(boxX, boxY, boxWidth, boxHeight, TFT_WHITE);
  tft.drawRect(boxX, boxY, boxWidth, boxHeight, TFT_BLACK);
  tft.setTextFont(4);
  tft.setTextSize(1);
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.setTextDatum(MC_DATUM);
  String scoreText = gameOver ? "Score: " + String(currentScore) + "/" + String(totalScore) : String(currentScore);
  tft.drawString(scoreText, boxX + boxWidth / 2, boxY + boxHeight / 2);
  tft.setTextColor(fgColor); // Reset to default foreground color
}

void drawGameScreen() {
  tft.fillScreen(bgColor);
  tft.setTextDatum(MC_DATUM);
  tft.setTextFont(4); // Increased to font 4 for larger, bold text
  tft.setTextSize(1);
  tft.setTextColor(fgColor);
  String levelText = (selectedLevel == 1) ? "4x4" : (selectedLevel == 2) ? "3x4" : "6x8";
  tft.drawString("Game: " + levelText, SCREEN_WIDTH / 2, 20);
  drawScoreBox(); // Draw score in a centered box
  if (gameOver) {
    tft.drawString("Game Over", SCREEN_WIDTH / 2, 110);
  }
  // Draw back button at bottom
  uint16_t backColor = tft.color565(139, 0, 0);
  tft.fillRoundRect(60, 190, 200, 35, 6, backColor);
  tft.setTextColor(touchedButton == "< Back" ? TFT_BLUE : TFT_WHITE);
  tft.setTextFont(2);
  tft.setTextSize(1);
  tft.drawString("< Back", 160, 208);      // Original
  tft.drawString("< Back", 161, 208);      // Offset x+1
  tft.drawString("< Back", 160, 209);      // Offset y+1
  drawWiFiSymbol();
  screenState = GAME_SCREEN;
}

void applyBrightness() {
  // Placeholder: Add hardware-specific brightness control if available
  // Currently does nothing
}

void scanWiFiAndDisplay() {
  tft.fillScreen(TFT_WHITE);
  tft.setTextColor(TFT_BLUE, TFT_WHITE);
  tft.setTextDatum(TL_DATUM);
  tft.setTextFont(2);
  tft.setTextSize(1);
  tft.setCursor(10, 10);
  tft.println("Scanning for WiFi...");

  int n = WiFi.scanNetworks();
  tft.setTextColor(TFT_BLACK);
  scannedCount = 0;

  if (n == 0) {
    tft.setCursor(10, 40);
    tft.println("No WiFi networks found");
  } else {
    int listX = 10; // Left margin
    int listY = 40; // Start below "Scanning for WiFi..."
    int entryHeight = 30;
    int entryWidth = 300; // Almost full width for longer SSIDs
    int maxNetworks = 6; // Limit to 6 networks

    for (int i = 0; i < n && scannedCount < maxNetworks; i++) {
      String ssid = WiFi.SSID(i);
      int rssi = WiFi.RSSI(i);
      String displayText = String(scannedCount + 1) + ": " + ssid + " (" + rssi + " dBm)";

      tft.setTextColor(touchedButton == ssid ? TFT_BLUE : TFT_BLACK);
      tft.setCursor(listX, listY);
      tft.println(displayText);
      scannedNetworks[scannedCount].ssid = ssid;
      scannedNetworks[scannedCount].x = listX;
      scannedNetworks[scannedCount].y = listY - 5;
      scannedNetworks[scannedCount].w = entryWidth;
      scannedNetworks[scannedCount].h = entryHeight;
      listY += entryHeight;
      scannedCount++;
    }
  }

  // Draw back button at bottom-right
  tft.fillRect(250, 200, 60, 30, TFT_RED);
  tft.setTextColor(touchedButton == "Back" ? TFT_BLUE : TFT_WHITE);
  tft.setTextFont(2);
  tft.setTextSize(1);
  tft.drawCentreString("Back", 280, 205, 2);      // Original
  tft.drawCentreString("Back", 281, 205, 2);      // Offset x+1
  tft.drawCentreString("Back", 280, 206, 2);      // Offset y+1

  WiFi.scanDelete();
}

void connectToWiFi(String ssid) {
  tft.fillScreen(TFT_WHITE);
  tft.setTextColor(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.setTextFont(2);
  tft.setTextSize(1);
  tft.drawString("Connecting to: " + ssid, SCREEN_WIDTH / 2, 40);

  WiFi.begin(ssid.c_str());

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
    delay(500);
    tft.drawString(".", SCREEN_WIDTH / 2, 60);
  }

  tft.setCursor(10, 80);
  if (WiFi.status() == WL_CONNECTED) {
    tft.setTextColor(TFT_GREEN);
    tft.drawString("Connected!", SCREEN_WIDTH / 2, 80);
    tft.setTextColor(TFT_BLACK);
    tft.drawString("IP: " + WiFi.localIP().toString(), SCREEN_WIDTH / 2, 100);

    // Connect TCP client to the external ESP32 AP server
    IPAddress serverIP = WiFi.gatewayIP();
    if (client.connect(serverIP, 80)) {
      tft.drawString("TCP client connected", SCREEN_WIDTH / 2, 120);
      // Request battery percentage from server
      client.println("GET_BATTERY");
    } else {
      tft.drawString("TCP connect failed", SCREEN_WIDTH / 2, 120);
    }
    wifiState = CONNECTED;
    delay(1000); // Brief delay to show connection status
    drawMainMenu(); // Automatically go to main menu
    screenState = MAIN_MENU;
  } else {
    tft.setTextColor(TFT_RED);
    tft.drawString("Connection failed.", SCREEN_WIDTH / 2, 80);
    tft.setTextColor(TFT_BLACK);
    wifiState = WAIT_TOUCH_SCAN;
  }

  // Draw Back button at bottom-right
  tft.fillRect(250, 200, 60, 30, TFT_RED);
  tft.setTextColor(touchedButton == "Back" ? TFT_BLUE : TFT_WHITE);
  tft.setTextFont(2);
  tft.setTextSize(1);
  tft.drawCentreString("Back", 280, 205, 2);      // Original
  tft.drawCentreString("Back", 281, 205, 2);      // Offset x+1
  tft.drawCentreString("Back", 280, 206, 2);      // Offset y+1
}

void drawTimingBox() {
  int boxWidth = 140;
  int boxHeight = 40;
  int boxX = (320 - boxWidth) / 2;
  int boxY = 20;

  unsigned long displayTime = timingRunning ? (millis() - timingStart) : elapsedTime;

  int seconds = (displayTime / 1000) % 60;
  int minutes = (displayTime / 1000) / 60;

  char timeStr[6];
  sprintf(timeStr, "%02d:%02d", minutes, seconds);

  tft.fillRect(boxX, boxY, boxWidth, boxHeight, TFT_WHITE);
  tft.drawRect(boxX, boxY, boxWidth, boxHeight, TFT_BLACK);

  tft.setTextFont(2);
  tft.setTextSize(1);
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.setCursor(boxX + 20, boxY + 10);
  tft.print(timeStr);

  // Reset color to normal foreground for future text
  tft.setTextColor(fgColor);
}

void setup() {
  Serial.begin(115200);
  tsSPI.begin(TCLK, TMISO, TMOSI, TCS);
  ts.begin(tsSPI);
  ts.setRotation(1);
  tft.init();
  tft.setRotation(1);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);

  updateColors();
  applyBrightness();

  tft.fillScreen(bgColor);
  showStartup();
  drawMainMenu();
}

void loop() {
  // Auto-reconnect WiFi if disconnected and selectedSSID is set
  static unsigned long lastReconnectAttempt = 0;
  if (WiFi.status() != WL_CONNECTED && selectedSSID != "" && millis() - lastReconnectAttempt >= 10000) {
    WiFi.begin(selectedSSID.c_str());
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) {
      delay(500);
    }
    if (WiFi.status() == WL_CONNECTED) {
      IPAddress serverIP = WiFi.gatewayIP();
      if (client.connect(serverIP, 80)) {
        client.println("GET_BATTERY");
      }
    }
    lastReconnectAttempt = millis();
  }

  // Check for incoming data from the server
  if (client.connected() && client.available()) {
    String data = client.readStringUntil('\n');
    if (data.startsWith("BATTERY:")) {
      String percentageStr = data.substring(8);
      batteryPercentage = percentageStr.toInt();
      batteryPercentage = constrain(batteryPercentage, 0, 100);
      // Redraw the screen to update the battery bar
      switch (screenState) {
        case MAIN_MENU:
          drawMainMenu();
          break;
        case MODE_MENU:
          drawModeMenu();
          break;
        case INSTRUMENT_MENU:
          drawInstrumentMenu();
          break;
        case LEVEL_SCREEN_STATE:
          drawGameModeWithLevels();
          break;
        case SUBLEVEL_SCREEN_STATE:
          drawSubLevelScreen();
          break;
        case TIMING_SCREEN:
          drawTimingScreen();
          break;
        case SETTINGS_SCREEN:
          drawSettingsScreen();
          break;
        case WIFI_SCREEN:
          // Do not redraw WiFi screen to avoid interrupting user input
          drawWiFiSymbol();
          break;
        case GAME_SCREEN:
          drawGameScreen();
          break;
      }
    } else if (data.indexOf('/') >= 0) {
      // Handle final score like "75/100"
      String scoreStr = data.substring(0, data.indexOf('/'));
      String totalStr = data.substring(data.indexOf('/') + 1);
      currentScore = scoreStr.toInt();
      totalScore = totalStr.toInt();
      gameOver = true;
      if (screenState == GAME_SCREEN) {
        drawGameScreen(); // Redraw to show score and Game Over
      }
    } else {
      // Handle single number scores like "1", "2", "3", "4"
      int score = data.toInt();
      if (score > 0) { // Ensure it's a valid number
        currentScore = score;
        totalScore = 0; // Reset totalScore for in-game scores
        if (screenState == GAME_SCREEN) {
          drawScoreBox(); // Redraw only the score box
        }
      }
    }
  }

  if (ts.touched()) {
    TS_Point p = ts.getPoint();
    int x = map(p.x, 200, 3700, 0, 320);  // Adjusted x mapping
    int y = map(p.y, 240, 3800, 0, 240);  // Adjusted y mapping
    delay(50);  // Small delay to avoid multiple touch detections

    int btnHeight = 40, btnWidth = 220, spacing = 10;
    int backBtnHeight = 40, backBtnWidth = 200;
    int xPos = (320 - btnWidth) / 2;  // Center button horizontally
    int yPos = 20;  // Starting Y position for level buttons
    int backBtnX = (320 - backBtnWidth) / 2;
    int backBtnY = 190; // Updated for MODE_MENU and INSTRUMENT_MENU

    // Reset touchedButton before processing new touch
    touchedButton = "";

    switch (screenState) {
      case MAIN_MENU:  // Main Menu
        // WiFi button touch area
        if (touchOnRect(x, y, 50, 10, 220, 40)) {
          touchedButton = "WiFi";
          drawMainMenu(); // Redraw to show blue text
          delay(100); // Brief delay to make color change visible
          if (wifiState == SHOW_NETWORKS && scannedCount > 0) {
            // Display existing scanned networks
            tft.fillScreen(TFT_WHITE);
            tft.setTextColor(TFT_BLACK);
            tft.setTextDatum(TL_DATUM);
            tft.setTextFont(2);
            tft.setTextSize(1);
            tft.setCursor(10, 10);
            tft.println("WiFi Networks:");
            int listX = 10;
            int listY = 40;
            int entryHeight = 30;
            for (int i = 0; i < scannedCount; i++) {
              String displayText = String(i + 1) + ": " + scannedNetworks[i].ssid;
              tft.setTextColor(touchedButton == scannedNetworks[i].ssid ? TFT_BLUE : TFT_BLACK);
              tft.setCursor(listX, listY);
              tft.println(displayText);
              listY += entryHeight;
            }
            // Draw back button at bottom-right
            tft.fillRect(250, 200, 60, 30, TFT_RED);
            tft.setTextColor(touchedButton == "Back" ? TFT_BLUE : TFT_WHITE);
            tft.setTextFont(2);
            tft.setTextSize(1);
            tft.drawCentreString("Back", 280, 205, 2);      // Original
            tft.drawCentreString("Back", 281, 205, 2);      // Offset x+1
            tft.drawCentreString("Back", 280, 206, 2);      // Offset y+1
            screenState = WIFI_SCREEN;
          } else {
            wifiState = WAIT_TOUCH_SCAN;  // Reset WiFi scanner state
            scanWiFiAndDisplay();
            screenState = WIFI_SCREEN;
          }
          if (client.connected()) {
            client.println("WiFi touched");
            Serial.println("WiFi touched");
          }
          touchedButton = ""; // Reset after action
          return;
        }

        // Select Mode button
        if (touchOnRect(x, y, 50, 60, 220, 40)) {
          touchedButton = "Select Instrument";
          drawMainMenu();
          delay(100);
          drawModeMenu();
          if (client.connected()) {
            client.println("Select Instrument touched");
            Serial.println("Select Instrument touched");
          }
          touchedButton = "";
          return;
        }

        // Game Mode button
        if (touchOnRect(x, y, 50, 110, 220, 40)) {
          touchedButton = "Game Mode";
          drawMainMenu();
          delay(100);
          drawGameModeWithLevels();  // Show level buttons
          if (client.connected()) {
            client.println("Game Mode touched");
            Serial.println("Game Mode touched");
          }
          touchedButton = "";
          return;
        }

        // Settings button
        if (touchOnRect(x, y, 50, 160, 220, 40)) {
          touchedButton = "Settings";
          drawMainMenu();
          delay(100);
          drawSettingsScreen();
          if (client.connected()) {
            client.println("Settings touched");
            Serial.println("Settings touched");
          }
          touchedButton = "";
          return;
        }
        break;

      case MODE_MENU: { // Mode menu
        // Laser button
        if (touchOnRect(x, y, 60, 40, 200, 35)) {
          touchedButton = "Laser";
          drawModeMenu();
          delay(100);
          laserSelected = true;
          selectedInstrument = ""; // Reset selected instrument
          drawInstrumentMenu();
          if (client.connected()) {
            client.println("Laser touched");
            Serial.println("Laser touched");
          }
          touchedButton = "";
          return;
        }
        // Octapad button
        if (touchOnRect(x, y, 60, 90, 200, 35)) {
          touchedButton = "Octapad";
          drawModeMenu();
          delay(100);
          laserSelected = false;
          selectedInstrument = ""; // Reset selected instrument
          drawInstrumentMenu();
          if (client.connected()) {
            client.println("Octapad touched");
            Serial.println("Octapad touched");
          }
          touchedButton = "";
          return;
        }
        // Back button
        if (touchOnRect(x, y, 60, 190, 200, 35)) {
          touchedButton = "< Back";
          drawModeMenu();
          delay(100);
          drawMainMenu();
          if (client.connected()) {
            client.println("Back touched");
            Serial.println("Back touched");
          }
          touchedButton = "";
          return;
        }
        break;
      }

      case WIFI_SCREEN:
        if (ts.tirqTouched() && ts.touched()) {
          TS_Point p = ts.getPoint();
          int tx = map(p.x, 200, 3700, 0, SCREEN_WIDTH);
          int ty = map(p.y, 240, 3800, 0, SCREEN_HEIGHT);

          // Handle Back button
          if (touchOnRect(tx, ty, 250, 200, 60, 30)) {
            touchedButton = "Back";
            scanWiFiAndDisplay();
            delay(100);
            drawMainMenu();
            screenState = MAIN_MENU;
            if (client.connected()) {
              client.println("Back touched");
              Serial.println("Back touched");
            }
            touchedButton = "";
            return;
          }

          switch (wifiState) {
            case WAIT_TOUCH_SCAN:
              touchedButton = "Scan WiFi";
              scanWiFiAndDisplay();
              delay(100);
              wifiState = SHOW_NETWORKS;
              if (client.connected()) {
                client.println("Scan WiFi touched");
                Serial.println("Scan WiFi touched");
              }
              touchedButton = "";
              break;

            case SHOW_NETWORKS:
              for (int i = 0; i < scannedCount; i++) {
                WiFiEntry &entry = scannedNetworks[i];
                if (touchOnRect(tx, ty, entry.x, entry.y, entry.w, entry.h)) {
                  touchedButton = entry.ssid;
                  delay(100);
                  selectedSSID = entry.ssid;
                  wifiState = CONNECTING; // Update state to CONNECTING
                  connectToWiFi(selectedSSID);
                  if (client.connected()) {
                    client.println(entry.ssid + " touched");
                    Serial.println(entry.ssid + " touched");
                  }
                  touchedButton = "";
                  break;
                }
              }
              break;

            case CONNECTING:
              // Back button
              if (touchOnRect(tx, ty, 250, 200, 60, 30)) {
                touchedButton = "Back";
                connectToWiFi(selectedSSID);
                delay(100);
                drawMainMenu();
                screenState = MAIN_MENU;
                if (client.connected()) {
                  client.println("Back touched");
                  Serial.println("Back touched");
                }
                touchedButton = "";
              }
              break;

            case CONNECTED:
              // Back button
              if (touchOnRect(tx, ty, 250, 200, 60, 30)) {
                touchedButton = "Back";
                connectToWiFi(selectedSSID);
                delay(100);
                drawMainMenu();
                screenState = MAIN_MENU;
                if (client.connected()) {
                  client.println("Back touched");
                  Serial.println("Back touched");
                }
                touchedButton = "";
              }
              break;
          }
        }
        break;

      case LEVEL_SCREEN_STATE:  // Level Selection Screen
        // 4x4
        if (touchOnRect(x, y, xPos, 20, btnWidth, btnHeight)) {
          touchedButton = "4x4";
          drawGameModeWithLevels();
          delay(100);
          selectedLevel = 1;
          drawSubLevelScreen();
          if (client.connected()) {
            client.println("4x4 touched");
            Serial.println("4x4 touched");
          }
          touchedButton = "";
          return;
        }
        // 3x4
        if (touchOnRect(x, y, xPos, 70, btnWidth, btnHeight)) {
          touchedButton = "3x4";
          drawGameModeWithLevels();
          delay(100);
          selectedLevel = 2;
          drawSubLevelScreen();
          if (client.connected()) {
            client.println("3x4 touched");
            Serial.println("3x4 touched");
          }
          touchedButton = "";
          return;
        }
        // 6x8
        if (touchOnRect(x, y, xPos, 120, btnWidth, btnHeight)) {
          touchedButton = "6x8";
          drawGameModeWithLevels();
          delay(100);
          selectedLevel = 3;
          drawSubLevelScreen();
          if (client.connected()) {
            client.println("6x8 touched");
            Serial.println("6x8 touched");
          }
          touchedButton = "";
          return;
        }
        // Back button
        if (touchOnRect(x, y, 60, 170, 200, 35)) {
          touchedButton = "< Back";
          drawGameModeWithLevels();
          delay(100);
          drawMainMenu();
          if (client.connected()) {
            client.println("Back touched");
            Serial.println("Back touched");
          }
          touchedButton = "";
          return;
        }
        break;

      case SUBLEVEL_SCREEN_STATE:  // Sublevel Selection Screen
        // Level 1
        if (touchOnRect(x, y, xPos, 20, btnWidth, btnHeight)) {
          touchedButton = (selectedLevel == 1 ? "4x4 L1" : (selectedLevel == 2 ? "3x4 L1" : "6x8 L1"));
          drawSubLevelScreen();
          delay(100);
          currentScore = 0;
          gameOver = false;
          drawGameScreen();
          if (client.connected()) {
            client.println((selectedLevel == 1 ? "4x4 L1" : (selectedLevel == 2 ? "3x4 L1" : "6x8 L1")) + String(" touched"));
            Serial.println((selectedLevel == 1 ? "4x4 L1" : (selectedLevel == 2 ? "3x4 L1" : "6x8 L1")) + String(" touched"));
          }
          touchedButton = "";
          return;
        }
        // Level 2
        if (touchOnRect(x, y, xPos, 70, btnWidth, btnHeight)) {
          touchedButton = (selectedLevel == 1 ? "4x4 L2" : (selectedLevel == 2 ? "3x4 L2" : "6x8 L2"));
          drawSubLevelScreen();
          delay(100);
          currentScore = 0;
          gameOver = false;
          drawGameScreen();
          if (client.connected()) {
            client.println((selectedLevel == 1 ? "4x4 L2" : (selectedLevel == 2 ? "3x4 L2" : "6x8 L2")) + String(" touched"));
            Serial.println((selectedLevel == 1 ? "4x4 L2" : (selectedLevel == 2 ? "3x4 L2" : "6x8 L2")) + String(" touched"));
          }
          touchedButton = "";
          return;
        }
        // Back button
        if (touchOnRect(x, y, 60, 150, 200, 35)) {
          touchedButton = "< Back";
          drawSubLevelScreen();
          delay(100);
          drawGameModeWithLevels();
          if (client.connected()) {
            client.println("Back touched");
            Serial.println("Back touched");
          }
          touchedButton = "";
          return;
        }
        break;

      case GAME_SCREEN:
        // Back button with proper touch coordinates
        if (ts.tirqTouched() && ts.touched()) {
          TS_Point p = ts.getPoint();
          int tx = map(p.x, 200, 3700, 0, SCREEN_WIDTH);
          int ty = map(p.y, 240, 3800, 0, SCREEN_HEIGHT);
          if (touchOnRect(tx, ty, 60, 190, 200, 35)) {
            touchedButton = "< Back";
            drawGameScreen();
            delay(100);
            drawSubLevelScreen();
            screenState = SUBLEVEL_SCREEN_STATE;
            if (client.connected()) {
              client.println("Back touched");
              Serial.println("Back touched");
            }
            touchedButton = "";
            return;
          }
        }
        break;

      case INSTRUMENT_MENU: { // Instrument Menu screen
        // Button dimensions and positions as in drawInstrumentMenu()
        uint16_t backBtnColor = tft.color565(205, 92, 0);
        int backBtnWidth = 200;
        int backBtnHeight = 40;
        int backBtnX = (320 - backBtnWidth) / 2;
        int backBtnY = 190;

        // Back button
        if (touchOnRect(x, y, backBtnX, backBtnY, backBtnWidth, backBtnHeight)) {
          touchedButton = "Back";
          drawInstrumentMenu();
          delay(100);
          drawModeMenu();  // Go back to Mode menu
          if (client.connected()) {
            client.println("Back touched");
            Serial.println("Back touched");
          }
          touchedButton = "";
          return;
        }

        // Handle instrument buttons with precise boundaries
        int btnHeight = 25;
        int spacing = 5;
        int leftX = 30; // Left side buttons
        int rightX = 170; // Right side buttons
        int btnWidth = 120;
        int yStart = 20;

        // Left side instruments (Classic/Piano, Rock/Drum, Electronic/Flute)
        const char* leftInstruments[] = {laserSelected ? "Piano" : "Classic", laserSelected ? "Bass" : "Rock", laserSelected ? "Flute" : "Electronic"};
        for (int i = 0; i < 3; i++) {
          int yPos = yStart + i * (btnHeight + spacing);
          // Precise touch detection for left side buttons
          if (touchOnRect(x, y, leftX, yPos, btnWidth, btnHeight)) {
            String instrument = leftInstruments[i];
            touchedButton = instrument;
            selectedInstrument = instrument; // Update selected instrument
            drawInstrumentMenu();
            delay(100);
            if (client.connected()) {
              client.println(instrument + " touched");
              Serial.println(instrument + " touched");
            }
            touchedButton = "";
            return;
          }
        }

        // Right side instruments (Bigroom/Guitar, Seismic/Violin, Heavy/Saxophone)
        const char* rightInstruments[] = {laserSelected ? "Guitar" : "Bigroom", laserSelected ? "Halp" : "Seismic", laserSelected ? "Synth" : "Heavy"};
        for (int i = 0; i < 3; i++) {
          int yPos = yStart + i * (btnHeight + spacing);
          // Precise touch detection for right side buttons
          if (touchOnRect(x, y, rightX, yPos, btnWidth, btnHeight)) {
            String instrument = rightInstruments[i];
            touchedButton = instrument;
            selectedInstrument = instrument; // Update selected instrument
            drawInstrumentMenu();
            delay(100);
            if (client.connected()) {
              client.println(instrument + " touched");
              Serial.println(instrument + " touched");
            }
            touchedButton = "";
            return;
          }
        }

        // Octave buttons if laserSelected == true and an instrument is selected
        if (laserSelected && selectedInstrument != "") {
          uint16_t octaveBtnColor = tft.color565(80, 0, 120);
          int octaveBtnWidth = 80;
          int octaveBtnHeight = 35;
          int octaveSpacing = 15;
          int totalOctaveWidth = 3 * octaveBtnWidth + 2 * octaveSpacing;
          int octaveStartX = (320 - totalOctaveWidth) / 2;
          int octaveY = 120;

          // High Octave (e.g., "Piano High")
          String highText = selectedInstrument + " High";
          if (touchOnRect(x, y, octaveStartX, octaveY, octaveBtnWidth, octaveBtnHeight)) {
            touchedButton = highText;
            drawInstrumentMenu();
            delay(100);
            currentOctave = 2;  // Select High octave
            drawInstrumentMenu();
            if (client.connected()) {
              client.println(highText + " touched");
              Serial.println(highText + " touched");
            }
            touchedButton = "";
            return;
          }

          // Middle Octave (e.g., "Piano Middle")
          String middleText = selectedInstrument + " Middle";
          int middleX = octaveStartX + octaveBtnWidth + octaveSpacing;
          if (touchOnRect(x, y, middleX, octaveY, octaveBtnWidth, octaveBtnHeight)) {
            touchedButton = middleText;
            drawInstrumentMenu();
            delay(100);
            currentOctave = 1;  // Select Middle octave
            drawInstrumentMenu();
            if (client.connected()) {
              client.println(middleText + " touched");
              Serial.println(middleText + " touched");
            }
            touchedButton = "";
            return;
          }

          // Low Octave (e.g., "Piano Low")
          String lowText = selectedInstrument + " Low";
          int lowX = middleX + octaveBtnWidth + octaveSpacing;
          if (touchOnRect(x, y, lowX, octaveY, octaveBtnWidth, octaveBtnHeight)) {
            touchedButton = lowText;
            drawInstrumentMenu();
            delay(100);
            currentOctave = 0;  // Select Low octave
            drawInstrumentMenu();
            if (client.connected()) {
              client.println(lowText + " touched");
              Serial.println(lowText + " touched");
            }
            touchedButton = "";
            return;
          }
        }
        break;
      }


      case SETTINGS_SCREEN:  // Settings Screen
        // Dark/Light mode toggle button
        if (touchOnRect(x, y, 100, 40, 120, 40)) {
          touchedButton = darkMode ? "Dark Mode" : "Light Mode";
          drawSettingsScreen();
          delay(100);
          darkMode = !darkMode;
          updateColors();
          applyBrightness();
          drawSettingsScreen();
          if (client.connected()) {
            client.println((darkMode ? "Dark Mode" : "Light Mode") + String(" touched"));
            Serial.println((darkMode ? "Dark Mode" : "Light Mode") + String(" touched"));
          }
          touchedButton = "";
          return;
        }

        // Timing button
        if (touchOnRect(x, y, 100, 90, 120, 40)) {
          touchedButton = "Timing";
          drawSettingsScreen();
          delay(100);
          drawTimingScreen();
          if (client.connected()) {
            client.println("Timing touched");
            Serial.println("Timing touched");
          }
          touchedButton = "";
          return;
        }

    
        // Back button
        if (touchOnRect(x, y, 60, 140, 200, 40)) {
          touchedButton = "< Back";
          drawSettingsScreen();
          delay(100);
          drawMainMenu();  // Go back to main menu
          if (client.connected()) {
            client.println("Back touched");
            Serial.println("Back touched");
          }
          touchedButton = "";
          return;
        }
        break;
 // Timing Screen
      case TIMING_SCREEN: {  // Timing Screen
        int btnHeight = 40;
        int btnWidth = 90;
        int spacing = 20;

        int totalWidth = btnWidth * 3 + spacing * 2;
        int startX = (320 - totalWidth) / 2;
        int yPos = 80;

        int backBtnWidth = 200;
        int backBtnHeight = 40;
        int backBtnX = (320 - backBtnWidth) / 2;
        int backBtnY = yPos + btnHeight + spacing;

        // Start button (now RESET)
        if (touchOnRect(x, y, startX, yPos, btnWidth, btnHeight)) {
          touchedButton = "Reset";
          drawTimingScreen();
          delay(100);
          timingRunning = false;
          elapsedTime = 0;
          timingBoxExpanded = false;
          drawTimingScreen();
          if (client.connected()) {
            client.println("Reset touched");
            Serial.println("Reset touched");
          }
          touchedButton = "";
          return;
        }

        // STOP button
        int stopX = startX + btnWidth + spacing;
        if (touchOnRect(x, y, stopX, yPos, btnWidth, btnHeight)) {
          touchedButton = "Stop time";
          drawTimingScreen();
          delay(100);
          if (timingRunning) {
            elapsedTime = millis() - timingStart;
            timingRunning = false;
            timingBoxExpanded = false;
            drawTimingScreen();
          }
          if (client.connected()) {
            client.println("Stop time touched");
            Serial.println("Stop time touched");
          }
          touchedButton = "";
          return;
        }

        // RESET button (now START)
        int resetX = stopX + btnWidth + spacing;
        if (touchOnRect(x, y, resetX, yPos, btnWidth, btnHeight)) {
          touchedButton = "Start time";
          drawTimingScreen();
          delay(100);
          if (!timingRunning) {
            timingStart = millis() - elapsedTime;
            timingRunning = true;
            timingBoxExpanded = true;
            drawTimingScreen();
          }
          if (client.connected()) {
            client.println("Start time touched");
            Serial.println("Start time touched");
          }
          touchedButton = "";
          return;
        }

        // Back button
        if (touchOnRect(x, y, backBtnX, backBtnY, backBtnWidth, backBtnHeight)) {
          touchedButton = "< Back";
          drawTimingScreen();
          delay(100);
          drawMainMenu();
          if (client.connected()) {
            client.println("Back touched");
            Serial.println("Back touched");
          }
          touchedButton = "";
          return;
        }
        break;
      }
    }
    touchedButton = ""; // Reset if no button was matched
  }

  // Continuously update the timing box if timing is running on screenState TIMING_SCREEN
  if (screenState == TIMING_SCREEN && timingRunning) {
    static unsigned long lastUpdate = 0;
    if (millis() - lastUpdate >= 500) {
      drawTimingBox();
      lastUpdate = millis();
    }
  }

  // Periodically request battery percentage from server
  static unsigned long lastBatteryRequest = 0;
  if (client.connected() && millis() - lastBatteryRequest >= 5000) { // Request every 5 seconds
    client.println("GET_BATTERY");
    lastBatteryRequest = millis();
  }
}
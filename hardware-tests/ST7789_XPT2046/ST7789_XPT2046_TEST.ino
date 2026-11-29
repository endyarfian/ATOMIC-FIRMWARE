/*
 * A.T.O.M. - ST7789 + XPT2046 hardware validation
 * Target: ESP32-S3 DevKitC-1 N16R8
 * Display: 2.8" ST7789 V1.1, 240x320, landscape
 * Touch: XPT2046 resistive controller
 *
 * Install libraries:
 * - Adafruit GFX Library
 * - Adafruit ST7735 and ST7789 Library
 * - XPT2046_Touchscreen
 *
 * Shared SPI bus:
 * SCK=14, MOSI=15, MISO=13
 *
 * Touch calibration is intentionally NOT guessed. This sketch reports raw
 * X/Y/Z values to Serial so the actual module can be calibrated first.
 */

#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <XPT2046_Touchscreen.h>

static constexpr int PIN_SPI_SCK   = 14;
static constexpr int PIN_SPI_MISO  = 13;
static constexpr int PIN_SPI_MOSI  = 15;

static constexpr int PIN_TFT_CS    = 21;
static constexpr int PIN_TFT_DC    = 1;
static constexpr int PIN_TFT_RST   = 2;

static constexpr int PIN_TOUCH_CS  = 16;
static constexpr int PIN_TOUCH_IRQ = 47; // Optional on the module; connect if available.

// Future microSD CS reservation only; microSD is not initialized in this test.
static constexpr int PIN_SD_CS     = 40;

Adafruit_ST7789 tft(PIN_TFT_CS, PIN_TFT_DC, PIN_TFT_RST);
XPT2046_Touchscreen touch(PIN_TOUCH_CS, PIN_TOUCH_IRQ);

static uint16_t accent = ST77XX_CYAN;
static uint32_t lastTouchLog = 0;

void drawButton(int x, int y, int w, int h, uint16_t color,
                const char *label) {
  tft.fillRoundRect(x, y, w, h, 8, color);
  tft.drawRoundRect(x, y, w, h, 8, ST77XX_WHITE);
  tft.setTextColor(ST77XX_WHITE);
  tft.setTextSize(2);
  int16_t x1, y1;
  uint16_t tw, th;
  tft.getTextBounds(label, 0, 0, &x1, &y1, &tw, &th);
  tft.setCursor(x + (w - tw) / 2, y + (h - th) / 2);
  tft.print(label);
}

void drawScreen() {
  tft.fillScreen(ST77XX_BLACK);

  tft.fillRect(0, 0, 320, 38, 0x1082);
  tft.setTextColor(ST77XX_CYAN);
  tft.setTextSize(2);
  tft.setCursor(12, 11);
  tft.print("A.T.O.M.");

  tft.setTextColor(ST77XX_WHITE);
  tft.setTextSize(1);
  tft.setCursor(205, 15);
  tft.print("DISPLAY / TOUCH TEST");

  tft.drawFastHLine(10, 47, 300, 0x4208);

  tft.setTextColor(ST77XX_WHITE);
  tft.setTextSize(2);
  tft.setCursor(14, 61);
  tft.print("ST7789  320 x 240");

  tft.setTextColor(ST77XX_GREEN);
  tft.setCursor(14, 91);
  tft.print("DISPLAY: INITIALIZED");

  tft.setTextColor(ST77XX_YELLOW);
  tft.setCursor(14, 119);
  tft.print("TOUCH: TAP A BUTTON");

  drawButton(12, 165, 92, 54, 0x001F, "BLUE");
  drawButton(114, 165, 92, 54, 0x07E0, "GREEN");
  drawButton(216, 165, 92, 54, 0xF800, "RED");

  tft.setTextColor(ST77XX_LIGHTGREY);
  tft.setTextSize(1);
  tft.setCursor(12, 226);
  tft.print("Raw touch coordinates are printed to Serial.");
}

void setup() {
  Serial.begin(115200);
  delay(300);

  // Keep all SPI devices deselected while the shared bus is initialized.
  pinMode(PIN_TFT_CS, OUTPUT);
  pinMode(PIN_TOUCH_CS, OUTPUT);
  pinMode(PIN_SD_CS, OUTPUT);
  digitalWrite(PIN_TFT_CS, HIGH);
  digitalWrite(PIN_TOUCH_CS, HIGH);
  digitalWrite(PIN_SD_CS, HIGH);

  SPI.begin(PIN_SPI_SCK, PIN_SPI_MISO, PIN_SPI_MOSI);

  tft.init(240, 320);
  tft.setRotation(1); // Landscape: logical 320 x 240
  tft.setSPISpeed(40000000);

  touch.begin();
  touch.setRotation(1);

  Serial.println();
  Serial.println("A.T.O.M. ST7789 + XPT2046 test");
  Serial.println("Landscape display initialized.");
  Serial.println("Touch the screen and record raw X/Y/Z values.");
  Serial.println("Do not use raw coordinates as calibrated UI positions yet.");

  drawScreen();
}

void loop() {
  if (!touch.touched()) {
    delay(8);
    return;
  }

  TS_Point p = touch.getPoint();

  if (millis() - lastTouchLog >= 120) {
    lastTouchLog = millis();
    Serial.printf("TOUCH raw: X=%d Y=%d Z=%d\n", p.x, p.y, p.z);
  }

  // Temporary visual feedback only; no coordinate mapping is assumed.
  tft.drawCircle(300, 12, 5, accent);
  delay(10);
}

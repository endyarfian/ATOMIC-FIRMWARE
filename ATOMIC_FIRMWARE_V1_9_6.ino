#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <RTClib.h>
#include <Adafruit_Fingerprint.h>
#include <Adafruit_NeoPixel.h>
#include <pgmspace.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include "mqtt_client.h"
#include "esp_crt_bundle.h"
#include "esp_sleep.h"

// ================= A.T.O.M. IDENTITY =====================
#define DEVICE_ID "ATOMIC-001"
#define FIRMWARE_VERSION "1.9.6"

// ============================================================
// A.T.O.M. (Access, Tracking & Operation Monitoring) - HYBRID MQTT TLS + WSS + RELAY + IGNITION V1.9.6
// ESP32-S3 DevKitC-1 N16R8
// ============================================================

// ================= GPIO ================================

#define BTN_UP        4
#define BTN_DOWN      5
#define BTN_OK        6
#define BTN_BACK      7

#define I2C_SDA       8
#define I2C_SCL       9

#define BUZZER_PIN    12

#define FP_RX         18
#define FP_TX         17

// RGB onboard ESP32-S3 DevKitC-1 menggunakan GPIO48.
#define RGB_LED_PIN   48
#define RGB_LED_COUNT 1

// Relay: 5V HIGH trigger. PC817 output: active LOW.
#define RELAY_PIN 10
#define IGNITION_SENSE_PIN 11
#define IGNITION_DEBOUNCE_MS 120UL
#define AUTO_SLEEP_TIMEOUT (60UL * 60UL * 1000UL)

#define BUZZER_ON     HIGH
#define BUZZER_OFF    LOW

// ================= OLED =================================

#define SCREEN_WIDTH  128
#define SCREEN_HEIGHT 64
#define OLED_ADDRESS  0x3C

Adafruit_SSD1306 display(
  SCREEN_WIDTH,
  SCREEN_HEIGHT,
  &Wire,
  -1
);

GFXcanvas1 canvasOld(SCREEN_WIDTH, SCREEN_HEIGHT);
GFXcanvas1 canvasNew(SCREEN_WIDTH, SCREEN_HEIGHT);

// ================= RTC ==================================

RTC_DS3231 rtc;

// ================= CLOCK SYNC (NTP / MANUAL) =============
Preferences clockPrefs;
bool clockPreferencesOK = false;
bool clockAutoSync = true;
bool ntpConfigured = false;
bool ntpSyncPending = false;
unsigned long ntpSyncStartedAt = 0;
unsigned long ntpLastAttemptAt = 0;
unsigned long ntpLastSuccessAt = 0;
static const unsigned long NTP_SYNC_TIMEOUT = 20000UL;
static const unsigned long NTP_RETRY_INTERVAL = 5UL * 60UL * 1000UL;
static const unsigned long NTP_RESYNC_INTERVAL = 6UL * 60UL * 60UL * 1000UL;

// ================= FINGERPRINT ==========================

HardwareSerial FPSerial(1);
Adafruit_Fingerprint finger(&FPSerial);

// ================= RGB LED =============================

Adafruit_NeoPixel rgbLed(
  RGB_LED_COUNT,
  RGB_LED_PIN,
  NEO_GRB + NEO_KHZ800
);

void setRGB(uint8_t r, uint8_t g, uint8_t b) {
  rgbLed.setPixelColor(0, rgbLed.Color(r, g, b));
  rgbLed.show();
}

void ledWaiting()      { setRGB(0, 0, 255); }
void ledGranted()      { setRGB(0, 255, 0); }
void ledDenied()       { setRGB(255, 0, 0); }
void ledSystemFailure(){ setRGB(255, 0, 0); }
void ledOff()          { setRGB(0, 0, 0); }

// ================= BITMAP PLACEHOLDERS ==================

#define LOGO_WIDTH   128
#define LOGO_HEIGHT  64
#define ICON_WIDTH   20
#define ICON_HEIGHT  20
#define ICON_BITMAP_SIZE (((ICON_WIDTH + 7) / 8) * ICON_HEIGHT)

const uint8_t logo_bitmap[LOGO_WIDTH * LOGO_HEIGHT / 8] PROGMEM = {
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 
	0x00, 0x00, 0x1f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xc0, 
	0x00, 0x00, 0x3f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xe0, 
	0x00, 0x00, 0x78, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x70, 
	0x00, 0x00, 0x77, 0xff, 0x00, 0x3f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xb8, 
	0x00, 0x00, 0x6f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xdc, 
	0x00, 0x00, 0x6f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xec, 
	0x00, 0x00, 0x6e, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x7f, 0xff, 0xe0, 0xff, 0xff, 0xec, 
	0x00, 0x00, 0x6f, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x3f, 0xfe, 0x00, 0x0f, 0xff, 0xec, 
	0x00, 0x00, 0x6f, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x9f, 0xfc, 0x0f, 0x07, 0xff, 0xcc, 
	0x00, 0x00, 0x6f, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcf, 0xf0, 0xff, 0xe1, 0xff, 0xcc, 
	0x00, 0x00, 0x6f, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcc, 0xcf, 0xe3, 0xf8, 0xf0, 0xff, 0xcc, 
	0x00, 0x00, 0x6f, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x99, 0x9f, 0xc7, 0x18, 0x1c, 0x7f, 0xcc, 
	0x00, 0x00, 0x6f, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x33, 0x3f, 0x8c, 0x1e, 0x0e, 0x7f, 0xec, 
	0x00, 0x00, 0x6e, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x7f, 0x98, 0xff, 0xc3, 0xff, 0xec, 
	0x00, 0x00, 0x6f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x19, 0xf1, 0xe1, 0x9f, 0xec, 
	0x00, 0x00, 0x6f, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe, 0x33, 0x80, 0xf8, 0x8f, 0xec, 
	0x00, 0x00, 0x6f, 0xc1, 0xfc, 0x00, 0x7f, 0x07, 0xf8, 0x78, 0x7e, 0x63, 0x07, 0x9c, 0xcf, 0xec, 
	0x00, 0x00, 0x6f, 0x80, 0xfc, 0x00, 0x7e, 0x03, 0xf8, 0x30, 0x7e, 0x66, 0x3f, 0x8e, 0x4f, 0xec, 
	0x00, 0x00, 0x6f, 0x00, 0x7c, 0x00, 0x7c, 0x21, 0xf8, 0x00, 0x7e, 0x66, 0x79, 0xc6, 0x4f, 0xec, 
	0x00, 0x00, 0x6f, 0x08, 0x7f, 0xc7, 0xfc, 0x71, 0xf8, 0x00, 0x7c, 0x66, 0x60, 0xe6, 0x67, 0xec, 
	0x00, 0x00, 0x6f, 0x1c, 0x7f, 0xc7, 0xfc, 0x71, 0xf8, 0x84, 0x7c, 0xc6, 0x60, 0x67, 0xe7, 0xdc, 
	0x00, 0x00, 0xef, 0x1c, 0x7f, 0xc7, 0xfc, 0x71, 0xf8, 0xcc, 0x7c, 0xce, 0x66, 0x67, 0xe7, 0xb8, 
	0x00, 0x01, 0xdf, 0x1c, 0x7f, 0xc7, 0xfc, 0x71, 0xf8, 0xcc, 0x7c, 0xc6, 0x7e, 0x66, 0x7f, 0x70, 
	0x00, 0x03, 0xbf, 0x00, 0x7f, 0xc7, 0xfc, 0x71, 0xf8, 0xfc, 0x7c, 0x66, 0x7e, 0x66, 0x67, 0x60, 
	0x00, 0x07, 0x7f, 0x00, 0x7f, 0xc7, 0xfc, 0x21, 0xf8, 0xfc, 0x7e, 0x7e, 0x67, 0xe6, 0x67, 0x60, 
	0x00, 0x0e, 0xff, 0x1c, 0x67, 0xc7, 0xce, 0x03, 0x98, 0xfc, 0x7e, 0x66, 0x67, 0xfc, 0xe7, 0x60, 
	0x00, 0x1d, 0xff, 0x1c, 0x67, 0xc7, 0xcf, 0x07, 0x98, 0xfc, 0x7e, 0x66, 0x66, 0x7c, 0xcf, 0x60, 
	0x00, 0x3b, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe, 0x66, 0x66, 0x64, 0xcf, 0x60, 
	0x00, 0x77, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe, 0x67, 0xe6, 0x66, 0x4f, 0x60, 
	0x00, 0xee, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1f, 0xe7, 0xe0, 0x66, 0x4f, 0x60, 
	0x01, 0xdf, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xe6, 0x70, 0xe7, 0xff, 0x60, 
	0x03, 0xbf, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe, 0x66, 0x7f, 0xe6, 0x7f, 0x60, 
	0x07, 0x7e, 0x73, 0x98, 0x63, 0x1c, 0x11, 0xce, 0x6d, 0x5b, 0x3e, 0x66, 0x4f, 0x26, 0xcf, 0x60, 
	0x0e, 0xfd, 0xad, 0x6b, 0xde, 0xff, 0x76, 0xb5, 0xab, 0x4a, 0xfe, 0x77, 0xe0, 0x7c, 0xcf, 0x60, 
	0x1d, 0xfd, 0xaf, 0x78, 0xe7, 0x3f, 0x76, 0xb5, 0xe7, 0x52, 0x9f, 0xff, 0xf0, 0xfc, 0xef, 0x60, 
	0x3b, 0xfc, 0x2d, 0x6b, 0xfb, 0xdf, 0x71, 0x85, 0xab, 0x5a, 0xdf, 0xfe, 0x7f, 0xff, 0xff, 0x60, 
	0x37, 0xfd, 0xb3, 0x98, 0x46, 0x3f, 0x76, 0xb6, 0x6d, 0x5b, 0x3f, 0xfe, 0x7f, 0xff, 0xff, 0x60, 
	0x37, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x70, 
	0x37, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xb8, 
	0x37, 0xff, 0xf9, 0x8c, 0x23, 0x98, 0x2c, 0xdb, 0x37, 0xe1, 0xcd, 0xa8, 0x33, 0x1a, 0xd8, 0xdc, 
	0x33, 0xff, 0xf6, 0xb5, 0xed, 0x6e, 0xeb, 0x4a, 0xd7, 0xea, 0xb4, 0xae, 0xed, 0x6a, 0x57, 0xec, 
	0x33, 0xff, 0xf6, 0xb4, 0x6d, 0x6e, 0xeb, 0x52, 0xd7, 0xea, 0xb5, 0x2e, 0xed, 0x6a, 0x94, 0xec, 
	0x33, 0xff, 0xf6, 0x8d, 0xe3, 0x0e, 0xeb, 0x5a, 0x17, 0xea, 0xb5, 0xae, 0xed, 0x1a, 0xd6, 0xec, 
	0x33, 0xff, 0xf9, 0xbc, 0x2d, 0x6e, 0xec, 0xda, 0xd0, 0xea, 0xcd, 0xae, 0xf3, 0x6a, 0xd9, 0xec, 
	0x33, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xec, 
	0x33, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xec, 
	0x33, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0f, 0xdc, 
	0x33, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xb8, 
	0x33, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0f, 0x70, 
	0x33, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfe, 0xe0, 
	0x33, 0x06, 0xed, 0xfb, 0x86, 0x0c, 0x18, 0x7c, 0x18, 0x38, 0xee, 0xff, 0x99, 0x99, 0x9d, 0xc0, 
	0x33, 0x7e, 0x6d, 0xfb, 0x7f, 0xbd, 0xfb, 0xbf, 0x7b, 0xf7, 0x6e, 0xff, 0x33, 0x33, 0x3b, 0x80, 
	0x37, 0x1e, 0xad, 0xfb, 0x8f, 0xbc, 0x7b, 0xbf, 0x78, 0xf7, 0xe0, 0xfe, 0x66, 0x66, 0x77, 0x00, 
	0x37, 0x7e, 0xad, 0xfb, 0xf7, 0xbd, 0xf8, 0x7f, 0x7b, 0xf7, 0xee, 0xfc, 0xcc, 0xcc, 0xee, 0x00, 
	0x37, 0x7e, 0xcd, 0xfb, 0x77, 0xbd, 0xfb, 0xbf, 0x7b, 0xf7, 0x6e, 0xf9, 0x99, 0x99, 0xdc, 0x00, 
	0x3b, 0x06, 0xee, 0x1b, 0x8f, 0xbc, 0x1b, 0xbf, 0x78, 0x38, 0xee, 0xd3, 0x33, 0x33, 0xb8, 0x00, 
	0x1d, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x70, 0x00, 
	0x0e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xe0, 0x00, 
	0x07, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xc0, 0x00, 
	0x03, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x80, 0x00, 
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
};

const uint8_t clock_icon[ICON_BITMAP_SIZE] PROGMEM = {
	0x00, 0x60, 0x00, 0x03, 0xfc, 0x00, 0x0f, 0x9f, 0x00, 0x1e, 0x07, 0x80, 0x38, 0x01, 0xc0, 0x30, 
	0x60, 0xc0, 0x70, 0x60, 0xe0, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0xc7, 0xe0, 0x30, 0xc7, 0xe0, 
	0x30, 0x60, 0x10, 0x60, 0x60, 0x08, 0x60, 0x70, 0x04, 0xe0, 0x30, 0x00, 0xc0, 0x38, 0x01, 0xc0, 
	0x1e, 0x07, 0x80, 0x0f, 0x9f, 0x00, 0x03, 0xfc, 0x00, 0x00, 0x60, 0x00
};
const uint8_t shield_icon[ICON_BITMAP_SIZE] PROGMEM = {
	0x00, 0x60, 0x00, 0x31, 0xf8, 0xc0, 0x7f, 0x9f, 0xe0, 0x7e, 0x07, 0xe0, 0x60, 0x00, 0x60, 0x60, 
	0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 
	0x60, 0x60, 0x60, 0x60, 0x60, 0x00, 0x60, 0x70, 0x60, 0xe0, 0x30, 0x60, 0xc0, 0x38, 0x01, 0xc0, 
	0x1e, 0x07, 0x80, 0x0f, 0x9f, 0x00, 0x03, 0xfc, 0x00, 0x00, 0x60, 0x00
};

const uint8_t fingerprint_icon[ICON_BITMAP_SIZE] PROGMEM = {
  0x03, 0xe4, 0x00, 0x04, 0x02, 0x00, 0x09, 0x99, 0x00, 0x12, 0x04, 0x80,
  0x24, 0xf2, 0x40, 0x29, 0x09, 0x20, 0x4a, 0x64, 0xa0, 0x52, 0x92, 0x80,
  0x44, 0x88, 0x80, 0x45, 0x28, 0x20, 0x55, 0x4a, 0x20, 0x15, 0x4a, 0x80,
  0x15, 0x52, 0xa0, 0x55, 0x54, 0xa0, 0x45, 0x54, 0x80, 0x51, 0x54, 0x80,
  0x52, 0x54, 0x80, 0x0a, 0x15, 0x00, 0x01, 0x80, 0x00, 0x00, 0x60, 0x00
};

const uint8_t fail_icon[ICON_BITMAP_SIZE] PROGMEM = {
	0x01, 0xf8, 0x00, 0x06, 0x06, 0x00, 0x18, 0x01, 0x80, 0x20, 0x00, 0x40, 0x2f, 0x0f, 0x40, 0x46, 
	0x06, 0x20, 0x46, 0x06, 0x20, 0x86, 0x06, 0x10, 0x8c, 0x03, 0x10, 0x99, 0xf9, 0x90, 0xb2, 0x04, 
	0xd0, 0xb4, 0x02, 0xd0, 0xb4, 0x02, 0xd0, 0x70, 0x00, 0xe0, 0x70, 0x00, 0xe0, 0x30, 0x00, 0xc0, 
	0x30, 0x00, 0xc0, 0x38, 0x01, 0xc0, 0x36, 0x06, 0xc0, 0x31, 0xf8, 0xc0
};

#define INFO_ICON_WIDTH  20
#define INFO_ICON_HEIGHT 20
const uint8_t information_icon[60] PROGMEM = {
  0x01, 0xf8, 0x00, 0x07, 0xfe, 0x00, 0x1f, 0x0f, 0x80, 0x38, 0x01, 0xc0,
  0x30, 0x60, 0xc0, 0x60, 0x60, 0x60, 0x60, 0x00, 0x60, 0xe0, 0x00, 0x70,
  0xc0, 0x60, 0x30, 0xc0, 0x60, 0x30, 0xc0, 0x60, 0x30, 0xc0, 0x60, 0x30,
  0xe0, 0x60, 0x30, 0x60, 0x60, 0x60, 0x60, 0x60, 0xe0, 0x30, 0x60, 0xc0,
  0x38, 0x03, 0xc0, 0x1f, 0x0f, 0x80, 0x07, 0xfe, 0x00, 0x01, 0xf8, 0x00
};

const uint8_t success_icon[ICON_BITMAP_SIZE] PROGMEM = {
  0x91, 0xf8, 0x90, 0x46, 0x06, 0x20, 0x18, 0x01, 0x80, 0xa0, 0x00, 0x50,
  0x20, 0x00, 0x40, 0x4f, 0x0f, 0x20, 0x50, 0x90, 0xa0, 0x90, 0x90, 0x90,
  0x80, 0x00, 0x10, 0x80, 0x00, 0x10, 0x8f, 0xff, 0x10, 0x90, 0x00, 0x90,
  0x90, 0x00, 0x90, 0x48, 0xf1, 0x20, 0x49, 0x69, 0x20, 0x25, 0x0a, 0x40,
  0x23, 0xfc, 0x40, 0x18, 0x01, 0x80, 0x06, 0x06, 0x00, 0x01, 0xf8, 0x00
};


// ================= DEVICE STATUS ========================

bool oledOK = false;
bool rtcOK = false;
bool fingerOK = false;


// ================= SCREEN SYSTEM ========================

enum ScreenId : uint8_t {
  SCREEN_MAIN_A = 0,
  SCREEN_MAIN_B,
  SCREEN_CLOCK_A,
  SCREEN_CLOCK_B,
  SCREEN_ADMIN_A,
  SCREEN_ADMIN_B,
  SCREEN_INFORMATION_A,
  SCREEN_INFORMATION_B,
  SCREEN_LOGO
};

ScreenId currentScreen = SCREEN_LOGO;

// Main menu order requested by user.
const ScreenId menuScreens[] = {
  SCREEN_MAIN_A,
  SCREEN_CLOCK_A,
  SCREEN_ADMIN_A,
  SCREEN_INFORMATION_A,
  SCREEN_LOGO
};

const uint8_t MENU_COUNT = sizeof(menuScreens) / sizeof(menuScreens[0]);
int8_t menuIndex = 0;

bool screenDirty = true;

// --- PROTOTYPE FUNGSI UNTUK MENCEGAH ERROR KOMPILASI ---
void drawScreen(GFXcanvas1 &c, ScreenId screen);
void slideAnimation(ScreenId from, ScreenId to, bool reverse);
int8_t findMenuIndex(ScreenId screen);
// -------------------------------------------------------

// Boot logo is also available as a menu item.
bool bootSplashActive = true;
unsigned long bootSplashStarted = 0;
const unsigned long BOOT_SPLASH_DURATION = 1200;

// ================= BUTTONS ==============================

bool lastUp = HIGH;
bool lastDown = HIGH;
bool lastOK = HIGH;
bool lastBack = HIGH;

unsigned long lastDebounce = 0;
const unsigned long DEBOUNCE_DELAY = 150;

// ================= BUZZER ================================

bool buzzerActive = false;
bool buzzerState = false;
int beepRemaining = 0;
unsigned long buzzerTimer = 0;

const unsigned long BEEP_ON_TIME = 100;
const unsigned long BEEP_OFF_TIME = 100;

void startBeep(bool success) {
  if (buzzerActive) return;

  beepRemaining = success ? 1 : 2;
  buzzerActive = true;
  buzzerState = true;

  digitalWrite(BUZZER_PIN, BUZZER_ON);
  buzzerTimer = millis();
}

void updateBuzzer() {
  if (!buzzerActive) return;

  unsigned long now = millis();
  unsigned long interval = buzzerState ? BEEP_ON_TIME : BEEP_OFF_TIME;
  if (now - buzzerTimer < interval) return;

  buzzerTimer = now;

  if (buzzerState) {
    digitalWrite(BUZZER_PIN, BUZZER_OFF);
    buzzerState = false;
    beepRemaining--;

    if (beepRemaining <= 0) {
      buzzerActive = false;
    }
  } else {
    digitalWrite(BUZZER_PIN, BUZZER_ON);
    buzzerState = true;
  }
}

// ================= AUTHENTICATION / SESSION ==============

bool waitingFingerRemoval = false;
unsigned long lastFingerprintScan = 0;
const unsigned long FINGERPRINT_INTERVAL = 120;

uint16_t matchedID = 0;
uint16_t confidence = 0;

String activeOperatorName = "";
bool sessionActive = false;
bool adminModeActive = false;

bool relayActive = false;
bool ignitionOn = false;
bool ignitionRawLast = false;
unsigned long ignitionRawChangedAt = 0;
unsigned long lastActivityMs = 0;

// ================= ADMIN MODE V1.7 ======================
// Ganti kedua password sebelum firmware digunakan.
// AP password minimal 8 karakter; admin password digunakan HTTP Basic Auth.
static const String ADMIN_AP_SSID = String(DEVICE_ID) + " SSID";
static const char* ADMIN_AP_PASSWORD = "atomicadmin";
static const char* ADMIN_WEB_USER = "admin";
static const char* ADMIN_WEB_PASSWORD = "atomicadmin";

static const uint16_t MAX_FINGERPRINT_ID = 127;
static const uint16_t FIRST_NEW_OPERATOR_ID = 1;
static const unsigned long ADMIN_IDLE_TIMEOUT = 10UL * 60UL * 1000UL;
static const unsigned long ENROLL_TIMEOUT = 45000UL;
static const unsigned long ENROLL_POLL_INTERVAL = 120UL;

WebServer adminServer(80);
Preferences operatorPrefs;
bool preferencesOK = false;
bool adminServerStarted = false;
bool adminRoutesRegistered = false;
unsigned long adminLastActivity = 0;

String operatorKey(uint16_t id) {
  char key[8];
  snprintf(key, sizeof(key), "op%03u", (unsigned)id);
  return String(key);
}

String jsonEscape(const String &input) {
  String out;
  out.reserve(input.length() + 8);
  for (size_t i = 0; i < input.length(); i++) {
    char c = input[i];
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if (c == '\n') out += "\\n";
    else if (c == '\r') out += "\\r";
    else if (c == '\t') out += "\\t";
    else if ((uint8_t)c >= 0x20) out += c;
  }
  return out;
}

String getOperatorName(uint16_t id) {
  if (preferencesOK) {
    String saved = operatorPrefs.getString(operatorKey(id).c_str(), "");
    if (saved.length()) return saved;
  }
  char fallback[24];
  snprintf(fallback, sizeof(fallback), "OPERATOR %02u", (unsigned)id);
  return String(fallback);
}

void clearLegacyPlaceholderNames() {
  if (!preferencesOK) return;
  const char* keys[] = {"op001", "op002", "op003"};
  const char* placeholders[] = {"OPERATOR 01", "OPERATOR 02", "OPERATOR 03"};
  for (uint8_t i = 0; i < 3; i++) {
    String saved = operatorPrefs.getString(keys[i], "");
    if (saved == placeholders[i]) operatorPrefs.remove(keys[i]);
  }
}

bool requireAdminAuth(bool countActivity = true) {
  if (!adminModeActive) {
    adminServer.send(403, "application/json", "{\"ok\":false,\"error\":\"Admin mode is inactive\"}");
    return false;
  }
  if (!adminServer.authenticate(ADMIN_WEB_USER, ADMIN_WEB_PASSWORD)) {
    adminServer.requestAuthentication(BASIC_AUTH, "A.T.O.M. ADMIN", "Authentication required");
    return false;
  }
  if (countActivity) adminLastActivity = millis();
  return true;
}

// ---------- Wi-Fi STA configuration and reconnect ----------
Preferences wifiPrefs;
bool wifiPreferencesOK = false;
bool wifiHasCredentials = false;
bool wifiConnecting = false;
String wifiConfiguredSsid = "";
String wifiConfiguredPassword = "";
unsigned long wifiAttemptStartedAt = 0;
unsigned long wifiLastAttemptAt = 0;
static const unsigned long WIFI_CONNECT_TIMEOUT = 20000UL;
static const unsigned long WIFI_RETRY_INTERVAL = 30000UL;

void beginWifiConnection() {
  if (!wifiHasCredentials || !wifiConfiguredSsid.length()) return;
  if (WiFi.status() == WL_CONNECTED) {
    wifiConnecting = false;
    return;
  }

  // Clear any previous/incomplete STA attempt before applying credentials again.
  // ESP32 may reject WiFi.begin() with "sta is connecting, cannot set config"
  // when a retry is issued while the previous association attempt is still active.
  Serial.println("[WIFI] Stopping previous STA attempt before reconnect");
  WiFi.disconnect(false, false);
  delay(150);

  WiFi.setAutoReconnect(true);
  wifi_mode_t targetMode = adminModeActive ? WIFI_AP_STA : WIFI_STA;
  if (WiFi.getMode() != targetMode) WiFi.mode(targetMode);
  WiFi.begin(wifiConfiguredSsid.c_str(), wifiConfiguredPassword.c_str());
  wifiConnecting = true;
  wifiAttemptStartedAt = millis();
  wifiLastAttemptAt = wifiAttemptStartedAt;
  Serial.print("[WIFI] Connecting to router SSID: ");
  Serial.println(wifiConfiguredSsid);
}

void updateWifiConnection() {
  if (!wifiHasCredentials) return;
  if (WiFi.status() == WL_CONNECTED) {
    if (wifiConnecting) Serial.println("[WIFI] Connected to router");
    wifiConnecting = false;
    return;
  }
  unsigned long now = millis();
  if (wifiConnecting && now - wifiAttemptStartedAt < WIFI_CONNECT_TIMEOUT) return;
  if (wifiConnecting) {
    wifiConnecting = false;
    Serial.println("[WIFI] Connection timeout; stopping incomplete STA attempt");
    WiFi.disconnect(false, false);
  }
  if (now - wifiLastAttemptAt >= WIFI_RETRY_INTERVAL) beginWifiConnection();
}

String wifiStatusText() {
  if (!wifiHasCredentials) return "not_configured";
  if (WiFi.status() == WL_CONNECTED) return "connected";
  if (wifiConnecting) return "connecting";
  return "disconnected";
}

bool isClockDateValid(const struct tm &value) {
  return value.tm_year + 1900 >= 2024 &&
         value.tm_mon >= 0 && value.tm_mon <= 11 &&
         value.tm_mday >= 1 && value.tm_mday <= 31 &&
         value.tm_hour >= 0 && value.tm_hour <= 23 &&
         value.tm_min >= 0 && value.tm_min <= 59 &&
         value.tm_sec >= 0 && value.tm_sec <= 60;
}

void requestNtpSync() {
  if (!clockAutoSync || !rtcOK) return;
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("[CLOCK] NTP requested; waiting for Wi-Fi");
    return;
  }
  configTzTime("WIB-7", "pool.ntp.org", "time.google.com");
  ntpConfigured = true;
  ntpSyncPending = true;
  ntpSyncStartedAt = millis();
  ntpLastAttemptAt = ntpSyncStartedAt;
  Serial.println("[CLOCK] NTP synchronization requested (Asia/Jakarta)");
}

void updateClockSync() {
  if (!clockAutoSync || !rtcOK || WiFi.status() != WL_CONNECTED) return;
  unsigned long now = millis();

  if (!ntpConfigured) requestNtpSync();

  if (ntpSyncPending) {
    struct tm timeInfo;
    if (getLocalTime(&timeInfo, 10) && isClockDateValid(timeInfo)) {
      rtc.adjust(DateTime(timeInfo.tm_year + 1900, timeInfo.tm_mon + 1,
        timeInfo.tm_mday, timeInfo.tm_hour, timeInfo.tm_min, timeInfo.tm_sec));
      ntpSyncPending = false;
      ntpLastSuccessAt = now;
      Serial.printf("[CLOCK] RTC synchronized from NTP: %04d-%02d-%02d %02d:%02d:%02d WIB\n",
        timeInfo.tm_year + 1900, timeInfo.tm_mon + 1, timeInfo.tm_mday,
        timeInfo.tm_hour, timeInfo.tm_min, timeInfo.tm_sec);
      return;
    }
    if (now - ntpSyncStartedAt >= NTP_SYNC_TIMEOUT) {
      ntpSyncPending = false;
      ntpLastAttemptAt = now;
      Serial.println("[CLOCK] NTP timeout; RTC retained, retry scheduled");
    }
    return;
  }

  if (ntpLastSuccessAt && now - ntpLastSuccessAt >= NTP_RESYNC_INTERVAL) {
    requestNtpSync();
  } else if (!ntpLastSuccessAt && now - ntpLastAttemptAt >= NTP_RETRY_INTERVAL) {
    requestNtpSync();
  }
}

String clockDateTimeText() {
  if (!rtcOK) return "RTC_UNAVAILABLE";
  DateTime now = rtc.now();
  char value[24];
  snprintf(value, sizeof(value), "%04u-%02u-%02uT%02u:%02u",
    (unsigned)now.year(), (unsigned)now.month(), (unsigned)now.day(),
    (unsigned)now.hour(), (unsigned)now.minute());
  return String(value);
}

// ---------- HYBRID MQTT V1.9.5 (ESP-MQTT / ESP-IDF 5.5) ----------
Preferences mqttPrefs;
bool mqttPreferencesOK = false;
bool mqttHasCredentials = false;
String mqttBrokerHost = "192.168.0.128";
uint16_t mqttBrokerPort = 1883;
String mqttTlsBrokerHost = "188.166.240.184";
uint16_t mqttTlsBrokerPort = 8883;
String mqttUsername = "atomic_device_001";
String mqttPassword = "";

static const char* MQTT_WSS_URI = "wss://mqtt.endyarfian.web.id:443/mqtt";
static const char MQTT_TLS_CA[] = R"ATOMCA(
-----BEGIN CERTIFICATE-----
MIIF2TCCA8GgAwIBAgIUCBkVyRKpOxL/Xpdq1JEnuNN9X18wDQYJKoZIhvcNAQEL
BQAwdDELMAkGA1UEBhMCSUQxIzAhBgNVBAoMGlBUIE51c2EgSGFsbWFoZXJhIE1p
bmVyYWxzMSQwIgYDVQQLDBtGbGVldCBNYW5hZ2VtZW50IFN5c3RlbSBEZXYxGjAY
BgNVBAMMEUZsZWV0IE1RVFQgRGV2IENBMB4XDTI2MTIwOTA0MzY0OFoXDTI5MDMx
MzA0MzY0OFowdDELMAkGA1UEBhMCSUQxIzAhBgNVBAoMGlBUIE51c2EgSGFsbWFo
ZXJhIE1pbmVyYWxzMSQwIgYDVQQLDBtGbGVldCBNYW5hZ2VtZW50IFN5c3RlbSBE
ZXYxGjAYBgNVBAMMEUZsZWV0IE1RVFQgRGV2IENBMIICIjANBgkqhkiG9w0BAQEF
AAOCAg8AMIICCgKCAgEApGqAqqkWcTMz95pfjIAN8QNmwQ/ywC2lF1/AC8laOqhS
9J/USv7WR93J3Q26KwRcVgwTscSWDf0GUFvkqOfW1pqqsszOk/W7CydlKsS3sS1j
a//Vqpu8PdhNvoQwwmQ8EVt46zDq0kOEGjsf5Rlaa3fzn++8NRZvvbJoszVVs2yx
w1wmFEN9RhF3Zdyd7OtFWEKt5lWLrTZeUoCosYqYomua2yLRUE3XmEzJ334Ypmww
jMMLZOA9objKk9JN2sUvSKTyI94rX4Vvl3IoxOVZWoETD+Cm3hiHDMhEssoj+vyc
bSlj8RlF3caNWB+xSHaLsH/Mz8UfR/qIj8p3qqNGdYAZJ6owhXc0lf6Ss4VfLPEe
h7vVq6ue85NIdQSGOLdMS09uHlYTHcffOAEmDwvcgf9Rb49uwBdcLkifTuoWPId3
fqarv/eqZStppsa4WksLj4kjtv7Sbb8OAzObG0CkYJU5LDBq1wsY8tdEzQVYoiLc
xY+jHRfzO8R0sK8IN2xUTjKpos9q5vgcBkbmxjZGTXi6SGyPnj0sB7DabQ0Octes
/xop9OqJNKBVScKMjtZR05rFkmy23uhG+OMMl0efaNPUG2F7H/6znVeOIc38FaOQ
CQze/OY/+8+4ktg049aPA58xVoTSKiEn2TIYnEPV/N1MBigN8KHuemhEhBYBECcC
AwEAAaNjMGEwHQYDVR0OBBYEFPfQ8m0xmeW4T4EijEil2weEvXk4MB8GA1UdIwQY
MBaAFPfQ8m0xmeW4T4EijEil2weEvXk4MA8GA1UdEwEB/wQFMAMBAf8wDgYDVR0P
AQH/BAQDAgGGMA0GCSqGSIb3DQEBCwUAA4ICAQAG4macgUe/WlZBieGCb5Gc09zi
A5ONt6oma5wwEOV+atF6tZJIlgN789OC0BnxMVvLlL3p7suQMWy9/QgFTwokplJr
ykd+30ve4GBAjJ0OP0BBEswUhr16Kb4aYFPl5r3lDyOZUIB6rcmFR7uRhleJHFXf
KrvI6A26eMHZZ22e1qaoqoqZuo+zPGTmhounLnwVRmd6y46kMmsVGjRHne36/HgK
IsFia5etLoQ+sBqA0ofl/cdbsP4unPwwd/2w8MkwGgfBHSaQBeBSVjZvWofxJZUh
NR/puPgkU7Dpp9Wf8CwXR7ss6RHcvnnsH/ljb8kWqha50D8fgwCX4L9QSVRuC+9i
td4iq+l5rohAIaz8OtHDe0L02P+g3ciQ9ZQI/jFrY3GC/a2Re4M6UCtrrFoIJ3N8
UbwN7+xauadW7uMSeo7Q3jv7lX7mUB2nZw/7qZu1zdGiFp8Fo7fscp+X/Veyi0Vu
ijbPjcgtwZvFRPvbIR4xoJsMhKJZWk/LTzJGlGta2y8aYkP8ZiKqOThSobnr8CBV
sQvqWiTPE2Nt6L7oO/PziUzR8rIe541EGKCIO9fsiSQ9Q/MZBlhLg7FLBWCS//zM
UPJCSjxrf/9ePSpTVGfwmMXQZ1ap3dAkgiEv0yPT2kArDHx7EDi23smHsNTOmpPw
34SSPDIhYl8o4WR1Hg==
-----END CERTIFICATE-----
)ATOMCA";
String mqttTlsUri() { return String("mqtts://") + mqttTlsBrokerHost + ":" + String(mqttTlsBrokerPort); }
static const unsigned long MQTT_RECONNECT_INTERVAL = 10000UL;
static const unsigned long MQTT_HEARTBEAT_INTERVAL = 30000UL;
static const unsigned long MQTT_LAN_CONNECT_TIMEOUT = 8000UL;
static const unsigned long MQTT_WSS_CONNECT_TIMEOUT = 15000UL;
static const unsigned long MQTT_LAN_PROBE_INTERVAL = 60000UL;
static const uint16_t MQTT_LAN_PROBE_TIMEOUT = 250;

enum MqttTransport : uint8_t { MQTT_TRANSPORT_NONE = 0, MQTT_TRANSPORT_LAN_TCP, MQTT_TRANSPORT_INTERNET_TLS, MQTT_TRANSPORT_INTERNET_WSS };
esp_mqtt_client_handle_t mqttEspClient = nullptr;
volatile bool mqttConnected = false;
MqttTransport mqttCurrentTransport = MQTT_TRANSPORT_NONE;
String mqttClientUri = "";
unsigned long mqttLastConnectAttempt = 0;
unsigned long mqttAttemptStartedAt = 0;
unsigned long mqttLastLanProbeAt = 0;
unsigned long mqttLastHeartbeat = 0;

const char* mqttTransportText(uint8_t transport) {
  switch (transport) {
    case MQTT_TRANSPORT_LAN_TCP: return "lan_tcp";
    case MQTT_TRANSPORT_INTERNET_TLS: return "internet_mqtt_tls";
    case MQTT_TRANSPORT_INTERNET_WSS: return "internet_wss";
    default: return "none";
  }
}

void stopMqttClient() {
  mqttConnected = false;
  if (mqttEspClient != nullptr) {
    esp_mqtt_client_stop(mqttEspClient);
    esp_mqtt_client_destroy(mqttEspClient);
    mqttEspClient = nullptr;
  }
  mqttCurrentTransport = MQTT_TRANSPORT_NONE;
  mqttClientUri = "";
}

static void mqttEventHandler(void* handlerArgs, esp_event_base_t base, int32_t eventId, void* eventData) {
  (void)handlerArgs; (void)base; (void)eventData;
  if (eventId == MQTT_EVENT_CONNECTED) {
    mqttConnected = true;
    mqttLastHeartbeat = 0;
    Serial.printf("[MQTT] Connected via %s\n", mqttTransportText(mqttCurrentTransport));
  } else if (eventId == MQTT_EVENT_DISCONNECTED) {
    mqttConnected = false;
    Serial.printf("[MQTT] Disconnected from %s\n", mqttTransportText(mqttCurrentTransport));
  } else if (eventId == MQTT_EVENT_ERROR) {
    mqttConnected = false;
    Serial.printf("[MQTT] Transport error on %s\n", mqttTransportText(mqttCurrentTransport));
  }
}

bool startMqttTransport(uint8_t transport) {
  stopMqttClient();
  if (WiFi.status() != WL_CONNECTED || !mqttHasCredentials) return false;

  mqttCurrentTransport = static_cast<MqttTransport>(transport);
  if (transport == MQTT_TRANSPORT_LAN_TCP) {
    mqttClientUri = "mqtt://" + mqttBrokerHost + ":" + String(mqttBrokerPort);
  } else if (transport == MQTT_TRANSPORT_INTERNET_TLS) {
    mqttClientUri = mqttTlsUri();
  } else {
    mqttClientUri = String(MQTT_WSS_URI);
  }

  esp_mqtt_client_config_t config = {};
  config.broker.address.uri = mqttClientUri.c_str();
  if (transport == MQTT_TRANSPORT_INTERNET_TLS) {
    // Trust only the supplied Fleet MQTT Dev CA; server identity verification stays enabled.
    config.broker.verification.certificate = MQTT_TLS_CA;
  } else if (transport == MQTT_TRANSPORT_INTERNET_WSS) {
    config.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
  }
  config.credentials.client_id = DEVICE_ID;
  config.credentials.username = mqttUsername.c_str();
  config.credentials.authentication.password = mqttPassword.c_str();
  config.session.keepalive = 30;
  config.network.timeout_ms = 5000;
  config.network.reconnect_timeout_ms = MQTT_RECONNECT_INTERVAL;
  config.network.disable_auto_reconnect = true;
  config.buffer.size = 512;

  mqttEspClient = esp_mqtt_client_init(&config);
  if (mqttEspClient == nullptr) {
    Serial.println("[MQTT] ESP-MQTT initialization failed");
    mqttCurrentTransport = MQTT_TRANSPORT_NONE; mqttClientUri = "";
    return false;
  }
  esp_err_t eventResult = esp_mqtt_client_register_event(mqttEspClient, (esp_mqtt_event_id_t)ESP_EVENT_ANY_ID, mqttEventHandler, nullptr);
  if (eventResult != ESP_OK) {
    Serial.printf("[MQTT] Event registration failed: %d\n", (int)eventResult);
    esp_mqtt_client_destroy(mqttEspClient); mqttEspClient = nullptr;
    mqttCurrentTransport = MQTT_TRANSPORT_NONE; mqttClientUri = "";
    return false;
  }
  esp_err_t startResult = esp_mqtt_client_start(mqttEspClient);
  if (startResult != ESP_OK) {
    Serial.printf("[MQTT] Client start failed: %d\n", (int)startResult);
    esp_mqtt_client_destroy(mqttEspClient); mqttEspClient = nullptr;
    mqttCurrentTransport = MQTT_TRANSPORT_NONE; mqttClientUri = "";
    return false;
  }
  mqttAttemptStartedAt = millis();
  mqttLastConnectAttempt = mqttAttemptStartedAt;
  Serial.printf("[MQTT] Starting %s via %s\n", mqttTransportText(transport), mqttClientUri.c_str());
  return true;
}

volatile bool mqttLanProbeRunning = false;
volatile bool mqttLanProbeCompleted = false;
volatile bool mqttLanProbeReachable = false;

static void mqttLanProbeTask(void* parameter) {
  (void)parameter;
  WiFiClient probeClient;
  probeClient.setTimeout(MQTT_LAN_PROBE_TIMEOUT);
  bool reachable = WiFi.status() == WL_CONNECTED &&
    probeClient.connect(mqttBrokerHost.c_str(), mqttBrokerPort, MQTT_LAN_PROBE_TIMEOUT);
  probeClient.stop();
  mqttLanProbeReachable = reachable;
  mqttLanProbeCompleted = true;
  mqttLanProbeRunning = false;
  vTaskDelete(nullptr);
}

void requestLanMqttProbe() {
  if (mqttLanProbeRunning || mqttLanProbeCompleted) return;
  mqttLanProbeRunning = true;
  BaseType_t taskResult = xTaskCreate(
    mqttLanProbeTask, "mqttLanProbe", 4096, nullptr, 1, nullptr
  );
  if (taskResult != pdPASS) {
    mqttLanProbeRunning = false;
    mqttLanProbeReachable = false;
    mqttLanProbeCompleted = true;
    Serial.println("[MQTT] Could not create LAN probe task");
  }
}

String activeSessionId = "";
String activeSessionStartedAt = "";
unsigned long activeSessionStartedMs = 0;

void setRelay(bool enabled) {
  relayActive = enabled;
  digitalWrite(RELAY_PIN, enabled ? HIGH : LOW);
  Serial.printf("[RELAY] %s\n", enabled ? "ON" : "OFF");
}

void publishIgnitionState(bool on) {
  String payload = "{\"event_id\":\"" + String(DEVICE_ID) + "-IGN-" + String(millis()) +
    "\",\"event_type\":\"" + String(on ? "IGNITION_ON" : "IGNITION_OFF") +
    "\",\"device_id\":\"" + String(DEVICE_ID) +
    "\",\"ignition_state\":\"" + String(on ? "ON" : "OFF") +
    "\",\"relay_state\":\"" + String(relayActive ? "ON" : "OFF") +
    "\",\"occurred_at\":\"" + atomTimestamp() + "\"}";
  if (!mqttPublishJson("events", payload)) Serial.println("[MQTT] Ignition event not published");
}

void updateIgnition() {
  bool rawOn = (digitalRead(IGNITION_SENSE_PIN) == LOW);
  unsigned long now = millis();
  if (rawOn != ignitionRawLast) {
    ignitionRawLast = rawOn;
    ignitionRawChangedAt = now;
  }
  if (rawOn == ignitionOn || now - ignitionRawChangedAt < IGNITION_DEBOUNCE_MS) return;

  ignitionOn = rawOn;
  lastActivityMs = now;
  Serial.printf("[IGNITION] %s\n", ignitionOn ? "ON" : "OFF");
  if (!ignitionOn && sessionActive) {
    Serial.println("[SESSION] Ignition OFF; closing active session");
    setRelay(false);
    endOperatorSession();
    sessionActive = false;
    activeOperatorName = "";
    currentScreen = SCREEN_MAIN_A;
    menuIndex = 0;
    screenDirty = true;
  }
  publishIgnitionState(ignitionOn);
}

void updateAutoSleep() {
  if (sessionActive || ignitionOn || adminModeActive) return;
  if (millis() - lastActivityMs < AUTO_SLEEP_TIMEOUT) return;

  Serial.println("[POWER] One hour without activity; entering deep sleep");
  setRelay(false);
  stopMqttClient();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  delay(100);
  esp_sleep_enable_ext1_wakeup(1ULL << BTN_OK, ESP_EXT1_WAKEUP_ANY_LOW);
  Serial.println("[POWER] Press OK to wake the device");
  Serial.flush();
  esp_deep_sleep_start();
}

String atomTimestamp() {
  if (!rtcOK) return "RTC_UNAVAILABLE";
  DateTime now = rtc.now();
  char value[24];
  snprintf(value, sizeof(value), "%04u-%02u-%02uT%02u:%02u:%02u",
    (unsigned)now.year(), (unsigned)now.month(), (unsigned)now.day(),
    (unsigned)now.hour(), (unsigned)now.minute(), (unsigned)now.second());
  return String(value);
}
String mqttTopic(const char* suffix) { return String("atomic/devices/") + DEVICE_ID + "/" + suffix; }
bool mqttPublishJson(const char* suffix, const String &payload) {
  if (!mqttConnected || mqttEspClient == nullptr) return false;
  String topic = mqttTopic(suffix);
  int messageId = esp_mqtt_client_publish(mqttEspClient, topic.c_str(), payload.c_str(), 0, 0, 0);
  return messageId >= 0;
}

// Publish operator metadata independently from access/session events.
// The subscriber listens on atomic/devices/<device_id>/operators.
bool publishOperatorUpsert(uint16_t operatorId, const String &operatorName) {
  String payload = "{\"event_id\":\"" + String(DEVICE_ID) + "-OP-" + String(operatorId) +
    "-" + String(millis()) +
    "\",\"event_type\":\"OPERATOR_UPSERT\",\"device_id\":\"" + String(DEVICE_ID) +
    "\",\"operator_id\":" + String(operatorId) +
    ",\"operator_name\":\"" + jsonEscape(operatorName) +
    "\",\"fingerprint_slot\":" + String(operatorId) +
    ",\"occurred_at\":\"" + atomTimestamp() + "\"}";
  bool published = mqttPublishJson("operators", payload);
  if (!published) Serial.printf("[MQTT][OPERATORS] UPSERT not published for ID %u (MQTT disconnected or publish failed)\n", (unsigned)operatorId);
  else Serial.printf("[MQTT][OPERATORS] UPSERT published for ID %u\n", (unsigned)operatorId);
  return published;
}

bool publishOperatorDeleted(uint16_t operatorId) {
  String payload = "{\"event_id\":\"" + String(DEVICE_ID) + "-OPDEL-" + String(operatorId) +
    "-" + String(millis()) +
    "\",\"event_type\":\"OPERATOR_DELETED\",\"device_id\":\"" + String(DEVICE_ID) +
    "\",\"operator_id\":" + String(operatorId) +
    ",\"fingerprint_slot\":" + String(operatorId) +
    ",\"occurred_at\":\"" + atomTimestamp() + "\"}";
  bool published = mqttPublishJson("operators", payload);
  if (!published) Serial.printf("[MQTT][OPERATORS] DELETE not published for ID %u (MQTT disconnected or publish failed)\n", (unsigned)operatorId);
  else Serial.printf("[MQTT][OPERATORS] DELETE published for ID %u\n", (unsigned)operatorId);
  return published;
}
void publishAccessEvent(bool granted) {
  String payload = "{\"event_id\":\"" + String(DEVICE_ID) + "-" + String(millis()) +
    "\",\"event_type\":\"" + String(granted ? "ACCESS_GRANTED" : "ACCESS_DENIED") +
    "\",\"device_id\":\"" + String(DEVICE_ID) +
    "\",\"operator_id\":" + String(granted ? matchedID : 0) +
    ",\"operator_name\":\"" + jsonEscape(granted ? activeOperatorName : String("")) +
    "\",\"fingerprint_slot\":" + String(granted ? matchedID : 0) +
    ",\"occurred_at\":\"" + atomTimestamp() + "\"}";
  if (!mqttPublishJson("events", payload)) Serial.println("[MQTT] Access event not published");
}
void beginOperatorSession() {
  activeSessionId = String(DEVICE_ID) + "-" + String(millis());
  activeSessionStartedAt = atomTimestamp();
  activeSessionStartedMs = millis();
  String payload = "{\"session_id\":\"" + activeSessionId +
    "\",\"event_type\":\"SESSION_STARTED\",\"device_id\":\"" + String(DEVICE_ID) +
    "\",\"operator_id\":" + String(matchedID) +
    ",\"operator_name\":\"" + jsonEscape(activeOperatorName) +
    "\",\"started_at\":\"" + activeSessionStartedAt + "\"}";
  if (!mqttPublishJson("sessions", payload)) Serial.println("[MQTT] Session start not published");
}
void endOperatorSession() {
  if (!activeSessionId.length()) return;
  unsigned long durationSeconds = (millis() - activeSessionStartedMs) / 1000UL;
  String payload = "{\"session_id\":\"" + activeSessionId +
    "\",\"event_type\":\"SESSION_ENDED\",\"device_id\":\"" + String(DEVICE_ID) +
    "\",\"operator_id\":" + String(matchedID) +
    ",\"operator_name\":\"" + jsonEscape(activeOperatorName) +
    "\",\"started_at\":\"" + activeSessionStartedAt +
    "\",\"ended_at\":\"" + atomTimestamp() +
    "\",\"duration_seconds\":" + String(durationSeconds) + "}";
  if (!mqttPublishJson("sessions", payload)) Serial.println("[MQTT] Session end not published");
  activeSessionId = ""; activeSessionStartedAt = ""; activeSessionStartedMs = 0;
}
void updateMqtt() {
  if (WiFi.status() != WL_CONNECTED || !mqttHasCredentials) {
    if (mqttEspClient != nullptr) stopMqttClient();
    mqttLastConnectAttempt = 0;
    return;
  }

  unsigned long now = millis();
  if (mqttEspClient == nullptr) {
    if (now - mqttLastConnectAttempt < MQTT_RECONNECT_INTERVAL) return;
    mqttLastConnectAttempt = now;
    startMqttTransport(MQTT_TRANSPORT_LAN_TCP);
    return;
  }

  if (mqttConnected) {
    if (now - mqttLastHeartbeat >= MQTT_HEARTBEAT_INTERVAL) {
      mqttLastHeartbeat = now;
      if (fingerOK) finger.getTemplateCount();
      String payload = "{\"device_id\":\"" + String(DEVICE_ID) +
        "\",\"firmware_version\":\"" + String(FIRMWARE_VERSION) +
        "\",\"status\":\"online\",\"ip\":\"" + WiFi.localIP().toString() +
        "\",\"rssi\":" + String(WiFi.RSSI()) +
        ",\"templates\":" + String(fingerOK ? finger.templateCount : 0) +
        ",\"ignition_state\":\"" + String(ignitionOn ? "ON" : "OFF") + "\"" +
        ",\"relay_state\":\"" + String(relayActive ? "ON" : "OFF") + "\"" +
        ",\"session_active\":" + String(sessionActive ? "true" : "false") +
        ",\"occurred_at\":\"" + atomTimestamp() + "\"}";
      mqttPublishJson("heartbeat", payload);
    }
    if (mqttCurrentTransport != MQTT_TRANSPORT_LAN_TCP) {
      if (!mqttLanProbeRunning && !mqttLanProbeCompleted &&
          now - mqttLastLanProbeAt >= MQTT_LAN_PROBE_INTERVAL) {
        mqttLastLanProbeAt = now;
        requestLanMqttProbe();
      }
      if (mqttLanProbeCompleted) {
        bool lanReachable = mqttLanProbeReachable;
        mqttLanProbeCompleted = false;
        if (lanReachable) {
          Serial.printf("[MQTT] LAN restored; switching %s -> LAN TCP\n", mqttTransportText(mqttCurrentTransport));
          startMqttTransport(MQTT_TRANSPORT_LAN_TCP);
        }
      }
    }
    return;
  }

  unsigned long timeout = mqttCurrentTransport == MQTT_TRANSPORT_LAN_TCP
    ? MQTT_LAN_CONNECT_TIMEOUT : MQTT_WSS_CONNECT_TIMEOUT;
  if (now - mqttAttemptStartedAt < timeout) return;

  if (mqttCurrentTransport == MQTT_TRANSPORT_LAN_TCP) {
    Serial.println("[MQTT] LAN TCP timeout; falling back to Internet MQTT TLS");
    startMqttTransport(MQTT_TRANSPORT_INTERNET_TLS);
    return;
  }
  if (mqttCurrentTransport == MQTT_TRANSPORT_INTERNET_TLS) {
    Serial.println("[MQTT] Internet MQTT TLS timeout; falling back to WSS");
    startMqttTransport(MQTT_TRANSPORT_INTERNET_WSS);
    return;
  }

  if (!mqttLanProbeRunning && !mqttLanProbeCompleted &&
      now - mqttLastLanProbeAt >= MQTT_RECONNECT_INTERVAL) {
    mqttLastLanProbeAt = now;
    requestLanMqttProbe();
    return;
  }
  if (mqttLanProbeCompleted) {
    bool lanReachable = mqttLanProbeReachable;
    mqttLanProbeCompleted = false;
    if (lanReachable) {
      startMqttTransport(MQTT_TRANSPORT_LAN_TCP);
    } else {
      startMqttTransport(MQTT_TRANSPORT_INTERNET_TLS);
    }
  }
}

// ---------- Fingerprint enrollment state machine ----------
enum EnrollState : uint8_t {
  ENROLL_IDLE = 0,
  ENROLL_WAIT_FIRST,
  ENROLL_WAIT_REMOVE,
  ENROLL_WAIT_SECOND,
  ENROLL_DONE,
  ENROLL_FAILED
};

EnrollState enrollState = ENROLL_IDLE;
uint16_t enrollTargetId = 0;
String enrollTargetName = "";
String enrollMessage = "Idle";
unsigned long enrollStartedAt = 0;
unsigned long enrollLastPoll = 0;

// ---------- Admin RGB indicator (non-blocking) ----------
enum AdminLedState : uint8_t { ADMIN_LED_IDLE = 0, ADMIN_LED_ENROLLMENT, ADMIN_LED_SUCCESS, ADMIN_LED_FAILURE };
AdminLedState adminLedState = ADMIN_LED_IDLE;
unsigned long adminLedChangedAt = 0;
unsigned long adminLedBreathAt = 0;
bool adminLedOn = true;
uint8_t adminLedLevel = 18;
int8_t adminLedDirection = 1;

void updateAdminRgbIndicator() {
  unsigned long now = millis();

  bool enrollmentInProgress =
    enrollState == ENROLL_WAIT_FIRST ||
    enrollState == ENROLL_WAIT_REMOVE ||
    enrollState == ENROLL_WAIT_SECOND;

  if (enrollmentInProgress) {
    if (adminLedState != ADMIN_LED_ENROLLMENT) {
      adminLedState = ADMIN_LED_ENROLLMENT;
      adminLedChangedAt = now;
      adminLedOn = true;
    }
    if (now - adminLedChangedAt >= 300) {
      adminLedChangedAt = now;
      adminLedOn = !adminLedOn;
    }
    setRGB(adminLedOn ? 255 : 0, adminLedOn ? 80 : 0, 0);
    return;
  }

  if (enrollState == ENROLL_DONE || enrollState == ENROLL_FAILED) {
    AdminLedState target = (enrollState == ENROLL_DONE) ? ADMIN_LED_SUCCESS : ADMIN_LED_FAILURE;
    if (adminLedState != target) {
      adminLedState = target;
      adminLedChangedAt = now;
      adminLedOn = true;
    }
    if (now - adminLedChangedAt >= 300) {
      adminLedChangedAt = now;
      adminLedOn = !adminLedOn;
    }
    if (target == ADMIN_LED_SUCCESS) setRGB(0, adminLedOn ? 255 : 0, 0);
    else setRGB(adminLedOn ? 255 : 0, 0, 0);
    return;
  }

  adminLedState = ADMIN_LED_IDLE;
  if (now - adminLedBreathAt >= 12) {
    adminLedBreathAt = now;
    adminLedLevel = (uint8_t)((int)adminLedLevel + adminLedDirection * 3);
    if (adminLedLevel >= 210) { adminLedLevel = 210; adminLedDirection = -1; }
    if (adminLedLevel <= 12) { adminLedLevel = 12; adminLedDirection = 1; }
    setRGB(0, 0, adminLedLevel);
  }
}


const char* enrollStateText() {
  switch (enrollState) {
    case ENROLL_WAIT_FIRST: return "Place finger (1/2)";
    case ENROLL_WAIT_REMOVE: return "Remove finger";
    case ENROLL_WAIT_SECOND: return "Place same finger (2/2)";
    case ENROLL_DONE: return "Completed";
    case ENROLL_FAILED: return "Failed";
    default: return "Idle";
  }
}

void failEnrollment(const String &reason) {
  enrollState = ENROLL_FAILED;
  enrollMessage = reason;
  Serial.print("[ADMIN][ENROLL] FAILED: "); Serial.println(reason);
}

void updateEnrollment() {
  if (enrollState != ENROLL_WAIT_FIRST && enrollState != ENROLL_WAIT_REMOVE && enrollState != ENROLL_WAIT_SECOND) return;

  unsigned long now = millis();
  if (now - enrollStartedAt >= ENROLL_TIMEOUT) {
    failEnrollment("Enrollment timeout");
    return;
  }
  if (now - enrollLastPoll < ENROLL_POLL_INTERVAL) return;
  enrollLastPoll = now;

  uint8_t result = finger.getImage();
  if (enrollState == ENROLL_WAIT_FIRST) {
    if (result == FINGERPRINT_NOFINGER) return;
    if (result != FINGERPRINT_OK) { failEnrollment("Image capture 1 failed: " + String(result)); return; }
    result = finger.image2Tz(1);
    if (result != FINGERPRINT_OK) { failEnrollment("Image conversion 1 failed: " + String(result)); return; }
    enrollState = ENROLL_WAIT_REMOVE;
    enrollMessage = "Remove finger completely";
    Serial.println("[ADMIN][ENROLL] First image captured");
    return;
  }

  if (enrollState == ENROLL_WAIT_REMOVE) {
    if (result == FINGERPRINT_NOFINGER) {
      enrollState = ENROLL_WAIT_SECOND;
      enrollMessage = "Place the same finger again";
      Serial.println("[ADMIN][ENROLL] Finger removed; waiting second scan");
    } else if (result != FINGERPRINT_OK && result != FINGERPRINT_NOFINGER) {
      failEnrollment("Finger removal check failed: " + String(result));
    }
    return;
  }

  if (enrollState == ENROLL_WAIT_SECOND) {
    if (result == FINGERPRINT_NOFINGER) return;
    if (result != FINGERPRINT_OK) { failEnrollment("Image capture 2 failed: " + String(result)); return; }
    result = finger.image2Tz(2);
    if (result != FINGERPRINT_OK) { failEnrollment("Image conversion 2 failed: " + String(result)); return; }
    result = finger.createModel();
    if (result != FINGERPRINT_OK) { failEnrollment("Fingerprint mismatch or model creation failed: " + String(result)); return; }
    result = finger.storeModel(enrollTargetId);
    if (result != FINGERPRINT_OK) { failEnrollment("Sensor storage failed: " + String(result)); return; }

    if (!preferencesOK) {
      finger.deleteModel(enrollTargetId);
      failEnrollment("NVS unavailable; template rolled back");
      return;
    }
    operatorPrefs.putString(operatorKey(enrollTargetId).c_str(), enrollTargetName);
    publishOperatorUpsert(enrollTargetId, enrollTargetName);
    enrollState = ENROLL_DONE;
    enrollMessage = "Operator enrolled successfully";
    finger.getTemplateCount();
    Serial.printf("[ADMIN][ENROLL] Stored ID %u (%s)\n", (unsigned)enrollTargetId, enrollTargetName.c_str());
  }
}

const char ADMIN_HTML[] PROGMEM = R"PC200HTML(
<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>A.T.O.M. Admin</title>
<style>body{font-family:Arial,sans-serif;background:#101820;color:#edf2f4;margin:0;padding:18px}main{max-width:760px;margin:auto}h1{font-size:22px}section{background:#1c2b36;padding:16px;border-radius:10px;margin:14px 0}input,button{padding:10px;margin:5px 3px;border-radius:6px;border:1px solid #647783}input{max-width:95%;background:#f7f7f7}button{background:#d9a441;color:#111;font-weight:bold;cursor:pointer}.muted{color:#aab7c0;font-size:13px}.operator{display:flex;gap:8px;align-items:center;justify-content:space-between;border-top:1px solid #40515c;padding:9px 0}.operator span{overflow-wrap:anywhere}.danger{background:#c94c4c;color:white}#message{white-space:pre-wrap}</style></head><body><main>
<div style="display: flex; align-items: center; gap: 12px">
  <svg
    xmlns="http://www.w3.org/2000/svg"
    width="32"
    height="32"
    viewBox="0 0 24 24"
    fill="none"
    stroke="currentColor"
    stroke-width="2"
    stroke-linecap="round"
    stroke-linejoin="round"
    class="lucide lucide-fingerprint-pattern preview-icon"
  >
    <path d="M12 10a2 2 0 0 0-2 2c0 1.02-.1 2.51-.26 4" />
    <path d="M14 13.12c0 2.38 0 6.38-1 8.88" />
    <path d="M17.29 21.02c.12-.6.43-2.3.5-3.02" />
    <path d="M2 12a10 10 0 0 1 18-6" />
    <path d="M2 16h.01" />
    <path d="M21.8 16c.2-2 .131-5.354 0-6" />
    <path d="M5 19.5C5.5 18 6 15 6 12a6 6 0 0 1 .34-2" />
    <path d="M8.65 22c.21-.66.45-1.32.57-2" />
    <path d="M9 6.8a6 6 0 0 1 9 5.2v2" />
  </svg>
  <h1 style="margin: 0">A.T.O.M. — ATOMIC ADMIN PAGE</h1>
</div>
<p class="muted">Access Tracking &amp; Operational Monitoring</p>
<section><h2>System status</h2><div id="status">Loading…</div><button onclick="refreshStatus()">Refresh status</button></section>
<section><h2>System Clock</h2><p id="clockStatus" class="muted">Loading clock status…</p><div><button type="button" onclick="setClockMode('auto')">Automatic NTP</button><button type="button" onclick="syncClockNow()">Sync NTP now</button></div><form id="clockForm"><label for="manualDateTime" class="muted">Set date and time manually (WIB)</label><br><input id="manualDateTime" type="datetime-local" required><button type="submit">Save manual time</button></form><p id="clockMessage" class="muted">Automatic mode uses NTP when router Wi-Fi is connected. Manual mode keeps the RTC clock without NTP correction.</p></section>
<section><h2>Wi-Fi Configuration</h2><form id="wifiForm"><input id="wifiSsid" maxlength="32" placeholder="Router Wi-Fi SSID" required><input id="wifiPassword" type="password" maxlength="63" placeholder="Router Wi-Fi password (leave blank for open network)"><button id="wifiSubmit" type="submit">Save &amp; Connect</button></form><p id="wifiMessage" class="muted">Enter router credentials to connect.</p><div id="wifiStatus" class="muted">Loading Wi-Fi status…</div></section>
<section><h2>MQTT Hybrid Configuration</h2><p class="muted">Failover priority: LAN TCP → Internet MQTT TLS → Internet WSS. Configure LAN and Internet TLS broker endpoints independently. TLS uses the embedded Fleet MQTT Dev CA; certificate verification remains enabled.</p><form id="mqttForm"><label for="mqttHost">LAN MQTT TCP host</label><input id="mqttHost" maxlength="63" value="192.168.0.128" placeholder="LAN broker host" required><label for="mqttPort">LAN MQTT TCP port</label><input id="mqttPort" type="number" min="1" max="65535" value="1883" required><label for="mqttTlsHost">Internet MQTT TLS host</label><input id="mqttTlsHost" maxlength="253" value="188.166.240.184" placeholder="TLS broker host or DNS name" required><label for="mqttTlsPort">Internet MQTT TLS port</label><input id="mqttTlsPort" type="number" min="1" max="65535" value="8883" required><label for="mqttUser">MQTT username</label><input id="mqttUser" maxlength="32" value="atomic_device_001" placeholder="MQTT username" required><label for="mqttPassword">MQTT password</label><input id="mqttPassword" type="password" maxlength="64" placeholder="MQTT password" required><button id="mqttSubmit" type="submit">Save MQTT Settings</button></form><p id="mqttStatus" class="muted">Loading MQTT status…</p></section>
<section><h2>Enroll operator</h2><p class="muted">Operator IDs start at 1. Use only IDs confirmed empty in the sensor.</p><form id="enrollForm"><input id="opid" type="number" min="1" max="127" placeholder="Fingerprint ID (1–127)" required><input id="opname" maxlength="20" placeholder="Operator name (max 20 char)" required><button type="submit">Start enrollment</button></form><p id="enrollStatus">Idle</p><button id="cancelEnroll" class="danger" onclick="cancelEnrollment()" hidden>Cancel enrollment</button></section>
<section><h2>Operators</h2><div id="operators">Loading…</div><button onclick="loadOperators()">Refresh operators</button></section>
<p id="message" class="muted"></p><p class="muted" style="text-align: center">ATOMIC SYSTEM © 2026, <a href="https://endyarfian.github.io" target="_blank" rel="noopener noreferrer" style="color: orange;">ENLISTERS TECHNOLOGY</a>.</p></main><script>
const $=id=>document.getElementById(id);const api = async (path,method='GET',data=null) => {let o={method,headers:{}};if(data){o.headers['Content-Type']='application/x-www-form-urlencoded';o.body=new URLSearchParams(data)}let r=await fetch(path,o);let j=await r.json();if(!r.ok||j.ok===false)throw Error(j.error||'Request failed');return j}
const refreshStatus = async () => {try{let s=await api('/api/status');$('status').textContent=`Device ID: ${s.device_id} | Firmware: ${s.firmware_version} | Admin: ${s.admin?'ACTIVE':'INACTIVE'} | Fingerprint: ${s.fingerprint?'READY':'ERROR'} | Templates: ${s.templates} | AP: ${s.ip}`}catch(e){$('status').textContent=e.message}}
const loadOperators = async () => {try{let j=await api('/api/operators');$('operators').innerHTML='';if(!j.operators.length){$('operators').textContent='No operator metadata';return}j.operators.forEach(o=>{let d=document.createElement('div');d.className='operator';let label=document.createElement('span');label.textContent=`ID ${o.id} — ${o.name}`;let edit=document.createElement('button');edit.textContent='Rename';edit.onclick=async()=>{let n=prompt('New operator name',o.name);if(n&&n.trim()){try{await api('/api/operator/rename','POST',{id:o.id,name:n.trim()});await loadOperators()}catch(e){alert(e.message)}}};let del=document.createElement('button');del.className='danger';del.textContent='Delete';del.onclick=async()=>{if(confirm(`Delete fingerprint ID ${o.id}?`)){try{await api('/api/operator/delete','POST',{id:o.id});await loadOperators();await refreshStatus()}catch(e){alert(e.message)}}};d.append(label,edit,del);$('operators').append(d)})}catch(e){$('operators').textContent=e.message}}
$('enrollForm').onsubmit=async e=>{e.preventDefault();try{let j=await api('/api/enroll/start','POST',{id:$('opid').value,name:$('opname').value.trim()});$('enrollStatus').textContent=j.message;$('cancelEnroll').hidden=false;pollEnroll()}catch(e){alert(e.message)}};
let poller=null;const pollEnroll = async () => {if(poller)clearInterval(poller);poller=setInterval(async()=>{try{let j=await api('/api/enroll/status');$('enrollStatus').textContent=j.state+' — '+j.message;if(j.state==='Completed'||j.state==='Failed'||j.state==='Idle'){clearInterval(poller);poller=null;$('cancelEnroll').hidden=true;loadOperators();refreshStatus()}}catch(e){$('enrollStatus').textContent=e.message;clearInterval(poller);poller=null}},900)}
const cancelEnrollment = async () => {try{await api('/api/enroll/cancel','POST',{});$('enrollStatus').textContent='Cancelled';$('cancelEnroll').hidden=true;if(poller){clearInterval(poller);poller=null}}catch(e){alert(e.message)}}

const refreshClockStatus = async () => {try{let c=await api("/api/clock/status");$("clockStatus").textContent="RTC: "+c.datetime+" WIB | Mode: "+(c.mode==="auto"?"Automatic NTP":"Manual")+" | NTP: "+c.ntp_status;$("clockStatus").style.color=c.valid?"#63d49b":"#e7bd62";if(!$("manualDateTime").value&&c.datetime!=="RTC_UNAVAILABLE")$("manualDateTime").value=c.datetime}catch(e){$("clockStatus").textContent=e.message}};
const setClockMode = async mode => {try{let j=await api("/api/clock/mode","POST",{mode});$("clockMessage").textContent=j.message;refreshClockStatus()}catch(e){$("clockMessage").textContent=e.message}};
const syncClockNow = async () => {try{let j=await api("/api/clock/sync","POST",{});$("clockMessage").textContent=j.message;refreshClockStatus()}catch(e){$("clockMessage").textContent=e.message}};
$("clockForm").onsubmit=async e=>{e.preventDefault();try{let value=$("manualDateTime").value;if(!value)throw Error("Choose date and time");let [date,time]=value.split("T");let [year,month,day]=date.split("-");let [hour,minute]=time.split(":");let j=await api("/api/clock/manual","POST",{year,month,day,hour,minute});$("clockMessage").textContent=j.message;refreshClockStatus()}catch(e){$("clockMessage").textContent=e.message}};
const refreshWifiStatus = async () => {try{let w=await api("/api/wifi/status");let state=w.status==="connected"?"Connected to router":w.status==="connecting"?"Connecting to router…":w.status==="disconnected"?"Disconnected — retrying automatically":"Not configured";let detail=w.connected?`SSID: ${w.ssid} | IP: ${w.ip} | Signal: ${w.rssi} dBm`:state;$("wifiStatus").textContent=detail;$("wifiStatus").style.color=w.connected?"#63d49b":w.connecting?"#e7bd62":"#aab7c0";if(w.connected&&$("wifiMessage").dataset.state!=="connected"){$("wifiMessage").textContent="Connected to router successfully.";$("wifiMessage").dataset.state="connected"}else if(w.status==="disconnected"&&$("wifiMessage").dataset.state!=="failed"){$("wifiMessage").textContent="Router connection unavailable. Check credentials or router; automatic retry is active.";$("wifiMessage").dataset.state="failed"}else if(w.connecting){$("wifiMessage").textContent="Connecting to router…";$("wifiMessage").dataset.state="connecting"}}catch(e){$("wifiStatus").textContent=e.message}};
const refreshMqttStatus = async () => {try{let m=await api("/api/mqtt/status");$("mqttStatus").textContent=(m.connected?"Connected":"Status: "+m.status)+" | Active: "+m.active_transport+" | LAN: "+m.host+":"+m.port+" | Internet TLS: "+m.tls_host+":"+m.tls_port+" | WSS: "+m.wss_endpoint;$("mqttStatus").style.color=m.connected?"#63d49b":"#e7bd62";if(!$("mqttTlsHost").dataset.loaded){$("mqttTlsHost").value=m.tls_host;$("mqttTlsPort").value=m.tls_port;$("mqttTlsHost").dataset.loaded="1"}}catch(e){$("mqttStatus").textContent=e.message}};
$("mqttForm").onsubmit=async e=>{e.preventDefault();$("mqttSubmit").disabled=true;try{await api("/api/mqtt/configure","POST",{host:$("mqttHost").value.trim(),port:$("mqttPort").value,tls_host:$("mqttTlsHost").value.trim(),tls_port:$("mqttTlsPort").value,user:$("mqttUser").value.trim(),password:$("mqttPassword").value});$("mqttPassword").value="";$("mqttStatus").textContent="Settings saved. Connecting…";refreshMqttStatus()}catch(e){$("mqttStatus").textContent=e.message}finally{$("mqttSubmit").disabled=false}};
$("wifiForm").onsubmit=async e=>{e.preventDefault();$("wifiSubmit").disabled=true;$("wifiMessage").textContent="Saving settings and connecting…";$("wifiMessage").dataset.state="connecting";try{await api("/api/wifi/configure","POST",{ssid:$("wifiSsid").value.trim(),password:$("wifiPassword").value});$("wifiPassword").value="";$("wifiMessage").textContent="Credentials saved. Connecting to router…";refreshWifiStatus()}catch(e){$("wifiMessage").textContent=e.message;$("wifiMessage").dataset.state="failed"}finally{$("wifiSubmit").disabled=false}};
refreshStatus();loadOperators();refreshWifiStatus();refreshMqttStatus();refreshClockStatus();setInterval(refreshWifiStatus,2000);setInterval(refreshMqttStatus,3000);setInterval(refreshClockStatus,5000);</script></body></html>
)PC200HTML";

void registerAdminRoutes() {
  adminServer.on("/", HTTP_GET, []() {
    if (!requireAdminAuth()) return;
    adminServer.send_P(200, "text/html", ADMIN_HTML);
  });

  adminServer.on("/api/status", HTTP_GET, []() {
    if (!requireAdminAuth()) return;
    if (fingerOK) finger.getTemplateCount();
    String json = "{\"ok\":true,\"admin\":true,\"device_id\":\"" + String(DEVICE_ID) +
      "\",\"firmware_version\":\"" + String(FIRMWARE_VERSION) +
      "\",\"fingerprint\":" + String(fingerOK ? "true" : "false") +
      ",\"templates\":" + String(fingerOK ? finger.templateCount : 0) +
      ",\"ip\":\"" + WiFi.softAPIP().toString() + "\"}";
    adminServer.send(200, "application/json", json);
  });

  adminServer.on("/api/wifi/status", HTTP_GET, []() {
    if (!requireAdminAuth(false)) return;
    bool connected = WiFi.status() == WL_CONNECTED;
    String json = "{\"ok\":true,\"configured\":" + String(wifiHasCredentials ? "true" : "false") +
      ",\"connected\":" + String(connected ? "true" : "false") +
      ",\"connecting\":" + String(wifiConnecting ? "true" : "false") +
      ",\"status\":\"" + wifiStatusText() +
      "\",\"ssid\":\"" + jsonEscape(wifiConfiguredSsid) +
      "\",\"ip\":\"" + (connected ? WiFi.localIP().toString() : String("")) +
      "\",\"rssi\":" + String(connected ? WiFi.RSSI() : 0) +
      ",\"mqtt\":\"" + String(mqttConnected ? "connected" : (mqttHasCredentials ? "disconnected" : "not_configured")) + "\"}";
    adminServer.send(200, "application/json", json);
  });

  adminServer.on("/api/wifi/configure", HTTP_POST, []() {
    if (!requireAdminAuth()) return;
    if (!wifiPreferencesOK) {
      adminServer.send(503, "application/json", "{\"ok\":false,\"error\":\"Wi-Fi settings storage unavailable\"}");
      return;
    }
    String ssid = adminServer.arg("ssid");
    String password = adminServer.arg("password");
    ssid.trim();
    if (!ssid.length() || ssid.length() > 32 || password.length() > 63 || (password.length() > 0 && password.length() < 8)) {
      adminServer.send(400, "application/json", "{\"ok\":false,\"error\":\"SSID must be 1-32 characters; password must be empty or 8-63 characters\"}");
      return;
    }
    if (wifiPrefs.putString("ssid", ssid) == 0 || wifiPrefs.putString("password", password) == 0) {
      adminServer.send(500, "application/json", "{\"ok\":false,\"error\":\"Failed to save Wi-Fi settings\"}");
      return;
    }
    wifiConfiguredSsid = ssid;
    wifiConfiguredPassword = password;
    wifiHasCredentials = true;
    wifiConnecting = false;
    wifiLastAttemptAt = 0;
    beginWifiConnection();
    adminServer.send(200, "application/json", "{\"ok\":true,\"message\":\"Wi-Fi credentials saved; connecting to router\"}");
  });


  adminServer.on("/api/clock/status", HTTP_GET, []() {
    if (!requireAdminAuth(false)) return;
    bool valid = rtcOK && rtc.now().year() >= 2024;
    String state = !clockAutoSync ? "manual" : (ntpSyncPending ? "syncing" : (WiFi.status() == WL_CONNECTED ? (ntpLastSuccessAt ? "synchronized" : "waiting_for_ntp") : "waiting_for_wifi"));
    String json = String(R"({"ok":true,"mode":")") + (clockAutoSync ? "auto" : "manual") +
      R"(","valid":)" + (valid ? "true" : "false") +
      R"(,"datetime":")" + clockDateTimeText() +
      R"(","ntp_status":")" + state + R"("})";
    adminServer.send(200, "application/json", json);
  });

  adminServer.on("/api/clock/mode", HTTP_POST, []() {
    if (!requireAdminAuth()) return;
    if (!clockPreferencesOK) { adminServer.send(503, "application/json", R"({"ok":false,"error":"Clock settings storage unavailable"})"); return; }
    String mode = adminServer.arg("mode"); mode.trim();
    if (mode != "auto" && mode != "manual") { adminServer.send(400, "application/json", R"({"ok":false,"error":"Mode must be auto or manual"})"); return; }
    clockAutoSync = (mode == "auto");
    clockPrefs.putBool("auto", clockAutoSync);
    ntpConfigured = false; ntpSyncPending = false; ntpLastSuccessAt = 0; ntpLastAttemptAt = 0;
    if (clockAutoSync) requestNtpSync();
    adminServer.send(200, "application/json", clockAutoSync ?
      R"({"ok":true,"message":"Automatic NTP mode enabled; synchronization will run when Wi-Fi is connected"})" :
      R"({"ok":true,"message":"Manual mode enabled; RTC will not be changed by NTP"})");
  });

  adminServer.on("/api/clock/sync", HTTP_POST, []() {
    if (!requireAdminAuth()) return;
    if (!clockAutoSync) { adminServer.send(409, "application/json", R"({"ok":false,"error":"Enable Automatic NTP mode first"})"); return; }
    if (WiFi.status() != WL_CONNECTED) { adminServer.send(503, "application/json", R"({"ok":false,"error":"Router Wi-Fi is not connected"})"); return; }
    ntpConfigured = false;
    requestNtpSync();
    adminServer.send(200, "application/json", R"({"ok":true,"message":"NTP synchronization requested; status will update shortly"})");
  });

  adminServer.on("/api/clock/manual", HTTP_POST, []() {
    if (!requireAdminAuth()) return;
    if (!rtcOK || !clockPreferencesOK) { adminServer.send(503, "application/json", R"({"ok":false,"error":"RTC or clock settings storage unavailable"})"); return; }
    int year = adminServer.arg("year").toInt();
    int month = adminServer.arg("month").toInt();
    int day = adminServer.arg("day").toInt();
    int hour = adminServer.arg("hour").toInt();
    int minute = adminServer.arg("minute").toInt();
    if (year < 2024 || year > 2099 || month < 1 || month > 12 || day < 1 || day > 31 || hour < 0 || hour > 23 || minute < 0 || minute > 59) {
      adminServer.send(400, "application/json", R"({"ok":false,"error":"Invalid date or time"})"); return;
    }
    DateTime candidate(year, month, day, hour, minute, 0);
    if (candidate.year() != year || candidate.month() != month || candidate.day() != day) {
      adminServer.send(400, "application/json", R"({"ok":false,"error":"Invalid calendar date"})"); return;
    }
    rtc.adjust(candidate);
    clockAutoSync = false;
    clockPrefs.putBool("auto", false);
    ntpSyncPending = false;
    ntpConfigured = false;
    adminServer.send(200, "application/json", R"({"ok":true,"message":"Manual WIB time saved to RTC; automatic NTP disabled"})");
    Serial.printf("[CLOCK] Manual RTC set: %04d-%02d-%02d %02d:%02d WIB\n", year, month, day, hour, minute);
  });

  adminServer.on("/api/mqtt/status", HTTP_GET, []() {
    if (!requireAdminAuth(false)) return;
    String state = mqttConnected ? "connected" : (mqttHasCredentials ? (WiFi.status() == WL_CONNECTED ? "connecting" : "waiting_for_wifi") : "not_configured");
    String json = "{\"ok\":true,\"configured\":" + String(mqttHasCredentials ? "true" : "false") +
      ",\"connected\":" + String(mqttConnected ? "true" : "false") +
      ",\"status\":\"" + state + "\"" +
      ",\"active_transport\":\"" + mqttTransportText(mqttCurrentTransport) + "\"" +
      ",\"active_endpoint\":\"" + jsonEscape(mqttClientUri) + "\"" +
      ",\"wss_endpoint\":\"" + String(MQTT_WSS_URI) + "\"" +
      ",\"tls_endpoint\":\"" + jsonEscape(mqttTlsUri()) + "\"" +
      ",\"tls_host\":\"" + jsonEscape(mqttTlsBrokerHost) + "\"" +
      ",\"tls_port\":" + String(mqttTlsBrokerPort) +
      ",\"host\":\"" + jsonEscape(mqttBrokerHost) +
      "\",\"port\":" + String(mqttBrokerPort) + ",\"username\":\"" + jsonEscape(mqttUsername) + "\"}";
    adminServer.send(200, "application/json", json);
  });
  adminServer.on("/api/mqtt/configure", HTTP_POST, []() {
    if (!requireAdminAuth()) return;
    if (!mqttPreferencesOK) { adminServer.send(503, "application/json", "{\"ok\":false,\"error\":\"MQTT settings storage unavailable\"}"); return; }
    String host = adminServer.arg("host"); host.trim();
    String tlsHost = adminServer.arg("tls_host"); tlsHost.trim();
    String user = adminServer.arg("user"); user.trim();
    String password = adminServer.arg("password");
    long port = adminServer.arg("port").toInt();
    long tlsPort = adminServer.arg("tls_port").toInt();
    if (!host.length() || host.length() > 63 || !tlsHost.length() || tlsHost.length() > 253 ||
        !user.length() || user.length() > 32 || !password.length() || password.length() > 64 ||
        port < 1 || port > 65535 || tlsPort < 1 || tlsPort > 65535) {
      adminServer.send(400, "application/json", "{\"ok\":false,\"error\":\"Enter valid LAN and TLS broker hosts, ports, username, and password\"}"); return;
    }
    if (!mqttPrefs.putString("host", host) || !mqttPrefs.putUInt("port", (uint32_t)port) ||
        !mqttPrefs.putString("tlshost", tlsHost) || !mqttPrefs.putUInt("tlsport", (uint32_t)tlsPort) ||
        !mqttPrefs.putString("user", user) || !mqttPrefs.putString("password", password)) {
      adminServer.send(500, "application/json", "{\"ok\":false,\"error\":\"Failed to save MQTT settings\"}"); return;
    }
    mqttBrokerHost = host; mqttBrokerPort = (uint16_t)port; mqttTlsBrokerHost = tlsHost; mqttTlsBrokerPort = (uint16_t)tlsPort; mqttUsername = user; mqttPassword = password;
    mqttHasCredentials = true; stopMqttClient(); mqttLastConnectAttempt = 0;
    adminServer.send(200, "application/json", "{\"ok\":true,\"message\":\"MQTT settings saved; connection will start automatically\"}");
  });
  adminServer.on("/api/operators", HTTP_GET, []() {
    if (!requireAdminAuth()) return;
    String json = "{\"ok\":true,\"operators\":[";
    bool first = true;
    if (preferencesOK) {
      for (uint16_t id = 1; id <= MAX_FINGERPRINT_ID; id++) {
        String name = operatorPrefs.getString(operatorKey(id).c_str(), "");
        if (!name.length()) continue;
        if (!first) json += ",";
        first = false;
        json += "{\"id\":" + String(id) + ",\"name\":\"" + jsonEscape(name) + "\"}";
      }
    }
    json += "]}";
    adminServer.send(200, "application/json", json);
  });

  adminServer.on("/api/enroll/start", HTTP_POST, []() {
    if (!requireAdminAuth()) return;
    uint16_t id = (uint16_t)adminServer.arg("id").toInt();
    String name = adminServer.arg("name"); name.trim();
    if (!fingerOK || !preferencesOK) { adminServer.send(503, "application/json", "{\"ok\":false,\"error\":\"Fingerprint sensor or NVS unavailable\"}"); return; }
    if (id < FIRST_NEW_OPERATOR_ID || id > MAX_FINGERPRINT_ID) { adminServer.send(400, "application/json", "{\"ok\":false,\"error\":\"Use an ID from 1 to 127\"}"); return; }
    if (!name.length() || name.length() > 20) { adminServer.send(400, "application/json", "{\"ok\":false,\"error\":\"Name must contain 1–20 characters\"}"); return; }
    if (enrollState == ENROLL_WAIT_FIRST || enrollState == ENROLL_WAIT_REMOVE || enrollState == ENROLL_WAIT_SECOND) { adminServer.send(409, "application/json", "{\"ok\":false,\"error\":\"Enrollment already running\"}"); return; }
    if (operatorPrefs.getString(operatorKey(id).c_str(), "").length()) { adminServer.send(409, "application/json", "{\"ok\":false,\"error\":\"ID already has operator metadata; delete it first\"}"); return; }
    enrollTargetId = id; enrollTargetName = name; enrollStartedAt = millis(); enrollLastPoll = 0;
    enrollState = ENROLL_WAIT_FIRST; enrollMessage = "Place finger (1/2)";
    adminServer.send(200, "application/json", "{\"ok\":true,\"message\":\"Enrollment started\"}");
    Serial.printf("[ADMIN][ENROLL] Started ID %u\n", (unsigned)id);
  });

  adminServer.on("/api/enroll/status", HTTP_GET, []() {
    if (!requireAdminAuth()) return;
    String json = "{\"ok\":true,\"state\":\"" + String(enrollStateText()) + "\",\"message\":\"" + jsonEscape(enrollMessage) + "\"}";
    adminServer.send(200, "application/json", json);
  });

  adminServer.on("/api/enroll/cancel", HTTP_POST, []() {
    if (!requireAdminAuth()) return;
    if (enrollState == ENROLL_WAIT_FIRST || enrollState == ENROLL_WAIT_REMOVE || enrollState == ENROLL_WAIT_SECOND) {
      enrollState = ENROLL_IDLE; enrollMessage = "Cancelled";
    }
    adminServer.send(200, "application/json", "{\"ok\":true}");
  });

  adminServer.on("/api/operator/rename", HTTP_POST, []() {
    if (!requireAdminAuth()) return;
    uint16_t id = (uint16_t)adminServer.arg("id").toInt();
    String name = adminServer.arg("name"); name.trim();
    if (!preferencesOK || id < 1 || id > MAX_FINGERPRINT_ID || !operatorPrefs.getString(operatorKey(id).c_str(), "").length()) {
      adminServer.send(404, "application/json", "{\"ok\":false,\"error\":\"Operator not found\"}"); return;
    }
    if (!name.length() || name.length() > 20) { adminServer.send(400, "application/json", "{\"ok\":false,\"error\":\"Name must contain 1–20 characters\"}"); return; }
    operatorPrefs.putString(operatorKey(id).c_str(), name);
    publishOperatorUpsert(id, name);
    adminServer.send(200, "application/json", "{\"ok\":true}");
  });

  adminServer.on("/api/operator/delete", HTTP_POST, []() {
    if (!requireAdminAuth()) return;
    uint16_t id = (uint16_t)adminServer.arg("id").toInt();
    if (!fingerOK || !preferencesOK || id < 1 || id > MAX_FINGERPRINT_ID) { adminServer.send(400, "application/json", "{\"ok\":false,\"error\":\"Invalid ID or device unavailable\"}"); return; }
    uint8_t result = finger.deleteModel(id);
    if (result != FINGERPRINT_OK) {
      adminServer.send(409, "application/json", (String("{\"ok\":false,\"error\":\"Sensor delete failed: ") + result + "\"}").c_str()); return;
    }
    operatorPrefs.remove(operatorKey(id).c_str());
    publishOperatorDeleted(id);
    adminServer.send(200, "application/json", "{\"ok\":true}");
    Serial.printf("[ADMIN] Deleted fingerprint ID %u\n", (unsigned)id);
  });

  adminServer.onNotFound([]() {
    if (!requireAdminAuth()) return;
    adminServer.send(404, "application/json", "{\"ok\":false,\"error\":\"Not found\"}");
  });
}

bool startAdminAccessPoint() {
  if (!fingerOK) Serial.println("[ADMIN] WARNING: fingerprint sensor is not ready");
  // Always start AP+STA so submitting router credentials never requires
  // switching Wi-Fi mode while the admin browser is connected.
  WiFi.mode(WIFI_AP_STA);
  IPAddress localIP(192, 168, 4, 1);
  IPAddress gateway(192, 168, 4, 1);
  IPAddress subnet(255, 255, 255, 0);
  if (!WiFi.softAPConfig(localIP, gateway, subnet)) {
    Serial.println("[ADMIN] SoftAP IP configuration failed");
    WiFi.mode(wifiHasCredentials ? WIFI_STA : WIFI_OFF);
    return false;
  }
  if (!WiFi.softAP(ADMIN_AP_SSID.c_str(), ADMIN_AP_PASSWORD, 6, false, 2)) {
    Serial.println("[ADMIN] SoftAP start failed");
    WiFi.mode(wifiHasCredentials ? WIFI_STA : WIFI_OFF);
    return false;
  }
  if (!adminRoutesRegistered) {
    registerAdminRoutes();
    adminRoutesRegistered = true;
  }
  adminServer.begin();
  adminServerStarted = true;
  adminLastActivity = millis();
  adminLedState = ADMIN_LED_IDLE;
  adminLedBreathAt = 0;
  adminLedLevel = 18;
  adminLedDirection = 1;
  setRGB(0, 0, adminLedLevel);
  Serial.println("[ADMIN] SoftAP started");
  Serial.print("[ADMIN] SSID: "); Serial.println(ADMIN_AP_SSID);
  Serial.print("[ADMIN] IP: "); Serial.println(WiFi.softAPIP());
  return true;
}

void stopAdminAccessPoint() {
  ledWaiting();
  if (enrollState == ENROLL_WAIT_FIRST || enrollState == ENROLL_WAIT_REMOVE || enrollState == ENROLL_WAIT_SECOND) {
    enrollState = ENROLL_IDLE;
    enrollMessage = "Cancelled because Admin Mode closed";
  }
  if (adminServerStarted) { adminServer.stop(); adminServerStarted = false; }
  WiFi.softAPdisconnect(false);
  if (wifiHasCredentials) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
  } else {
    WiFi.mode(WIFI_OFF);
  }
  adminModeActive = false;
  Serial.println("[ADMIN] SoftAP stopped; Wi-Fi STA retained; Admin Mode inactive");
}

void updateAdminMode() {
  if (!adminModeActive) return;
  if (adminServerStarted) adminServer.handleClient();
  updateAdminRgbIndicator();

  static EnrollState lastRenderedEnrollState = ENROLL_IDLE;
  static String lastRenderedEnrollMessage = "Idle";
  static EnrollState previousEnrollState = ENROLL_IDLE;
  static unsigned long terminalStateStartedAt = 0;
  const unsigned long ENROLL_RESULT_DISPLAY_DURATION = 4000UL;

  updateEnrollment();

  // Pertahankan layar hasil (success/fail) selama 4 detik,
  // lalu kembalikan state dan OLED ke tampilan Admin Mode idle.
  if (enrollState == ENROLL_DONE || enrollState == ENROLL_FAILED) {
    if (previousEnrollState != enrollState || terminalStateStartedAt == 0) {
      terminalStateStartedAt = millis();
    }

    if (millis() - terminalStateStartedAt >= ENROLL_RESULT_DISPLAY_DURATION) {
      Serial.println("[ADMIN][ENROLL] Result display timeout; returning to idle");
      enrollState = ENROLL_IDLE;
      enrollMessage = "Idle";
      terminalStateStartedAt = 0;
    }
  } else {
    terminalStateStartedAt = 0;
  }

  previousEnrollState = enrollState;

  if (
    currentScreen == SCREEN_ADMIN_B &&
    (lastRenderedEnrollState != enrollState || lastRenderedEnrollMessage != enrollMessage)
  ) {
    lastRenderedEnrollState = enrollState;
    lastRenderedEnrollMessage = enrollMessage;
    screenDirty = true;
  }

  if (millis() - adminLastActivity >= ADMIN_IDLE_TIMEOUT) {
    Serial.println("[ADMIN] Inactivity timeout; closing Admin Mode");
    stopAdminAccessPoint();
    slideAnimation(currentScreen, SCREEN_MAIN_A, true);
    menuIndex = 0;
  }
}



unsigned long deniedScreenStarted = 0;
const unsigned long DENIED_SCREEN_DURATION = 3000;


// ================= DATE / TEXT HELPERS ===================

const char* monthShort(uint8_t month) {
  static const char* months[] = {
    "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
    "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
  };
  if (month < 1 || month > 12) return "---";
  return months[month - 1];
}

const char* monthLong(uint8_t month) {
  static const char* months[] = {
    "JANUARY", "FEBRUARY", "MARCH", "APRIL",
    "MAY", "JUNE", "JULY", "AUGUST",
    "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER"
  };
  if (month < 1 || month > 12) return "UNKNOWN";
  return months[month - 1];
}

void drawCenteredText(GFXcanvas1 &c, const char* text, int16_t topY, uint8_t textSize = 1) {
  c.setTextSize(textSize);
  c.setTextColor(SSD1306_WHITE);

  int16_t x1, y1;
  uint16_t w, h;
  c.getTextBounds(text, 0, 0, &x1, &y1, &w, &h);

  int16_t x = (SCREEN_WIDTH - (int16_t)w) / 2 - x1;
  int16_t y = topY - y1;

  c.setCursor(x, y);
  c.print(text);
}

void drawCenteredTextAtY(GFXcanvas1 &c, const char* text, int16_t centerY, uint8_t textSize = 1) {
  c.setTextSize(textSize);
  int16_t x1, y1;
  uint16_t w, h;
  c.getTextBounds(text, 0, 0, &x1, &y1, &w, &h);
  int16_t topY = centerY - (int16_t)h / 2;
  drawCenteredText(c, text, topY, textSize);
}

void drawCenteredHeader(GFXcanvas1 &c, const char* text) {
  drawCenteredText(c, text, 2, 1);
}

void makeHeaderDateTime(char* buffer, size_t length) {
  if (!rtcOK) {
    snprintf(buffer, length, "RTC NOT AVAILABLE");
    return;
  }

  DateTime now = rtc.now();
  snprintf(buffer, length, "%02u %s %04u %02u:%02u",
    (unsigned)now.day(), monthShort(now.month()), (unsigned)now.year(),
    (unsigned)now.hour(), (unsigned)now.minute()
  );
}

void makeClockDate(char* buffer, size_t length) {
  if (!rtcOK) {
    snprintf(buffer, length, "RTC NOT AVAILABLE");
    return;
  }

  DateTime now = rtc.now();
  snprintf(buffer, length, "%02u %s %04u",
    (unsigned)now.day(), monthLong(now.month()), (unsigned)now.year()
  );
}

// ================= SCREEN RENDERING ======================

void drawMainScreenA(GFXcanvas1 &c) {
  char header[32];
  makeHeaderDateTime(header, sizeof(header));
  drawCenteredHeader(c, header);

  char ignitionLabel[24];
  snprintf(ignitionLabel, sizeof(ignitionLabel), "IGNITION : %s", ignitionOn ? "ON" : "OFF");
  drawCenteredTextAtY(c, ignitionLabel, 31, 1);
  drawCenteredTextAtY(c, "PLACE YOUR FINGER", 45, 1);
}

void drawMainScreenB(GFXcanvas1 &c) {
  char header[32];
  makeHeaderDateTime(header, sizeof(header));
  drawCenteredHeader(c, header);

  const char* line1 = sessionActive ? activeOperatorName.c_str() : "UNKNOWN FINGER";
  const char* line2 = sessionActive ? "ACCESS GRANTED" : "ACCESS DENIED";

  drawCenteredTextAtY(c, line1, 31, 1);
  drawCenteredTextAtY(c, line2, 45, 1);
}

void drawClockScreenA(GFXcanvas1 &c) {
  c.drawBitmap((SCREEN_WIDTH - ICON_WIDTH) / 2, 16, clock_icon, ICON_WIDTH, ICON_HEIGHT, SSD1306_WHITE);
  drawCenteredTextAtY(c, "SYSTEM CLOCK", 45, 1);
}

void drawClockScreenB(GFXcanvas1 &c) {
  drawCenteredHeader(c, "SYSTEM CLOCK");

  if (!rtcOK) {
    drawCenteredTextAtY(c, "RTC NOT AVAILABLE", 38, 1);
    return;
  }

  DateTime now = rtc.now();
  char timeBuffer[12];
  char dateBuffer[28];

  snprintf(timeBuffer, sizeof(timeBuffer), "%02u:%02u:%02u", (unsigned)now.hour(), (unsigned)now.minute(), (unsigned)now.second());
  makeClockDate(dateBuffer, sizeof(dateBuffer));

  drawCenteredTextAtY(c, timeBuffer, 32, 2);
  drawCenteredTextAtY(c, dateBuffer, 49, 1);
}

void drawInformationScreenA(GFXcanvas1 &c) {
  c.drawBitmap((SCREEN_WIDTH - INFO_ICON_WIDTH) / 2, 16, information_icon, INFO_ICON_WIDTH, INFO_ICON_HEIGHT, SSD1306_WHITE);
  drawCenteredTextAtY(c, "INFORMATION", 45, 1);
}

void drawInformationScreenB(GFXcanvas1 &c) {
  // Device ID replaces the INFORMATION header; retain the original details below.
  drawCenteredHeader(c, DEVICE_ID);
  drawCenteredTextAtY(c, "ATOMIC FIRMWARE", 25, 1);
  drawCenteredTextAtY(c, FIRMWARE_VERSION, 39, 1);
  drawCenteredTextAtY(c, "192.168.4.1", 53, 1);
}

void drawAdminScreenA(GFXcanvas1 &c) {
  c.drawBitmap((SCREEN_WIDTH - ICON_WIDTH) / 2, 16, shield_icon, ICON_WIDTH, ICON_HEIGHT, SSD1306_WHITE);
  drawCenteredTextAtY(c, "ADMIN MODE", 45, 1);
}

void drawAdminScreenB(GFXcanvas1 &c) {
  drawCenteredHeader(c, "ADMIN MODE");

  // Tampilan idle dipertahankan persis seperti V1.7.
  if (enrollState == ENROLL_IDLE) {
    c.drawBitmap((SCREEN_WIDTH - ICON_WIDTH) / 2, 19, shield_icon, ICON_WIDTH, ICON_HEIGHT, SSD1306_WHITE);
    drawCenteredTextAtY(c, "ADMIN SESSION", 47, 1);
    drawCenteredTextAtY(c, "IS RUNNING!", 57, 1);
    return;
  }

  const uint8_t* statusIcon = fingerprint_icon;
  if (enrollState == ENROLL_FAILED) statusIcon = fail_icon;
  else if (enrollState == ENROLL_DONE) statusIcon = success_icon;

  c.drawBitmap((SCREEN_WIDTH - ICON_WIDTH) / 2, 13, statusIcon, ICON_WIDTH, ICON_HEIGHT, SSD1306_WHITE);

  // Pesan dinamis yang sama dengan field "message" pada Web Admin.
  String remaining = enrollMessage;
  const uint8_t maxCharsPerLine = 21;
  const int16_t lineCenters[] = {42, 51, 60};

  for (uint8_t line = 0; line < 3 && remaining.length(); line++) {
    remaining.trim();
    if (!remaining.length()) break;

    String currentLine;
    if (remaining.length() <= maxCharsPerLine) {
      currentLine = remaining;
      remaining = "";
    } else {
      int splitAt = remaining.lastIndexOf(' ', maxCharsPerLine);
      if (splitAt <= 0) splitAt = maxCharsPerLine;
      currentLine = remaining.substring(0, splitAt);
      remaining = remaining.substring(splitAt);
      remaining.trim();
    }

    if (line == 2 && remaining.length()) {
      while (currentLine.length() > 18) currentLine.remove(currentLine.length() - 1);
      currentLine += "...";
      remaining = "";
    }

    drawCenteredTextAtY(c, currentLine.c_str(), lineCenters[line], 1);
  }
}

void drawLogoScreen(GFXcanvas1 &c) {
  c.drawBitmap(0, 0, logo_bitmap, LOGO_WIDTH, LOGO_HEIGHT, SSD1306_WHITE);
}

void drawScreen(GFXcanvas1 &c, ScreenId screen) {
  c.fillScreen(SSD1306_BLACK);
  c.setTextColor(SSD1306_WHITE);
  c.setTextSize(1);

  switch (screen) {
    case SCREEN_MAIN_A:  drawMainScreenA(c); break;
    case SCREEN_MAIN_B:  drawMainScreenB(c); break;
    case SCREEN_CLOCK_A: drawClockScreenA(c); break;
    case SCREEN_CLOCK_B: drawClockScreenB(c); break;
    case SCREEN_ADMIN_A: drawAdminScreenA(c); break;
    case SCREEN_ADMIN_B: drawAdminScreenB(c); break;
    case SCREEN_INFORMATION_A: drawInformationScreenA(c); break;
    case SCREEN_INFORMATION_B: drawInformationScreenB(c); break;
    case SCREEN_LOGO:    drawLogoScreen(c); break;
  }
}

void showCurrentScreen() {
  if (!oledOK) return;

  drawScreen(canvasNew, currentScreen);
  display.clearDisplay();
  display.drawBitmap(0, 0, canvasNew.getBuffer(), SCREEN_WIDTH, SCREEN_HEIGHT, SSD1306_WHITE);
  display.display();
  screenDirty = false;
}

// ================= V1.4 SCROLL ANIMATION =================

void slideAnimation(ScreenId from, ScreenId to, bool reverse) {
  if (!oledOK) {
    currentScreen = to;
    screenDirty = true;
    return;
  }

  drawScreen(canvasOld, from);
  drawScreen(canvasNew, to);

  for (int offset = 0; offset <= SCREEN_HEIGHT; offset += 4) {
    display.clearDisplay();

    if (!reverse) {
      display.drawBitmap(0, -offset, canvasOld.getBuffer(), SCREEN_WIDTH, SCREEN_HEIGHT, SSD1306_WHITE);
      display.drawBitmap(0, SCREEN_HEIGHT - offset, canvasNew.getBuffer(), SCREEN_WIDTH, SCREEN_HEIGHT, SSD1306_WHITE);
    } else {
      display.drawBitmap(0, offset, canvasOld.getBuffer(), SCREEN_WIDTH, SCREEN_HEIGHT, SSD1306_WHITE);
      display.drawBitmap(0, offset - SCREEN_HEIGHT, canvasNew.getBuffer(), SCREEN_WIDTH, SCREEN_HEIGHT, SSD1306_WHITE);
    }

    display.display();
    delay(15);
  }

  currentScreen = to;
  screenDirty = false;
}

// ================= MENU NAVIGATION ======================

int8_t findMenuIndex(ScreenId screen) {
  for (uint8_t i = 0; i < MENU_COUNT; i++) {
    if (menuScreens[i] == screen) return (int8_t)i;
  }
  return -1;
}

void navigateMenu(int8_t direction) {
  int8_t currentIndex = findMenuIndex(currentScreen);
  if (currentIndex < 0) return;

  int8_t newIndex = currentIndex + direction;

  if (newIndex < 0) newIndex = MENU_COUNT - 1;
  if (newIndex >= MENU_COUNT) newIndex = 0;

  if (newIndex == currentIndex) return;

  ScreenId target = menuScreens[newIndex];
  slideAnimation(currentScreen, target, direction < 0);
  menuIndex = newIndex;

  Serial.print("MENU INDEX: ");
  Serial.println(menuIndex);
}

void returnToMainMenu(bool reverse = true) {
  if (adminModeActive) stopAdminAccessPoint();

  if (currentScreen != SCREEN_MAIN_A) {
    slideAnimation(currentScreen, SCREEN_MAIN_A, reverse);
  } else {
    screenDirty = true;
  }

  menuIndex = 0;
}

// ================= SCREEN ACTIONS ========================


void handleOK() {
  Serial.println("BUTTON OK");

  switch (currentScreen) {
    case SCREEN_CLOCK_A:
      slideAnimation(SCREEN_CLOCK_A, SCREEN_CLOCK_B, false);
      break;

    case SCREEN_ADMIN_A:
      if (startAdminAccessPoint()) {
        adminModeActive = true;
        Serial.println("ADMIN MODE ACTIVE");
        slideAnimation(SCREEN_ADMIN_A, SCREEN_ADMIN_B, false);
      } else {
        Serial.println("[ADMIN] Failed to start access point");
      }
      break;

    case SCREEN_INFORMATION_A:
      slideAnimation(SCREEN_INFORMATION_A, SCREEN_INFORMATION_B, false);
      break;

    case SCREEN_LOGO:
    case SCREEN_MAIN_A:
      // Tidak ada bunyi saat tombol OK ditekan.
      break;

    case SCREEN_CLOCK_B:
    case SCREEN_ADMIN_B:
    case SCREEN_MAIN_B:
      break;
  }
}


void handleBack() {
  Serial.println("BUTTON BACK");

  switch (currentScreen) {
    case SCREEN_MAIN_B:
      if (sessionActive) {
        Serial.println("SESSION CLOSED BY USER");
        setRelay(false);
        endOperatorSession();
      }
      sessionActive = false;
      activeOperatorName = "";
      returnToMainMenu(true);
      break;
    case SCREEN_CLOCK_A:
    case SCREEN_CLOCK_B:
    case SCREEN_ADMIN_A:
    case SCREEN_ADMIN_B:
    case SCREEN_INFORMATION_A:
    case SCREEN_LOGO:
      if (currentScreen == SCREEN_ADMIN_B || currentScreen == SCREEN_ADMIN_A) {
        if (adminModeActive) stopAdminAccessPoint();
        Serial.println("ADMIN MODE INACTIVE");
      }
      returnToMainMenu(true);
      break;
    case SCREEN_INFORMATION_B:
      slideAnimation(SCREEN_INFORMATION_B, SCREEN_INFORMATION_A, true);
      break;
    case SCREEN_MAIN_A:
      break;
  }
}

// ================= BUTTON DETECTION ======================

bool pressed(int pin, bool &lastState) {
  bool now = digitalRead(pin);

  if (lastState == HIGH && now == LOW && millis() - lastDebounce > DEBOUNCE_DELAY) {
    lastDebounce = millis();
    lastActivityMs = millis();
    lastState = now;
    return true;
  }
  lastState = now;
  return false;
}

void updateButtons() {
  if (bootSplashActive) return;

  if (pressed(BTN_UP, lastUp)) { Serial.println("BUTTON UP"); navigateMenu(-1); }
  if (pressed(BTN_DOWN, lastDown)) { Serial.println("BUTTON DOWN"); navigateMenu(1); }
  if (pressed(BTN_OK, lastOK)) handleOK();
  if (pressed(BTN_BACK, lastBack)) handleBack();
}

// ================= FINGERPRINT SCANNER ===================

void showAuthenticationResult(bool granted) {
  if (granted) {
    sessionActive = true;
    beginOperatorSession();
    setRelay(true);
    publishAccessEvent(true);
    deniedScreenStarted = 0;
    ledGranted();
    startBeep(true);

    Serial.println("[AUTH] ACCESS GRANTED");
    Serial.print("[AUTH] ID: ");
    Serial.println(matchedID);
    Serial.print("[AUTH] OPERATOR: ");
    Serial.println(activeOperatorName);
    Serial.print("[AUTH] CONFIDENCE: ");
    Serial.println(confidence);

  } else {
    sessionActive = false;
    activeOperatorName = "";
    publishAccessEvent(false);

    ledDenied();
    startBeep(false);

    Serial.println("[AUTH] ACCESS DENIED");
  }

  // Jalankan animasi sampai selesai
  slideAnimation(SCREEN_MAIN_A, SCREEN_MAIN_B, false);

  // Mulai timer setelah animasi selesai
  if (!granted) {
    deniedScreenStarted = millis();
    Serial.println("[AUTH] Denied screen timer started");
  }
}

void updateFingerprint() {
  if (!fingerOK) {
    ledSystemFailure();
    return;
  }

  if (currentScreen != SCREEN_MAIN_A || adminModeActive) return;

  unsigned long now = millis();
  if (now - lastFingerprintScan < FINGERPRINT_INTERVAL) return;

  lastFingerprintScan = now;

  uint32_t t0 = millis();
  uint8_t p = finger.getImage();
  uint32_t elapsed = millis() - t0;

  if (p != FINGERPRINT_NOFINGER) {
    lastActivityMs = millis();
    Serial.printf("[FP] getImage=%lu ms | status=%u\n", (unsigned long)elapsed, (unsigned int)p);
  }

  if (p == FINGERPRINT_NOFINGER) {
    if (waitingFingerRemoval) {
      waitingFingerRemoval = false;
      Serial.println("[FP] Finger removed; scanner ready");
      ledWaiting();
    }
    return;
  }

  if (waitingFingerRemoval) return;

  if (p != FINGERPRINT_OK) {
    Serial.print("[FP] GET IMAGE ERROR: "); Serial.println(p);
    waitingFingerRemoval = true;
    ledSystemFailure();
    startBeep(false);
    return;
  }

  Serial.println("[FP] Fingerprint captured");

  t0 = millis();
  p = finger.image2Tz();
  Serial.printf("[FP] image2Tz=%lu ms | status=%u\n", (unsigned long)(millis() - t0), (unsigned int)p);

  if (p != FINGERPRINT_OK) {
    Serial.print("[FP] IMAGE2TZ ERROR: "); Serial.println(p);
    waitingFingerRemoval = true;
    ledDenied();
    startBeep(false);
    return;
  }

  t0 = millis();
  p = finger.fingerFastSearch();
  Serial.printf("[FP] fingerFastSearch=%lu ms | status=%u\n", (unsigned long)(millis() - t0), (unsigned int)p);

  waitingFingerRemoval = true;

  if (p == FINGERPRINT_OK) {
    matchedID = finger.fingerID;
    confidence = finger.confidence;
    activeOperatorName = getOperatorName(matchedID);
    // All-state authentication: a valid fingerprint grants full access
    // regardless of ignition state. Ignition remains an independent input
    // used for telemetry and other system behavior.
    Serial.printf("[AUTH] Fingerprint matched; ignition=%s; granting full access\n",
      ignitionOn ? "ON" : "OFF");
    showAuthenticationResult(true);
  } else {
    if (p != FINGERPRINT_NOTFOUND) {
      Serial.print("[FP] SEARCH ERROR: "); Serial.println(p);
    }
    showAuthenticationResult(false);
  }
}

// ================= DEVICE INITIALIZATION =================

void initializeDevices() {
  Serial.println("Initializing peripherals...");

  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(100000);

  oledOK = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS);
  Serial.println(oledOK ? "OLED OK" : "OLED ERROR");

  rtcOK = rtc.begin();
  Serial.println(rtcOK ? "RTC OK" : "RTC ERROR");

  if (rtcOK && rtc.lostPower()) {
    Serial.println("WARNING: RTC lost power; set clock if required.");
  }

  FPSerial.begin(57600, SERIAL_8N1, FP_RX, FP_TX);

  finger.begin(57600);
  fingerOK = finger.verifyPassword();
  Serial.println(fingerOK ? "FINGERPRINT OK" : "FINGERPRINT ERROR");
}

// ================= SETUP =================================

void setup() {
  Serial.begin(115200);
  delay(300);

  Serial.println();
  Serial.println("========================================");
  Serial.println("A.T.O.M. - Access, Tracking & Operation Monitoring");
  Serial.print("FIRMWARE VERSION: "); Serial.println(FIRMWARE_VERSION);
  Serial.print("DEVICE ID: "); Serial.println(DEVICE_ID);
  Serial.println("========================================");

  rgbLed.begin();
  rgbLed.setBrightness(40);
  rgbLed.clear();
  rgbLed.show();

  pinMode(BTN_UP, INPUT_PULLUP);
  pinMode(BTN_DOWN, INPUT_PULLUP);
  pinMode(BTN_OK, INPUT_PULLUP);
  pinMode(BTN_BACK, INPUT_PULLUP);

  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, BUZZER_OFF);

  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);
  relayActive = false;
  pinMode(IGNITION_SENSE_PIN, INPUT_PULLUP);
  ignitionOn = (digitalRead(IGNITION_SENSE_PIN) == LOW);
  ignitionRawLast = ignitionOn;
  ignitionRawChangedAt = millis();
  lastActivityMs = millis();

  initializeDevices();

  preferencesOK = operatorPrefs.begin("pc200ops", false);
  Serial.println(preferencesOK ? "OPERATOR NVS OK" : "OPERATOR NVS ERROR");
  if (preferencesOK) clearLegacyPlaceholderNames();

  mqttPreferencesOK = mqttPrefs.begin("atomicmqtt", false);
  Serial.println(mqttPreferencesOK ? "MQTT NVS OK" : "MQTT NVS ERROR");
  if (mqttPreferencesOK) {
    mqttBrokerHost = mqttPrefs.getString("host", "192.168.0.128");
    mqttBrokerPort = (uint16_t)mqttPrefs.getUInt("port", 1883);
    mqttTlsBrokerHost = mqttPrefs.getString("tlshost", "188.166.240.184");
    mqttTlsBrokerPort = (uint16_t)mqttPrefs.getUInt("tlsport", 8883);
    mqttUsername = mqttPrefs.getString("user", "atomic_device_001");
    mqttPassword = mqttPrefs.getString("password", "");
    mqttHasCredentials = mqttBrokerHost.length() && mqttUsername.length() && mqttPassword.length();
    if (mqttHasCredentials) Serial.println("[MQTT] Saved broker settings found");
  }
  // ESP-MQTT configures a 512-byte buffer for each transport.

  clockPreferencesOK = clockPrefs.begin("atomicclock", false);
  if (clockPreferencesOK) clockAutoSync = clockPrefs.getBool("auto", true);
  Serial.printf("[CLOCK] Mode: %s\n", clockAutoSync ? "AUTO NTP" : "MANUAL");

  wifiPreferencesOK = wifiPrefs.begin("atomicwifi", false);
  Serial.println(wifiPreferencesOK ? "WI-FI NVS OK" : "WI-FI NVS ERROR");
  if (wifiPreferencesOK) {
    wifiConfiguredSsid = wifiPrefs.getString("ssid", "");
    wifiConfiguredPassword = wifiPrefs.getString("password", "");
    wifiHasCredentials = wifiConfiguredSsid.length() > 0;
    if (wifiHasCredentials) {
      Serial.println("[WIFI] Saved router credentials found; starting STA connection");
      beginWifiConnection();
    }
  }

  if (fingerOK) ledWaiting();
  else ledSystemFailure();

  Serial.println("----------------------------------------");
  Serial.println("SYSTEM READY");
  Serial.println("BOOT LOGO");
  Serial.println("----------------------------------------");

  currentScreen = SCREEN_LOGO;
  bootSplashStarted = millis();

  if (oledOK) showCurrentScreen();
}

// ================= MAIN LOOP =============================

void loop() {
  unsigned long now = millis();

  if (bootSplashActive && now - bootSplashStarted >= BOOT_SPLASH_DURATION) {
    bootSplashActive = false;
    currentScreen = SCREEN_MAIN_A;
    menuIndex = 0;
    screenDirty = true;
    Serial.println("[UI] MAIN MENU");
  }

  updateButtons();
  updateIgnition();
  updateWifiConnection();
  updateClockSync();
  updateMqtt();
  if (adminModeActive) updateAdminMode();
  else updateFingerprint();
  updateBuzzer();

  if (
    currentScreen == SCREEN_MAIN_B &&
    !sessionActive &&
    deniedScreenStarted != 0 &&
    millis() - deniedScreenStarted >= DENIED_SCREEN_DURATION
  ) {
    deniedScreenStarted = 0;
    Serial.println("[AUTH] Denied screen timeout");
    slideAnimation(SCREEN_MAIN_B, SCREEN_MAIN_A, true);
    menuIndex = 0;
  }

  static unsigned long lastClockRefresh = 0;
  if (
    (currentScreen == SCREEN_MAIN_A || currentScreen == SCREEN_MAIN_B || currentScreen == SCREEN_CLOCK_B) &&
    now - lastClockRefresh >= 1000
  ) {
    lastClockRefresh = now;
    screenDirty = true;
  }

  if (screenDirty) showCurrentScreen();
  updateAutoSleep();
}
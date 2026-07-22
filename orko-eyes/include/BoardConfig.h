#pragma once

// Hosyond / LCDWiki ES3C28P (ESP32-S3 2.8" IPS capacitive)

static constexpr int LCD_WIDTH  = 240;
static constexpr int LCD_HEIGHT = 320;

static constexpr int PIN_LCD_CS  = 10;
static constexpr int PIN_LCD_SCK = 12;
static constexpr int PIN_LCD_MOSI = 11;
static constexpr int PIN_LCD_MISO = 13;
static constexpr int PIN_LCD_DC  = 46;
static constexpr int PIN_LCD_BL  = 45;
// LCD RST is tied to ESP32 EN — do not drive a separate GPIO

static constexpr int PIN_TOUCH_SDA = 16;
static constexpr int PIN_TOUCH_SCL = 15;
static constexpr int PIN_TOUCH_INT = 17;
static constexpr int PIN_TOUCH_RST = 18;

static constexpr int PIN_RGB_LED = 42;

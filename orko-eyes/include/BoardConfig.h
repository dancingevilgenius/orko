#pragma once

#include <stdint.h>

// Hosyond / LCDWiki ES3C28P (ESP32-S3 2.8" IPS capacitive)
// Full board capabilities (audio, mic, SD, battery, expansion I/O, wireless):
// see docs/HARDWARE.md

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

static constexpr int TOUCH_I2C_PORT = 0;
static constexpr uint8_t TOUCH_I2C_ADDR = 0x38;
static constexpr uint32_t TOUCH_I2C_FREQ = 400000;

// FT6336 power mode register. Monitor scans at a reduced rate but still drives
// INT, and the chip promotes itself back to Active on the first contact.
static constexpr uint8_t FT6336_PMODE_REG = 0xA5;
static constexpr uint8_t FT6336_PMODE_ACTIVE = 0x00;
static constexpr uint8_t FT6336_PMODE_MONITOR = 0x01;

// Shared I2C bus (touch + Qwiic accessories)
static constexpr int PIN_I2C_SDA = PIN_TOUCH_SDA;
static constexpr int PIN_I2C_SCL = PIN_TOUCH_SCL;

static constexpr int PIN_RGB_LED = 42;

// ILI9341 IPS on ES3C28P inverts RGB565 channels; pre-invert logical colors before draw.
static constexpr uint16_t invert565(uint16_t c) {
  return ((31 - (c >> 11)) << 11) | ((63 - ((c >> 5) & 0x3F)) << 5) | (31 - (c & 0x1F));
}

static constexpr uint16_t panelColor(uint16_t logical565) {
  return invert565(logical565);
}

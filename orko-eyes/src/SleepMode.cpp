#include "SleepMode.h"

#include <Arduino.h>
#include <driver/gpio.h>
#include <esp_sleep.h>

#include "BoardConfig.h"
#include "OrkoDisplay.h"
#include "TouchGesture.h"

namespace {

constexpr uint32_t kFadeMs = 260;
constexpr uint8_t kFadeSteps = 24;

// ILI9341 wants 120ms either side of SLPIN/SLPOUT before it accepts commands.
constexpr uint32_t kPanelSettleMs = 120;

// How long to keep sampling after an INT wake before giving up on the gesture.
// A deliberate swipe finishes well inside this.
constexpr uint32_t kGestureWindowMs = 1200;
// A wake with no contact at all (line noise, a USB event) is dismissed here so
// the hold loop does not stay awake for the full gesture window.
constexpr uint32_t kNoContactMs = 60;
constexpr uint32_t kPollMs = 12;

// INT is held low for as long as a finger is down, and light sleep returns
// immediately while it is. Wait for the release rather than thrash.
constexpr uint32_t kReleaseTimeoutMs = 5000;
constexpr uint32_t kReleasePollMs = 20;

// Clock for the brief awake windows inside the hold loop. 80MHz is the lowest
// step that keeps the PLL — and with it the USB peripheral — alive.
constexpr uint32_t kSleepCpuMhz = 80;
constexpr uint32_t kAwakeCpuMhz = 240;

}  // namespace

void SleepMode::begin(OrkoDisplay* display, uint8_t awakeBrightness) {
  _display = display;
  _brightness = awakeBrightness;
}

void SleepMode::fadeBacklight(uint8_t from, uint8_t to) {
  for (uint8_t step = 1; step <= kFadeSteps; ++step) {
    const int32_t level =
        (int32_t)from + ((int32_t)to - (int32_t)from) * step / kFadeSteps;
    _display->setBacklight((uint8_t)level);
    delay(kFadeMs / kFadeSteps);
  }
  _display->setBacklight(to);
}

void SleepMode::restoreBacklight() {
  fadeBacklight(0, _brightness);
}

void SleepMode::waitForRelease() {
  const uint32_t startMs = millis();
  while (digitalRead(PIN_TOUCH_INT) == LOW) {
    if (millis() - startMs > kReleaseTimeoutMs) return;
    delay(kReleasePollMs);
  }
}

bool SleepMode::readSwipeUp(TouchGesture& gesture) {
  gesture.reset();
  const uint32_t wokeMs = millis();
  bool sawTouch = false;

  for (;;) {
    const uint32_t now = millis();
    if ((now - wokeMs) > (sawTouch ? kGestureWindowMs : kNoContactMs)) {
      return false;
    }

    int16_t x = 0;
    int16_t y = 0;
    const bool touching = _display->getTouch(&x, &y) != 0;
    if (touching) sawTouch = true;
    if (gesture.update(touching, x, y, now) == TouchGesture::Swipe::Up) {
      return true;
    }
    if (sawTouch && !touching) return false;  // lifted, and it was not a swipe up

    delay(kPollMs);
  }
}

void SleepMode::run(TouchGesture& gesture) {
  const uint32_t enteredMs = millis();

  fadeBacklight(_brightness, 0);
  // SLPIN stops the panel oscillator, booster and gate driver. Its framebuffer
  // survives, so the closed lid is still on the glass when we come back.
  _display->panelSleep();
  delay(kPanelSettleMs);
  _display->setTouchPowerMode(FT6336_PMODE_MONITOR);

  // Nothing drives the status LED, so it sits at whatever it powered up with.
  // Blank it rather than leave a milliamp lit for the whole nap.
  neopixelWrite(PIN_RGB_LED, 0, 0, 0);

  // The FT5x06 driver runs the chip in INT-polling mode, where INT is a level
  // rather than a pulse, so "low" means exactly "someone is on the glass".
  pinMode(PIN_TOUCH_INT, INPUT_PULLUP);
  gpio_wakeup_enable((gpio_num_t)PIN_TOUCH_INT, GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
  // Flash and PSRAM keep their supply: their contents are what we resume into.
  esp_sleep_pd_config(ESP_PD_DOMAIN_VDDSDIO, ESP_PD_OPTION_ON);

  setCpuFrequencyMhz(kSleepCpuMhz);
  Serial.flush();

  gesture.reset();
  for (;;) {
    waitForRelease();
    esp_light_sleep_start();
    if (readSwipeUp(gesture)) break;
  }

  setCpuFrequencyMhz(kAwakeCpuMhz);
  gpio_wakeup_disable((gpio_num_t)PIN_TOUCH_INT);
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);

  _display->setTouchPowerMode(FT6336_PMODE_ACTIVE);
  _display->panelWake();
  delay(kPanelSettleMs);

  _lastDurationMs = millis() - enteredMs;
}

#include <Arduino.h>
#include "OrkoDisplay.h"
#include "CartoonEye.h"
#include "BoardConfig.h"
#include "EyeSync.h"
#include "BuildInfo.h"

#if ORKO_ENABLE_EXTERNAL_INPUT
#include "input/InputRouter.h"
#include "input/BleHidGamepadSource.h"
#include "input/QwiicJoystickSource.h"
#endif

OrkoDisplay display;
lgfx::LGFX_Sprite canvas(&display);
CartoonEye eye;
EyeSync eyeSync;
bool useCanvas = false;

#if ORKO_ENABLE_EXTERNAL_INPUT
InputRouter inputs;
BleHidGamepadSource blePad;
QwiicJoystickSource qwiicStick;
bool prevBlinkPressed = false;
#endif

static void showBootSplash(lgfx::LovyanGFX& dst) {
  dst.fillScreen(panelColor(0x0000));
  dst.setFont(&fonts::Font4);
  dst.setTextSize(1);
  dst.setTextColor(panelColor(0xFFFF), panelColor(0x0000));
  dst.setTextWrap(true);
  dst.setCursor(8, 28);
  dst.println("Build");
  dst.println(ORKO_BUILD_DATE);
  dst.println();
  dst.println("Commit");
  dst.println(ORKO_GIT_COMMIT_MSG);

  Serial.printf("Boot splash: %s | %s\n", ORKO_BUILD_DATE, ORKO_GIT_COMMIT_MSG);
  delay(10000);
  dst.fillScreen(panelColor(0x0000));
}

void setup() {
  Serial.begin(115200);
  delay(200);

  display.init();
  display.setRotation(2);  // portrait 180°; matches current LCD mount
  display.setBrightness(200);
  display.fillScreen(panelColor(TFT_BLACK));
  showBootSplash(display);

  canvas.setColorDepth(16);
  useCanvas = canvas.createSprite(LCD_WIDTH, LCD_HEIGHT);
  if (!useCanvas) {
    Serial.println("Full-frame sprite alloc failed; drawing direct to panel");
  }

  randomSeed(esp_random());
  eye.begin(LCD_WIDTH, LCD_HEIGHT);
  eyeSync.begin();

#if ORKO_ENABLE_EXTERNAL_INPUT
  // Controllers only when explicitly enabled (see platformio.ini).
  inputs.add(&blePad);
  inputs.add(&qwiicStick);
  inputs.begin();
  Serial.println("orko-eyes ready (external input ON)");
#else
  Serial.println("orko-eyes ready (external input OFF)");
#endif
}

void loop() {
  const uint32_t now = millis();

  if (!eye.remoteControl()) {
#if ORKO_ENABLE_EXTERNAL_INPUT
    inputs.update();
    const InputState in = inputs.read();
    if (in.present && in.active) {
      const float screenX = (LCD_WIDTH * 0.5f) + in.lookX * (LCD_WIDTH * 0.42f);
      const float screenY = (LCD_HEIGHT * 0.5f) + in.lookY * (LCD_HEIGHT * 0.42f);
      eye.lookAt(screenX, screenY, true);
      if (in.blinkPressed && !prevBlinkPressed) {
        eye.triggerBlink();
      }
    } else {
      int16_t tx = 0, ty = 0;
      eye.lookAt((float)tx, (float)ty, display.getTouch(&tx, &ty));
    }
    prevBlinkPressed = in.blinkPressed;
#else
    int16_t tx = 0, ty = 0;
    eye.lookAt((float)tx, (float)ty, display.getTouch(&tx, &ty));
#endif
  }

  eye.update(now);
  eyeSync.update(eye);

  // Smallest catchlight: warm white until peer seen, then red=leader / blue=follower
  // (elected by lower BLE MAC). Slow blink while waiting, fast while scanning /
  // connecting, solid once linked.
  uint16_t statusColor = panelColor(0xFFDE);  // unknown role
  if (eyeSync.roleKnown()) {
    statusColor = eyeSync.isLeader() ? panelColor(0xF800) : panelColor(0x001F);
  }
  CartoonEye::StatusBlink statusBlink = CartoonEye::StatusBlink::Slow;
  if (eyeSync.connected()) {
    statusBlink = CartoonEye::StatusBlink::Solid;
  } else if (eyeSync.isPairing()) {
    statusBlink = CartoonEye::StatusBlink::Fast;
  }
  eye.setStatusIndicator(statusColor, statusBlink);

  if (useCanvas) {
    eye.draw(canvas);
    canvas.pushSprite(0, 0);
  } else {
    eye.draw(display);
  }

  delay(16);
}

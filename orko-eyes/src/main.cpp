#include <Arduino.h>
#include "OrkoDisplay.h"
#include "CartoonEye.h"
#include "BoardConfig.h"

OrkoDisplay display;
lgfx::LGFX_Sprite canvas(&display);
CartoonEye eye;
bool useCanvas = false;

void setup() {
  Serial.begin(115200);
  delay(200);

  display.init();
  display.setRotation(0);  // portrait; USB toward bottom on ES3C28P
  display.setBrightness(200);
  display.fillScreen(panelColor(TFT_BLACK));

  canvas.setColorDepth(16);
  useCanvas = canvas.createSprite(LCD_WIDTH, LCD_HEIGHT);
  if (!useCanvas) {
    Serial.println("Full-frame sprite alloc failed; drawing direct to panel");
  }

  randomSeed(esp_random());
  eye.begin(LCD_WIDTH, LCD_HEIGHT);

  Serial.println("orko-eyes ready");
}

void loop() {
  const uint32_t now = millis();

  int16_t tx = 0, ty = 0;
  eye.lookAt((float)tx, (float)ty, display.getTouch(&tx, &ty));
  eye.update(now);

  if (useCanvas) {
    eye.draw(canvas);
    canvas.pushSprite(0, 0);
  } else {
    eye.draw(display);
  }

  delay(16);
}

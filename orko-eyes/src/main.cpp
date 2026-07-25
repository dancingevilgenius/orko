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
lgfx::LGFX_Sprite spinSprite(&display);
CartoonEye eye;
EyeSync eyeSync;
bool useCanvas = false;
bool spinReady = false;

#if ORKO_ENABLE_EXTERNAL_INPUT
InputRouter inputs;
BleHidGamepadSource blePad;
QwiicJoystickSource qwiicStick;
bool prevBlinkPressed = false;
#endif

// On-screen pairing progress (full-screen text until link is up).
enum class PairUi : uint8_t {
  Looking,
  PeerFound,
  RoleElected,
  Paired,
  Done,
};

static PairUi pairUi = PairUi::Looking;
static PairUi pairUiDrawn = PairUi::Done;  // force first draw
static uint32_t pairUiSinceMs = 0;
static constexpr uint32_t kPairMsgMs = 2000;

static constexpr int kSpinSize = 96;
static constexpr int kSpinCx = LCD_WIDTH / 2;
static constexpr int kSpinCy = 210;
static constexpr int kSpinClear = 140;  // covers rotated corners
static constexpr uint32_t kSpinPeriodMs = 2500;

static void buildSpinSprite() {
  spinSprite.setColorDepth(16);
  if (!spinSprite.createSprite(kSpinSize, kSpinSize)) {
    Serial.println("Spin sprite alloc failed");
    spinReady = false;
    return;
  }
  spinSprite.fillScreen(panelColor(0x0000));
  // Centered static eye: no blink animation, no status catchlight.
  const float savedLookX = eye.lookX();
  const float savedLookY = eye.lookY();
  const float savedBlink = eye.blink();
  eye.applyRemote(0.0f, 0.0f, 0.0f);
  eye.drawAt(spinSprite, kSpinSize * 0.5f, kSpinSize * 0.5f, 34.0f, false);
  eye.applyRemote(savedLookX, savedLookY, savedBlink);
  spinSprite.setPivot(kSpinSize * 0.5f, kSpinSize * 0.5f);
  spinReady = true;
}

static void drawPairStatus(lgfx::LovyanGFX& dst, PairUi phase, bool isLeader) {
  dst.fillScreen(panelColor(0x0000));
  dst.setFont(&fonts::Font4);
  dst.setTextSize(1);
  dst.setTextColor(panelColor(0xFFFF), panelColor(0x0000));
  dst.setTextWrap(true);
  dst.setCursor(8, 48);

  switch (phase) {
    case PairUi::Looking:
      dst.println("Looking for");
      dst.println("other eye...");
      break;
    case PairUi::PeerFound:
      dst.println("Peer found");
      break;
    case PairUi::RoleElected:
      dst.println("Role:");
      dst.println(isLeader ? "MASTER" : "SLAVE");
      break;
    case PairUi::Paired:
      dst.println("Paired!");
      break;
    case PairUi::Done:
      break;
  }
}

static void drawLookingSpinner(uint32_t now) {
  if (!spinReady) return;
  const int clearX = kSpinCx - kSpinClear / 2;
  const int clearY = kSpinCy - kSpinClear / 2;
  display.fillRect(clearX, clearY, kSpinClear, kSpinClear, panelColor(0x0000));
  const float angle = (now % kSpinPeriodMs) * (360.0f / (float)kSpinPeriodMs);
  spinSprite.pushRotateZoom(&display, (float)kSpinCx, (float)kSpinCy, angle, 1.0f, 1.0f);
}

static void updatePairUi(const EyeSync& sync, uint32_t now) {
  switch (pairUi) {
    case PairUi::Looking:
      if (sync.roleKnown()) {
        pairUi = PairUi::PeerFound;
        pairUiSinceMs = now;
      }
      break;
    case PairUi::PeerFound:
      if (now - pairUiSinceMs >= kPairMsgMs) {
        pairUi = PairUi::RoleElected;
        pairUiSinceMs = now;
      }
      break;
    case PairUi::RoleElected:
      // Keep role on screen briefly, then wait for the BLE link.
      if (sync.connected() && (now - pairUiSinceMs >= kPairMsgMs)) {
        pairUi = PairUi::Paired;
        pairUiSinceMs = now;
      }
      break;
    case PairUi::Paired:
      if (now - pairUiSinceMs >= kPairMsgMs) {
        pairUi = PairUi::Done;
        pairUiDrawn = PairUi::Looking;  // force clear on next draw path
      }
      break;
    case PairUi::Done:
      if (!sync.connected()) {
        pairUi = PairUi::Looking;
        pairUiSinceMs = now;
      }
      break;
  }
}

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
  buildSpinSprite();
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
  updatePairUi(eyeSync, now);

  // Full-screen pairing text until the link is confirmed; then eye only.
  if (pairUi != PairUi::Done) {
    if (pairUi != pairUiDrawn) {
      pairUiDrawn = pairUi;
      drawPairStatus(display, pairUi, eyeSync.isLeader());
      Serial.printf("Pair UI: phase=%u leader=%d connected=%d\n",
                    (unsigned)pairUi, (int)eyeSync.isLeader(), (int)eyeSync.connected());
    }
    if (pairUi == PairUi::Looking) {
      // Text stays static; only the spinner region is redrawn/rotated.
      drawLookingSpinner(now);
    }
    delay(16);
    return;
  }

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

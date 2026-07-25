#include <Arduino.h>
#include <esp_system.h>
#include <string.h>
#include "OrkoDisplay.h"
#include "CartoonEye.h"
#include "BoardConfig.h"
#include "EyeSync.h"
#include "SleepMode.h"
#include "TouchGesture.h"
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
TouchGesture gesture;
SleepMode sleepMode;
bool useCanvas = false;
bool spinReady = false;

static constexpr uint8_t kAwakeBrightness = 200;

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
static uint32_t pairUiSinceMs = 0;
static constexpr uint32_t kPairMsgMs = 2000;

// ---- Queued diagnostics -----------------------------------------------------
// BLE callbacks run on the NimBLE host task, so messages are queued under a
// spinlock and revealed one at a time by the render loop. Nothing flashes past:
// each line stays up for at least kMsgDwellMs.
static constexpr uint8_t kMsgLen = 40;
static constexpr uint8_t kMsgQueueLen = 24;
static constexpr uint8_t kMsgVisible = 7;
static constexpr uint32_t kMsgDwellMs = 1200;

static char msgQueue[kMsgQueueLen][kMsgLen];
static uint8_t msgHead = 0;
static uint8_t msgTail = 0;
static char msgLastQueued[kMsgLen] = {};
static portMUX_TYPE msgMux = portMUX_INITIALIZER_UNLOCKED;

static char msgLines[kMsgVisible][kMsgLen];
static uint8_t msgLineCount = 0;
static uint32_t msgLastRevealMs = 0;

static void pushMessage(const char* text) {
  if (!text || !*text) return;
  portENTER_CRITICAL(&msgMux);
  if (strncmp(msgLastQueued, text, kMsgLen - 1) != 0) {
    const uint8_t next = (uint8_t)((msgHead + 1) % kMsgQueueLen);
    if (next == msgTail) {
      msgTail = (uint8_t)((msgTail + 1) % kMsgQueueLen);  // drop oldest pending
    }
    strncpy(msgQueue[msgHead], text, kMsgLen - 1);
    msgQueue[msgHead][kMsgLen - 1] = '\0';
    strncpy(msgLastQueued, text, kMsgLen - 1);
    msgLastQueued[kMsgLen - 1] = '\0';
    msgHead = next;
  }
  portEXIT_CRITICAL(&msgMux);
}

static void revealDueMessage(uint32_t now) {
  if (now - msgLastRevealMs < kMsgDwellMs) return;

  char line[kMsgLen];
  bool have = false;
  portENTER_CRITICAL(&msgMux);
  if (msgTail != msgHead) {
    memcpy(line, msgQueue[msgTail], kMsgLen);
    msgTail = (uint8_t)((msgTail + 1) % kMsgQueueLen);
    have = true;
  }
  portEXIT_CRITICAL(&msgMux);
  if (!have) return;

  if (msgLineCount < kMsgVisible) {
    memcpy(msgLines[msgLineCount++], line, kMsgLen);
  } else {
    for (uint8_t i = 1; i < kMsgVisible; ++i) {
      memcpy(msgLines[i - 1], msgLines[i], kMsgLen);
    }
    memcpy(msgLines[kMsgVisible - 1], line, kMsgLen);
  }
  msgLastRevealMs = now;
}

// ---- Search spinner ---------------------------------------------------------
// A static eye rendered once into a sprite, then rotated each frame. Sits below
// the message log so longer diagnostics have room.
static constexpr int kSpinSize = 88;
static constexpr int kSpinCx = LCD_WIDTH / 2;
static constexpr int kSpinCy = 250;
static constexpr uint32_t kSpinPeriodMs = 2000;

static constexpr int kLogTop = 68;
static constexpr int kLogLineH = 16;

static void buildSpinSprite() {
  spinSprite.setColorDepth(16);
  if (!spinSprite.createSprite(kSpinSize, kSpinSize)) {
    Serial.println("Spinner sprite alloc failed");
    return;
  }
  spinSprite.fillScreen(panelColor(0x0000));
  // Centered, unblinking, no pairing catchlight — rotation supplies the motion.
  eye.applyRemote(0.0f, 0.0f, 0.0f);
  eye.drawAt(spinSprite, kSpinSize * 0.5f, kSpinSize * 0.5f, 32.0f, false);
  spinSprite.setPivot(kSpinSize * 0.5f, kSpinSize * 0.5f);
  spinReady = true;
}

static void renderPairScreen(lgfx::LovyanGFX& dst, PairUi phase, bool isLeader, uint32_t now) {
  dst.fillScreen(panelColor(0x0000));
  dst.setTextColor(panelColor(0xFFFF), panelColor(0x0000));
  dst.setTextWrap(false);

  dst.setFont(&fonts::Font4);
  dst.setTextSize(1);
  dst.setCursor(8, 6);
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

  if (phase != PairUi::Paired) {
    dst.setFont(&fonts::Font2);
    for (uint8_t i = 0; i < msgLineCount; ++i) {
      dst.setCursor(6, kLogTop + i * kLogLineH);
      dst.print(msgLines[i]);
    }

    if (spinReady) {
      const float angle = (now % kSpinPeriodMs) * (360.0f / (float)kSpinPeriodMs);
      spinSprite.pushRotateZoom(&dst, (float)kSpinCx, (float)kSpinCy, angle, 1.0f, 1.0f);
    }
  }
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
      }
      break;
    case PairUi::Done:
      // Terminal on purpose: once the eyes have met, a dropped link re-pairs
      // silently behind the eye rather than throwing the boot screens back up.
      break;
  }
}

// Why the chip came up. Distinguishes a firmware crash from a host/USB reset or
// a power dip, which the serial log cannot show once the link itself resets.
static const char* resetReasonName() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "power-on";
    case ESP_RST_EXT:       return "external pin";
    case ESP_RST_SW:        return "software";
    case ESP_RST_PANIC:     return "PANIC/crash";
    case ESP_RST_INT_WDT:   return "int watchdog";
    case ESP_RST_TASK_WDT:  return "task watchdog";
    case ESP_RST_WDT:       return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep sleep";
    case ESP_RST_BROWNOUT:  return "BROWNOUT";
    case ESP_RST_SDIO:      return "sdio";
    default:                return "unknown";
  }
}

static void showBootSplash(lgfx::LovyanGFX& dst, const char* resetReason) {
  dst.fillScreen(panelColor(0x0000));
  dst.setFont(&fonts::Font4);
  dst.setTextSize(1);
  dst.setTextColor(panelColor(0xFFFF), panelColor(0x0000));
  dst.setTextWrap(true);
  dst.setCursor(8, 16);
  dst.println("Reset:");
  dst.println(resetReason);
  dst.println();
  dst.println("Build");
  dst.println(ORKO_BUILD_DATE);
  dst.println();
  dst.println(ORKO_GIT_COMMIT_MSG);

  Serial.printf("Boot: reset=%s heap=%lu | %s | %s\n", resetReason,
                (unsigned long)esp_get_free_heap_size(), ORKO_BUILD_DATE,
                ORKO_GIT_COMMIT_MSG);
  delay(10000);
  dst.fillScreen(panelColor(0x0000));
}

static void renderEye() {
  if (useCanvas) {
    eye.draw(canvas);
    canvas.pushSprite(0, 0);
  } else {
    eye.draw(display);
  }
}

// Drives the lid straight from here rather than through the blink schedule: the
// eye has to end up fully shut and stay shut, which a blink will not do.
static void animateLid(bool closing) {
  static constexpr uint32_t kLidMs = 420;
  const uint32_t startMs = millis();
  for (;;) {
    const uint32_t elapsed = millis() - startMs;
    if (elapsed >= kLidMs) break;
    const float t = (float)elapsed / (float)kLidMs;
    eye.applyRemote(0.0f, 0.0f, closing ? t : 1.0f - t);
    renderEye();
  }
  eye.applyRemote(0.0f, 0.0f, closing ? 1.0f : 0.0f);
  renderEye();
}

// Swipe down. Closes the eye, drops everything that draws current, and blocks
// until a swipe up comes back through the touch controller.
static void enterSleep() {
  Serial.println("Sleep: swipe down");
  animateLid(true);
  eyeSync.end();

  sleepMode.run(gesture);

  Serial.printf("Wake: swipe up after %lums\n",
                (unsigned long)sleepMode.lastDurationMs());
  // Panel is back but dark, so put the closed lid up before the light: the eye
  // opens from where it fell asleep instead of flashing a stale frame.
  renderEye();
  sleepMode.restoreBacklight();
  animateLid(false);
  eyeSync.begin();
}

void setup() {
  Serial.begin(115200);
  delay(200);

  const char* resetReason = resetReasonName();

  display.init();
  display.setRotation(2);  // portrait 180°; matches current LCD mount
  display.setBrightness(kAwakeBrightness);
  display.fillScreen(panelColor(TFT_BLACK));
  showBootSplash(display, resetReason);
  sleepMode.begin(&display, kAwakeBrightness);

  canvas.setColorDepth(16);
  useCanvas = canvas.createSprite(LCD_WIDTH, LCD_HEIGHT);
  if (!useCanvas) {
    Serial.println("Full-frame sprite alloc failed; drawing direct to panel");
  }

  randomSeed(esp_random());
  eye.begin(LCD_WIDTH, LCD_HEIGHT);
  buildSpinSprite();

  eyeSync.setLogSink(pushMessage);
  // Keep the restart cause on the pairing screen too, in case the splash was
  // missed: a repeat offender shows up here every time it comes back.
  {
    char line[kMsgLen];
    snprintf(line, sizeof(line), "Reset: %s", resetReason);
    pushMessage(line);
  }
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

  // Polled every frame even when a controller or the peer is driving the gaze:
  // the swipe recognizer is the only way into sleep.
  int16_t tx = 0, ty = 0;
  const bool touching = display.getTouch(&tx, &ty) != 0;
  if (gesture.update(touching, tx, ty, now) == TouchGesture::Swipe::Down) {
    enterSleep();
    return;
  }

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
      eye.lookAt((float)tx, (float)ty, touching);
    }
    prevBlinkPressed = in.blinkPressed;
#else
    eye.lookAt((float)tx, (float)ty, touching);
#endif
  }

  eye.update(now);
  eyeSync.update(eye);
  // Unlinked eyes would each wander on their own, so park them centered and
  // still until the link is back. The catchlight keeps reporting sync state.
  eye.setHold(!eyeSync.connected());
  updatePairUi(eyeSync, now);

  // Pairing screen composited off-screen and blitted once, so text and spinner
  // never flicker.
  if (pairUi != PairUi::Done) {
    revealDueMessage(now);
    if (useCanvas) {
      renderPairScreen(canvas, pairUi, eyeSync.isLeader(), now);
      canvas.pushSprite(0, 0);
    } else {
      renderPairScreen(display, pairUi, eyeSync.isLeader(), now);
    }
    delay(16);
    return;
  }

  // Smallest catchlight: warm white until peer seen, then red=leader / blue=follower
  // (elected by lower BLE MAC). Slow blink while waiting, fast while scanning /
  // connecting, solid once linked.
  uint16_t statusColor = panelColor(0xFFDE);  // unknown role
  if (eyeSync.roleKnown()) {
    // Deliberately dim: this is a debug tell, not part of the look.
    statusColor = eyeSync.isLeader() ? panelColor(0x3800) : panelColor(0x001F);
  }
  CartoonEye::StatusBlink statusBlink = CartoonEye::StatusBlink::Slow;
  if (eyeSync.connected()) {
    statusBlink = CartoonEye::StatusBlink::Solid;
  } else if (eyeSync.isPairing()) {
    statusBlink = CartoonEye::StatusBlink::Fast;
  }
  eye.setStatusIndicator(statusColor, statusBlink);

  renderEye();

  // Frame rate bounds how tightly a shared blink instant can actually be shown,
  // so report it next to the link latency.
  static uint32_t frameCount = 0;
  static uint32_t frameWindowMs = 0;
  frameCount++;
  if (now - frameWindowMs >= 4000) {
    Serial.printf("Render: %lu fps, blink lead %lums, link %lums\n",
                  (unsigned long)(frameCount * 1000UL / (now - frameWindowMs)),
                  (unsigned long)CartoonEye::kBlinkLeadMs,
                  (unsigned long)eyeSync.linkLatencyMs());
    frameCount = 0;
    frameWindowMs = now;
  }

  // The panel push already paces this loop at ~30ms; an extra idle delay only
  // widens the window in which two eyes can be showing different lid positions.
  // Yield just long enough for the BLE host task.
  delay(1);
}

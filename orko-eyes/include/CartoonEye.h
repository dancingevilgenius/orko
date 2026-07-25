#pragma once

#include <LovyanGFX.hpp>
#include <stdint.h>
#include "BoardConfig.h"

// Procedural cartoon eye rendered into a sprite / canvas.
class CartoonEye {
 public:
  // Blink cadence for the small catchlight used as a pairing-status debug indicator.
  enum class StatusBlink : uint8_t { Slow, Fast, Solid };

  void begin(int width, int height);
  void update(uint32_t nowMs);
  void draw(lgfx::LovyanGFX& dst);
  // Draw at an explicit center/radius without clearing the destination.
  // showStatusDot=false omits the pairing catchlight (used by the search spinner).
  void drawAt(lgfx::LovyanGFX& dst, float cx, float cy, float eyeR, bool showStatusDot = true);

  // Optional: steer gaze toward a screen point (e.g. touch). Pass false to resume idle.
  void lookAt(float x, float y, bool active);

  // When true, update() does not advance local idle animation; use applyRemote().
  void setRemoteControl(bool on) { _remoteControl = on; }
  bool remoteControl() const { return _remoteControl; }
  void applyRemote(float lookX, float lookY, float blink);

  // Gaze only. The blink is driven by the shared schedule below so it is not
  // dragged behind by link latency.
  void applyRemoteGaze(float lookX, float lookY);

  // Blink starting at a specific local millisecond. Both eyes agree on the
  // instant, so each animates the same lid position at the same moment even
  // though their render frames are not aligned.
  void scheduleBlink(uint32_t atMs, uint16_t durationMs);
  bool blinkScheduled() const { return _blinkScheduled; }
  uint32_t blinkScheduledAtMs() const { return _blinkScheduledAtMs; }
  uint16_t blinkScheduledDurationMs() const { return _blinkScheduledDurationMs; }

  // How far ahead a blink is announced, giving the peer time to hear about it.
  static constexpr uint32_t kBlinkLeadMs = 180;

  // Start a blink on the next update (e.g. controller face button / stick click).
  void triggerBlink();

  // Hold a still, centered pose (no idle gaze, no new blinks). Used while the
  // pair is unlinked so two eyes cannot drift into mismatched motion.
  void setHold(bool on);
  bool held() const { return _hold; }

  // Color + blink the smallest pupil catchlight for sync debug (leader/follower).
  void setStatusIndicator(uint16_t color, StatusBlink blink);

  float lookX() const { return _lookX; }
  float lookY() const { return _lookY; }
  float blink() const { return _blink; }

 private:
  void pickNextLook(uint32_t nowMs);
  void pickNextBlink(uint32_t nowMs);
  void advanceBlink(uint32_t nowMs);
  void startScheduledBlink(uint32_t nowMs);
  float easeInOut(float t) const;

  int _w = 240;
  int _h = 320;

  float _cx = 120.0f;
  float _cy = 160.0f;
  float _eyeR = 108.0f;

  float _lookX = 0.0f;
  float _lookY = 0.0f;
  float _lookFromX = 0.0f;
  float _lookFromY = 0.0f;
  float _lookToX = 0.0f;
  float _lookToY = 0.0f;
  uint32_t _lookStartMs = 0;
  uint32_t _lookDurationMs = 400;
  uint32_t _nextLookMs = 0;

  bool _touchSteer = false;
  float _touchLookX = 0.0f;
  float _touchLookY = 0.0f;

  float _blink = 0.0f;  // 0 open .. 1 closed
  uint32_t _blinkStartMs = 0;
  uint32_t _blinkDurationMs = 160;
  uint32_t _nextBlinkMs = 0;
  bool _blinking = false;

  bool _blinkScheduled = false;
  uint32_t _blinkScheduledAtMs = 0;
  uint16_t _blinkScheduledDurationMs = 160;

  bool _remoteControl = false;
  bool _hold = false;

  uint16_t _statusColor = panelColor(0x3800);  // dim red until role is known
  StatusBlink _statusBlink = StatusBlink::Slow;
  bool statusDotVisible(uint32_t nowMs) const;

  // Logical palette — panelColor() compensates for IPS RGB565 inversion on this display.
  uint16_t _bg        = panelColor(0x0000);  // black
  uint16_t _sclera    = panelColor(0x0000);  // black eye base
  uint16_t _irisOuter = panelColor(0xFDE0);  // yellow (high R, mid-high G, no blue)
  uint16_t _irisInner = panelColor(0x4208);  // dark gray
  uint16_t _pupil     = panelColor(0x0000);  // black
  uint16_t _lid       = panelColor(0x0000);  // black
  uint16_t _highlight = panelColor(0xFFDE);  // warm catchlight on pupil
};

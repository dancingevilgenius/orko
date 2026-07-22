#pragma once

#include <LovyanGFX.hpp>
#include <stdint.h>

// Procedural cartoon eye rendered into a sprite / canvas.
class CartoonEye {
 public:
  void begin(int width, int height);
  void update(uint32_t nowMs);
  void draw(lgfx::LovyanGFX& dst);

  // Optional: steer gaze toward a screen point (e.g. touch). Pass false to resume idle.
  void lookAt(float x, float y, bool active);

 private:
  void pickNextLook(uint32_t nowMs);
  void pickNextBlink(uint32_t nowMs);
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

  // Palette — warm amber iris on near-black surround
  uint16_t _bg       = 0x1082;  // deep charcoal
  uint16_t _sclera   = 0xEF5D;  // off-white
  uint16_t _irisOuter = 0xC340; // amber
  uint16_t _irisInner = 0xFE60; // bright gold
  uint16_t _pupil    = 0x0000;
  uint16_t _lid      = 0x2945;  // dark lid
  uint16_t _highlight = 0xFFFF;
};

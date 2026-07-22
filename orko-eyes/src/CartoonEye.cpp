#include "CartoonEye.h"
#include <Arduino.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void CartoonEye::begin(int width, int height) {
  _w = width;
  _h = height;
  _cx = width * 0.5f;
  _cy = height * 0.5f;
  _eyeR = (width < height ? width : height) * 0.42f;

  uint32_t now = millis();
  pickNextLook(now);
  pickNextBlink(now);
}

float CartoonEye::easeInOut(float t) const {
  if (t < 0.0f) return 0.0f;
  if (t > 1.0f) return 1.0f;
  return t * t * (3.0f - 2.0f * t);
}

void CartoonEye::pickNextLook(uint32_t nowMs) {
  _lookFromX = _lookX;
  _lookFromY = _lookY;

  const float maxOff = 0.38f;
  if (random(100) < 35) {
    _lookToX = 0.0f;
    _lookToY = 0.0f;
  } else {
    _lookToX = ((random(2001) / 1000.0f) - 1.0f) * maxOff;
    _lookToY = ((random(2001) / 1000.0f) - 1.0f) * maxOff * 0.75f;
  }

  _lookStartMs = nowMs;
  _lookDurationMs = 280 + random(420);
  _nextLookMs = nowMs + _lookDurationMs + 400 + random(1800);
}

void CartoonEye::pickNextBlink(uint32_t nowMs) {
  _nextBlinkMs = nowMs + 1800 + random(4200);
}

void CartoonEye::lookAt(float x, float y, bool active) {
  _touchSteer = active;
  if (!active) return;

  float nx = (x - _cx) / _eyeR;
  float ny = (y - _cy) / _eyeR;
  float len = sqrtf(nx * nx + ny * ny);
  if (len > 1.0f) {
    nx /= len;
    ny /= len;
  }
  _touchLookX = nx * 0.42f;
  _touchLookY = ny * 0.42f;
}

void CartoonEye::update(uint32_t nowMs) {
  if (_touchSteer) {
    _lookX += (_touchLookX - _lookX) * 0.22f;
    _lookY += (_touchLookY - _lookY) * 0.22f;
  } else {
    if (nowMs >= _nextLookMs) {
      pickNextLook(nowMs);
    }
    float t = easeInOut((nowMs - _lookStartMs) / (float)_lookDurationMs);
    _lookX = _lookFromX + (_lookToX - _lookFromX) * t;
    _lookY = _lookFromY + (_lookToY - _lookFromY) * t;
  }

  if (!_blinking && nowMs >= _nextBlinkMs) {
    _blinking = true;
    _blinkStartMs = nowMs;
    _blinkDurationMs = 140 + random(80);
  }

  if (_blinking) {
    float u = (nowMs - _blinkStartMs) / (float)_blinkDurationMs;
    if (u >= 1.0f) {
      _blink = 0.0f;
      _blinking = false;
      pickNextBlink(nowMs);
      if (random(100) < 18) {
        _nextBlinkMs = nowMs + 120 + random(80);
      }
    } else if (u < 0.45f) {
      _blink = easeInOut(u / 0.45f);
    } else {
      _blink = 1.0f - easeInOut((u - 0.45f) / 0.55f);
    }
  }
}

void CartoonEye::draw(lgfx::LovyanGFX& dst) {
  dst.fillScreen(_bg);

  const int cx = (int)_cx;
  const int cy = (int)_cy;
  const int eyeR = (int)_eyeR;

  dst.fillCircle(cx, cy, eyeR + 10, _lid);
  dst.fillCircle(cx, cy, eyeR + 2, _sclera);

  const int irisR = (int)(eyeR * 0.52f);
  const int pupilR = (int)(eyeR * 0.22f);
  const int irisX = cx + (int)(_lookX * eyeR * 0.55f);
  const int irisY = cy + (int)(_lookY * eyeR * 0.55f);

  dst.fillCircle(irisX, irisY, irisR, _irisOuter);
  dst.fillCircle(irisX, irisY, (int)(irisR * 0.62f), _irisInner);

  for (int a = 0; a < 360; a += 18) {
    float rad = a * (float)M_PI / 180.0f;
    int x1 = irisX + (int)(cosf(rad) * irisR * 0.25f);
    int y1 = irisY + (int)(sinf(rad) * irisR * 0.25f);
    int x2 = irisX + (int)(cosf(rad) * irisR * 0.95f);
    int y2 = irisY + (int)(sinf(rad) * irisR * 0.95f);
    dst.drawLine(x1, y1, x2, y2, _irisOuter);
  }

  dst.fillCircle(irisX, irisY, pupilR, _pupil);

  const int hx = irisX - pupilR / 2 - 4;
  const int hy = irisY - pupilR / 2 - 6;
  const int hiBig = pupilR / 3 > 3 ? pupilR / 3 : 3;
  const int hiSmall = pupilR / 5 > 2 ? pupilR / 5 : 2;
  dst.fillCircle(hx, hy, hiBig, _highlight);
  dst.fillCircle(hx + pupilR / 2 + 2, hy + pupilR / 2 + 4, hiSmall, _highlight);

  if (_blink > 0.01f) {
    const int closePx = (int)(_blink * (eyeR * 2 + 8));
    const int topY = cy - eyeR - 4;
    const int botY = cy + eyeR + 4;

    dst.fillRect(cx - eyeR - 12, topY - 20, eyeR * 2 + 24, closePx / 2 + 20, _lid);
    dst.fillRect(cx - eyeR - 12, botY - closePx / 2, eyeR * 2 + 24, closePx / 2 + 20, _lid);

    if (_blink < 0.95f) {
      int slit = (int)((1.0f - _blink) * eyeR * 1.6f);
      if (slit < 2) slit = 2;
      dst.fillRoundRect(cx - eyeR - 2, cy - slit / 2, eyeR * 2 + 4, slit, slit / 2, _sclera);
      dst.setClipRect(cx - eyeR, cy - slit / 2, eyeR * 2, slit);
      dst.fillCircle(irisX, irisY, irisR, _irisOuter);
      dst.fillCircle(irisX, irisY, (int)(irisR * 0.62f), _irisInner);
      dst.fillCircle(irisX, irisY, pupilR, _pupil);
      dst.fillCircle(hx, hy, hiBig, _highlight);
      dst.clearClipRect();
    }
  }

  dst.drawCircle(cx, cy, eyeR + 1, _lid);
  dst.drawCircle(cx, cy, eyeR + 2, _bg);
}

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
  if (_remoteControl || _hold) return;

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

void CartoonEye::applyRemote(float lookX, float lookY, float blink) {
  _lookX = lookX;
  _lookY = lookY;
  if (blink < 0.0f) blink = 0.0f;
  if (blink > 1.0f) blink = 1.0f;
  _blink = blink;
  _blinking = blink > 0.01f;
}

void CartoonEye::applyRemoteGaze(float lookX, float lookY) {
  _lookX = lookX;
  _lookY = lookY;
}

void CartoonEye::scheduleBlink(uint32_t atMs, uint16_t durationMs) {
  if (_blinking) return;
  _blinkScheduled = true;
  _blinkScheduledAtMs = atMs;
  _blinkScheduledDurationMs = durationMs ? durationMs : 160;
}

void CartoonEye::startScheduledBlink(uint32_t nowMs) {
  if (!_blinkScheduled) return;

  const int32_t late = (int32_t)(nowMs - _blinkScheduledAtMs);
  if (late < 0) return;  // still ahead of the shared instant

  _blinkScheduled = false;
  if (_blinking) return;
  if (late >= (int32_t)_blinkScheduledDurationMs) return;  // arrived too late to play

  _blinking = true;
  // Anchor to the agreed instant rather than this frame, so a late frame shows
  // the blink already part-way through instead of restarting it.
  _blinkStartMs = _blinkScheduledAtMs;
  _blinkDurationMs = _blinkScheduledDurationMs;
}

void CartoonEye::triggerBlink() {
  if (_remoteControl || _hold || _blinking || _blinkScheduled) return;
  scheduleBlink(millis() + kBlinkLeadMs, 140 + random(80));
}

void CartoonEye::setHold(bool on) {
  if (_hold == on) return;
  _hold = on;
  if (on) {
    _touchSteer = false;
    _blinkScheduled = false;
    return;
  }
  // Resume idle animation from wherever the hold left the gaze.
  const uint32_t now = millis();
  _lookFromX = _lookX;
  _lookFromY = _lookY;
  _lookToX = _lookX;
  _lookToY = _lookY;
  _lookStartMs = now;
  _lookDurationMs = 1;
  _nextLookMs = now + 300;
  pickNextBlink(now);
}

void CartoonEye::setStatusIndicator(uint16_t color, StatusBlink blink) {
  _statusColor = color;
  _statusBlink = blink;
}

bool CartoonEye::statusDotVisible(uint32_t nowMs) const {
  if (_statusBlink == StatusBlink::Solid) return true;
  // Slow ~1 Hz, fast ~5 Hz — half-period on, half off.
  const uint32_t periodMs = (_statusBlink == StatusBlink::Fast) ? 200 : 1000;
  return ((nowMs / (periodMs / 2)) & 1u) == 0u;
}

void CartoonEye::advanceBlink(uint32_t nowMs) {
  if (!_blinking) return;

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

void CartoonEye::update(uint32_t nowMs) {
  if (_remoteControl) {
    // Gaze is streamed from the leader, but the blink plays from the shared
    // schedule locally so it is not delayed by the radio round trip.
    startScheduledBlink(nowMs);
    advanceBlink(nowMs);
    return;
  }

  if (_hold) {
    // Settle to center and start no new motion; an in-flight blink still
    // finishes so the lid cannot stick part-closed.
    _lookX += (0.0f - _lookX) * 0.15f;
    _lookY += (0.0f - _lookY) * 0.15f;
    advanceBlink(nowMs);
    return;
  }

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

  // Announce the blink ahead of time instead of starting it now: the peer needs
  // those milliseconds to hear about it and close its lid on the same beat.
  if (!_blinking && !_blinkScheduled && nowMs >= _nextBlinkMs) {
    scheduleBlink(nowMs + kBlinkLeadMs, 140 + random(80));
  }

  startScheduledBlink(nowMs);
  advanceBlink(nowMs);
}

void CartoonEye::draw(lgfx::LovyanGFX& dst) {
  dst.fillScreen(_bg);
  drawAt(dst, _cx, _cy, _eyeR);
}

void CartoonEye::drawAt(lgfx::LovyanGFX& dst, float cxF, float cyF, float eyeRF, bool showStatusDot) {
  const int cx = (int)cxF;
  const int cy = (int)cyF;
  const int eyeR = (int)eyeRF;

  // Yellow iris stays centered; long axis follows the screen's wider side.
  // Base size was 0.8 * eyeR; +50% in both axes → 1.2 * eyeR.
  const int irisLong = (int)(eyeR * 1.2f);
  const float aspect = (_w >= _h) ? ((float)_h / (float)_w) : ((float)_w / (float)_h);
  const int irisShort = (int)(irisLong * aspect);
  const int irisRx = (_w >= _h) ? irisLong : irisShort;
  const int irisRy = (_w >= _h) ? irisShort : irisLong;
  const int innerR = (int)(irisLong * 0.31f);  // half of previous 0.62
  const int pupilR = (int)(eyeR * 0.22f);

  // Yellow fixed at center; pupil/inner gray look around within the ellipse.
  const int pupilX = cx + (int)(_lookX * irisRx * 0.55f);
  const int pupilY = cy + (int)(_lookY * irisRy * 0.55f);

  dst.fillEllipse(cx, cy, irisRx, irisRy, _irisOuter);

  for (int a = 0; a < 360; a += 18) {
    float rad = a * (float)M_PI / 180.0f;
    const float c = cosf(rad);
    const float s = sinf(rad);
    int x1 = cx + (int)(c * irisRx * 0.25f);
    int y1 = cy + (int)(s * irisRy * 0.25f);
    int x2 = cx + (int)(c * irisRx * 0.95f);
    int y2 = cy + (int)(s * irisRy * 0.95f);
    dst.drawLine(x1, y1, x2, y2, _irisOuter);
  }

  dst.fillCircle(pupilX, pupilY, innerR, _irisInner);
  dst.fillCircle(pupilX, pupilY, pupilR, _pupil);

  const int hx = pupilX - pupilR / 2 - 4;
  const int hy = pupilY - pupilR / 2 - 6;
  const int hiBig = pupilR / 3 > 3 ? pupilR / 3 : 3;
  const int hiSmall = pupilR / 5 > 2 ? pupilR / 5 : 2;
  const int hiSmallX = hx + pupilR / 2 + 2;
  const int hiSmallY = hy + pupilR / 2 + 4;
  dst.fillCircle(hx, hy, hiBig, _highlight);
  if (showStatusDot) {
    const uint16_t statusDot =
        statusDotVisible(millis()) ? _statusColor : _pupil;
    dst.fillCircle(hiSmallX, hiSmallY, hiSmall, statusDot);
  } else {
    dst.fillCircle(hiSmallX, hiSmallY, hiSmall, _highlight);
  }

  if (_blink > 0.01f) {
    const int closePx = (int)(_blink * (eyeR * 2 + 8));
    const int topY = cy - eyeR - 4;
    const int botY = cy + eyeR + 4;

    dst.fillRect(cx - eyeR - 12, topY - 20, eyeR * 2 + 24, closePx / 2 + 20, _lid);
    dst.fillRect(cx - eyeR - 12, botY - closePx / 2, eyeR * 2 + 24, closePx / 2 + 20, _lid);

    if (_blink < 0.95f) {
      int slit = (int)((1.0f - _blink) * eyeR * 1.6f);
      if (slit < 2) slit = 2;
      dst.fillRoundRect(cx - eyeR - 2, cy - slit / 2, eyeR * 2 + 4, slit, slit / 2, _bg);
      dst.setClipRect(cx - eyeR, cy - slit / 2, eyeR * 2, slit);
      dst.fillEllipse(cx, cy, irisRx, irisRy, _irisOuter);
      dst.fillCircle(pupilX, pupilY, innerR, _irisInner);
      dst.fillCircle(pupilX, pupilY, pupilR, _pupil);
      dst.fillCircle(hx, hy, hiBig, _highlight);
      if (showStatusDot) {
        const uint16_t statusDot =
            statusDotVisible(millis()) ? _statusColor : _pupil;
        dst.fillCircle(hiSmallX, hiSmallY, hiSmall, statusDot);
      } else {
        dst.fillCircle(hiSmallX, hiSmallY, hiSmall, _highlight);
      }
      dst.clearClipRect();
    }
  }
}

#include "TouchGesture.h"

void TouchGesture::reset() {
  _down = false;
  _fired = false;
}

TouchGesture::Swipe TouchGesture::update(bool touching, int16_t x, int16_t y,
                                         uint32_t nowMs) {
  if (!touching) {
    _down = false;
    _fired = false;
    return Swipe::None;
  }

  if (!_down || (nowMs - _startMs) > kWindowMs) {
    _down = true;
    _startX = x;
    _startY = y;
    _startMs = nowMs;
    return Swipe::None;
  }

  if (_fired) return Swipe::None;

  const int32_t dx = (int32_t)x - (int32_t)_startX;
  const int32_t dy = (int32_t)y - (int32_t)_startY;
  const int32_t travel = dy < 0 ? -dy : dy;
  if (travel < kTravelPx) return Swipe::None;

  const int32_t slant = dx < 0 ? -dx : dx;
  if (slant * 10 > travel * kSlantTenths) return Swipe::None;

  _fired = true;
  // Screen y grows downward, so an upward swipe ends above where it started.
  return dy < 0 ? Swipe::Up : Swipe::Down;
}

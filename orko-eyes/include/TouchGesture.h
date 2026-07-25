#pragma once

#include <stdint.h>

// Vertical swipe recognizer for the capacitive panel. It is fed one sample per
// poll from the same getTouch() call that steers the gaze, so the same instance
// works in the render loop and in the sleep hold loop.
class TouchGesture {
 public:
  enum class Swipe : uint8_t { None, Up, Down };

  // Reports a swipe once, on the poll that completes it, then stays quiet until
  // the finger lifts. x/y are ignored when touching is false.
  Swipe update(bool touching, int16_t x, int16_t y, uint32_t nowMs);

  void reset();

 private:
  // A quarter of the 320px tall panel: far enough that dragging the pupil
  // around cannot trip it, short enough for a flick.
  static constexpr int32_t kTravelPx = 80;
  // Vertical dominance in tenths: |dx| * 10 must stay under |dy| * this.
  static constexpr int32_t kSlantTenths = 9;
  // Travel spread over longer than this is someone steering the eye, so the
  // measurement re-anchors instead of eventually adding up to a swipe.
  static constexpr uint32_t kWindowMs = 900;

  bool _down = false;
  bool _fired = false;
  int16_t _startX = 0;
  int16_t _startY = 0;
  uint32_t _startMs = 0;
};

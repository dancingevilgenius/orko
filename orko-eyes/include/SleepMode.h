#pragma once

#include <stdint.h>

class OrkoDisplay;
class TouchGesture;

// Screen-off, radio-off idle state.
//
// The touch controller is the only thing left running: the chip sits in light
// sleep until INT pulls low, samples the panel long enough to classify the
// gesture, and drops straight back to sleep for anything that is not a swipe
// up. RAM is retained throughout, so waking resumes the same frame rather than
// rebooting.
//
// The radio is not this class's business — bring BLE down before calling run()
// and back up after it returns.
class SleepMode {
 public:
  void begin(OrkoDisplay* display, uint8_t awakeBrightness);

  // Blocks until a swipe up. Returns with the panel awake but the backlight
  // still dark, so the caller can put a frame up before restoreBacklight().
  void run(TouchGesture& gesture);
  void restoreBacklight();

  uint32_t lastDurationMs() const { return _lastDurationMs; }

 private:
  void fadeBacklight(uint8_t from, uint8_t to);
  void waitForRelease();
  bool readSwipeUp(TouchGesture& gesture);

  OrkoDisplay* _display = nullptr;
  uint8_t _brightness = 200;
  uint32_t _lastDurationMs = 0;
};

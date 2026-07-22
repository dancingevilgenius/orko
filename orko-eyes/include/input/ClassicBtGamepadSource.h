#pragma once

#include "input/IInputSource.h"

// Placeholder for Bluepad32 / Classic BR+EDR gamepads (DualSense, DualShock)
// on boards that support Bluetooth Classic (original ESP32, Pico W).
// Do not instantiate on ESP32-S3 — hardware lacks BR/EDR.
class ClassicBtGamepadSource : public IInputSource {
 public:
  void begin() override {}
  void update() override {}
  InputState read() const override { return InputState{}; }
  const char* name() const override { return "ClassicBtGamepad"; }
  int priority() const override { return 100; }
};

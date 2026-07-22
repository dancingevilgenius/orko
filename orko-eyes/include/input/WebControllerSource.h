#pragma once

#include "input/IInputSource.h"

// Placeholder for a Wi-Fi / captive-portal / webpage stick controller.
// Keep InputRouter wiring the same; swap this in when a web UI is added.
class WebControllerSource : public IInputSource {
 public:
  void begin() override {}
  void update() override {}
  InputState read() const override { return InputState{}; }
  const char* name() const override { return "WebController"; }
  int priority() const override { return 80; }
};

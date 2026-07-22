#pragma once

#include "input/InputState.h"

// Swap-friendly controller backend. Add a new class for Classic BT, Wi-Fi web,
// etc. without changing CartoonEye / main loop wiring.
class IInputSource {
 public:
  virtual ~IInputSource() = default;

  virtual void begin() = 0;
  virtual void update() = 0;
  virtual InputState read() const = 0;
  virtual const char* name() const = 0;

  // Higher priority wins when multiple sources are present.
  virtual int priority() const = 0;
};

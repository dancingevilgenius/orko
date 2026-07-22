#pragma once

#include "input/IInputSource.h"

// SparkFun Qwiic Joystick (default I2C 0x20) on the board's shared I2C bus
// (same SDA/SCL as the capacitive touch controller).
class QwiicJoystickSource : public IInputSource {
 public:
  void begin() override;
  void update() override;
  InputState read() const override { return _state; }
  const char* name() const override { return "QwiicJoystick"; }
  int priority() const override { return 50; }

 private:
  InputState _state;
  bool _ok = false;
};

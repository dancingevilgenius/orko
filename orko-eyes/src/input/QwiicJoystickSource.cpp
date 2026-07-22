#include "input/QwiicJoystickSource.h"

#if ORKO_ENABLE_EXTERNAL_INPUT

#include "BoardConfig.h"
#include <Wire.h>
#include <SparkFun_Qwiic_Joystick_Arduino_Library.h>
#include <math.h>

namespace {
JOYSTICK gJoystick;
constexpr float kDeadzone = 0.12f;
constexpr float kCenter = 512.0f;
constexpr float kScale = 512.0f;

float axisFromRaw(uint16_t raw) {
  float v = (raw - kCenter) / kScale;
  if (v < -1.0f) v = -1.0f;
  if (v > 1.0f) v = 1.0f;
  if (fabsf(v) < kDeadzone) return 0.0f;
  const float sign = v < 0.0f ? -1.0f : 1.0f;
  return sign * (fabsf(v) - kDeadzone) / (1.0f - kDeadzone);
}
}  // namespace

void QwiicJoystickSource::begin() {
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  Wire.setClock(400000);

  _ok = gJoystick.begin(Wire, QWIIC_JOYSTICK_ADDR);
  if (!_ok) {
    Serial.println("QwiicJoystick: not found on I2C (ok if unplugged)");
    _state = InputState{};
    return;
  }

  Serial.printf("QwiicJoystick: connected, fw %s\n", gJoystick.getVersion().c_str());
  _state.present = true;
  _state.sourceName = name();
}

void QwiicJoystickSource::update() {
  _state = InputState{};
  _state.sourceName = name();

  if (!_ok) {
    _ok = gJoystick.isConnected();
    if (!_ok) return;
  }

  if (!gJoystick.isConnected()) {
    _ok = false;
    return;
  }

  _state.present = true;
  _state.lookX = axisFromRaw(gJoystick.getHorizontal());
  _state.lookY = -axisFromRaw(gJoystick.getVertical());
  _state.blinkPressed = (gJoystick.getButton() == 0);
  _state.active = _state.blinkPressed ||
                  fabsf(_state.lookX) > 0.001f ||
                  fabsf(_state.lookY) > 0.001f;
}

#else

void QwiicJoystickSource::begin() {}
void QwiicJoystickSource::update() {}

#endif

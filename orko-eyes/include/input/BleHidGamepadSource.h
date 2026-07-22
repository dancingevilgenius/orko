#pragma once

#include "input/IInputSource.h"
#include <stddef.h>
#include <stdint.h>

class NimBLEAdvertisedDevice;

// BLE HID gamepad / joystick host (NimBLE). Works with BLE HID pads that
// advertise the standard HID service (0x1812), including many modern BLE
// gamepads. Classic DualShock/DualSense need ClassicBtGamepadSource instead.
class BleHidGamepadSource : public IInputSource {
 public:
  static BleHidGamepadSource* instance() { return _instance; }

  void begin() override;
  void update() override;
  InputState read() const override { return _state; }
  const char* name() const override { return "BleHidGamepad"; }
  int priority() const override { return 100; }

  // Called from EyeSync's shared scan callback. Returns true if this ad was claimed.
  bool onAdvertisedDevice(NimBLEAdvertisedDevice* device);

  void onHidNotify(uint8_t* data, size_t length);

 private:
  static BleHidGamepadSource* _instance;

  bool connect(NimBLEAdvertisedDevice* device);
  void parseReport(const uint8_t* data, size_t length);

  InputState _state;
  bool _connecting = false;
  uint32_t _lastAxisMs = 0;
};

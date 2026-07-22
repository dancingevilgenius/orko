#include "input/BleHidGamepadSource.h"

BleHidGamepadSource* BleHidGamepadSource::_instance = nullptr;

#if ORKO_ENABLE_EXTERNAL_INPUT

#include <NimBLEDevice.h>
#include <Arduino.h>
#include <math.h>
#include <string.h>
#include <vector>

namespace {

static NimBLEUUID HID_SERVICE("1812");
static NimBLEClient* gPadClient = nullptr;
static NimBLERemoteCharacteristic* gReportChar = nullptr;
static constexpr float kDeadzone = 0.10f;

static float axisFromU8(uint8_t v) {
  float f = (v - 127.5f) / 127.5f;
  if (f < -1.0f) f = -1.0f;
  if (f > 1.0f) f = 1.0f;
  if (fabsf(f) < kDeadzone) return 0.0f;
  const float sign = f < 0.0f ? -1.0f : 1.0f;
  return sign * (fabsf(f) - kDeadzone) / (1.0f - kDeadzone);
}

class PadClientCallbacks : public NimBLEClientCallbacks {
  void onConnect(NimBLEClient* /*c*/) override {
    Serial.println("BleHidGamepad: connected");
  }
  void onDisconnect(NimBLEClient* /*c*/) override {
    Serial.println("BleHidGamepad: disconnected");
    gReportChar = nullptr;
  }
};

static void hidNotify(NimBLERemoteCharacteristic* /*c*/, uint8_t* data, size_t length,
                      bool /*isNotify*/) {
  if (BleHidGamepadSource::instance()) {
    BleHidGamepadSource::instance()->onHidNotify(data, length);
  }
}

}  // namespace

void BleHidGamepadSource::begin() {
  _instance = this;
  NimBLEDevice::setSecurityAuth(true, true, true);
  Serial.println("BleHidGamepad: waiting for BLE HID gamepad (service 0x1812)");
}

void BleHidGamepadSource::update() {
  const bool linked = gPadClient && gPadClient->isConnected();
  if (!linked) {
    if (_state.present && (millis() - _lastAxisMs > 500)) {
      _state = InputState{};
      _state.sourceName = name();
    }
    _connecting = false;
    return;
  }

  _state.present = true;
  _state.sourceName = name();
  _state.active = _state.blinkPressed ||
                  fabsf(_state.lookX) > 0.001f ||
                  fabsf(_state.lookY) > 0.001f;
}

bool BleHidGamepadSource::onAdvertisedDevice(NimBLEAdvertisedDevice* device) {
  if (!device) return false;
  if (_connecting) return false;
  if (gPadClient && gPadClient->isConnected()) return false;

  const bool isHid =
      device->isAdvertisingService(HID_SERVICE) ||
      (device->haveServiceUUID() && device->getServiceUUID().equals(HID_SERVICE));
  if (!isHid) return false;

  Serial.printf("BleHidGamepad: found %s — connecting\n",
                device->getAddress().toString().c_str());
  return connect(device);
}

bool BleHidGamepadSource::connect(NimBLEAdvertisedDevice* device) {
  _connecting = true;
  NimBLEDevice::getScan()->stop();

  if (!gPadClient) {
    gPadClient = NimBLEDevice::createClient();
    gPadClient->setClientCallbacks(new PadClientCallbacks(), false);
  }

  if (!gPadClient->connect(device)) {
    Serial.println("BleHidGamepad: connect failed");
    _connecting = false;
    return false;
  }

  NimBLERemoteService* svc = gPadClient->getService(HID_SERVICE);
  if (!svc) {
    Serial.println("BleHidGamepad: HID service missing");
    gPadClient->disconnect();
    _connecting = false;
    return false;
  }

  NimBLERemoteCharacteristic* report = svc->getCharacteristic("2A4D");
  if (!report) {
    std::vector<NimBLERemoteCharacteristic*>* chars = svc->getCharacteristics(true);
    if (chars) {
      for (auto* ch : *chars) {
        if (ch && ch->canNotify()) {
          report = ch;
          break;
        }
      }
    }
  }

  if (!report || !report->canNotify()) {
    Serial.println("BleHidGamepad: no notifiable report char");
    gPadClient->disconnect();
    _connecting = false;
    return false;
  }

  gReportChar = report;
  if (!gReportChar->subscribe(true, hidNotify)) {
    Serial.println("BleHidGamepad: subscribe failed");
    gPadClient->disconnect();
    _connecting = false;
    return false;
  }

  _state.present = true;
  _state.sourceName = name();
  _connecting = false;
  Serial.println("BleHidGamepad: subscribed to HID reports");
  return true;
}

void BleHidGamepadSource::onHidNotify(uint8_t* data, size_t length) {
  parseReport(data, length);
}

void BleHidGamepadSource::parseReport(const uint8_t* data, size_t length) {
  if (!data || length < 3) return;

  uint8_t lx = 0x80;
  uint8_t ly = 0x80;
  uint8_t buttons = 0;

  if (length >= 7) {
    lx = data[0];
    ly = data[1];
    buttons = data[length >= 8 ? 7 : 5];
  } else if (length >= 4) {
    lx = data[0];
    ly = data[1];
    buttons = data[2];
  } else {
    lx = data[1];
    ly = data[2];
    buttons = data[0];
  }

  _state.present = true;
  _state.sourceName = name();
  _state.lookX = axisFromU8(lx);
  _state.lookY = -axisFromU8(ly);
  _state.blinkPressed = (buttons & 0x01) != 0 || (buttons & 0x02) != 0;
  _state.active = _state.blinkPressed ||
                  fabsf(_state.lookX) > 0.001f ||
                  fabsf(_state.lookY) > 0.001f;
  _lastAxisMs = millis();
}

#else

void BleHidGamepadSource::begin() {}
void BleHidGamepadSource::update() {}
bool BleHidGamepadSource::onAdvertisedDevice(NimBLEAdvertisedDevice* /*device*/) { return false; }
void BleHidGamepadSource::onHidNotify(uint8_t* /*data*/, size_t /*length*/) {}
bool BleHidGamepadSource::connect(NimBLEAdvertisedDevice* /*device*/) { return false; }
void BleHidGamepadSource::parseReport(const uint8_t* /*data*/, size_t /*length*/) {}

#endif

#include "EyeSync.h"
#include "CartoonEye.h"

#if ORKO_ENABLE_EXTERNAL_INPUT
#include "input/BleHidGamepadSource.h"
#endif

#include <NimBLEDevice.h>
#include <Arduino.h>
#include <string.h>

namespace {

static NimBLEUUID SERVICE_UUID("7f2a0001-8c4e-4f1b-9a6d-12ab34cd5601");
static NimBLEUUID GAZE_UUID("7f2a0002-8c4e-4f1b-9a6d-12ab34cd5601");

static constexpr size_t kGazeBytes = 6;
static constexpr uint32_t kPublishIntervalMs = 33;   // ~30 Hz
static constexpr uint32_t kScanRestartMs = 3000;

static NimBLEServer* gServer = nullptr;
static NimBLECharacteristic* gGazeChar = nullptr;
static NimBLEClient* gClient = nullptr;
static NimBLERemoteCharacteristic* gRemoteGaze = nullptr;

static uint8_t gLocalMac[6] = {};
static volatile bool gPeerConnected = false;
static volatile bool gHaveIncoming = false;
static uint8_t gIncoming[kGazeBytes] = {};
static bool gConnecting = false;

static void packGaze(uint8_t* out, float lookX, float lookY, float blink) {
  auto q15 = [](float v) -> int16_t {
    if (v < -1.0f) v = -1.0f;
    if (v > 1.0f) v = 1.0f;
    return (int16_t)(v * 32767.0f);
  };
  int16_t x = q15(lookX);
  int16_t y = q15(lookY);
  uint8_t b = (uint8_t)((blink < 0.0f ? 0.0f : (blink > 1.0f ? 1.0f : blink)) * 255.0f);
  out[0] = (uint8_t)(x & 0xFF);
  out[1] = (uint8_t)((x >> 8) & 0xFF);
  out[2] = (uint8_t)(y & 0xFF);
  out[3] = (uint8_t)((y >> 8) & 0xFF);
  out[4] = b;
  out[5] = 0;
}

static void unpackGaze(const uint8_t* in, float& lookX, float& lookY, float& blink) {
  int16_t x = (int16_t)(in[0] | (in[1] << 8));
  int16_t y = (int16_t)(in[2] | (in[3] << 8));
  lookX = x / 32767.0f;
  lookY = y / 32767.0f;
  blink = in[4] / 255.0f;
}

static int cmpMac(const uint8_t* a, const uint8_t* b) {
  for (int i = 0; i < 6; ++i) {
    if (a[i] < b[i]) return -1;
    if (a[i] > b[i]) return 1;
  }
  return 0;
}

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* /*server*/) override {
    gPeerConnected = true;
    Serial.println("EyeSync: peer connected (peripheral)");
  }

  void onDisconnect(NimBLEServer* /*server*/) override {
    gPeerConnected = false;
    gHaveIncoming = false;
    Serial.println("EyeSync: peer disconnected (peripheral)");
    NimBLEDevice::startAdvertising();
  }
};

class ClientCallbacks : public NimBLEClientCallbacks {
  void onConnect(NimBLEClient* /*client*/) override {
    gPeerConnected = true;
    gConnecting = false;
    Serial.println("EyeSync: connected to peer (central/follower)");
  }

  void onDisconnect(NimBLEClient* /*client*/) override {
    gPeerConnected = false;
    gRemoteGaze = nullptr;
    gHaveIncoming = false;
    gConnecting = false;
    Serial.println("EyeSync: disconnected from peer (central)");
  }
};

class GazeCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* chr) override {
    std::string v = chr->getValue();
    if (v.size() >= kGazeBytes) {
      memcpy((void*)gIncoming, v.data(), kGazeBytes);
      gHaveIncoming = true;
    }
  }
};

static void notifyCb(NimBLERemoteCharacteristic* /*chr*/, uint8_t* data, size_t length,
                     bool /*isNotify*/) {
  if (length >= kGazeBytes) {
    memcpy((void*)gIncoming, data, kGazeBytes);
    gHaveIncoming = true;
  }
}

static bool connectAsFollower(NimBLEAdvertisedDevice* advertisedDevice) {
  if (gConnecting || (gClient && gClient->isConnected())) return false;
  gConnecting = true;

  NimBLEDevice::getScan()->stop();

  if (!gClient) {
    gClient = NimBLEDevice::createClient();
    gClient->setClientCallbacks(new ClientCallbacks(), false);
  }

  Serial.printf("EyeSync: connecting to leader %s\n",
                advertisedDevice->getAddress().toString().c_str());

  if (!gClient->connect(advertisedDevice)) {
    Serial.println("EyeSync: connect failed");
    gConnecting = false;
    return false;
  }

  NimBLERemoteService* svc = gClient->getService(SERVICE_UUID);
  if (!svc) {
    Serial.println("EyeSync: service missing");
    gClient->disconnect();
    gConnecting = false;
    return false;
  }

  gRemoteGaze = svc->getCharacteristic(GAZE_UUID);
  if (!gRemoteGaze) {
    Serial.println("EyeSync: gaze char missing");
    gClient->disconnect();
    gConnecting = false;
    return false;
  }

  if (gRemoteGaze->canNotify()) {
    if (!gRemoteGaze->subscribe(true, notifyCb)) {
      Serial.println("EyeSync: notify subscribe failed");
    }
  }

  return true;
}

class ScanCallbacks : public NimBLEAdvertisedDeviceCallbacks {
  void onResult(NimBLEAdvertisedDevice* advertisedDevice) override {
#if ORKO_ENABLE_EXTERNAL_INPUT
    // Only claim HID pads when external input is compiled in and begun.
    if (BleHidGamepadSource::instance() &&
        BleHidGamepadSource::instance()->onAdvertisedDevice(advertisedDevice)) {
      return;
    }
#endif

    if (!advertisedDevice->isAdvertisingService(SERVICE_UUID)) return;
    if (gConnecting || (gClient && gClient->isConnected())) return;

    const uint8_t* peer = advertisedDevice->getAddress().getNative();
    // Higher MAC connects to lower MAC (lower MAC stays leader/peripheral).
    if (cmpMac(gLocalMac, peer) <= 0) return;

    connectAsFollower(advertisedDevice);
  }
};

}  // namespace

int EyeSync::compareMac(const uint8_t* a, const uint8_t* b) {
  return cmpMac(a, b);
}

void EyeSync::begin() {
  NimBLEDevice::init("OrkoEye");
  NimBLEDevice::setPower(ESP_PWR_LVL_P6);
#if ORKO_ENABLE_EXTERNAL_INPUT
  // Bonding helps many BLE HID pads; skip when input is disabled.
  NimBLEDevice::setSecurityAuth(true, true, true);
#endif

  NimBLEAddress local = NimBLEDevice::getAddress();
  memcpy(_localMac, local.getNative(), 6);
  memcpy(gLocalMac, _localMac, 6);
  Serial.printf("EyeSync: local MAC %s\n", local.toString().c_str());

  gServer = NimBLEDevice::createServer();
  gServer->setCallbacks(new ServerCallbacks());

  NimBLEService* service = gServer->createService(SERVICE_UUID);
  gGazeChar = service->createCharacteristic(
      GAZE_UUID,
      NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::WRITE);
  gGazeChar->setCallbacks(new GazeCallbacks());
  uint8_t zeros[kGazeBytes] = {};
  gGazeChar->setValue(zeros, kGazeBytes);
  service->start();

  startAdvertising();
  startScan();
  _started = true;
  _isLeader = true;
  Serial.println("EyeSync: advertising + scanning for peer");
}

void EyeSync::startAdvertising() {
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(SERVICE_UUID);
  adv->setScanResponse(true);
  adv->setMinPreferred(0x06);
  adv->setMaxPreferred(0x12);
  NimBLEDevice::startAdvertising();
}

void EyeSync::startScan() {
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setAdvertisedDeviceCallbacks(new ScanCallbacks(), false);
  scan->setInterval(100);
  scan->setWindow(80);
  scan->setActiveScan(true);
  scan->start(0, nullptr, false);
  _lastScanMs = millis();
}

void EyeSync::publish(CartoonEye& eye) {
  if (!gGazeChar) return;
  uint8_t buf[kGazeBytes];
  packGaze(buf, eye.lookX(), eye.lookY(), eye.blink());
  gGazeChar->setValue(buf, kGazeBytes);
  gGazeChar->notify();
}

void EyeSync::applyIncoming(CartoonEye& eye) {
  if (!gHaveIncoming) return;
  gHaveIncoming = false;
  float lx, ly, bl;
  uint8_t copy[kGazeBytes];
  noInterrupts();
  memcpy(copy, (const void*)gIncoming, kGazeBytes);
  interrupts();
  unpackGaze(copy, lx, ly, bl);
  eye.applyRemote(lx, ly, bl);
}

void EyeSync::update(CartoonEye& eye) {
  if (!_started) return;

  const bool following = (gClient && gClient->isConnected());
  _connected = gPeerConnected || following;
  _isLeader = !following;

  if (following) {
    eye.setRemoteControl(true);
    applyIncoming(eye);
  } else {
    eye.setRemoteControl(false);
    if (_connected && (millis() - _lastPublishMs >= kPublishIntervalMs)) {
      _lastPublishMs = millis();
      publish(eye);
    }
  }

  if (!following && !gConnecting) {
    NimBLEScan* scan = NimBLEDevice::getScan();
    if (!scan->isScanning() && (millis() - _lastScanMs > kScanRestartMs)) {
      startAdvertising();
      scan->start(0, nullptr, false);
      _lastScanMs = millis();
    }
  }
}

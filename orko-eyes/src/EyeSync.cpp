#include "EyeSync.h"
#include "CartoonEye.h"

#if ORKO_ENABLE_EXTERNAL_INPUT
#include "input/BleHidGamepadSource.h"
#endif

#include <NimBLEDevice.h>
#include <nimble/nimble/include/nimble/hci_common.h>
#include <Arduino.h>
#include <stdarg.h>
#include <string.h>
#include <string>

namespace {

static NimBLEUUID SERVICE_UUID("7f2a0001-8c4e-4f1b-9a6d-12ab34cd5601");
static NimBLEUUID GAZE_UUID("7f2a0002-8c4e-4f1b-9a6d-12ab34cd5601");

static constexpr size_t kGazeBytes = 6;
static constexpr uint32_t kPublishIntervalMs = 33;    // ~30 Hz
static constexpr uint32_t kStatusMs = 4000;
static constexpr uint32_t kConnectRetryMs = 1500;

// Peer tag lives in the primary advertisement so a passive scan can match it
// without waiting for a scan response.
static constexpr uint8_t kMfgOrko[6] = {0xFF, 0xFF, 'O', 'R', 'K', 'O'};

static EyeSync::LogFn gLogSink = nullptr;

static void esLog(const char* fmt, ...) {
  char buf[40];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  Serial.printf("EyeSync: %s\n", buf);
  if (gLogSink) gLogSink(buf);
}

static NimBLEServer* gServer = nullptr;
static NimBLECharacteristic* gGazeChar = nullptr;
static NimBLEClient* gClient = nullptr;
static NimBLERemoteCharacteristic* gRemoteGaze = nullptr;

static uint8_t gLocalMac[6] = {};
static uint8_t gPeerMac[6] = {};
static volatile bool gPeerMacKnown = false;
static volatile bool gPeerConnected = false;
static volatile bool gHaveIncoming = false;
static uint8_t gIncoming[kGazeBytes] = {};
static bool gConnecting = false;
static volatile bool gPendingConnect = false;
static uint32_t gNextConnectMs = 0;
static NimBLEAddress gPendingLeader;
static volatile uint32_t gScanHitCount = 0;
static volatile uint32_t gPeerHitCount = 0;

static void notePeerMac(const uint8_t* peer) {
  if (!peer) return;
  memcpy(gPeerMac, peer, 6);
  gPeerMacKnown = true;
}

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

// NimBLE 1.4.x NimBLEAdvertisedDevice::isConnectable() ANDs the legacy event
// type against extended-advertising bitmasks, so a plain ADV_IND (enum value 0)
// reports as non-connectable and every peer sighting gets discarded.
static bool advIsConnectable(NimBLEAdvertisedDevice* device) {
  const uint8_t type = device->getAdvType();
  return type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND ||
         type == BLE_HCI_ADV_RPT_EVTYPE_DIR_IND;
}

// Last-resort match straight off the raw advertisement bytes.
static bool payloadHasOrkoTag(NimBLEAdvertisedDevice* device) {
  const uint8_t* payload = device->getPayload();
  const size_t len = device->getPayloadLength();
  if (!payload || len < sizeof(kMfgOrko)) return false;
  for (size_t i = 0; i + sizeof(kMfgOrko) <= len; ++i) {
    if (memcmp(payload + i, kMfgOrko, sizeof(kMfgOrko)) == 0) return true;
  }
  return false;
}

static bool looksLikePeer(NimBLEAdvertisedDevice* device) {
  if (!device) return false;
  if (device->haveManufacturerData()) {
    const std::string mfg = device->getManufacturerData();
    if (mfg.size() >= sizeof(kMfgOrko) &&
        memcmp(mfg.data(), kMfgOrko, sizeof(kMfgOrko)) == 0) {
      return true;
    }
  }
  if (device->haveName() && device->getName() == "OrkoEye") return true;
  if (device->isAdvertisingService(SERVICE_UUID)) return true;
  return payloadHasOrkoTag(device);
}

static void ensureAdvertising() {
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (!adv->isAdvertising()) {
    adv->start();
  }
}

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* server) override {
    gPeerConnected = true;
    // Peripheral link means we won MAC election (lower MAC).
    if (server && server->getConnectedCount() > 0) {
      NimBLEConnInfo info = server->getPeerInfo(0);
      notePeerMac(info.getAddress().getNative());
    }
    esLog("Linked: peer joined (MASTER)");
  }

  void onDisconnect(NimBLEServer* /*server*/) override {
    gPeerConnected = false;
    gHaveIncoming = false;
    esLog("Peer dropped; re-advertising");
    NimBLEDevice::getAdvertising()->start();
  }
};

class ClientCallbacks : public NimBLEClientCallbacks {
  void onConnect(NimBLEClient* client) override {
    gPeerConnected = true;
    gConnecting = false;
    if (client) {
      notePeerMac(client->getPeerAddress().getNative());
    }
    esLog("Linked: joined peer (SLAVE)");
  }

  void onDisconnect(NimBLEClient* /*client*/) override {
    gPeerConnected = false;
    gRemoteGaze = nullptr;
    gHaveIncoming = false;
    gConnecting = false;
    gPendingConnect = true;
    gNextConnectMs = millis() + kConnectRetryMs;
    esLog("Lost master; will reconnect");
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

static void retryConnectLater() {
  gConnecting = false;
  gPendingConnect = true;
  gNextConnectMs = millis() + kConnectRetryMs;
  ensureAdvertising();
}

static bool connectAsFollower(const NimBLEAddress& leaderAddr) {
  if (gConnecting || (gClient && gClient->isConnected())) return false;
  gConnecting = true;

  NimBLEDevice::getScan()->stop();

  if (!gClient) {
    gClient = NimBLEDevice::createClient();
    gClient->setClientCallbacks(new ClientCallbacks(), false);
    // Bounded so a bad attempt cannot stall the render loop for long.
    gClient->setConnectTimeout(6);
  }

  esLog("Connecting to master...");

  if (!gClient->connect(leaderAddr, true)) {
    esLog("Connect failed; retrying");
    retryConnectLater();
    return false;
  }

  NimBLERemoteService* svc = gClient->getService(SERVICE_UUID);
  if (!svc) {
    esLog("Peer missing eye service");
    gClient->disconnect();
    retryConnectLater();
    return false;
  }

  gRemoteGaze = svc->getCharacteristic(GAZE_UUID);
  if (!gRemoteGaze) {
    esLog("Peer missing gaze channel");
    gClient->disconnect();
    retryConnectLater();
    return false;
  }

  if (gRemoteGaze->canNotify() && !gRemoteGaze->subscribe(true, notifyCb)) {
    esLog("Warn: notify subscribe failed");
  }

  gConnecting = false;
  return true;
}

class ScanCallbacks : public NimBLEAdvertisedDeviceCallbacks {
  void onResult(NimBLEAdvertisedDevice* advertisedDevice) override {
#if ORKO_ENABLE_EXTERNAL_INPUT
    if (BleHidGamepadSource::instance() &&
        BleHidGamepadSource::instance()->onAdvertisedDevice(advertisedDevice)) {
      return;
    }
#endif
    if (!advertisedDevice) return;
    gScanHitCount++;

    if (!looksLikePeer(advertisedDevice)) return;
    if (advertisedDevice->getAddress() == NimBLEDevice::getAddress()) return;

    gPeerHitCount++;

    const uint8_t* peer = advertisedDevice->getAddress().getNative();
    const bool firstSighting = !gPeerMacKnown;
    notePeerMac(peer);

    const int cmp = cmpMac(gLocalMac, peer);
    if (cmp == 0) return;

    if (firstSighting) {
      esLog("Peer %s", advertisedDevice->getAddress().toString().c_str());
      esLog(cmp < 0 ? "Elected MASTER (low MAC)" : "Elected SLAVE (high MAC)");
    }

    // Lower MAC stays peripheral and waits to be connected to.
    if (cmp < 0) return;

    if (!advIsConnectable(advertisedDevice)) return;
    if (gConnecting || gPendingConnect || (gClient && gClient->isConnected())) return;

    gPendingLeader = advertisedDevice->getAddress();
    gPendingConnect = true;
  }
};

static ScanCallbacks gScanCallbacks;

}  // namespace

void EyeSync::setLogSink(LogFn fn) {
  gLogSink = fn;
}

void EyeSync::begin() {
  NimBLEDevice::init("OrkoEye");
  NimBLEDevice::setPower(ESP_PWR_LVL_P9);
#if ORKO_ENABLE_EXTERNAL_INPUT
  NimBLEDevice::setSecurityAuth(true, true, true);
#endif

  NimBLEAddress local = NimBLEDevice::getAddress();
  memcpy(_localMac, local.getNative(), 6);
  memcpy(gLocalMac, _localMac, 6);
  esLog("Me %s", local.toString().c_str());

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
  _roleKnown = false;
  gPeerMacKnown = false;
}

void EyeSync::startAdvertising() {
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  // Keep the payload small: flags + tag + short name all fit in one ADV packet,
  // so a passive scanner can identify us from the primary advertisement alone.
  adv->setManufacturerData(
      std::string(reinterpret_cast<const char*>(kMfgOrko), sizeof(kMfgOrko)));
  adv->setName("OrkoEye");
  adv->setScanResponse(false);
  adv->setMinInterval(0x20);  // 20ms
  adv->setMaxInterval(0x40);  // 40ms
  if (adv->start()) {
    esLog("Advertising as OrkoEye");
  } else {
    esLog("ERROR: advertising failed");
  }
}

void EyeSync::startScan() {
  NimBLEScan* scan = NimBLEDevice::getScan();
  // wantDuplicates=true: every packet is delivered, so a peer that appears
  // mid-scan is not suppressed by the duplicate filter.
  scan->setAdvertisedDeviceCallbacks(&gScanCallbacks, true);
  scan->setInterval(160);  // ~100ms
  scan->setWindow(48);     // ~30ms listen, leaves airtime for our own ADV
  // Passive: NimBLE reports the primary ADV immediately instead of holding the
  // callback until a scan response arrives.
  scan->setActiveScan(false);
  scan->setMaxResults(0);
  if (scan->start(0, nullptr, false)) {
    esLog("Scanning for other eye");
  } else {
    esLog("ERROR: scan start failed");
  }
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

  const uint32_t now = millis();

  // connect() blocks waiting on GAP events, so it must never run inside the
  // scan callback (that deadlocks the NimBLE host task).
  if (gPendingConnect && !gConnecting && now >= gNextConnectMs &&
      !(gClient && gClient->isConnected())) {
    gPendingConnect = false;
    connectAsFollower(gPendingLeader);
  }

  const bool following = (gClient && gClient->isConnected());
  _connected = gPeerConnected || following;

  // Elect role from peer MAC as soon as known; connection only confirms it.
  if (gPeerMacKnown) {
    _roleKnown = true;
    _isLeader = cmpMac(_localMac, gPeerMac) < 0;
  } else if (following) {
    _roleKnown = true;
    _isLeader = false;
  } else if (gPeerConnected) {
    _roleKnown = true;
    _isLeader = true;
  } else {
    _roleKnown = false;
    _isLeader = true;  // protocol default until a peer is observed
  }

  NimBLEScan* scan = NimBLEDevice::getScan();
  const bool scanning = scan->isScanning();
  _pairing = !_connected && (gConnecting || gPendingConnect || scanning);

  if (following) {
    eye.setRemoteControl(true);
    applyIncoming(eye);
  } else {
    eye.setRemoteControl(false);
    if (_connected && (now - _lastPublishMs >= kPublishIntervalMs)) {
      _lastPublishMs = now;
      publish(eye);
    }
  }

  // Advertise and scan concurrently until linked: alternating exclusive phases
  // let two co-booted boards line up and miss each other entirely.
  if (!_connected && !gConnecting) {
    ensureAdvertising();
    if (!scanning) {
      startScan();
    }
  } else if (_connected) {
    if (scanning) {
      scan->stop();
    }
    if (!following) {
      ensureAdvertising();
    }
  }

  if (now - _lastStatusMs >= kStatusMs) {
    _lastStatusMs = now;
    if (!_connected) {
      esLog("Seen %lu ads, %lu from eye",
            (unsigned long)gScanHitCount, (unsigned long)gPeerHitCount);
    }
    Serial.printf(
        "EyeSync: connected=%d roleKnown=%d leader=%d following=%d scanning=%d "
        "pending=%d adv=%d scanHits=%lu peerHits=%lu\n",
        (int)_connected, (int)_roleKnown, (int)_isLeader, (int)following,
        (int)scanning, (int)gPendingConnect,
        (int)NimBLEDevice::getAdvertising()->isAdvertising(),
        (unsigned long)gScanHitCount, (unsigned long)gPeerHitCount);
  }
}

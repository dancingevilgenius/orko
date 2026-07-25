#include "EyeSync.h"
#include "CartoonEye.h"

#if ORKO_ENABLE_EXTERNAL_INPUT
#include "input/BleHidGamepadSource.h"
#endif

#include <NimBLEDevice.h>
#include <Arduino.h>
#include <string.h>
#include <string>

namespace {

static NimBLEUUID SERVICE_UUID("7f2a0001-8c4e-4f1b-9a6d-12ab34cd5601");
static NimBLEUUID GAZE_UUID("7f2a0002-8c4e-4f1b-9a6d-12ab34cd5601");

static constexpr size_t kGazeBytes = 6;
static constexpr uint32_t kPublishIntervalMs = 33;    // ~30 Hz
static constexpr uint32_t kStatusLogMs = 5000;
static constexpr uint8_t kMfgOrko[6] = {0xFF, 0xFF, 'O', 'R', 'K', 'O'};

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
static bool gScanBurstActive = false;
static bool gPendingConnect = false;
static NimBLEAddress gPendingLeader;
static uint32_t gScanHitCount = 0;
static uint32_t gPeerHitCount = 0;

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

static bool looksLikePeer(NimBLEAdvertisedDevice* device) {
  if (!device) return false;
  if (device->isAdvertisingService(SERVICE_UUID)) return true;
  if (device->haveServiceUUID() && device->getServiceUUID().equals(SERVICE_UUID)) return true;
  if (device->haveName()) {
    const std::string& name = device->getName();
    if (name == "OrkoEye" || name.find("Orko") != std::string::npos) return true;
  }
  if (device->haveManufacturerData()) {
    const std::string mfg = device->getManufacturerData();
    if (mfg.size() >= sizeof(kMfgOrko) &&
        memcmp(mfg.data(), kMfgOrko, sizeof(kMfgOrko)) == 0) {
      return true;
    }
  }
  return false;
}

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* server) override {
    gPeerConnected = true;
    // Peripheral link means we won MAC election (lower MAC). Record peer if available.
    if (server && server->getConnectedCount() > 0) {
      NimBLEConnInfo info = server->getPeerInfo(0);
      NimBLEAddress addr = info.getAddress();
      notePeerMac(addr.getNative());
    }
    Serial.println("EyeSync: peer connected (we are LEADER / peripheral)");
  }

  void onDisconnect(NimBLEServer* /*server*/) override {
    gPeerConnected = false;
    gHaveIncoming = false;
    Serial.println("EyeSync: peer disconnected (peripheral)");
    NimBLEDevice::startAdvertising();
  }
};

class ClientCallbacks : public NimBLEClientCallbacks {
  void onConnect(NimBLEClient* client) override {
    gPeerConnected = true;
    gConnecting = false;
    if (client) {
      notePeerMac(client->getPeerAddress().getNative());
    }
    Serial.println("EyeSync: connected to peer (we are FOLLOWER / central)");
  }

  void onDisconnect(NimBLEClient* /*client*/) override {
    gPeerConnected = false;
    gRemoteGaze = nullptr;
    gHaveIncoming = false;
    gConnecting = false;
    Serial.println("EyeSync: disconnected from peer (central) — will rescan");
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

static void ensureAdvertising() {
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  if (!adv->isAdvertising()) {
    NimBLEDevice::startAdvertising();
  }
}

static bool connectAsFollower(const NimBLEAddress& leaderAddr) {
  if (gConnecting || (gClient && gClient->isConnected())) return false;
  gConnecting = true;

  NimBLEDevice::getScan()->stop();
  gScanBurstActive = false;

  if (!gClient) {
    gClient = NimBLEDevice::createClient();
    gClient->setClientCallbacks(new ClientCallbacks(), false);
  }

  Serial.printf("EyeSync: connecting to leader %s\n", leaderAddr.toString().c_str());

  if (!gClient->connect(leaderAddr, true)) {
    Serial.println("EyeSync: connect failed — will retry");
    gConnecting = false;
    ensureAdvertising();
    return false;
  }

  NimBLERemoteService* svc = gClient->getService(SERVICE_UUID);
  if (!svc) {
    Serial.println("EyeSync: service missing on peer");
    gClient->disconnect();
    gConnecting = false;
    ensureAdvertising();
    return false;
  }

  gRemoteGaze = svc->getCharacteristic(GAZE_UUID);
  if (!gRemoteGaze) {
    Serial.println("EyeSync: gaze characteristic missing");
    gClient->disconnect();
    gConnecting = false;
    ensureAdvertising();
    return false;
  }

  if (gRemoteGaze->canNotify()) {
    if (!gRemoteGaze->subscribe(true, notifyCb)) {
      Serial.println("EyeSync: notify subscribe failed");
    } else {
      Serial.println("EyeSync: subscribed to gaze notifications");
    }
  } else {
    Serial.println("EyeSync: peer gaze char cannot notify");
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

    if (!looksLikePeer(advertisedDevice)) {
      // Occasional breadcrumb so we know the radio is hearing anything at all.
      if ((gScanHitCount % 25u) == 1u) {
        Serial.printf("EyeSync: scan hearing devices (hits=%lu) last='%s'\n",
                      (unsigned long)gScanHitCount,
                      advertisedDevice->haveName() ? advertisedDevice->getName().c_str() : "(no name)");
      }
      return;
    }
    if (!advertisedDevice->isConnectable()) return;
    if (advertisedDevice->getAddress() == NimBLEDevice::getAddress()) return;

    gPeerHitCount++;
    const uint8_t* peer = advertisedDevice->getAddress().getNative();
    const bool alreadyKnown = gPeerMacKnown;
    notePeerMac(peer);

    // Higher MAC connects to lower MAC (lower MAC stays leader/peripheral).
    const int cmp = cmpMac(gLocalMac, peer);
    if (cmp < 0) {
      // We are lower MAC: stay peripheral; peer should connect to us.
      if (!alreadyKnown) {
        Serial.printf("EyeSync: saw peer %s — MAC election: we are LEADER\n",
                      advertisedDevice->getAddress().toString().c_str());
      }
      return;
    }
    if (cmp == 0) return;

    if (gConnecting || gPendingConnect || (gClient && gClient->isConnected())) return;

    Serial.printf("EyeSync: saw peer %s (name='%s') — MAC election: we are FOLLOWER, queue connect\n",
                  advertisedDevice->getAddress().toString().c_str(),
                  advertisedDevice->haveName() ? advertisedDevice->getName().c_str() : "");
    gPendingLeader = advertisedDevice->getAddress();
    gPendingConnect = true;
  }
};

static ScanCallbacks gScanCallbacks;

}  // namespace

int EyeSync::compareMac(const uint8_t* a, const uint8_t* b) {
  return cmpMac(a, b);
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
  Serial.printf("EyeSync: local MAC %s\n", local.toString().c_str());
  Serial.println("EyeSync: no manual pairing — keep both boards powered nearby");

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
  Serial.println("EyeSync: concurrent adv+scan as OrkoEye; role = lower BLE MAC");
}

void EyeSync::startAdvertising() {
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  // Put the peer ID in the primary ADV payload. Active scanning waits for a
  // scan response before onResult(); if that RSP is missed, the peer is never
  // reported during an infinite scan.
  adv->setManufacturerData(std::string(reinterpret_cast<const char*>(kMfgOrko), sizeof(kMfgOrko)));
  adv->setName("OrkoEye");
  adv->setScanResponse(false);
  adv->setMinInterval(0x20);  // 20ms
  adv->setMaxInterval(0x40);  // 40ms
  adv->setMinPreferred(0x06);
  adv->setMaxPreferred(0x12);
  NimBLEDevice::startAdvertising();
  Serial.println("EyeSync: advertising started");
}

void EyeSync::startScan() {
  NimBLEScan* scan = NimBLEDevice::getScan();
  // wantDuplicates=true so a later packet can still match after a thin first ADV.
  scan->setAdvertisedDeviceCallbacks(&gScanCallbacks, true);
  scan->setInterval(160);  // ≈ 100ms
  scan->setWindow(48);     // ≈ 30ms — leave airtime for our own advertising
  // Passive: report primary ADV immediately (do not wait for SCAN_RSP).
  scan->setActiveScan(false);
  scan->setMaxResults(0);
  scan->start(0, nullptr, false);
  gScanBurstActive = true;
  Serial.println("EyeSync: passive scan started (concurrent with advertising)");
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

  // Never connect from the NimBLE scan callback — it runs on the host task and
  // connect() blocks waiting for GAP events, which deadlocks the stack.
  if (gPendingConnect && !gConnecting && !(gClient && gClient->isConnected())) {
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
    // Peer connected to our peripheral GATT server → we are the leader.
    _roleKnown = true;
    _isLeader = true;
  } else {
    _roleKnown = false;
    _isLeader = true;  // protocol default until a peer is observed
  }

  // Fast-blink while actively hunting or connecting.
  _pairing = !_connected && (gConnecting || gPendingConnect || gScanBurstActive);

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

  if (!_connected && !gConnecting) {
    // Stay visible + keep listening until linked.
    ensureAdvertising();
    if (!gScanBurstActive || !NimBLEDevice::getScan()->isScanning()) {
      startScan();
    }
  } else if (_connected) {
    if (gScanBurstActive) {
      NimBLEDevice::getScan()->stop();
      gScanBurstActive = false;
    }
    if (!following) {
      ensureAdvertising();
    }
  }

  if (millis() - _lastStatusMs >= kStatusLogMs) {
    _lastStatusMs = millis();
    Serial.printf(
        "EyeSync: status connected=%d roleKnown=%d leader=%d following=%d scanning=%d "
        "pending=%d scanHits=%lu peerHits=%lu adv=%d\n",
        (int)_connected, (int)_roleKnown, (int)_isLeader, (int)following,
        (int)gScanBurstActive, (int)gPendingConnect,
        (unsigned long)gScanHitCount, (unsigned long)gPeerHitCount,
        (int)NimBLEDevice::getAdvertising()->isAdvertising());
  }
}

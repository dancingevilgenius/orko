#include "EyeSync.h"
#include "CartoonEye.h"

#if ORKO_ENABLE_EXTERNAL_INPUT
#include "input/BleHidGamepadSource.h"
#endif

#include <NimBLEDevice.h>
#include <nimble/nimble/include/nimble/hci_common.h>
#include <Arduino.h>
#include <esp_system.h>
#include <stdarg.h>
#include <string.h>
#include <string>

namespace {

static NimBLEUUID SERVICE_UUID("7f2a0001-8c4e-4f1b-9a6d-12ab34cd5601");
static NimBLEUUID GAZE_UUID("7f2a0002-8c4e-4f1b-9a6d-12ab34cd5601");

// Leader -> follower state, 14 bytes (fits the default 23-byte ATT MTU):
//   [0]     'G'
//   [1]     blink sequence
//   [2..3]  lookX  int16 q15
//   [4..5]  lookY  int16 q15
//   [6..7]  ms until the scheduled blink (kNoBlink when none)
//   [8..9]  blink duration ms
//   [10..11] echoed probe token
//   [12..13] ms the leader held that probe before echoing
// Follower -> leader probe, 4 bytes: 'P', reserved, token lo, token hi.
static constexpr size_t kGazeBytes = 14;
static constexpr size_t kProbeBytes = 4;
static constexpr uint16_t kNoBlink = 0xFFFF;
static constexpr uint32_t kPublishIntervalMs = 33;    // ~30 Hz
static constexpr uint32_t kProbeIntervalMs = 750;
static constexpr uint32_t kMaxOneWayMs = 150;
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
// Leader-side: pending echo of the follower's latency probe.
static volatile uint16_t gProbeToken = 0;
static volatile uint32_t gProbeRecvMs = 0;
static volatile bool gProbePending = false;
static uint8_t gBlinkSeq = 0;
static uint32_t gAnnouncedBlinkAtMs = 0;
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

static void putU16(uint8_t* out, uint16_t v) {
  out[0] = (uint8_t)(v & 0xFF);
  out[1] = (uint8_t)(v >> 8);
}

static uint16_t getU16(const uint8_t* in) {
  return (uint16_t)(in[0] | ((uint16_t)in[1] << 8));
}

static int16_t toQ15(float v) {
  if (v < -1.0f) v = -1.0f;
  if (v > 1.0f) v = 1.0f;
  return (int16_t)(v * 32767.0f);
}

static float fromQ15(uint16_t raw) {
  return (int16_t)raw / 32767.0f;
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
    // Already the central in a pair: ignore a stray inbound link so it cannot
    // overwrite the elected peer MAC and flip our role.
    if (gClient && gClient->isConnected()) return;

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
    // Latency probe from the follower; echoed on the next state packet along
    // with how long we sat on it, so the follower can subtract our delay.
    if (v.size() >= kProbeBytes && v[0] == 'P') {
      gProbeToken = getU16(reinterpret_cast<const uint8_t*>(v.data()) + 2);
      gProbeRecvMs = millis();
      gProbePending = true;
    }
  }
};

// Statics rather than new: begin() runs again after every wake from sleep, and
// nothing here owns a heap-allocated callback long enough to free it.
static ServerCallbacks gServerCallbacks;
static ClientCallbacks gClientCallbacks;
static GazeCallbacks gGazeCallbacks;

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
    gClient->setClientCallbacks(&gClientCallbacks, false);
    // Bounded so a bad attempt cannot stall the render loop for long.
    gClient->setConnectTimeout(6);
    // 7.5-15ms connection interval: a packet waits less for its slot, which
    // shrinks the spread on the one-way latency estimate the blinks rely on.
    gClient->setConnectionParams(6, 12, 0, 400);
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
  gServer->setCallbacks(&gServerCallbacks, false);

  NimBLEService* service = gServer->createService(SERVICE_UUID);
  gGazeChar = service->createCharacteristic(
      GAZE_UUID,
      NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::WRITE);
  gGazeChar->setCallbacks(&gGazeCallbacks);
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

void EyeSync::end() {
  if (!_started) return;

  // Hang up first so the peer sees a disconnect instead of waiting out its
  // supervision timeout wondering where we went.
  if (gClient && gClient->isConnected()) {
    gClient->disconnect();
  }
  for (int i = 0; gServer && gServer->getConnectedCount() && i < 4; ++i) {
    gServer->disconnect(gServer->getPeerInfo(0).getConnHandle());
    delay(20);
  }
  NimBLEDevice::getScan()->stop();
  NimBLEDevice::stopAdvertising();
  delay(20);

  // clearAll deletes the server, scan and client objects; the call also takes
  // the controller down with the host, so the radio stops drawing current.
  NimBLEDevice::deinit(true);

  gServer = nullptr;
  gGazeChar = nullptr;
  gClient = nullptr;
  gRemoteGaze = nullptr;
  gPeerMacKnown = false;
  gPeerConnected = false;
  gHaveIncoming = false;
  gConnecting = false;
  gPendingConnect = false;
  gProbePending = false;
  gBlinkSeq = 0;
  gAnnouncedBlinkAtMs = 0;
  gScanHitCount = 0;
  gPeerHitCount = 0;

  _started = false;
  _connected = false;
  _isLeader = true;
  _roleKnown = false;
  _pairing = false;
  _oneWayMs = 0;
  _probeOutstanding = false;
  _lastBlinkSeq = 0xFFFF;

  esLog("BLE off");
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

void EyeSync::publish(CartoonEye& eye, uint32_t nowMs) {
  if (!gGazeChar) return;

  uint16_t msUntilBlink = kNoBlink;
  uint16_t blinkDuration = 0;
  if (eye.blinkScheduled()) {
    const uint32_t at = eye.blinkScheduledAtMs();
    if (at != gAnnouncedBlinkAtMs) {
      gAnnouncedBlinkAtMs = at;
      gBlinkSeq++;
    }
    const int32_t remaining = (int32_t)(at - nowMs);
    msUntilBlink = (uint16_t)(remaining <= 0 ? 0 : (remaining > 60000 ? 60000 : remaining));
    blinkDuration = eye.blinkScheduledDurationMs();
  }

  uint16_t echoToken = 0;
  uint16_t holdMs = 0;
  if (gProbePending) {
    gProbePending = false;
    echoToken = gProbeToken;
    const uint32_t held = nowMs - gProbeRecvMs;
    holdMs = (uint16_t)(held > 60000 ? 60000 : held);
  }

  uint8_t buf[kGazeBytes] = {};
  buf[0] = 'G';
  buf[1] = gBlinkSeq;
  putU16(buf + 2, (uint16_t)toQ15(eye.lookX()));
  putU16(buf + 4, (uint16_t)toQ15(eye.lookY()));
  putU16(buf + 6, msUntilBlink);
  putU16(buf + 8, blinkDuration);
  putU16(buf + 10, echoToken);
  putU16(buf + 12, holdMs);

  gGazeChar->setValue(buf, kGazeBytes);
  gGazeChar->notify();
}

void EyeSync::sendLatencyProbe(uint32_t nowMs) {
  if (!gRemoteGaze) return;
  // One probe per interval. An unanswered probe simply ages out and the next
  // token supersedes it.
  if ((nowMs - _probeSentMs) < kProbeIntervalMs) return;

  if (++_probeToken == 0) _probeToken = 1;
  uint8_t probe[kProbeBytes] = {'P', 0, 0, 0};
  putU16(probe + 2, _probeToken);
  // Write without response: nothing should sit between send and echo.
  if (gRemoteGaze->writeValue(probe, kProbeBytes, false)) {
    _probeSentMs = nowMs;
    _probeOutstanding = true;
  }
}

void EyeSync::applyIncoming(CartoonEye& eye) {
  if (!gHaveIncoming) return;
  gHaveIncoming = false;

  uint8_t p[kGazeBytes];
  noInterrupts();
  memcpy(p, (const void*)gIncoming, kGazeBytes);
  interrupts();
  if (p[0] != 'G') return;

  const uint32_t now = millis();

  // Round trip minus the leader's own hold time gives one-way flight time.
  const uint16_t echoToken = getU16(p + 10);
  if (_probeOutstanding && echoToken != 0 && echoToken == _probeToken) {
    _probeOutstanding = false;
    const uint32_t rtt = now - _probeSentMs;
    int32_t oneWay = ((int32_t)rtt - (int32_t)getU16(p + 12)) / 2;
    if (oneWay < 0) oneWay = 0;
    if (oneWay > (int32_t)kMaxOneWayMs) oneWay = kMaxOneWayMs;
    // Smoothed: a single sample rides on whatever connection event it landed in.
    _oneWayMs = _oneWayMs ? ((_oneWayMs * 3 + (uint32_t)oneWay) / 4) : (uint32_t)oneWay;
  }

  eye.applyRemoteGaze(fromQ15(getU16(p + 2)), fromQ15(getU16(p + 4)));

  const uint16_t msUntilBlink = getU16(p + 6);
  if (msUntilBlink != kNoBlink && p[1] != _lastBlinkSeq) {
    _lastBlinkSeq = p[1];
    // This packet left the leader _oneWayMs ago, so the agreed instant is that
    // much nearer than the countdown claims.
    const int32_t at = (int32_t)now + (int32_t)msUntilBlink - (int32_t)_oneWayMs;
    eye.scheduleBlink((uint32_t)at, getU16(p + 8));
  }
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
    sendLatencyProbe(now);
  } else {
    eye.setRemoteControl(false);
    _probeOutstanding = false;
    _lastBlinkSeq = 0xFFFF;
    if (_connected) {
      // A queued blink or a probe awaiting echo is time-critical; ordinary gaze
      // can wait for the next slot.
      const bool urgent = gProbePending || (eye.blinkScheduled() &&
                                            eye.blinkScheduledAtMs() != gAnnouncedBlinkAtMs);
      if (urgent || (now - _lastPublishMs >= kPublishIntervalMs)) {
        _lastPublishMs = now;
        publish(eye, now);
      }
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
    // Neither role needs to stay discoverable once linked, and staying visible
    // invites a stranger to open a second link. Disconnect handlers and the
    // branch above bring advertising back if the pair breaks.
    if (NimBLEDevice::getAdvertising()->isAdvertising()) {
      NimBLEDevice::stopAdvertising();
    }
  }

  if (now - _lastStatusMs >= kStatusMs) {
    _lastStatusMs = now;
    if (!_connected) {
      esLog("Seen %lu ads, %lu from eye",
            (unsigned long)gScanHitCount, (unsigned long)gPeerHitCount);
    }
    // heap/min included so a slow leak shows up before it aborts the firmware.
    Serial.printf(
        "EyeSync: connected=%d roleKnown=%d leader=%d following=%d scanning=%d "
        "pending=%d adv=%d scanHits=%lu peerHits=%lu lat=%lums heap=%lu min=%lu\n",
        (int)_connected, (int)_roleKnown, (int)_isLeader, (int)following,
        (int)scanning, (int)gPendingConnect,
        (int)NimBLEDevice::getAdvertising()->isAdvertising(),
        (unsigned long)gScanHitCount, (unsigned long)gPeerHitCount,
        (unsigned long)_oneWayMs,
        (unsigned long)esp_get_free_heap_size(),
        (unsigned long)esp_get_minimum_free_heap_size());
  }
}

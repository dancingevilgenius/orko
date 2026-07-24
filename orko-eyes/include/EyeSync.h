#pragma once

#include <stdint.h>

class CartoonEye;

// Dual-role BLE peer sync for two Orko eye modules.
// Both advertise + scan. The device with the lower MAC address is the leader
// (drives animation); the higher-MAC device connects as client and follows.
class EyeSync {
 public:
  void begin();
  void update(CartoonEye& eye);

  bool connected() const { return _connected; }
  bool isLeader() const { return _isLeader; }
  // True while a follower connect is queued or in progress (fast-blink debug).
  bool isPairing() const { return _pairing; }

 private:
  void startAdvertising();
  void startScan();
  void publish(CartoonEye& eye);
  void applyIncoming(CartoonEye& eye);
  static int compareMac(const uint8_t* a, const uint8_t* b);

  bool _started = false;
  bool _connected = false;
  bool _isLeader = true;
  bool _pairing = false;
  uint32_t _lastPublishMs = 0;
  uint32_t _lastStatusMs = 0;
  uint8_t _localMac[6] = {};
};

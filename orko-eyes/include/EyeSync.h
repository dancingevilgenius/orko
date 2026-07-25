#pragma once

#include <stdint.h>

class CartoonEye;

// Dual-role BLE peer sync for two Orko eye modules.
// Both advertise + scan. Role is elected by BLE MAC: lower MAC = leader
// (peripheral, drives animation); higher MAC = follower (central, mirrors).
// Role is known as soon as a peer advertisement is seen — not only after link.
class EyeSync {
 public:
  // Short (<40 char) human-readable pairing events for on-screen display.
  using LogFn = void (*)(const char* msg);

  void begin();
  void update(CartoonEye& eye);

  // Hang up, stop the host task and power the BLE controller down. begin()
  // brings it all back and re-runs role election from scratch.
  void end();

  // Install before begin() to capture startup messages.
  void setLogSink(LogFn fn);

  bool connected() const { return _connected; }
  bool isLeader() const { return _isLeader; }
  // True once we have seen a peer MAC (or completed a role-defining link).
  bool roleKnown() const { return _roleKnown; }
  // True while a follower connect is queued or in progress (fast-blink debug).
  bool isPairing() const { return _pairing; }

  // Measured one-way link latency, used to align blinks. 0 until a follower has
  // completed its first round-trip probe.
  uint32_t linkLatencyMs() const { return _oneWayMs; }

 private:
  void startAdvertising();
  void startScan();
  void publish(CartoonEye& eye, uint32_t nowMs);
  void applyIncoming(CartoonEye& eye);
  void sendLatencyProbe(uint32_t nowMs);

  bool _started = false;
  bool _connected = false;
  bool _isLeader = true;
  bool _roleKnown = false;
  bool _pairing = false;
  uint32_t _lastPublishMs = 0;
  uint32_t _lastStatusMs = 0;
  uint8_t _localMac[6] = {};

  // Follower-side clock alignment.
  uint32_t _oneWayMs = 0;
  uint32_t _probeSentMs = 0;
  uint16_t _probeToken = 0;
  bool _probeOutstanding = false;
  uint16_t _lastBlinkSeq = 0xFFFF;  // never matches a uint8 sequence
};

#pragma once

// Normalized controller sample used by every input backend.
struct InputState {
  bool present = false;       // hardware detected / linked
  bool active = false;        // producing steering (outside deadzone or pressed)
  float lookX = 0.0f;         // -1 .. +1
  float lookY = 0.0f;         // -1 .. +1
  bool blinkPressed = false;  // primary face / stick click
  const char* sourceName = "";
};

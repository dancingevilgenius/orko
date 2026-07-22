#pragma once

#include <Arduino.h>

// Arduino UNO R4 — 3.5 mm TRS audio jacks (line / headphone level)
//
// Suggested analog front-end (per jack):
//   Tip    -> 10 uF coupling cap -> signal
//   Sleeve -> GND
//   Ring   -> leave unconnected (mono) or tie to sleeve
//
// Input (A1): bias to mid-rail (~1.65 V) with 100k/100k divider after the cap.
// Output (A0 DAC): 10 uF coupling cap -> jack tip; add a small op-amp or LM386 if
// driving low-impedance headphones.

static constexpr uint8_t PIN_AUDIO_IN  = A1;   // ADC — microphone / line in
static constexpr uint8_t PIN_AUDIO_OUT = DAC;  // 12-bit DAC on A0 — line / headphone out

// 12-bit DAC mid-scale (silence)
static constexpr uint16_t DAC_MID = 2048;
static constexpr uint16_t DAC_MAX = 4095;

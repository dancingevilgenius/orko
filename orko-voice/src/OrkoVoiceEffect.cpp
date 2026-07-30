#include "OrkoVoiceEffect.h"

#include <Arduino.h>
#include <math.h>

namespace {
constexpr float kHpAlpha = 0.995f;

int16_t lerpSample(int16_t a, int16_t b, float t) {
  return static_cast<int16_t>(a + (b - a) * t);
}
}  // namespace

void OrkoVoiceEffect::begin() {
  reset();
}

void OrkoVoiceEffect::reset() {
  for (size_t i = 0; i < kRingBufferSize; ++i) {
    buffer_[i] = 0;
  }
  writeIndex_ = 0;
  readPosition_ = 0.0f;
  hpState_ = 0.0f;
  vibratoPhase_ = 0.0f;
  primed_ = false;
}

void OrkoVoiceEffect::setPitchRatio(float ratio) {
  if (ratio < kMinPitchRatio) {
    ratio = kMinPitchRatio;
  } else if (ratio > kMaxPitchRatio) {
    ratio = kMaxPitchRatio;
  }
  pitchRatio_ = ratio;
}

float OrkoVoiceEffect::vibratoModulation() const {
  return 1.0f + (vibratoDepth_ * sinf(vibratoPhase_));
}

int16_t OrkoVoiceEffect::toSigned(uint16_t adcSample) {
  return static_cast<int16_t>(adcSample) - 2048;
}

uint16_t OrkoVoiceEffect::toUnsigned(int16_t sample) {
  int32_t value = static_cast<int32_t>(sample) + 2048;
  if (value < 0) {
    value = 0;
  } else if (value > 4095) {
    value = 4095;
  }
  return static_cast<uint16_t>(value);
}

uint16_t OrkoVoiceEffect::process(uint16_t adcSample) {
  int16_t centered = toSigned(adcSample);

  // Remove DC offset from the input path.
  hpState_ = (kHpAlpha * (hpState_ + static_cast<float>(centered))) -
             (static_cast<float>(centered) * kHpAlpha);
  int16_t filtered = static_cast<int16_t>(hpState_ * inputGain_);

  if (!enabled_) {
    return toUnsigned(filtered);
  }

  buffer_[writeIndex_] = filtered;
  writeIndex_ = static_cast<uint16_t>((writeIndex_ + 1) % kRingBufferSize);

  if (!primed_) {
    readPosition_ = static_cast<float>((writeIndex_ + kRingBufferSize / 2) % kRingBufferSize);
    primed_ = true;
    return toUnsigned(filtered);
  }

  vibratoPhase_ += (2.0f * PI * vibratoRateHz_) / kSampleRateHz;
  if (vibratoPhase_ > (2.0f * PI)) {
    vibratoPhase_ -= 2.0f * PI;
  }

  const float pitch = pitchRatio_ * vibratoModulation();
  const uint16_t index0 = static_cast<uint16_t>(readPosition_) % kRingBufferSize;
  const uint16_t index1 = static_cast<uint16_t>(index0 + 1) % kRingBufferSize;
  const float fraction = readPosition_ - floorf(readPosition_);
  int16_t pitched = lerpSample(buffer_[index0], buffer_[index1], fraction);

  readPosition_ += pitch;
  if (readPosition_ >= kRingBufferSize) {
    readPosition_ -= kRingBufferSize;
  }

  float lag = static_cast<float>(writeIndex_) - readPosition_;
  if (lag < 0.0f) {
    lag += kRingBufferSize;
  }
  if (lag < kBufferLagSamples) {
    readPosition_ = static_cast<float>(writeIndex_) - kBufferLagSamples;
    if (readPosition_ < 0.0f) {
      readPosition_ += kRingBufferSize;
    }
  }

  return toUnsigned(pitched);
}

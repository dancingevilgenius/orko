#pragma once

#include <stdint.h>
#include "AudioConfig.h"

class OrkoVoiceEffect {
 public:
  void begin();
  void reset();

  void setEnabled(bool enabled) { enabled_ = enabled; }
  bool enabled() const { return enabled_; }

  void setPitchRatio(float ratio);
  float pitchRatio() const { return pitchRatio_; }

  void setInputGain(float gain) { inputGain_ = gain; }
  float inputGain() const { return inputGain_; }

  void setVibratoDepth(float depth) { vibratoDepth_ = depth; }
  float vibratoDepth() const { return vibratoDepth_; }

  void setVibratoRateHz(float rateHz) { vibratoRateHz_ = rateHz; }
  float vibratoRateHz() const { return vibratoRateHz_; }

  // Called once per audio sample from the timer ISR path.
  uint16_t process(uint16_t adcSample);

 private:
  float vibratoModulation() const;
  static int16_t toSigned(uint16_t adcSample);
  static uint16_t toUnsigned(int16_t sample);

  bool enabled_ = true;
  float pitchRatio_ = kDefaultPitchRatio;
  float inputGain_ = kDefaultInputGain;
  float vibratoDepth_ = kDefaultVibratoDepth;
  float vibratoRateHz_ = kDefaultVibratoRateHz;
  float vibratoPhase_ = 0.0f;

  float hpState_ = 0.0f;
  int16_t buffer_[kRingBufferSize] = {};
  uint16_t writeIndex_ = 0;
  float readPosition_ = 0.0f;
  bool primed_ = false;
};

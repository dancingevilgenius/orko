#include "AudioEngine.h"

#include <Arduino.h>
#include "BoardConfig.h"
#include "AudioConfig.h"
#include "r4/DacFast.h"

AudioEngine* AudioEngine::instance_ = nullptr;

bool AudioEngine::begin() {
  instance_ = this;
  effect_.begin();

  analogReadResolution(12);
  pinMode(PIN_AUDIO_IN, INPUT);
  r4::dacBegin();
  r4::dacWrite(DAC_MID);

  uint8_t timerType = GPT_TIMER;
  int8_t channel = FspTimer::get_available_timer(timerType);
  if (channel < 0) {
    channel = FspTimer::get_available_timer(timerType, true);
  }
  if (channel < 0) {
    return false;
  }

  FspTimer::force_use_of_pwm_reserved_timer();

  if (!timer_.begin(TIMER_MODE_PERIODIC, timerType, channel, kSampleRateHz, 0.0f, onTimer)) {
    return false;
  }
  if (!timer_.setup_overflow_irq()) {
    return false;
  }
  if (!timer_.open()) {
    return false;
  }
  if (!timer_.start()) {
    return false;
  }

  return true;
}

void AudioEngine::end() {
  timer_.stop();
  instance_ = nullptr;
  r4::dacWrite(DAC_MID);
}

void AudioEngine::onTimer(timer_callback_args_t* /*args*/) {
  if (instance_ != nullptr) {
    instance_->service();
  }
}

void AudioEngine::service() {
  const uint16_t input = static_cast<uint16_t>(analogRead(PIN_AUDIO_IN));
  const uint16_t output = effect_.process(input);
  r4::dacWrite(output);
}

#pragma once

#include <FspTimer.h>
#include "OrkoVoiceEffect.h"

class AudioEngine {
 public:
  bool begin();
  void end();

  OrkoVoiceEffect& effect() { return effect_; }
  const OrkoVoiceEffect& effect() const { return effect_; }

 private:
  static void onTimer(timer_callback_args_t* args);
  void service();

  FspTimer timer_;
  OrkoVoiceEffect effect_;
  static AudioEngine* instance_;
};

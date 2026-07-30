#include <Arduino.h>

#include "AudioEngine.h"
#include "BoardConfig.h"

AudioEngine audio;

void printHelp() {
  Serial.println();
  Serial.println(F("orko-voice serial commands:"));
  Serial.println(F("  h        help"));
  Serial.println(F("  b        bypass effect (dry passthrough)"));
  Serial.println(F("  e        enable Orko effect"));
  Serial.println(F("  p <val>  set pitch ratio (1.0 - 2.2)"));
  Serial.println(F("  g <val>  set input gain"));
  Serial.println(F("  v <val>  set vibrato depth (0.0 - 0.1)"));
  Serial.println(F("  r <val>  set vibrato rate Hz"));
  Serial.println(F("  s        print current settings"));
  Serial.println();
}

void printStatus(const OrkoVoiceEffect& effect) {
  Serial.print(F("effect="));
  Serial.print(effect.enabled() ? F("on") : F("bypass"));
  Serial.print(F(" pitch="));
  Serial.print(effect.pitchRatio(), 2);
  Serial.print(F(" gain="));
  Serial.print(effect.inputGain(), 2);
  Serial.print(F(" vibrato="));
  Serial.print(effect.vibratoDepth(), 3);
  Serial.print(F(" rate="));
  Serial.println(effect.vibratoRateHz(), 1);
}

void handleSerialCommand() {
  if (!Serial.available()) {
    return;
  }

  const char cmd = static_cast<char>(Serial.read());
  while (Serial.available() && Serial.peek() <= ' ') {
    Serial.read();
  }

  OrkoVoiceEffect& effect = audio.effect();

  switch (cmd) {
    case 'h':
    case '?':
      printHelp();
      break;
    case 'b':
      effect.setEnabled(false);
      Serial.println(F("bypass enabled"));
      break;
    case 'e':
      effect.setEnabled(true);
      effect.reset();
      Serial.println(F("Orko effect enabled"));
      break;
    case 'p':
      effect.setPitchRatio(Serial.parseFloat());
      printStatus(effect);
      break;
    case 'g':
      effect.setInputGain(Serial.parseFloat());
      printStatus(effect);
      break;
    case 'v':
      effect.setVibratoDepth(Serial.parseFloat());
      printStatus(effect);
      break;
    case 'r':
      effect.setVibratoRateHz(Serial.parseFloat());
      printStatus(effect);
      break;
    case 's':
      printStatus(effect);
      break;
    default:
      break;
  }

  while (Serial.available()) {
    Serial.read();
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);

  if (!audio.begin()) {
    Serial.println(F("orko-voice: audio engine failed to start"));
    pinMode(LED_BUILTIN, OUTPUT);
    while (true) {
      digitalWrite(LED_BUILTIN, !digitalRead(LED_BUILTIN));
      delay(100);
    }
  }

  Serial.println(F("orko-voice ready"));
  Serial.println(F("Audio in: A1  |  Audio out: A0 (DAC)"));
  printHelp();
  printStatus(audio.effect());
}

void loop() {
  handleSerialCommand();
}

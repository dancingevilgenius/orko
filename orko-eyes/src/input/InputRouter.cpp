#include "input/InputRouter.h"

bool InputRouter::add(IInputSource* source) {
  if (!source || _count >= kMaxInputSources) return false;
  _sources[_count++] = source;
  return true;
}

void InputRouter::begin() {
  for (int i = 0; i < _count; ++i) {
    _sources[i]->begin();
  }
}

void InputRouter::update() {
  for (int i = 0; i < _count; ++i) {
    _sources[i]->update();
  }

  _active = nullptr;
  _state = InputState{};
  int bestPri = -9999;

  for (int i = 0; i < _count; ++i) {
    InputState s = _sources[i]->read();
    if (!s.present) continue;
    const int pri = _sources[i]->priority();
    if (!_active || pri > bestPri) {
      _active = _sources[i];
      bestPri = pri;
      _state = s;
    }
  }
}

InputState InputRouter::read() const {
  return _state;
}

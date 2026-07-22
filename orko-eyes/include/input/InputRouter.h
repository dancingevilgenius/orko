#pragma once

#include "input/IInputSource.h"

static constexpr int kMaxInputSources = 4;

// Picks the highest-priority present source each frame.
class InputRouter {
 public:
  bool add(IInputSource* source);
  void begin();
  void update();
  InputState read() const;
  IInputSource* activeSource() const { return _active; }

 private:
  IInputSource* _sources[kMaxInputSources] = {};
  int _count = 0;
  IInputSource* _active = nullptr;
  InputState _state;
};

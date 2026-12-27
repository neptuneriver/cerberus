// cerberus: the story it tells until it knows which lock to watch. Every face is in it.
#pragma once
#include "mood.h"

namespace hound_core {

class Story {
 public:
  // Moves the story on and says what the world looks like. `next` skips to the next scene.
  World tick(float dt, bool next) {
    static const Scene SCENES[] = {
        // seconds, linked, lock, door, visitor, night, bell
        {4.5f, false, Lock::UNKNOWN, Door::UNKNOWN, false, false, false},   // no word from the house
        {8.0f, true, Lock::LOCKED, Door::SHUT, false, false, false},        // sees, and is locked
        {5.0f, true, Lock::LOCKED, Door::SHUT, true, false, false},         // someone outside
        {9.0f, true, Lock::LOCKED, Door::SHUT, true, false, true},          // and they ring
        {1.2f, true, Lock::UNLOCKING, Door::SHUT, false, false, false},
        {8.0f, true, Lock::UNLOCKED, Door::SHUT, false, false, false},
        {7.0f, true, Lock::UNLOCKED, Door::OPEN, false, false, false},
        {1.5f, true, Lock::UNLOCKED, Door::SHUT, false, false, false},
        {1.1f, true, Lock::LOCKING, Door::SHUT, false, false, false},
        {11.0f, true, Lock::LOCKED, Door::SHUT, false, false, false},       // the weld
        {24.0f, true, Lock::UNLOCKED, Door::OPEN, false, true, false},      // left open after dark
        {8.0f, true, Lock::LOCKED, Door::SHUT, false, true, false},
        {8.0f, true, Lock::JAMMED, Door::SHUT, false, true, false},
        {7.0f, true, Lock::UNKNOWN, Door::UNKNOWN, false, false, false},    // the lock doesn't answer
    };
    constexpr int COUNT = sizeof(SCENES) / sizeof(SCENES[0]);
    this->t_ += dt;
    if (next || this->t_ > SCENES[this->i_].seconds) { this->i_ = (this->i_ + 1) % COUNT; this->t_ = 0; this->bell_ = SCENES[this->i_].bell; }
    const Scene &s = SCENES[this->i_];
    World w;
    w.linked = s.linked; w.lock = s.lock; w.door = s.door; w.visitor = s.visitor; w.night = s.night; w.battery = 84;
    return w;
  }
  // True once, when someone in the story presses the doorbell.
  bool rang() { const bool r = this->bell_; this->bell_ = false; return r; }

 private:
  struct Scene { float seconds; bool linked; Lock lock; Door door; bool visitor, night, bell; };
  int i_ = 0;
  float t_ = 0;
  bool bell_ = false;
};

}  // namespace hound_core

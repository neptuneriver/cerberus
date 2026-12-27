// The demo feeds the same drawing code as a real door. Only the readings change.
#pragma once

#include "mood.h"

namespace hound_core {

class Story {
 public:
  // A tap skips ahead. Otherwise each scene runs for the time in the first column.
  World tick(float dt, bool next) {
    static constexpr World locked{true, Lock::LOCKED, Door::SHUT};
    static constexpr World visitor{true, Lock::LOCKED, Door::SHUT, true};
    static constexpr World unlocked{true, Lock::UNLOCKED, Door::SHUT};
    static constexpr World open{true, Lock::UNLOCKED, Door::OPEN};
    static constexpr Scene scenes[] = {
        {4.5f, {}},  // Home Assistant hasn't connected yet.
        {8.0f, locked},
        {5.0f, visitor},
        {9.0f, visitor, true},  // Same visitor, now ringing the bell.
        {1.2f, {true, Lock::UNLOCKING, Door::SHUT}},
        {8.0f, unlocked},
        {7.0f, open},
        {1.5f, unlocked},
        {1.1f, {true, Lock::LOCKING, Door::SHUT}},
        {11.0f, locked},
        {24.0f, {true, Lock::UNLOCKED, Door::OPEN, false, true}},  // Left open after dark.
        {8.0f, {true, Lock::LOCKED, Door::SHUT, false, true}},
        {8.0f, {true, Lock::JAMMED, Door::SHUT, false, true}},
        {7.0f, {true, Lock::UNKNOWN}},  // Home Assistant is back, but the lock isn't answering.
    };
    constexpr int count = sizeof(scenes) / sizeof(scenes[0]);
    this->elapsed_ += dt;
    if (next || this->elapsed_ > scenes[this->index_].seconds) {
      this->index_ = (this->index_ + 1) % count;
      this->elapsed_ = 0;
      this->bell_ = scenes[this->index_].bell;
    }

    World world = scenes[this->index_].world;
    world.battery = 84;  // Sample reading for the whole demo.
    return world;
  }

  // A single doorbell press should only make one ring, even over many frames.
  bool rang() {
    const bool rang = this->bell_;
    this->bell_ = false;
    return rang;
  }

 private:
  struct Scene {
    float seconds;
    World world;
    bool bell = false;
  };

  int index_ = 0;
  float elapsed_ = 0;
  bool bell_ = false;
};

}  // namespace hound_core

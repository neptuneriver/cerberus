// cerberus: the mind behind the face.
//
// Takes what Home Assistant knows about the door and decides how the face looks.
// One rule comes before everything else: it never shows "locked" on a guess.
#pragma once
#include "face.h"

namespace hound_core {

enum class Lock : uint8_t { UNKNOWN, LOCKED, UNLOCKED, LOCKING, UNLOCKING, JAMMED };
enum class Door : uint8_t { UNKNOWN, SHUT, OPEN };

struct World {
  bool linked = false;        // Home Assistant is talking to us
  Lock lock = Lock::UNKNOWN;
  Door door = Door::UNKNOWN;  // stays UNKNOWN if there is no door sensor
  bool visitor = false;
  bool night = false;
  int battery = -1;           // the lock's battery in percent, below 0 if unknown
};

struct Settings {
  float night_grace = 300;    // seconds the door may stay open or unlocked after dark
  float day_grace = 0;        // the same by day, 0 for no limit
  float bolt_out_grace = 4;   // seconds the bolt may be out while the door is open
  float hold_time = 1.2f;     // how long to hold the button to lock
  int battery_low = 20;
};

enum class State : uint8_t {
  HOUSE_SILENT,  // no word from Home Assistant
  GATE_UNSEEN,   // Home Assistant is there, the lock doesn't answer
  ASLEEP,        // locked
  AWAKE,         // unlocked or open
  LOCKING,
  UNLOCKING,
  LEFT_OPEN,     // open or unlocked for too long
  BOLT_OUT,      // locked, but the door is open
  CAUGHT,        // jammed
};
const char *state_name(State s);

class Mood {
 public:
  Settings settings;

  void set(const World &w) { this->world_ = w; }
  // Says something for a while. Alarms still come first.
  void say(const char *words, float seconds);
  // The doorbell: the bronze rings like a struck bell and the eye that watches outside flies open.
  void ring();
  // The button: call with true every frame while it is held.
  // Returns true once, when it has been held long enough to lock the door.
  bool press(bool down, float dt);

  void tick(float dt, Pose &pose);

  State state() const { return this->state_; }
  bool alarm() const { return this->state_ == State::LEFT_OPEN || this->state_ == State::BOLT_OUT || this->state_ == State::CAUGHT; }
  bool blind() const { return this->state_ == State::HOUSE_SILENT || this->state_ == State::GATE_UNSEEN; }
  bool visitor() const { return this->visitor_left_ > 0; }
  // 0 to 1 for each of red, green and blue
  void light(float &r, float &g, float &b) const { r = this->led_[0]; g = this->led_[1]; b = this->led_[2]; }
  // How strongly the screen should call for attention: 0 follows the set brightness, 1 is full
  float attention() const { return this->attention_; }
  // Frames per second worth drawing right now
  int pace() const { return this->pace_; }

 private:
  struct Gaze { float x = 0, y = 0, tx = 0, ty = 0, wait = 1; float blink = -1, next_blink = 3; float open = 0; };

  State judge_(float dt);
  void enter_(State from, State to);
  const char *choose_words_();
  void look_(Gaze &g, float dt, float reach_x, float reach_y, float calm);
  float rnd_();
  void strike_();

  World world_;
  State state_ = State::HOUSE_SILENT;
  bool started_ = false, was_night_ = false;
  float in_state_ = 0, exposed_ = 0, bolt_out_ = 0;
  float visitor_left_ = 0, since_visitor_ = 99;
  float ring_ = -1, called_ = 0;  // seconds since the bell, and how much longer to speak of it
  Gaze gaze_[3];
  float time_ = 0, cold_ = 1, burn_ = 0, heat_ = 0, ambient_ = 0.3f, bolt_ = 0.5f, bolt_glow_ = 0;
  float fire_[3] = {0, 0, 0}, pupil_ = 0.4f, attention_ = 0;
  float strike_t_ = -1, weld_age_ = -1, flash_ = 0, peek_ = 0, report_ = 0;
  Burst burst_[MAX_BURSTS];
  int next_burst_ = 0;

  char words_[MAX_LINE] = "", next_words_[MAX_LINE] = "", said_[MAX_LINE] = "";
  float words_age_ = 0, words_fade_ = 1, words_wait_ = 0, said_left_ = 0, turn_ = 0;
  char line_[48] = "";
  int verse_ = 0;

  float held_ = 0, asked_ = -1;
  bool down_ = false, sent_ = false;

  float led_[3] = {0, 0, 0};
  int pace_ = 20;
  uint32_t seed_ = 0x9E3779B9u;
};

}  // namespace hound_core

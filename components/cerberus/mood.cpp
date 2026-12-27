#include "mood.h"
#include "animation_math.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace hound_core {

static void ease_to(float &v, float to, float rate, float dt) { v += (to - v) * (1 - expf(-rate * dt)); }
static void step_to(float &v, float to, float per_s, float dt) {
  const float d = per_s * dt;
  v = fabsf(to - v) <= d ? to : v + (to > v ? d : -d);
}

const char *state_name(State s) {
  switch (s) {
    case State::HOUSE_SILENT: return "no word from Home Assistant";
    case State::GATE_UNSEEN: return "lock not answering";
    case State::ASLEEP: return "locked";
    case State::AWAKE: return "unlocked or open";
    case State::LOCKING: return "locking";
    case State::UNLOCKING: return "unlocking";
    case State::LEFT_OPEN: return "left open";
    case State::BOLT_OUT: return "bolt out, door open";
    case State::CAUGHT: return "jammed";
  }
  return "";
}

float Mood::rnd_() {
  this->seed_ ^= this->seed_ << 13;
  this->seed_ ^= this->seed_ >> 17;
  this->seed_ ^= this->seed_ << 5;
  return (this->seed_ & 0xFFFFFF) / 16777215.0f;
}

// Which reading should the face show?

State Mood::judge_(float dt) {
  const World &w = this->world_;
  const bool known = w.linked && w.lock != Lock::UNKNOWN;
  const bool locked = known && w.lock == Lock::LOCKED;
  const bool bolt_out = locked && w.door == Door::OPEN;
  // With no door sensor I can report the bolt, but I can't say the door is shut.
  const bool shut = locked && !bolt_out;

  this->exposed_ = known && !shut ? this->exposed_ + dt : 0;
  // After dark the clock starts again, so sunset alone doesn't set off the alarm.
  if (w.night != this->was_night_) {
    this->was_night_ = w.night;
    this->exposed_ = 0;
  }
  this->bolt_out_ = bolt_out ? this->bolt_out_ + dt : 0;

  if (!w.linked) return State::HOUSE_SILENT;
  if (w.lock == Lock::UNKNOWN) return State::GATE_UNSEEN;
  if (w.lock == Lock::JAMMED) return State::CAUGHT;
  if (bolt_out && this->bolt_out_ > this->settings.bolt_out_grace) return State::BOLT_OUT;
  if (shut) return State::ASLEEP;
  const float grace = w.night ? this->settings.night_grace : this->settings.day_grace;
  if (grace > 0 && this->exposed_ > grace) return State::LEFT_OPEN;
  if (w.lock == Lock::LOCKING) return State::LOCKING;
  if (w.lock == Lock::UNLOCKING) return State::UNLOCKING;
  return State::AWAKE;
}

void Mood::sparks_(float x, float y, float sweep, uint8_t count) {
  Burst &burst = this->burst_[this->next_burst_++ % MAX_BURSTS];
  burst = Burst{x, y, 0, sweep, count, (uint8_t) (this->rnd_() * 255)};
}

void Mood::enter_(State from, State to) {
  // Reconnecting to a locked door is different from seeing the bolt move.
  const bool just_locked = to == State::ASLEEP && !missing_reading_(from);
  this->strike_t_ = just_locked ? 0 : -1;
  this->weld_age_ = -1;
  if (to == State::ASLEEP || to == State::CAUGHT)
    this->asked_ = -1;
  this->in_state_ = 0;
  this->verse_ = (int) (this->rnd_() * 5);
  this->turn_ = 0;
}

// Choosing the message

void Mood::say(const char *words, float seconds) {
  strncpy(this->said_, words, MAX_LINE - 1);
  this->said_[MAX_LINE - 1] = 0;
  this->said_left_ = words[0] ? seconds : 0;
}

void Mood::ring() {
  if (!this->world_.linked) return;
  this->ring_ = 0;
  this->called_ = 10;
  this->verse_++;
}

const char *Mood::choose_words_() {
  // Some lines repeat on purpose. Those messages come up more often.
  static const char *const SHUT_DAY[] = {"THE GATE|IS SHUT.", "THE BOLT|HOLDS.", "ALL IS|STILL.", "I KEEP|THE GATE.", "NOTHING|STIRS."};
  static const char *const SHUT_NIGHT[] = {"THE GATE|IS SHUT.", "THE HOUSE|SLEEPS.", "I DO NOT|SLEEP.", "THE BOLT|HOLDS.", "NIGHT IS|KEPT OUT."};
  static const char *const BOLTED[] = {"THE BOLT|IS HOME.", "THE BOLT|HOLDS.", "I KEEP|THE GATE.", "THE BOLT|IS HOME.", "THE BOLT|HOLDS."};
  static const char *const DRAWN[] = {"THE BOLT|IS DRAWN.", "THE GATE|MAY OPEN.", "I WATCH|THE WAY.", "THE BOLT|IS DRAWN.", "I WATCH|THE WAY."};
  static const char *const OPEN[] = {"THE GATE|STANDS OPEN.", "THE WAY|IS OPEN.", "THE GATE|STANDS OPEN.", "THE WAY|IS OPEN.", "I WATCH|THE WAY."};
  static const char *const SEEN[] = {"SOMEONE|IS NEAR.", "A STEP|OUTSIDE.", "I SEE|SOMEONE.", "SOMEONE|IS NEAR.", "A STEP|OUTSIDE."};
  static const char *const RUNG[] = {"SOMEONE|CALLS.", "THE BELL|HAS RUNG.", "SOMEONE|CALLS.", "THE BELL|HAS RUNG.", "SOMEONE|CALLS."};
  const World &w = this->world_;
  const int v = this->verse_ % 5;

  switch (this->state_) {
    case State::HOUSE_SILENT: return "THE HOUSE|IS SILENT.";
    case State::GATE_UNSEEN: return this->called_ > 0 ? RUNG[v] : "I CANNOT SEE|THE GATE.";
    case State::CAUGHT: return "THE BOLT|IS CAUGHT.";
    case State::BOLT_OUT: return "BOLT OUT.|THE GATE|IS OPEN.";
    case State::LEFT_OPEN:
      if (w.night) return w.door == Door::OPEN ? "NIGHT.|THE GATE|STANDS OPEN." : "NIGHT.|THE BOLT|IS DRAWN.";
      return w.door == Door::OPEN ? "THE GATE|STANDS OPEN." : "THE BOLT|IS DRAWN.";
    default: break;
  }
  if (this->held_ > 0.12f && !this->sent_) return this->state_ == State::ASLEEP ? "IT IS|LOCKED." : "HOLD TO|LOCK.";
  if (this->waiting_for_lock_()) return "THE BOLT|FALLS.";
  if (this->asked_ >= 0) return "THE BOLT DID|NOT MOVE.";
  if (this->report_ > 0) {  // Keep the reading current while the report is on screen.
    const char *what = w.lock != Lock::LOCKED ? "NOT LOCKED." : w.door == Door::OPEN ? "BOLT OUT,|GATE OPEN." : "LOCKED.";
    if (w.battery < 0) return what;
    snprintf(this->line_, sizeof(this->line_), "%s|BATTERY %d%%.", what, w.battery % 1000);
    return this->line_;
  }
  if (this->called_ > 0) return RUNG[v];
  if (this->said_left_ > 0) return this->said_;
  if (this->state_ == State::LOCKING) return "THE BOLT|FALLS.";
  if (this->state_ == State::UNLOCKING) return "THE BOLT|LIFTS.";
  if (this->visitor()) return SEEN[v];
  if (w.battery >= 0 && w.battery < this->settings.battery_low && (this->verse_ & 1)) {
    snprintf(this->line_, sizeof(this->line_), "THE LOCK|GROWS WEAK.|%d%% IS LEFT.", w.battery % 1000);
    return this->line_;
  }
  if (this->state_ == State::ASLEEP) {
    if (w.door != Door::SHUT) return BOLTED[v];
    return w.night ? SHUT_NIGHT[v] : SHUT_DAY[v];
  }
  return w.door == Door::OPEN ? OPEN[v] : DRAWN[v];
}

// A tap asks for a report. A hold can ask Home Assistant to lock once.

bool Mood::press(bool down, float dt) {
  bool lock_now = false;
  if (down) {
    this->held_ += dt;
    if (!this->sent_ && this->held_ >= this->settings.hold_time) {
      this->sent_ = true;
      // This sends a request. I still wait for the lock to confirm it.
      if (!this->blind() && this->world_.lock != Lock::LOCKED) {
        lock_now = true;
        this->asked_ = 0;
      }
    }
  } else {
    if (this->down_ && !this->sent_ && this->held_ > 0.03f && this->held_ < 0.6f && !this->blind()) {
      this->report_ = 5;
      this->peek_ = 1.9f;
    }
    this->held_ = 0;
    this->sent_ = false;
  }
  this->down_ = down;
  return lock_now;
}

// Eye movement and blinking

void Mood::look_(Gaze &g, float dt, float reach_x, float reach_y, float calm) {
  g.wait -= dt;
  if (g.wait <= 0) {
    if (this->rnd_() < 0.38f) { g.tx = g.ty = 0; }
    else { g.tx = (this->rnd_() * 2 - 1) * reach_x; g.ty = (this->rnd_() * 2 - 1) * reach_y; }
    g.wait = (0.45f + 2.6f * this->rnd_() * this->rnd_()) * calm;
  }
  ease_to(g.x, g.tx, 26, dt);  // eyes jump, they don't slide
  ease_to(g.y, g.ty, 26, dt);
  g.next_blink -= dt;
  if (g.next_blink <= 0) {
    g.blink = 0;
    g.next_blink = this->rnd_() < 0.18f ? 0.32f : 2.4f + 5.5f * this->rnd_();
  }
  if (g.blink >= 0) { g.blink += dt; if (g.blink > 0.26f) g.blink = -1; }
}
static float lid(float blink) {  // quick down, slower up
  if (blink < 0) return 1;
  return blink < 0.07f ? 1 - blink / 0.07f : blink < 0.10f ? 0 : clamp01((blink - 0.10f) / 0.16f);
}

void Mood::tick(float dt, Pose &p) {
  if (dt > 0.25f) dt = 0.25f;
  this->time_ += dt;
  if (this->time_ > 7111.1111f) this->time_ -= 7111.1111f;  // a whole number of turns of the fire
  const float t = this->time_;
  const World &w = this->world_;

  const State now = this->judge_(dt);
  if (now != this->state_ || !this->started_) {
    const State before = this->started_ ? this->state_ : State::HOUSE_SILENT;
    this->state_ = now;
    this->started_ = true;
    this->enter_(before, now);
  }
  this->in_state_ += dt;
  const float since = this->in_state_;
  const bool blind = this->blind(), alarm = this->alarm();

  // The doorbell. Whoever pressed it is still standing there, even if the camera misses them.
  if (!w.linked) { this->ring_ = -1; this->called_ = 0; }
  if (this->ring_ >= 0) {
    if (this->ring_ == 0 && !blind) { this->visitor_left_ = 12; this->since_visitor_ = 0; }
    this->ring_ += dt;
    if (this->ring_ > RING_TIME) this->ring_ = -1;
  }
  if (this->called_ > 0) this->called_ -= dt;

  // Someone outside. The eye stays open a little after they leave.
  if (w.visitor && !blind) {
    if (this->visitor_left_ <= 0) { this->since_visitor_ = 0; this->verse_++; }
    this->visitor_left_ = fmaxf(this->visitor_left_ - dt, 4);
  } else {
    this->visitor_left_ -= dt;
    if (blind) this->visitor_left_ = 0;
  }
  this->since_visitor_ += dt;
  // After 12 seconds I show the failed request for another five seconds.
  if (this->asked_ >= 0) {
    this->asked_ += dt;
    if (this->asked_ > 17)
      this->asked_ = -1;
  }
  if (this->peek_ > 0) this->peek_ -= dt;
  if (this->report_ > 0) this->report_ -= dt;

  // The metal: green creeps in when it can't see, and burns off when it can.
  const float cold_before = this->cold_;
  step_to(this->cold_, blind ? 1 : 0, blind ? 0.42f : 0.55f, dt);
  ease_to(this->burn_, this->cold_ < cold_before ? 1 : 0, 9, dt);
  const float heat = this->state_ == State::LEFT_OPEN ? 0.42f + 0.50f * clamp01(since / 90)
                     : this->state_ == State::BOLT_OUT || this->state_ == State::CAUGHT ? 0.62f : 0;
  ease_to(this->heat_, heat, heat > this->heat_ ? 0.9f : 1.6f, dt);
  const float pulse = alarm ? sinf(t * 3.3f) : 0;
  const float throb = 0.09f * pulse;
  ease_to(this->ambient_, blind ? 0.86f : alarm ? 0.55f : w.night ? 0.62f : 1.0f, 1.6f, dt);

  // The bolt.
  float hold = clamp01(this->held_ / this->settings.hold_time);
  if (this->sent_ || this->state_ == State::ASLEEP) hold = 0;
  float bolt = this->bolt_;
  if (this->state_ == State::ASLEEP) {
    if (this->strike_t_ >= 0) {
      this->strike_t_ += dt;
      bolt += dt / 0.20f;
      if (bolt >= 1 && this->bolt_ < 1) {  // home, with a blow
        this->flash_ = 1;
        this->bolt_glow_ = 1;
        this->sparks_(27, 206, 0, 34);
      }
      if (bolt > 1) bolt = 1;
    } else {
      step_to(bolt, 1, 1.6f, dt);
    }
  } else if (this->state_ == State::LOCKING || (this->waiting_for_lock_() && !alarm && !blind)) {
    ease_to(bolt, 0.80f, 1.5f, dt);
  } else if (this->state_ == State::UNLOCKING) {
    ease_to(bolt, 0.15f, 3.0f, dt);
  } else if (this->state_ == State::CAUGHT) {
    ease_to(bolt, 0.52f + 0.05f * sinf(t * 31) * (sinf(t * 2.1f) > 0.2f ? 1 : 0), 30, dt);
  } else if (this->state_ == State::BOLT_OUT) {
    step_to(bolt, 1, 3, dt);
  } else if (blind) {
    ease_to(bolt, 0.5f, 1.2f, dt);  // neither home nor drawn: it doesn't know
  } else {
    ease_to(bolt, 0.34f * hold, 9, dt);
  }
  this->bolt_ = bolt;
  ease_to(this->bolt_glow_, 0, 1.15f, dt);
  ease_to(this->flash_, 0, 7, dt);

  // The lids.
  Gaze &a = this->gaze_[LOCK_EYE], &d = this->gaze_[DOOR_EYE], &v = this->gaze_[VISITOR_EYE];
  const bool slam = this->state_ == State::ASLEEP && this->strike_t_ >= 0;
  float want = 0, rate = 7;
  switch (this->state_) {
    case State::ASLEEP: want = 0; rate = slam ? 0 : 5; break;
    case State::LOCKING: want = 0.45f; rate = 4; break;
    case State::UNLOCKING: want = 0.0f; rate = 6; break;
    case State::HOUSE_SILENT: want = 0.66f; rate = 1.6f; break;
    case State::GATE_UNSEEN: want = 0.74f; rate = 1.6f; break;
    case State::LEFT_OPEN: case State::BOLT_OUT: case State::CAUGHT: want = 1.04f; rate = 9; break;
    default: want = 0.96f; rate = since < 1.2f ? 5.5f : 9; break;
  }
  if (this->state_ == State::AWAKE && this->waiting_for_lock_()) want = 0.45f;
  want = lerp(want, 0.16f, hold);
  if (this->state_ == State::ASLEEP && this->peek_ > 0 && !slam) { want = 0.30f; rate = 9; }
  if (slam) {
    if (this->strike_t_ > 0.24f) step_to(a.open, 0, 9.5f, dt);
    if (a.open <= 0 && this->weld_age_ < 0 && this->strike_t_ < 3) {  // the lids meet and are welded shut
      this->weld_age_ = 0;
      this->flash_ = 1;
      this->sparks_(18, 109, 390, 58);
    }
    if (this->strike_t_ > 7.5f) this->strike_t_ = -1;
  } else {
    ease_to(a.open, want, rate, dt);
  }
  if (this->weld_age_ >= 0) { this->weld_age_ += dt; if (this->weld_age_ > 8) this->weld_age_ = -1; }
  ease_to(d.open, blind ? 0.68f : w.door == Door::OPEN ? 0.95f : 0, blind ? 1.6f : 7, dt);
  ease_to(v.open, blind ? 0.68f : this->visitor() ? 1.0f : 0, blind ? 1.6f : this->visitor() ? 16 : 3.5f, dt);

  // Where they look.
  if (blind) {
    for (Gaze *g : {&a, &d, &v}) { ease_to(g->x, 0, 3, dt); ease_to(g->y, 0, 3, dt); g->blink = -1; }
  } else if (alarm) {  // it stares
    a.tx = a.ty = 0; ease_to(a.x, 0.7f * sinf(t * 11), 20, dt); ease_to(a.y, 0.4f * sinf(t * 9.1f), 20, dt); a.blink = -1;
    this->look_(d, dt, 3, 1.5f, 1.4f); d.blink = -1;
    this->look_(v, dt, 5, 2, 0.6f); v.blink = -1;
  } else {
    this->look_(a, dt, 17, 7, 1);
    if (this->visitor() && this->since_visitor_ < 1.4f) { a.tx = 13; a.ty = 9; a.wait = 0.4f; }
    if (hold > 0.1f || this->peek_ > 0) { a.tx = 0; a.ty = this->peek_ > 0 ? 9 : 5; a.wait = 0.3f; }
    this->look_(d, dt, 5, 2, 1.3f);
    this->look_(v, dt, 7, 2.5f, 0.45f);
  }

  // Fire.
  const float flick = 0.05f * sinf(t * 7.3f) + 0.04f * sinf(t * 11.9f + 1) + 0.03f * sinf(t * 17.7f);
  ease_to(this->fire_[0], blind ? 0 : alarm ? 1 : this->state_ == State::ASLEEP && this->peek_ <= 0 ? 0.55f : 0.90f, 4, dt);
  ease_to(this->fire_[1], blind ? 0 : 0.92f, 4, dt);
  ease_to(this->fire_[2], blind ? 0 : 1.0f, 4, dt);
  const float pupil = alarm ? 0.0f : this->visitor() ? 0.22f : w.night ? 0.72f : 0.42f + 0.07f * sinf(t * 0.7f);
  ease_to(this->pupil_, pupil, 6, dt);
  float ember = 0;
  if (this->state_ == State::ASLEEP) ember = 0.36f + 0.13f * sinf(t * 1.15f) - 0.10f * ease(1 - since / 6);
  if (this->state_ == State::UNLOCKING) ember = 0.45f + 0.5f * clamp01(since / 0.8f);

  this->update_words_(dt, alarm || blind, slam && this->strike_t_ < 0.9f);

  for (Burst &b : this->burst_)
    if (b.age >= 0) { b.age += dt; if (b.age > 2) b.age = -1; }

  // Copy the finished frame so the drawing task can release the shared data.
  p.time = t;
  for (int k = 0; k < 3; k++) {
    EyePose &e = p.eye[k];
    const Gaze &g = this->gaze_[k];
    e.open = g.open * (blind ? 1 : lid(g.blink));
    e.gx = g.x;
    e.gy = g.y;
    e.pupil = this->pupil_;
    e.fire = clamp01(this->fire_[k] + (blind ? 0 : flick));
  }
  p.cold = this->cold_; p.burn = this->burn_;
  p.heat = clamp01(this->heat_ + throb * clamp01(this->heat_ * 3));
  p.ambient = this->ambient_;
  p.bolt = clamp01(this->bolt_); p.bolt_glow = this->bolt_glow_;
  p.ember = clamp01(ember);
  p.weld_age = this->weld_age_;
  memcpy(p.words, this->words_, MAX_LINE);
  p.words_age = this->words_age_; p.words_fade = ease(this->words_fade_);
  p.words_heat = alarm ? 0.80f + 0.20f * pulse : 0;
  for (int i = 0; i < MAX_BURSTS; i++) p.burst[i] = this->burst_[i];
  p.ring = this->ring_;
  // Two strokes, high and low, and the whole mask trembles with each.
  float stroke = 0;
  if (this->ring_ >= 0) stroke = expf(-this->ring_ * 5) + (this->ring_ > RING_LOW ? expf(-(this->ring_ - RING_LOW) * 5) : 0);
  const float jolt = fmaxf(this->flash_ > 0.12f ? this->flash_ * 3.2f : 0, stroke > 0.25f ? stroke * 2.0f : 0);
  p.shake_x = (int8_t) lroundf(jolt * sinf(t * 91)); p.shake_y = (int8_t) lroundf(jolt * cosf(t * 77));

  this->update_light_(pulse, flick, stroke, hold, dt);

  const bool still = this->words_age_ > 6.5f && this->words_fade_ >= 1 && this->ring_ < 0 &&
                     this->strike_t_ < 0 && this->bolt_glow_ < 0.02f;
  if (blind)
    this->pace_ = still && this->cold_ >= 1 ? 2 : 24;
  else if (this->state_ == State::ASLEEP && still && this->peek_ <= 0 && !this->visitor())
    this->pace_ = 12;
  else
    this->pace_ = 30;
}

void Mood::update_words_(float dt, bool paused, bool striking) {
  // An alarm or a lost connection pauses the timer on my own message.
  if (this->said_left_ > 0 && !paused)
    this->said_left_ -= dt;
  this->turn_ += dt;
  if (this->turn_ > 75) {
    this->turn_ = 0;
    this->verse_++;
  }

  if (!striking) {
    const char *next = this->choose_words_();
    if (strcmp(next, this->next_words_) != 0) {
      strncpy(this->next_words_, next, MAX_LINE - 1);
      this->next_words_[MAX_LINE - 1] = 0;
    }
  }
  if (strcmp(this->next_words_, this->words_) == 0) {
    this->words_fade_ = 1;
    this->words_age_ = fminf(1000, this->words_age_ + dt);
    return;
  }

  // Let the old letters fade before drawing the new ones.
  step_to(this->words_fade_, 0, 2.6f, dt);
  if (this->words_fade_ <= 0) {
    memcpy(this->words_, this->next_words_, MAX_LINE);
    this->words_age_ = 0;
    this->words_fade_ = 1;
  }
}

void Mood::update_light_(float pulse, float flick, float stroke, float hold, float dt) {
  const float t = this->time_;
  float red, green, blue;
  if (this->blind()) {
    red = 0;
    green = 0.05f;
    blue = 0.03f;
  } else if (this->alarm()) {
    red = 0.35f + 0.65f * ease(0.5f + 0.5f * pulse);
    green = 0.03f * red;
    blue = 0;
  } else if (this->visitor()) {
    red = 0.45f + 0.35f * ease(0.5f + 0.5f * sinf(t * 5));
    green = 0.50f * red;
    blue = 0.12f * red;
  } else if (this->state_ == State::ASLEEP) {
    red = 0.045f + 0.035f * sinf(t * 1.15f);
    green = 0.30f * red;
    blue = 0;
  } else {
    red = 0.34f + flick;
    green = 0.36f * red;
    blue = 0.02f * red;
  }
  const float flash = fmaxf(this->flash_, stroke);
  this->led_[0] = clamp01(red + flash);
  this->led_[1] = clamp01(green + 0.62f * flash);
  this->led_[2] = clamp01(blue + 0.25f * flash);

  // The bell and alarms get full brightness, even if I've dimmed the screen.
  const bool fresh_weld = this->weld_age_ >= 0 && this->weld_age_ < 3;
  float target = 0;
  if (this->alarm() || this->ring_ >= 0)
    target = 1;
  else if (this->visitor() || this->peek_ > 0)
    target = 0.75f;
  else if (fresh_weld || hold > 0)
    target = 0.6f;
  ease_to(this->attention_, target, 4, dt);
}

}  // namespace hound_core

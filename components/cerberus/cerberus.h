// cerberus: the part that knows ESPHome.
//
// Two jobs run side by side. ESPHome's own loop listens to Home Assistant and relays the
// lock's Bluetooth. A task on the other core draws, so the eyes never hold the lock up.
#pragma once

#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/core/defines.h"
#include "esphome/core/preferences.h"
#include "esphome/components/binary_sensor/binary_sensor.h"
#include "esphome/components/display/display.h"
#include "esphome/components/output/float_output.h"
#include "esphome/components/text_sensor/text_sensor.h"
#ifdef USE_CERBERUS_WATCH
#include "esphome/components/text/text.h"
#endif
#ifdef USE_CERBERUS_LITTLE_LIGHT
#include "esphome/components/light/light_state.h"
#endif
#ifdef USE_CERBERUS_HEARTBEAT
#include "esphome/components/time/real_time_clock.h"
#endif

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "face.h"
#include "mood.h"
#include "story.h"

namespace esphome::cerberus {

class Cerberus : public Component {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::LATE; }

  void set_display(display::Display *d) { this->display_ = d; }
  void set_backlight(output::FloatOutput *o) { this->backlight_ = o; }
#ifdef USE_CERBERUS_LITTLE_LIGHT
  void set_little_light(light::LightState *l) { this->little_light_ = l; }
#endif
  void set_button(binary_sensor::BinarySensor *b) { this->button_ = b; }
#ifdef USE_CERBERUS_WATCH
  // The boxes in Home Assistant that say what to watch. Each remembers what was typed into it.
  void set_watch_lock(text::Text *box) { this->watch_(LOCK, box); }
  void set_watch_door(text::Text *box) { this->watch_(DOOR, box); }
  void set_watch_person(text::Text *box) { this->watch_(PERSON, box); }
  void set_watch_doorbell(text::Text *box) { this->watch_(DOORBELL, box); }
  void set_watch_battery(text::Text *box) { this->watch_(BATTERY, box); }
#endif
#ifdef USE_CERBERUS_HEARTBEAT
  void set_heartbeat(time::RealTimeClock *t);
#endif
  void set_state_sensor(text_sensor::TextSensor *s) { this->state_sensor_ = s; }
  void set_alarm_sensor(binary_sensor::BinarySensor *s) { this->alarm_sensor_ = s; }
  void set_night_grace(uint32_t s) { this->night_grace_ = s; }
  void set_day_grace(uint32_t s) { this->mood_.settings.day_grace = s; }
  Trigger<> *get_lock_request_trigger() { return &this->lock_request_; }

  // For the YAML file
  // It tells its story until it knows which lock to watch.
  bool telling() const { return this->name_[LOCK].empty(); }
  const std::string &lock_name() const { return this->name_[LOCK]; }
  void set_brightness(float v) { this->brightness_ = v; }              // 0 to 1
  void set_night_brightness(float v) { this->night_brightness_ = v; }  // 0 to 1
  void set_little_light_on(bool on) { this->little_light_on_ = on; }
  void say(const std::string &words, int seconds);
  // Home Assistant came or went. What it said is forgotten the moment it goes.
  void client(const std::string &name, bool here);

 protected:
  enum Topic : uint8_t { LOCK, DOOR, PERSON, DOORBELL, BATTERY, SUN, TOPICS };
#ifdef USE_CERBERUS_WATCH
  void watch_(Topic topic, text::Text *box);
#endif
  void ask_(Topic topic);
  void hear_(Topic topic, const std::string &x);
  void forget_();
  ::hound_core::World world_now_();
  static void task_(void *self);
  static void forging_(void *self, float done);
  void draw_forever_();

  display::Display *display_{nullptr};
  output::FloatOutput *backlight_{nullptr};
#ifdef USE_CERBERUS_LITTLE_LIGHT
  light::LightState *little_light_{nullptr};
#endif
  binary_sensor::BinarySensor *button_{nullptr};
  text_sensor::TextSensor *state_sensor_{nullptr};
  binary_sensor::BinarySensor *alarm_sensor_{nullptr};
  Trigger<> lock_request_;

  std::string name_[TOPICS];   // what Home Assistant calls each thing, empty if there is none
  std::string heard_[TOPICS];  // empty until Home Assistant has spoken
  std::string last_ring_;      // what the doorbell said last, to tell a new ring from an old one
  bool rang_{false}, listening_{false};
#ifdef USE_CERBERUS_WATCH
  text::Text *box_[TOPICS] = {};
#endif
  uint8_t home_assistants_{0};
  uint32_t last_word_{0};  // when it last said anything at all
  bool has_heartbeat_{false};

  // Shared with the drawing task, always behind the mutex
  SemaphoreHandle_t mutex_{nullptr};
  ::hound_core::Mood mood_;

  ::hound_core::Story story_;
  ::hound_core::Face face_;
  ::hound_core::Pose pose_;
  TaskHandle_t task_handle_{nullptr};
  uint16_t *strip_{nullptr};
  volatile bool forged_{false}, failed_{false}, seen_{false}, swap_colors_{false}, redraw_{false}, sign_{false};
  volatile uint32_t frames_{0}, busy_ms_{0};

  bool little_light_on_{true};
  float brightness_{0.8f}, night_brightness_{0.25f}, night_grace_{300};
  float level_{-1}, led_[3] = {-1, -1, -1};
  uint32_t last_loop_{0}, last_light_{0}, last_report_{0}, held_ms_{0};
  bool swapped_this_hold_{false}, was_down_{false};
  ESPPreferenceObject colors_pref_;
  ::hound_core::State told_state_{::hound_core::State::HOUSE_SILENT};
  bool told_{false}, told_alarm_{false};
};

}  // namespace esphome::cerberus

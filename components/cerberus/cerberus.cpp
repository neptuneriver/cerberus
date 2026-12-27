#include "cerberus.h"

#ifdef USE_ESP32

#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/helpers.h"
#include "esphome/core/log.h"
#ifdef USE_API
#include "esphome/components/api/api_server.h"
#endif
#ifdef USE_NETWORK
#include "esphome/components/network/util.h"
#endif

#include <esp_heap_caps.h>
#include <esp_timer.h>

#include <cmath>
#include <cstdlib>

namespace esphome::cerberus {

static const char *const TAG = "cerberus";

using ::hound_core::Door;
using ::hound_core::H;
using ::hound_core::Lock;
using ::hound_core::State;
using ::hound_core::W;
using ::hound_core::World;

static constexpr int STRIP = 10;  // rows sent to the screen at a time
static constexpr float STORY_NIGHT_GRACE = 3;
static constexpr uint32_t SILENCE_MS = 35000;  // three heartbeats missed
static constexpr uint32_t RENAMED_MS = 8000;   // time to fill in the other boxes too

static void *take_big(size_t n) { return heap_caps_calloc(1, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static void *take_fast(size_t n) {
  void *p = heap_caps_calloc(1, n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  return p != nullptr ? p : take_big(n);
}
static void give_back(void *p) { heap_caps_free(p); }

void Cerberus::setup() {
  this->colors_pref_ = global_preferences->make_preference<bool>(fnv1_hash("cerberus_swap_colors"));
  bool swap = false;
  if (this->colors_pref_.load(&swap))
    this->swap_colors_ = swap;

#ifdef USE_CERBERUS_WATCH
  this->name_[SUN] = "sun.sun";
  for (uint8_t t = 0; t < TOPICS; t++)
    this->ask_((Topic) t);
#endif
  this->listening_ = true;
  this->sign_ = this->telling();

  if (this->backlight_ != nullptr)
    this->backlight_->set_level(0);  // dark until there is something to see
  this->mutex_ = xSemaphoreCreateMutex();
  // Core 0, just above idle: the radio always goes first, and ESPHome keeps core 1.
  if (this->mutex_ == nullptr ||
      xTaskCreatePinnedToCore(task_, "cerberus", 8192, this, 1, &this->task_handle_, 0) != pdPASS)
    this->mark_failed();
  this->last_loop_ = millis();
}

void Cerberus::dump_config() {
  ESP_LOGCONFIG(TAG, "cerberus:");
  ESP_LOGCONFIG(TAG, "  Shows: %s", this->telling() ? "its story, not the real door" : "the real door");
#ifdef USE_CERBERUS_WATCH
  static const char *const WHAT[] = {"Lock", "Door", "Person", "Doorbell", "Battery", "Sun"};
  for (uint8_t t = 0; t < TOPICS; t++)
    ESP_LOGCONFIG(TAG, "  %s: %s", WHAT[t], this->name_[t].empty() ? "not set" : this->name_[t].c_str());
#endif
  ESP_LOGCONFIG(TAG, "  After dark it may stay open for %.0f s", this->night_grace_);
  if (this->failed_)
    ESP_LOGE(TAG, "  Not enough memory for the face. Is psram: set up?");
}

// ---------------------------------------------------------------- listening

#ifdef USE_CERBERUS_WATCH
static std::string tidy(const std::string &typed) {  // as Home Assistant writes names: small letters, no spaces
  std::string s;
  for (char c : typed)
    if (c > ' ')
      s += (char) (c >= 'A' && c <= 'Z' ? c + 32 : c);
  return s;
}

void Cerberus::watch_(Topic topic, text::Text *box) {
  this->box_[topic] = box;
  box->add_on_state_callback([this, topic](const std::string &typed) {
    const std::string name = tidy(typed);
    if (!this->listening_ || name == this->name_[topic])
      return;
    // Home Assistant is told what to report when it connects, so a new name takes a fresh start.
    // Until then nothing from the old one counts.
    this->name_[topic] = name;
    this->forget_();
    ESP_LOGI(TAG, "New name, starting again in a moment");
    this->set_timeout("renamed", RENAMED_MS, []() { App.safe_reboot(); });
  });
}
#endif

void Cerberus::ask_(Topic topic) {
#if defined(USE_CERBERUS_WATCH) && defined(USE_API)
  if (this->box_[topic] != nullptr)
    this->name_[topic] = tidy(this->box_[topic]->state);
  if (this->name_[topic].empty() || api::global_api_server == nullptr)
    return;
  std::function<void(StringRef)> tell = [this, topic](StringRef x) { this->hear_(topic, std::string(x.c_str(), x.size())); };
  api::global_api_server->subscribe_home_assistant_state(this->name_[topic], {}, std::move(tell));
#endif
}

void Cerberus::hear_(Topic topic, const std::string &x) {
  this->last_word_ = millis();
  this->heard_[topic] = x;
  // A doorbell shows the time of its last ring, or says "on". The first thing it says is old news.
  if (topic == DOORBELL && x != "unavailable") {
    this->rang_ = this->rang_ || (!this->last_ring_.empty() && x != this->last_ring_ && x != "off" && x != "unknown");
    this->last_ring_ = x;
  }
}

#ifdef USE_CERBERUS_HEARTBEAT
// ESPHome asks Home Assistant for the time every few seconds. The answer proves that it is alive.
void Cerberus::set_heartbeat(time::RealTimeClock *t) {
  this->has_heartbeat_ = true;
  t->add_on_time_sync_callback([this]() { this->last_word_ = millis(); });
}
#endif

void Cerberus::forget_() {
  for (auto &h : this->heard_)
    h.clear();
  this->last_ring_.clear();
  this->rang_ = false;
}

void Cerberus::client(const std::string &name, bool here) {
  if (name.rfind("Home Assistant", 0) != 0)
    return;  // a log viewer, for example, says nothing about the door
  if (here) {
    this->home_assistants_++;
    this->last_word_ = millis();
  } else if (this->home_assistants_ > 0 && --this->home_assistants_ == 0) {
    this->forget_();
  }
}

World Cerberus::world_now_() {
  World w;
#ifdef USE_API
  bool up = this->home_assistants_ > 0 && api::global_api_server != nullptr && api::global_api_server->is_connected();
#ifdef USE_NETWORK
  up = up && network::is_connected();
#endif
  if (!up) {
    if (this->home_assistants_ > 0 && api::global_api_server != nullptr && !api::global_api_server->is_connected())
      this->home_assistants_ = 0;
    this->forget_();
    return w;
  }
  // A computer that dies doesn't say goodbye, and the connection looks fine for minutes.
  if (this->has_heartbeat_ && millis() - this->last_word_ > SILENCE_MS)
    return w;
  w.linked = true;
  const std::string &l = this->heard_[LOCK];
  w.lock = l == "locked"                       ? Lock::LOCKED
           : l == "unlocked" || l == "open"    ? Lock::UNLOCKED
           : l == "locking"                    ? Lock::LOCKING
           : l == "unlocking" || l == "opening" ? Lock::UNLOCKING
           : l == "jammed"                     ? Lock::JAMMED
                                               : Lock::UNKNOWN;
  const std::string &d = this->heard_[DOOR];
  w.door = d == "on" || d == "open" ? Door::OPEN : d == "off" || d == "closed" ? Door::SHUT : Door::UNKNOWN;
  w.visitor = this->heard_[PERSON] == "on";
  w.night = this->heard_[SUN] == "below_horizon";
  char *end = nullptr;
  const float b = strtof(this->heard_[BATTERY].c_str(), &end);
  if (end != this->heard_[BATTERY].c_str() && b >= 0 && b <= 100)
    w.battery = (int) lroundf(b);
#endif
  return w;
}

void Cerberus::say(const std::string &words, int seconds) {
  if (this->mutex_ == nullptr)
    return;
  xSemaphoreTake(this->mutex_, portMAX_DELAY);
  this->mood_.say(words.c_str(), seconds > 0 ? seconds : 60);
  xSemaphoreGive(this->mutex_);
}

void Cerberus::loop() {
  const uint32_t now = millis();
  const float dt = (now - this->last_loop_) / 1000.0f;
  if (dt < 0.015f)
    return;
  this->last_loop_ = now;

  const bool down = this->button_ != nullptr && this->button_->state;
  const bool telling = this->telling();
  if (telling != this->sign_) {  // the story and the real door never mix: it starts out knowing nothing
    xSemaphoreTake(this->mutex_, portMAX_DELAY);
    const auto settings = this->mood_.settings;
    this->mood_ = ::hound_core::Mood();
    this->mood_.settings = settings;
    xSemaphoreGive(this->mutex_);
    this->sign_ = telling;
  }
  bool next = false;
  if (telling) {
    // In its story a press turns the page, and five seconds swap red and blue for screens wired that way.
    if (down) {
      this->held_ms_ += (uint32_t) (dt * 1000);
      if (this->held_ms_ > 5000 && !this->swapped_this_hold_) {
        this->swapped_this_hold_ = true;
        bool swap = !this->swap_colors_;
        this->swap_colors_ = swap;
        this->redraw_ = true;
        this->colors_pref_.save(&swap);
        global_preferences->sync();
        ESP_LOGI(TAG, "Red and blue are now %s", swap ? "swapped" : "as usual");
      }
    } else {
      next = this->was_down_ && !this->swapped_this_hold_;
      this->held_ms_ = 0;
      this->swapped_this_hold_ = false;
    }
    this->was_down_ = down;
  }
  const World w = telling ? this->story_.tick(dt, next) : this->world_now_();
  const bool rang = telling ? this->story_.rang() : this->rang_;
  this->rang_ = false;

  float r, g, b;
  bool lock_now, alarm;
  float attention;
  State state;
  xSemaphoreTake(this->mutex_, portMAX_DELAY);
  this->mood_.settings.night_grace = telling ? STORY_NIGHT_GRACE : this->night_grace_;
  this->mood_.set(w);
  if (rang)
    this->mood_.ring();
  lock_now = this->mood_.press(down && !telling, dt);
  this->mood_.light(r, g, b);
  attention = this->mood_.attention();
  state = this->mood_.state();
  alarm = this->mood_.alarm();
  xSemaphoreGive(this->mutex_);

  if (rang && !telling)
    ESP_LOGD(TAG, "The doorbell rang");
  if (lock_now) {
    ESP_LOGI(TAG, "The button was held: asking Home Assistant to lock the door");
    this->lock_request_.trigger();
  }

  // What Home Assistant gets to see. The story stays out of it.
  if (!telling && this->forged_ && (!this->told_ || state != this->told_state_ || alarm != this->told_alarm_)) {
    this->told_ = true;
    this->told_state_ = state;
    this->told_alarm_ = alarm;
    ESP_LOGD(TAG, "Now: %s", ::hound_core::state_name(state));
    if (this->state_sensor_ != nullptr)
      this->state_sensor_->publish_state(::hound_core::state_name(state));
    if (this->alarm_sensor_ != nullptr)
      this->alarm_sensor_->publish_state(alarm);
  }

  // The screen's own light, and the little one on the back.
  if (this->backlight_ != nullptr && this->seen_) {
    const float set = w.night ? this->night_brightness_ : this->brightness_;
    float level = set + (1 - set) * attention;
    level = level * level;  // eyes judge brightness this way
    if (level < 0.004f && set > 0)
      level = 0.004f;
    if (fabsf(level - this->level_) > 0.003f) {
      this->level_ = level;
      this->backlight_->set_level(level);
    }
  }
#ifdef USE_CERBERUS_LITTLE_LIGHT
  if (this->little_light_ != nullptr && now - this->last_light_ > 70) {
    this->last_light_ = now;
    if (!this->little_light_on_)
      r = g = b = 0;
    if (fabsf(r - this->led_[0]) + fabsf(g - this->led_[1]) + fabsf(b - this->led_[2]) > 0.012f) {
      this->led_[0] = r; this->led_[1] = g; this->led_[2] = b;
      const float top = std::max(r, std::max(g, b));
      auto call = this->little_light_->make_call();
      call.set_state(top > 0.002f);
      if (top > 0.002f) {
        call.set_brightness(top);
        call.set_rgb(r / top, g / top, b / top);
      }
      call.set_transition_length(0);
      call.set_publish(false);
      call.set_save(false);
      call.perform();
    }
  }
#endif

  if (now - this->last_report_ > 60000) {
    const uint32_t frames = this->frames_, busy = this->busy_ms_;
    this->frames_ = 0;
    this->busy_ms_ = 0;
    if (this->last_report_ != 0 && frames > 0)
      ESP_LOGD(TAG, "Drew %.1f frames a second, %.1f ms each", frames * 1000.0f / (now - this->last_report_),
               (float) busy / frames);
    this->last_report_ = now;
  }
}

// ---------------------------------------------------------------- drawing, on the other core

void Cerberus::task_(void *self) { static_cast<Cerberus *>(self)->draw_forever_(); }

// While the mask is being forged, a line of ember grows across the dark screen.
void Cerberus::forging_(void *self, float done) {
  auto *me = static_cast<Cerberus *>(self);
  const int reach = (int) (56 * done);
  for (int x = 0; x < W; x++) {
    const int far = x < W / 2 ? W / 2 - x : x - W / 2 + 1;
    const int left = reach - far;
    const uint16_t c = left < 0 ? 0x0000 : left < 3 ? 0xFEC8 : left < 10 ? 0xFB80 : 0x9180;
    const uint16_t d = me->swap_colors_ ? (uint16_t) ((c & 0x07E0) | c >> 11 | c << 11) : c;
    me->strip_[x] = me->strip_[x + W] = (uint16_t) (d >> 8 | d << 8);
  }
  me->display_->draw_pixels_at(0, H / 2 - 1, W, 2, (const uint8_t *) me->strip_, display::COLOR_BITNESS_565, true);
}

void Cerberus::draw_forever_() {
  uint16_t *strip = this->strip_ = (uint16_t *) heap_caps_calloc(W * STRIP, 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  const int64_t t0 = esp_timer_get_time();
  if (strip != nullptr) {
    for (int y = 0; y < H; y += STRIP)
      this->display_->draw_pixels_at(0, y, W, STRIP, (const uint8_t *) strip, display::COLOR_BITNESS_565, true);
    this->seen_ = true;  // the screen is dark now, so its light may come on
  }
  if (strip == nullptr || !this->face_.begin(take_big, take_fast, give_back, forging_, this)) {
    this->failed_ = true;
    ESP_LOGE(TAG, "Not enough memory for the face. Is psram: set up?");
    vTaskDelete(nullptr);
    return;
  }
  this->forged_ = true;
  ESP_LOGI(TAG, "The mask was forged in %d ms", (int) ((esp_timer_get_time() - t0) / 1000));

  int64_t last = esp_timer_get_time();
  while (true) {
    const int64_t start = esp_timer_get_time();
    const float dt = (start - last) / 1e6f;
    last = start;

    xSemaphoreTake(this->mutex_, portMAX_DELAY);
    this->mood_.tick(dt, this->pose_);
    const int pace = this->mood_.pace();
    xSemaphoreGive(this->mutex_);

    this->pose_.demo = this->sign_;
    if (this->redraw_) {
      this->redraw_ = false;
      this->face_.redraw_all();
    }
    this->face_.prepare(this->pose_);
    if (this->face_.changed()) {
      const bool swap = this->swap_colors_;
      for (int y = this->face_.first_row(); y <= this->face_.last_row(); y += STRIP) {
        const int n = std::min(STRIP, this->face_.last_row() + 1 - y);
        for (int i = 0; i < n; i++)
          this->face_.row(y + i, strip + i * W, true);
        if (swap) {
          for (int i = 0; i < n * W; i++) {
            const uint16_t v = (uint16_t) (strip[i] >> 8 | strip[i] << 8);
            const uint16_t s = (uint16_t) ((v & 0x07E0) | v >> 11 | v << 11);
            strip[i] = (uint16_t) (s >> 8 | s << 8);
          }
        }
        this->display_->draw_pixels_at(0, y, W, n, (const uint8_t *) strip, display::COLOR_BITNESS_565, true);
      }
    }
    const uint32_t spent = (uint32_t) ((esp_timer_get_time() - start) / 1000);
    this->frames_ = this->frames_ + 1;
    this->busy_ms_ = this->busy_ms_ + spent;
    // Always leave some time over, even when a frame ran late.
    const int wait = 1000 / pace - (int) spent;
    vTaskDelay(pdMS_TO_TICKS(wait > 3 ? wait : 3));
  }
}

}  // namespace esphome::cerberus

#endif  // USE_ESP32

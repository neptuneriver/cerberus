// I run make test on my computer. The readings below stand in for the hardware.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <vector>

#include "face.h"
#include "mood.h"
#include "story.h"

using namespace hound_core;

static int failures = 0;
#define CHECK(what, ...) \
  do { if (!(what)) { failures++; printf("  FAILED line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void *take(size_t n) { return calloc(1, n); }
static void give(void *p) { free(p); }
static uint32_t seed = 12345;
// The same seed gives me the same set of cases each time I run the tests.
static uint32_t dice() {
  seed ^= seed << 13;
  seed ^= seed >> 17;
  seed ^= seed << 5;
  return seed;
}
static float dice01() { return (dice() & 0xFFFFFF) / 16777215.0f; }

static constexpr float DT = 1 / 30.0f;

static bool really_locked(const World &w) { return w.linked && w.lock == Lock::LOCKED && w.door != Door::OPEN; }
static bool looks_locked(const Pose &p) { return p.eye[LOCK_EYE].open < 0.08f && p.bolt > 0.95f && p.cold < 0.25f; }
static bool says_locked(const Pose &p) {
  if (strstr(p.words, "NOT LOCKED") != nullptr) return false;
  for (const char *s : {"SHUT", "LOCKED.|", "HOLDS", "HOME", "KEEP", "SLEEPS"})
    if (strstr(p.words, s) != nullptr) return true;
  return false;
}

// When a reading changes, I time how long the old picture and message linger.
// I also check that the test saw enough locked frames to make the result meaningful.
static void never_guesses() {
  printf("never shows locked on a guess\n");
  Mood m;
  Pose p;
  World w;
  long looked = 0, frames = 0;
  float wrong_look = 0, wrong_words = 0, worst_look = 0, worst_words = 0;
  for (int scene = 0; scene < 40000; scene++) {
    w.linked = dice() % 8 != 0;
    w.lock = (Lock) (dice() % 6);
    if (dice() % 3 == 0) w.lock = Lock::LOCKED;
    w.door = (Door) (dice() % 3);
    w.visitor = dice() % 5 == 0;
    w.night = dice() % 2;
    w.battery = dice() % 3 == 0 ? -1 : (int) (dice() % 101);
    const int n = 1 + (int) (dice01() * dice01() * 300);
    const bool hold = dice() % 6 == 0, bell = dice() % 6 == 0;
    for (int i = 0; i < n; i++) {
      m.set(w);
      if (bell && i == 5) m.ring();
      m.press(hold && i < 60, DT);
      m.tick(DT, p);
      frames++;
      const bool ok = really_locked(w);
      const bool closed = looks_locked(p);
      if (closed) looked++;
      wrong_look = !ok && closed ? wrong_look + DT : 0;
      wrong_words = !ok && says_locked(p) && p.words_fade > 0.05f ? wrong_words + DT : 0;
      if (wrong_look > worst_look) worst_look = wrong_look;
      if (wrong_words > worst_words) worst_words = wrong_words;
    }
  }
  printf("  %ld frames, %ld of them looked locked. Longest wrong look %.2f s, longest wrong words %.2f s\n", frames, looked, worst_look, worst_words);
  CHECK(looked > frames / 20, "it hardly ever looked locked, so this test proves nothing");
  CHECK(worst_look <= 0.40f, "it looked locked for %.2f s when it wasn't", worst_look);
  CHECK(worst_words <= 0.60f, "it said locked for %.2f s when it wasn't", worst_words);
}

// Move the clock forward while the sensor readings stay the same.
static State advance(Mood &mood, Pose &pose, const World &world, float seconds) {
  mood.set(world);
  for (float t = 0; t < seconds; t += DT)
    mood.tick(DT, pose);
  return mood.state();
}

static int lock_requests(const World &world, float seconds) {
  Mood mood;
  Pose pose;
  advance(mood, pose, world, 3);
  int requests = 0;
  for (float t = 0; t < seconds; t += DT) {
    requests += mood.press(true, DT);
    mood.tick(DT, pose);
  }
  return requests + mood.press(false, DT);
}

static void button_only_locks() {
  printf("the button only ever locks\n");
  const World unlocked{true, Lock::UNLOCKED, Door::SHUT};
  CHECK(lock_requests(unlocked, 0.3f) == 0, "a short press asked to lock");
  CHECK(lock_requests(unlocked, 1.0f) == 0, "1.0 s was enough");
  CHECK(lock_requests(unlocked, 1.3f) == 1, "a hold just over 1.2 s should ask once");
  CHECK(lock_requests(unlocked, 6) == 1, "a long hold should ask exactly once");
  CHECK(lock_requests({true, Lock::LOCKED, Door::SHUT}, 6) == 0, "already locked");
  CHECK(lock_requests({true, Lock::UNKNOWN, Door::SHUT}, 6) == 0, "lock isn't answering");
  CHECK(lock_requests({false, Lock::UNLOCKED, Door::SHUT}, 6) == 0, "Home Assistant is offline");

  // I hold the button, but the lock keeps reporting that it's unlocked.
  Mood mood;
  Pose pose;
  mood.set(unlocked);
  bool reported_failure = false;
  for (float t = 0; t < 20; t += DT) {
    mood.press(t > 2 && t < 4, DT);
    mood.tick(DT, pose);
    reported_failure |= strstr(pose.words, "NOT MOVE") != nullptr;
  }
  CHECK(reported_failure, "the bolt didn't move and the screen never said so");
}

static void alarms() {
  printf("turns red when it should\n");
  const World night{true, Lock::UNLOCKED, Door::SHUT, false, true};
  const World day{true, Lock::UNLOCKED, Door::SHUT};
  const World locked{true, Lock::LOCKED, Door::SHUT, false, true};
  const World bolt_out{true, Lock::LOCKED, Door::OPEN};
  Pose pose;

  Mood after_dark;
  CHECK(advance(after_dark, pose, night, 290) == State::AWAKE, "red before five minutes");
  CHECK(advance(after_dark, pose, night, 15) == State::LEFT_OPEN, "not red after five minutes");
  CHECK(advance(after_dark, pose, locked, 1) == State::ASLEEP, "locking didn't clear the alarm");

  Mood sunset;
  CHECK(advance(sunset, pose, day, 3600) == State::AWAKE, "red by day");
  CHECK(advance(sunset, pose, night, 280) == State::AWAKE, "daytime counted toward the night limit");
  CHECK(advance(sunset, pose, night, 30) == State::LEFT_OPEN, "never red after sunset");

  Mood open;
  CHECK(advance(open, pose, bolt_out, 3) != State::ASLEEP, "asleep with the door open");
  CHECK(!open.alarm(), "warned before the four-second delay");
  CHECK(advance(open, pose, bolt_out, 3) == State::BOLT_OUT, "missed the bolt on an open door");

  Mood jam;
  CHECK(advance(jam, pose, {true, Lock::JAMMED}, 1) == State::CAUGHT, "missed a jam");
  Mood offline;
  CHECK(advance(offline, pose, {}, 1) == State::HOUSE_SILENT, "missed the loss of Home Assistant");
  Mood silent_lock;
  CHECK(advance(silent_lock, pose, {true, Lock::UNKNOWN}, 1) == State::GATE_UNSEEN, "missed a silent lock");
}

static bool mentions_bell(const Pose &pose) {
  return strstr(pose.words, "CALLS") || strstr(pose.words, "RUNG");
}

static void doorbell() {
  printf("hears the doorbell without changing the lock reading\n");
  const World locked{true, Lock::LOCKED, Door::SHUT, false, false, 84};
  Pose pose;
  Mood mood;
  advance(mood, pose, locked, 12);
  mood.ring();
  advance(mood, pose, locked, 1.5f);
  CHECK(mentions_bell(pose), "it says '%s'", pose.words);
  CHECK(pose.eye[VISITOR_EYE].open > 0.9f, "the visitor eye stayed shut");
  CHECK(pose.ring > 1 && looks_locked(pose) && mood.state() == State::ASLEEP, "the bell changed the lock");
  advance(mood, pose, locked, 25);
  CHECK(!mentions_bell(pose) && pose.ring < 0 && pose.eye[VISITOR_EYE].open < 0.05f, "bell didn't clear");

  const World jammed{true, Lock::JAMMED, Door::SHUT, false, false, 84};
  Mood jam;
  advance(jam, pose, jammed, 5);
  jam.ring();
  advance(jam, pose, jammed, 2);
  CHECK(!mentions_bell(pose) && jam.alarm(), "the bell hid an alarm");

  World disconnected = jammed;
  disconnected.linked = false;
  Mood offline;
  advance(offline, pose, disconnected, 5);
  offline.ring();
  advance(offline, pose, disconnected, 2);
  CHECK(!mentions_bell(pose) && pose.ring < 0, "heard a bell without Home Assistant");
}

static void missing_door_sensor() {
  printf("a lock reading alone never claims the door is shut\n");
  Mood mood;
  Pose pose;
  const World bolt_only{true, Lock::LOCKED, Door::UNKNOWN};
  for (int i = 0; i < 6; i++) {
    advance(mood, pose, bolt_only, 76);
    CHECK(mood.state() == State::ASLEEP, "lost a confirmed bolt reading");
    CHECK(!strstr(pose.words, "SHUT") && !strstr(pose.words, "HOUSE|SLEEPS"),
          "claimed the door was shut without a sensor: '%s'", pose.words);
  }

  mood.say("Dinner is ready", 60);
  advance(mood, pose, bolt_only, 1);
  CHECK(strcmp(pose.words, "Dinner is ready") == 0, "the custom message didn't appear");
  advance(mood, pose, {true, Lock::JAMMED}, 1);
  CHECK(mood.alarm() && strstr(pose.words, "CAUGHT"), "a message hid a jam");
  // The bolt animation plays first. Then the old warning fades out.
  advance(mood, pose, bolt_only, 1);
  CHECK(!mood.alarm() && pose.words_fade < 1, "the jam warning didn't start fading");
  advance(mood, pose, bolt_only, 0.5f);
  CHECK(strcmp(pose.words, "Dinner is ready") == 0, "the message didn't resume after the jam");
}

static void words_fit(Face &f) {
  printf("every line fits its panel\n");
  // I only need to measure a particular line once.
  std::set<std::string> all;
  Mood m;
  Pose p;
  World w;
  for (int scene = 0; scene < 12000; scene++) {
    w.linked = dice() % 10 != 0;
    w.lock = (Lock) (dice() % 6);
    w.door = (Door) (dice() % 3);
    w.visitor = dice() % 4 == 0;
    w.night = dice() % 2;
    w.battery = dice() % 4 == 0 ? -1 : (int) (dice() % 101);
    const int n = 20 + dice() % 60; const bool hold = dice() % 5 == 0;
    if (dice() % 6 == 0) { m.set(w); m.ring(); }
    for (int i = 0; i < n; i++) {
      m.set(w);
      m.press(hold && i > 5 && i < (int) (8 + dice() % 60), DT);
      m.tick(DT * 3, p);
      if (p.words[0]) all.emplace(p.words);
    }
  }
  int letters_wrong = 0;
  for (const auto &s : all) {
    Pose q;
    memcpy(q.words, s.c_str(), s.size() + 1);
    f.redraw_all();
    f.prepare(q);
    int want = 0;
    for (char c : s)
      want += c != ' ' && c != '|';
    if (f.letters() != want) { letters_wrong++; printf("  '%s' lost %d letters\n", s.c_str(), want - f.letters()); }
  }
  printf("  %zu different lines\n", all.size());
  CHECK(all.size() > 40 && letters_wrong == 0, "%d lines don't fit", letters_wrong);
  // Even an odd or very long message must stay inside the available memory.
  for (int i = 0; i < 3000; i++) {
    Pose q;
    const int n = dice() % MAX_LINE;
    for (int k = 0; k < n; k++) q.words[k] = (char) (dice() % 7 == 0 ? '|' : dice() % 5 == 0 ? ' ' : 1 + dice() % 255);
    q.words[n] = 0;  // n is always below MAX_LINE.
    q.words_age = dice01() * 7;
    f.prepare(q);
    uint16_t row[W];
    for (int y = 230; y < 310; y++) f.row(y, row, false);
  }
}

// Drawing only what changed must give the same picture as drawing everything.
static void partial_redraw_matches_full_frame(Face &f) {
  printf("drawing only the changed rows gives the same picture\n");
  Mood m;
  m.settings.night_grace = 3;
  Story story;
  Pose p;
  std::vector<uint16_t> fb(W * H), whole(W * H);
  long wrong = 0, frames = 0, rows = 0;
  f.redraw_all();
  for (int i = 0; i < 30 * 118; i++) {
    m.set(story.tick(DT, false));
    if (story.rang()) m.ring();
    m.tick(DT, p);
    f.prepare(p);
    frames++;
    for (int y = f.first_row(); y <= f.last_row(); y++) {
      f.row(y, &fb[y * W], false);
      rows++;
    }
    if (i % 7 == 0) {
      f.redraw_all();
      f.prepare(p);
      for (int y = 0; y < H; y++) f.row(y, &whole[y * W], false);
      if (fb != whole) {
        wrong++;
        fb = whole;
      }
    }
  }
  printf("  %ld frames, %.0f%% of the rows needed drawing\n", frames, 100.0 * rows / (frames * H));
  CHECK(wrong == 0, "%ld frames differ", wrong);
}

static void odd_poses(Face &f) {
  printf("survives any pose\n");
  uint16_t row[W];
  for (int i = 0; i < 1500; i++) {
    Pose p;
    // I deliberately go past the normal limits for brightness and eye movement.
    for (auto &e : p.eye) {
      e.open = dice01() * 1.4f - 0.2f;
      e.gx = dice01() * 300 - 150;
      e.gy = dice01() * 300 - 150;
      e.pupil = dice01() * 3 - 1;
      e.fire = dice01() * 3 - 1;
    }
    p.time = dice01() * 7111;
    p.heat = dice01() * 2 - 0.5f;
    p.cold = dice01() * 1.4f - 0.2f;
    p.burn = dice01();
    p.ambient = dice01() * 1.5f - 0.2f;
    p.bolt = dice01() * 1.6f - 0.3f;
    p.bolt_glow = dice01() * 1.5f;
    p.ember = dice01() * 1.5f;
    p.weld_age = dice01() * 9 - 1;
    p.ring = dice01() * 6 - 2;
    p.words_heat = dice01() * 2;
    p.shake_x = (int8_t) (dice() % 9 - 4);
    p.shake_y = (int8_t) (dice() % 9 - 4);
    p.demo = dice() % 2;
    for (auto &b : p.burst) {
      b = Burst{dice01() * 400 - 100, dice01() * 600 - 100, dice01() * 2 - 0.3f,
                dice() % 2 ? 390.0f : 0.0f, (uint8_t) dice(), (uint8_t) dice()};
    }
    f.prepare(p);
    for (int y = 0; y < H; y += 1 + dice() % 3) f.row(y, row, dice() % 2);
  }
}

int main() {
  never_guesses();
  button_only_locks();
  alarms();
  doorbell();
  missing_door_sensor();
  Face f;
  if (!f.begin(take, take, give)) { printf("no memory\n"); return 1; }
  words_fit(f);
  partial_redraw_matches_full_frame(f);
  odd_poses(f);
  if (failures) printf("\n%d checks FAILED\n", failures);
  else printf("\nall checks passed\n");
  return failures != 0;
}

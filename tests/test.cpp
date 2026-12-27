// Runs on your Mac, no board needed:  make test
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
static uint32_t dice() { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static float dice01() { return (dice() & 0xFFFFFF) / 16777215.0f; }

static constexpr float DT = 1 / 30.0f;

static bool really_locked(const World &w) { return w.linked && w.lock == Lock::LOCKED && w.door != Door::OPEN; }
static bool looks_locked(const Pose &p) { return p.eye[0].open < 0.08f && p.bolt > 0.95f && p.cold < 0.25f; }
static bool says_locked(const Pose &p) {
  for (const char *s : {"SHUT", "LOCKED.|", "HOLDS", "HOME", "KEEP", "SLEEPS"})
    if (strstr(p.words, s) != nullptr && strstr(p.words, "NOT LOCKED") == nullptr) return true;
  return false;
}

// The rule that matters most: whatever happens, it never looks or reads "locked" unless the door is.
static void never_guesses() {
  printf("never shows locked on a guess\n");
  Mood m; Pose p; World w;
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
      if (looks_locked(p)) looked++;
      wrong_look = !ok && looks_locked(p) ? wrong_look + DT : 0;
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

static void button_only_locks() {
  printf("the button only ever locks\n");
  auto hold = [](World w, float seconds) {
    Mood m; Pose p; int asked = 0;
    for (float t = 0; t < 3; t += DT) { m.set(w); m.press(false, DT); m.tick(DT, p); }
    for (float t = 0; t < seconds; t += DT) { m.set(w); asked += m.press(true, DT); m.tick(DT, p); }
    asked += m.press(false, DT);
    return asked;
  };
  World w; w.linked = true; w.lock = Lock::UNLOCKED; w.door = Door::SHUT;
  CHECK(hold(w, 0.3f) == 0, "a short press asked to lock");
  CHECK(hold(w, 1.0f) == 0, "1.0 s was enough");
  CHECK(hold(w, 6.0f) == 1, "a long hold should ask exactly once");
  w.lock = Lock::LOCKED; CHECK(hold(w, 6) == 0, "asked although it was locked");
  w.lock = Lock::UNKNOWN; CHECK(hold(w, 6) == 0, "asked although the lock doesn't answer");
  w.linked = false; w.lock = Lock::UNLOCKED; CHECK(hold(w, 6) == 0, "asked although nobody listens");
  // Asked, but the lock never moves: it has to say so.
  w = World(); w.linked = true; w.lock = Lock::UNLOCKED; w.door = Door::SHUT;
  Mood m; Pose p; bool said = false;
  for (float t = 0; t < 20; t += DT) { m.set(w); m.press(t > 2 && t < 4, DT); m.tick(DT, p); said |= strstr(p.words, "NOT MOVE") != nullptr; }
  CHECK(said, "the bolt didn't move and it kept quiet");
}

static void alarms() {
  printf("turns red when it should\n");
  auto run = [](Mood &m, World w, float s) { Pose p; for (float t = 0; t < s; t += DT) { m.set(w); m.tick(DT, p); } return m.state(); };
  World w; w.linked = true; w.lock = Lock::UNLOCKED; w.door = Door::SHUT; w.night = true;
  { Mood m; CHECK(run(m, w, 290) == State::AWAKE, "red before five minutes"); CHECK(run(m, w, 15) == State::LEFT_OPEN, "not red after five minutes");
    w.lock = Lock::LOCKED; CHECK(run(m, w, 1) == State::ASLEEP, "locking didn't calm it"); }
  w.lock = Lock::UNLOCKED; w.night = false;
  { Mood m; CHECK(run(m, w, 3600) == State::AWAKE, "red by day");
    w.night = true; CHECK(run(m, w, 280) == State::AWAKE, "red right at sunset"); CHECK(run(m, w, 30) == State::LEFT_OPEN, "never red after sunset"); }
  w = World(); w.linked = true; w.lock = Lock::LOCKED; w.door = Door::OPEN;
  { Mood m; CHECK(run(m, w, 3) != State::ASLEEP, "asleep with the door open"); CHECK(run(m, w, 3) == State::BOLT_OUT, "missed a bolt thrown on an open door"); }
  w = World(); w.linked = true; w.lock = Lock::JAMMED; { Mood m; CHECK(run(m, w, 1) == State::CAUGHT, "missed a jam"); }
  w = World(); { Mood m; CHECK(run(m, w, 1) == State::HOUSE_SILENT, "Home Assistant is gone"); }
  w.linked = true; { Mood m; CHECK(run(m, w, 1) == State::GATE_UNSEEN, "the lock doesn't answer"); }
}

static void doorbell() {
  printf("hears the doorbell, and nothing else changes\n");
  auto live = [](Mood &m, Pose &p, const World &w, float s) { for (float t = 0; t < s; t += DT) { m.set(w); m.tick(DT, p); } };
  auto speaks_of_it = [](const Pose &p) { return strstr(p.words, "CALLS") != nullptr || strstr(p.words, "RUNG") != nullptr; };
  World w; w.linked = true; w.lock = Lock::LOCKED; w.door = Door::SHUT; w.battery = 84;
  { Mood m; Pose p; live(m, p, w, 12);
    m.ring(); live(m, p, w, 1.5f);
    CHECK(speaks_of_it(p), "it says '%s'", p.words);
    CHECK(p.eye[VISITOR_EYE].open > 0.9f, "the eye that watches outside stayed shut");
    CHECK(p.ring > 1 && looks_locked(p) && m.state() == State::ASLEEP, "the bell changed how the lock looks");
    live(m, p, w, 25);
    CHECK(!speaks_of_it(p) && p.ring < 0 && p.eye[VISITOR_EYE].open < 0.05f, "it never got over the bell"); }
  { Mood m; Pose p; w.lock = Lock::JAMMED; live(m, p, w, 5); m.ring(); live(m, p, w, 2);
    CHECK(!speaks_of_it(p) && m.alarm(), "the bell hid an alarm"); }
  { Mood m; Pose p; w.linked = false; live(m, p, w, 5); m.ring(); live(m, p, w, 2);
    CHECK(!speaks_of_it(p) && p.ring < 0, "it heard a bell without Home Assistant"); }
}

static void words_fit(Face &f) {
  printf("every line fits its panel\n");
  // Collect everything it can say by living through a lot of situations.
  std::vector<std::string> all;
  Mood m; Pose p; World w;
  for (int scene = 0; scene < 12000; scene++) {
    w.linked = dice() % 10 != 0; w.lock = (Lock) (dice() % 6); w.door = (Door) (dice() % 3); w.visitor = dice() % 4 == 0; w.night = dice() % 2;
    w.battery = dice() % 4 == 0 ? -1 : (int) (dice() % 101);
    const int n = 20 + dice() % 60; const bool hold = dice() % 5 == 0;
    if (dice() % 6 == 0) { m.set(w); m.ring(); }
    for (int i = 0; i < n; i++) {
      m.set(w); m.press(hold && i > 5 && i < (int) (8 + dice() % 60), DT); m.tick(DT * 3, p);
      bool known = p.words[0] == 0;
      for (auto &s : all) known |= s == p.words;
      if (!known) all.push_back(p.words);
    }
  }
  int letters_wrong = 0;
  for (auto &s : all) {
    Pose q; strncpy(q.words, s.c_str(), MAX_LINE - 1);
    f.redraw_all(); f.prepare(q);
    int want = 0; for (char c : s) want += c != ' ' && c != '|';
    if (f.letters() != want) { letters_wrong++; printf("  '%s' lost %d letters\n", s.c_str(), want - f.letters()); }
  }
  printf("  %zu different lines\n", all.size());
  CHECK(all.size() > 40 && letters_wrong == 0, "%d lines don't fit", letters_wrong);
  // Anything at all from Home Assistant, however long or odd.
  for (int i = 0; i < 3000; i++) {
    Pose q; const int n = dice() % MAX_LINE;
    for (int k = 0; k < n; k++) q.words[k] = (char) (dice() % 7 == 0 ? '|' : dice() % 5 == 0 ? ' ' : 1 + dice() % 255);
    q.words[n < MAX_LINE ? n : MAX_LINE - 1] = 0; q.words_age = dice01() * 7;
    f.prepare(q);
    uint16_t row[W];
    for (int y = 230; y < 310; y++) f.row(y, row, false);
  }
}

// Drawing only what changed must give the same picture as drawing everything.
static void short_cuts_are_right(Face &f) {
  printf("drawing only the changed rows gives the same picture\n");
  Mood m; m.settings.night_grace = 3; Story story; Pose p;
  std::vector<uint16_t> fb(W * H), whole(W * H);
  long wrong = 0, frames = 0, rows = 0;
  f.redraw_all();
  for (int i = 0; i < 30 * 118; i++) {
    m.set(story.tick(DT, false)); if (story.rang()) m.ring(); m.tick(DT, p); f.prepare(p); frames++;
    if (f.changed()) for (int y = f.first_row(); y <= f.last_row(); y++) { f.row(y, &fb[y * W], false); rows++; }
    if (i % 7 == 0) {
      f.redraw_all(); f.prepare(p);
      for (int y = 0; y < H; y++) f.row(y, &whole[y * W], false);
      if (memcmp(fb.data(), whole.data(), fb.size() * 2) != 0) { wrong++; fb = whole; }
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
    for (auto &e : p.eye) { e.open = dice01() * 1.4f - 0.2f; e.gx = dice01() * 300 - 150; e.gy = dice01() * 300 - 150; e.pupil = dice01() * 3 - 1; e.fire = dice01() * 3 - 1; }
    p.time = dice01() * 7111; p.heat = dice01() * 2 - 0.5f; p.cold = dice01() * 1.4f - 0.2f; p.burn = dice01(); p.ambient = dice01() * 1.5f - 0.2f;
    p.bolt = dice01() * 1.6f - 0.3f; p.bolt_glow = dice01() * 1.5f; p.ember = dice01() * 1.5f; p.weld_age = dice01() * 9 - 1; p.ring = dice01() * 6 - 2; p.words_heat = dice01() * 2;
    p.shake_x = (int8_t) (dice() % 9 - 4); p.shake_y = (int8_t) (dice() % 9 - 4); p.demo = dice() % 2;
    for (auto &b : p.burst) b = Burst{dice01() * 400 - 100, dice01() * 600 - 100, dice01() * 2 - 0.3f, dice() % 2 ? 390.0f : 0.0f, (uint8_t) dice(), (uint8_t) dice()};
    f.prepare(p);
    for (int y = 0; y < H; y += 1 + dice() % 3) f.row(y, row, dice() % 2);
  }
}

int main() {
  never_guesses();
  button_only_locks();
  alarms();
  doorbell();
  Face f;
  if (!f.begin(take, take, give)) { printf("no memory\n"); return 1; }
  words_fit(f);
  short_cuts_are_right(f);
  odd_poses(f);
  printf(failures ? "\n%d checks FAILED\n" : "\nall checks passed\n", failures);
  return failures != 0;
}

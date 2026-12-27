// cerberus: the face.
//
// Everything on the screen is worked out here, by the board itself: there are no pictures.
// This file and face.cpp know nothing about ESPHome, so the same code runs on the board,
// in the browser preview and in the tests.
#pragma once
#include <cstddef>
#include <cstdint>

namespace hound_core {

constexpr int W = 172;
constexpr int H = 320;

enum EyeIndex : uint8_t { LOCK_EYE = 0, DOOR_EYE = 1, VISITOR_EYE = 2 };

struct EyePose {
  float open = 0;         // 0 shut, 1 wide open
  float gx = 0, gy = 0;   // where it looks, in pixels from the middle
  float pupil = 0.4f;     // 0 pinpoint, 1 wide
  float fire = 0;         // how brightly it burns, 0 to 1
};

// A shower of sparks. Every spark follows from the numbers here, so nothing has to be stored.
struct Burst {
  float x = 0, y = 0;     // where it starts
  float age = -1;         // seconds since it started, below 0 when there is none
  float sweep = 0;        // px/s the source travels along x (the weld), 0 for one hit
  uint8_t count = 0;
  uint8_t seed = 0;
};

// The doorbell: a high stroke, a low one RING_LOW seconds later, and all still after RING_TIME.
constexpr float RING_LOW = 0.62f, RING_TIME = 3.4f;

constexpr int MAX_BURSTS = 3;
constexpr int MAX_LINE = 72;

struct Pose {
  float time = 0;         // seconds, keeps the fire moving
  EyePose eye[3];
  float heat = 0;         // 0 cold metal, 1 red-hot
  float cold = 0;         // 0 living bronze, 1 a green statue with blank eyes
  float burn = 0;         // 1 while the green burns off: its edge glows
  float ambient = 1;      // light falling on the metal
  float bolt = 1;         // 0 drawn back, 1 home
  float bolt_glow = 0;    // hot from the strike
  float ember = 0;        // light leaking through the shut lids and the keyhole
  float weld_age = -1;    // seconds since the lids met, below 0 when there is no weld
  float ring = -1;        // seconds since the doorbell, below 0 when it is quiet
  char words[MAX_LINE] = "";
  float words_age = 99;   // seconds since the words were struck
  float words_fade = 1;   // 1 there, 0 gone
  float words_heat = 0;   // keeps the letters glowing
  Burst burst[MAX_BURSTS];
  bool demo = false;      // puts up a DEMO sign
  int8_t shake_x = 0, shake_y = 0;  // the whole mask jolts, in pixels
};

class Face {
 public:
  using Alloc = void *(*)(size_t bytes);
  using Release = void (*)(void *);
  using Progress = void (*)(void *who, float done);  // called now and then while forging, 0 to 1

  // Forges the mask, which takes the board a few seconds.
  // `big` hands out the large tables, `fast` the small busy ones.
  bool begin(Alloc big, Alloc fast, Release release, Progress progress = nullptr, void *who = nullptr);

  // Gets a frame ready. Afterwards only the rows from first_row() to last_row() need drawing.
  void prepare(const Pose &pose);
  bool changed() const { return this->row0_ <= this->row1_; }
  int first_row() const { return this->row0_; }
  int last_row() const { return this->row1_; }
  void redraw_all() { this->full_ = true; }
  int letters() const { return this->letters_; }  // how many letters the words came to

  // Draws one row of W pixels, RGB565, with the bytes swapped if the screen wants that.
  void row(int y, uint16_t *out, bool swap);

 private:
  struct Eye {
    int cx, cy;
    float hw, up, dn;           // the socket: half width, height above and below the middle
    float seam, top, bottom;    // lid edges at x = cx: shut, and wide open
    int iris;                   // radius, px
    int x0, x1, y0, y1;         // the box around the socket, x1 and y1 not included
    int lid_h;
    uint8_t *cover;             // how much of each pixel is socket
    uint8_t *ball;              // light on the eyeball
    uint8_t *glint;             // the wet highlight
    uint32_t *lid_bronze[2], *lid_green[2];  // upper and lower lid, row 0 is the edge
    uint32_t *lid[2];           // the same in the present light
    uint8_t *polar_r, *polar_t; // distance and angle from the iris centre, in half pixels
    int polar_n;
    // worked out for every frame
    int16_t *edge_t, *edge_b;   // lid edges for each column, 1/16 px
    int ox, oy;                 // iris centre in half pixels
    uint8_t rtex[256], rgain[256], rball[256];  // what each distance from the centre shows
    int fire;                   // 0 to 256
    int shut;                   // 0 open .. 256 shut
  };

  struct Spark { int16_t x, next; uint32_t c; };

  bool forge_(Alloc big, Release release, Progress progress, void *who);
  void make_eye_(Eye &e, Alloc big, Alloc fast);
  void make_iris_();
  void relight_(const Pose &p);
  void palettes_();
  void place_words_(const Pose &p);
  void place_sparks_(const Pose &p);
  void eye_row_(const Eye &e, int y, uint32_t *line);
  void bolt_row_(int y, uint32_t *line);
  void words_row_(int y, uint32_t *line);
  void ring_row_(int y, uint32_t *line);
  void demo_row_(int y, uint32_t *line);

  Eye eye_[3];
  uint32_t *metal_ = nullptr;      // the mask in the present light
  uint32_t *bronze_ = nullptr;     // under full light
  uint32_t *green_ = nullptr;      // the same, gone green
  uint8_t *lit_[3] = {};           // how each spot answers to the light of each eye
  uint8_t *hot_ = nullptr;         // how soon each spot glows
  uint8_t *creep_ = nullptr;       // how soon each spot goes green
  uint8_t *part_ = nullptr;        // which part of the mask: plate, bolt channel, keeper, keyhole
  uint8_t *far_ = nullptr;         // how far each spot is from the eye that watches outside, 2 px steps
  uint8_t *iris_tex_ = nullptr;
  uint8_t *flow_tex_ = nullptr;

  uint32_t warm_[256];             // bronze lit by the eyes
  uint32_t glow_[256];             // glowing metal, dark to white-hot
  uint32_t fire_[256];             // the iris
  uint32_t ball_[256];             // the eyeball
  uint8_t swirl_[64];
  uint8_t weld_[W];

  float lit_ambient_ = -1, lit_cold_ = -1, lit_burn_ = -1;
  uint8_t g_[3] = {};
  uint8_t heat_ = 0, cold_ = 0, ember_ = 0, bolt_glow_ = 0;
  int bolt_x_ = 0;
  uint8_t flow_phase_ = 0;
  bool welding_ = false;
  int16_t wave_[128];              // light the bell adds (above 0) or takes, by distance
  bool ringing_ = false;

  static constexpr int MAX_LETTERS = 48;
  struct Letter { const uint8_t *alpha; int16_t x, y; uint8_t w, h; uint8_t heat; uint8_t ink; };
  Letter letter_[MAX_LETTERS];
  int letters_ = 0;
  int words_y0_ = 0, words_y1_ = 0;
  uint32_t ink_ = 0;

  static constexpr int MAX_SPARKS = 288;
  Spark spark_[MAX_SPARKS];
  int16_t spark_row_[H];
  int sparks_ = 0;

  bool demo_ = false;
  int shake_x_ = 0, shake_y_ = 0;
  uint32_t shown_[3] = {};

  bool full_ = true;
  int row0_ = 0, row1_ = H - 1;
  uint32_t last_key_ = 0;
};

}  // namespace hound_core

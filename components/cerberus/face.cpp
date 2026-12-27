#include "face.h"
#include "animation_math.h"

// The board has to draw this many times a second, so speed beats size here.
#pragma GCC optimize("O3")

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "glyphs.h"

namespace hound_core {

// Color and texture helpers

// A color is three 9-bit channels in one word: red at bit 20, green at 10, blue at 0.
// The spare bit above each channel catches the overflow when two colors are added.
static constexpr uint32_t OVER = 0x20080200u;
static constexpr uint32_t KEEP = 0x1FF7FDFFu;

static inline uint32_t add(uint32_t a, uint32_t b) {
  uint32_t v = a + b, m = v & OVER;
  return (v | (m - (m >> 9))) & KEEP;
}
static inline uint32_t mix(uint32_t a, uint32_t b, uint32_t k) {  // k: 0 gives a, 256 gives b
  const uint32_t j = 256 - k;
  uint32_t r = ((a >> 20) * j + (b >> 20) * k) >> 8;
  uint32_t g = (((a >> 10) & 1023) * j + ((b >> 10) & 1023) * k) >> 8;
  uint32_t l = ((a & 1023) * j + (b & 1023) * k) >> 8;
  return r << 20 | g << 10 | l;
}
static inline uint32_t dim(uint32_t a, uint32_t k) {  // k: 0 to 256
  return ((a >> 20) * k >> 8) << 20 | (((a >> 10) & 1023) * k >> 8) << 10 | ((a & 1023) * k >> 8);
}

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline float smooth(float lo, float hi, float v) {
  return ease((v - lo) / (hi - lo));
}
static inline float bump(float v) {  // a round ridge between -1 and 1
  v = 1 - v * v;
  return v > 0 ? sqrtf(v) : 0;
}
static inline float gauss(float v) { return expf(-v * v); }

static inline uint32_t hash(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
  return x;
}
static inline float hash01(int x, int y, int s) {
  return (hash((uint32_t) x * 73856093u ^ (uint32_t) y * 19349663u ^ (uint32_t) s * 83492791u) & 0xFFFF) / 65535.0f;
}
// The iris wraps left to right. The moving fire also wraps top to bottom.
// Using the same sample at both edges keeps the seam out of sight.
static int wrap_index(int index, int period) {
  return period ? ((index % period) + period) % period : index;
}

static float noise(float x, float y, int seed, int wrap_x = 0, int wrap_y = 0) {
  const int ix = (int) floorf(x), iy = (int) floorf(y);
  const int x0 = wrap_index(ix, wrap_x), x1 = wrap_index(ix + 1, wrap_x);
  const int y0 = wrap_index(iy, wrap_y), y1 = wrap_index(iy + 1, wrap_y);
  const float fx = ease(x - ix), fy = ease(y - iy);
  const float top = lerp(hash01(x0, y0, seed), hash01(x1, y0, seed), fx);
  const float bottom = lerp(hash01(x0, y1, seed), hash01(x1, y1, seed), fx);
  return lerp(top, bottom, fy);
}

static float cloud(float x, float y, int s) {
  return noise(x, y, s) * 0.5f + noise(x * 2.1f, y * 2.1f, s + 1) * 0.3f + noise(x * 4.3f, y * 4.3f, s + 2) * 0.2f;
}

struct V3 { float x, y, z; };
static inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static inline V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
static inline V3 operator*(V3 a, V3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
static inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 unit(V3 a) { return a * (1.0f / sqrtf(dot(a, a))); }
static inline V3 blend(V3 a, V3 b, float t) { return a * (1 - t) + b * t; }

// Light adds up in straight numbers; screens want them bent. This table does the bending.
static uint16_t bend_[1025];
static void make_bend() {
  for (int i = 0; i <= 1024; i++)
    bend_[i] = (uint16_t) lroundf(powf(i / 1024.0f, 1 / 2.2f) * 511);
}
static uint32_t pack(V3 c) {
  auto ch = [](float v) -> uint32_t { return bend_[clampi((int) (v * 1024), 0, 1024)]; };
  return ch(c.x) << 20 | ch(c.y) << 10 | ch(c.z);
}
static V3 film(V3 c) {  // keeps highlights from clipping
  auto f = [](float v) { return 1 - expf(-v * 1.35f); };
  return {f(c.x), f(c.y), f(c.z)};
}

// Shapes I use to build the mask

// Distance to an almond with its corners at +-hw, reaching `up` above and `dn` below.
static float almond(float x, float y, float hw, float up, float dn) {
  const float rt = (hw * hw + up * up) / (2 * up), rb = (hw * hw + dn * dn) / (2 * dn);
  const float ty = rt - up, by = dn - rb;
  const float dt = sqrtf(x * x + (y - ty) * (y - ty)) - rt;
  const float db = sqrtf(x * x + (y - by) * (y - by)) - rb;
  if (dt <= 0 && db <= 0)
    return dt > db ? dt : db;
  const float ax = fabsf(x) - hw;
  float d = sqrtf(ax * ax + y * y);  // the nearer corner
  if (dt > 0 && ty + (y - ty) * rt / (dt + rt) <= 0 && dt < d) d = dt;
  if (db > 0 && by + (y - by) * rb / (db + rb) >= 0 && db < d) d = db;
  return d;
}
static float slab(float x, float y, float hx, float hy, float r) {  // rounded box
  const float qx = fabsf(x) - hx + r, qy = fabsf(y) - hy + r;
  const float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
  const float in = qx > qy ? qx : qy;
  return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - r;
}
static float keyhole(float x, float y) {
  const float ring = sqrtf(x * x + y * y) - 4.6f;
  const float t = clamp01(y / 14.0f);
  const float skirt = fmaxf(fabsf(x) - (1.7f + 2.6f * t), fmaxf(-y, y - 14.0f));
  return ring < skirt ? ring : skirt;
}

// One repeat of the Greek key, 8 by 7.
static const uint8_t KEY[7] = {0b11111110, 0b10000010, 0b10111010, 0b10101010, 0b10100010, 0b10111110, 0b10000000};
static float greek_key(float x, float y) {
  const int c = (int) floorf(x), r = (int) floorf(y);
  if (r < 0 || r > 7) return 0;
  if (r == 7) return 1;
  return (KEY[r] >> (7 - (((c % 8) + 8) % 8))) & 1;
}

static constexpr int BOLT_Y = 208;          // middle of the bolt
static constexpr int KEEPER_X[2] = {50, 122};
static constexpr int WORDS_Y = 268;         // middle of the lettering
static constexpr int WORDS_TOP = WORDS_Y - 36;
static constexpr int WORDS_BOTTOM = WORDS_Y + 36;
static constexpr int KEYHOLE_Y = 166;

enum Part : uint8_t { PLATE = 0, CHANNEL = 1, KEEPER = 2, HOLE = 3, PANEL = 4 };

// Lighting the bronze

static const V3 LAMP = unit({-0.50f, -0.62f, 0.60f});
static const V3 HALF = unit({-0.50f / 1.6f, -0.62f / 1.6f, (0.60f + 1.0f) / 1.6f});

// Old metal in a dim room: one cool lamp up on the left and a horizon mirrored in it.
static V3 metal(V3 n, V3 base, V3 shine, float open, float gloss) {
  const float d = dot(n, LAMP), s = dot(n, HALF);
  const float lit = d > 0 ? d : 0;
  const float spec = s > 0 ? powf(s, 46) * 1.05f + powf(s, 11) * 0.12f : 0;
  const float ry = 2 * n.z * n.y;  // where the mirrored ray goes
  const float sky = 0.022f + 0.24f * gauss((ry + 0.50f) / 0.17f) + 0.055f * gauss((ry - 0.55f) / 0.22f);
  const V3 lamp = {0.80f, 0.82f, 0.88f}, fill = {0.055f, 0.050f, 0.050f};
  V3 c = base * (lamp * (lit * lit * 0.78f) + fill) * open;
  return c + shine * lamp * ((spec + sky * open) * gloss);
}
static const V3 BRONZE = {0.200f, 0.098f, 0.040f}, BRONZE_SHINE = {0.92f, 0.56f, 0.25f};
static const V3 WORN = {0.560f, 0.315f, 0.120f};  // where hands have polished it
static const V3 GREEN = {0.070f, 0.185f, 0.155f}, GREEN_SHINE = {0.30f, 0.46f, 0.40f};

// I average a short stretch of pixels, then slide it along one pixel at a time.
// For a row I move one place in memory. For a column I move one screen width.
static void blur_line(const float *src, float *dst, int length, int stride, int radius) {
  const float scale = 1.0f / (2 * radius + 1);
  auto sample = [&](int i) { return src[clampi(i, 0, length - 1) * stride]; };
  float sum = 0;
  for (int i = -radius; i <= radius; i++)
    sum += sample(i);
  for (int i = 0; i < length; i++) {
    dst[i * stride] = sum * scale;
    sum += sample(i + radius + 1) - sample(i - radius);
  }
}

static void blur(float *pixels, float *tmp, int radius) {
  for (int y = 0; y < H; y++)
    blur_line(pixels + y * W, tmp + y * W, W, 1, radius);
  for (int x = 0; x < W; x++)
    blur_line(tmp + x, pixels + x, H, W, radius);
}

bool Face::forge_(Alloc big, Release release, Progress progress, void *who) {
  auto told = [&](float done) { if (progress) progress(who, done); };
  float *h = (float *) big(W * H * sizeof(float));
  float *hb = (float *) big(W * H * sizeof(float));
  float *tmp = (float *) big(W * H * sizeof(float));
  if (!h || !hb || !tmp) {
    release(h); release(hb); release(tmp);
    return false;
  }
  const Eye &e0 = this->eye_[0], &e1 = this->eye_[1], &e2 = this->eye_[2];

  // First the stamped border, softened a little so its edges catch the light.
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      float v = 0;
      if (y >= 7 && y < 29) {
        for (int j = 0; j < 3; j++)
          for (int i = 0; i < 3; i++) {
            const float px = x + (i + 0.5f) / 3, py = y + (j + 0.5f) / 3;
            float k = 0;
            if (px > 6 && px < 166) k = greek_key((px - 6) / 2, (py - 10) / 2) * 1.9f;
            v += k / 9;
          }
      }
      h[y * W + x] = v;
    }
  blur(h, tmp, 1);

  for (int y = 0; y < H; y++) {
    if (!(y & 7)) told(0.05f + 0.25f * y / H);
    for (int x = 0; x < W; x++) {
      const float px = x + 0.5f, py = y + 0.5f;
      float z = h[y * W + x];
      uint8_t part = PLATE;
      const float curve = -0.0021f * (px - 86) * (px - 86) - 0.00042f * (py - 150) * (py - 150);
      z += curve;  // The plate and the bolt guides follow the same curve.

      // Hammer marks: the distance to the nearest of a scatter of points makes shallow dishes.
      float near = 99;
      const int cx = (int) floorf(px / 11), cy = (int) floorf(py / 11);
      for (int j = -1; j <= 1; j++)
        for (int i = -1; i <= 1; i++) {
          const float qx = (cx + i + 0.15f + 0.7f * hash01(cx + i, cy + j, 7)) * 11 - px;
          const float qy = (cy + j + 0.15f + 0.7f * hash01(cx + i, cy + j, 8)) * 11 - py;
          const float d = qx * qx + qy * qy;
          if (d < near) near = d;
        }
      float worked = 1;  // how much of the hammering still shows

      // The great eye: a rolled rim, a heavy brow above, fine lines around.
      const float d0 = almond(px - e0.cx, py - e0.cy, e0.hw, e0.up, e0.dn);
      const float above = smooth(6, -26, py - e0.cy);
      if (d0 > -4) {
        z += 4.6f * bump((d0 - 3.6f) / 4.0f);
        z -= 1.6f * gauss((d0 - 9.2f) / 1.1f);
        z += 4.2f * above * bump((d0 - 17.0f) / 7.0f);
        z -= 1.0f * above * gauss((d0 - 25.6f) / 0.9f);
        z -= 1.0f * (1 - above) * (gauss((d0 - 12.6f) / 0.8f) + gauss((d0 - 16.0f) / 0.8f));
        if (d0 < 25) worked = 0.25f;
      }
      // The two small eyes.
      for (const Eye *e : {&e1, &e2}) {
        const float d = almond(px - e->cx, py - e->cy, e->hw, e->up, e->dn);
        z += 3.0f * bump((d - 2.3f) / 2.7f);
        z -= 1.2f * gauss((d - 6.0f) / 0.9f);
        z += 1.2f * bump((d - 9.0f) / 2.4f);
        if (d < 11) worked = 0.2f;
      }
      // The keyhole and the plate around it.
      const float kx = px - 86, ky = py - KEYHOLE_Y;
      const float kp = slab(kx, ky - 4.5f, 11.0f, 16.5f, 10.5f);
      z += 1.7f * smooth(1.2f, -1.2f, kp) + 0.9f * bump((kp + 2.2f) / 1.6f);
      if (kp < 1) worked = 0;
      const float kd = keyhole(kx, ky);
      z -= 4.0f * smooth(0.8f, -1.4f, kd);
      if (kd < 0.3f) part = HOLE;
      // The channel the bolt runs in, open on the right, and its two keepers.
      const float bd = slab(px - 130, py - BOLT_Y, 114, 6.5f, 5.0f);
      z -= 3.4f * smooth(0.8f, -1.6f, bd);
      z += 1.3f * bump((bd - 2.2f) / 1.8f);
      if (bd < 3) worked = 0.1f;
      if (bd < 0) part = CHANNEL;
      for (int kxp : KEEPER_X) {
        const float d = slab(px - kxp, py - BOLT_Y, 8.0f, 11.5f, 2.0f);
        if (d < 1.5f) {
          const float t = smooth(1.0f, -2.2f, d);
          z = lerp(z, curve + 4.2f, t);
          z += 1.5f * bump(sqrtf((px - kxp) * (px - kxp) + (fabsf(py - BOLT_Y) - 7.6f) * (fabsf(py - BOLT_Y) - 7.6f)) / 2.3f);
          worked = 0;
          if (d < 0) part = KEEPER;
        }
      }
      // The panel that carries the words.
      const float wd = slab(px - 86, py - WORDS_Y, 74, 37, 12);
      z -= 2.0f * smooth(0.6f, -1.8f, wd);
      z += 1.7f * bump((wd - 2.4f) / 2.0f);
      if (wd < 5) worked = 0.12f;
      if (wd < 0 && part == PLATE) part = PANEL;
      // Rails of the border.
      z += 1.5f * bump((py - 7.6f) / 1.5f) + 1.5f * bump((py - 28.6f) / 1.5f);
      if (py < 30) worked = 0;
      // Four rivets.
      for (int i = 0; i < 4; i++) {
        const float rx = px - (i & 1 ? 161 : 11), ry = py - (i & 2 ? 146 : 40);
        z += 2.8f * bump(sqrtf(rx * rx + ry * ry) / 3.6f);
      }
      z += worked * near * 0.021f;
      z += (cloud(px * 0.30f, py * 0.30f, 21) - 0.5f) * (0.25f + 0.40f * worked);  // casting grain
      h[y * W + x] = z;
      this->part_[y * W + x] = part;
      hb[y * W + x] = z;
    }
  }

  // Two passes soften the shadows around the raised edges.
  for (int pass = 0; pass < 2; pass++)
    blur(hb, tmp, 4);

  static constexpr float LIGHT_HEIGHT[3] = {15, 8, 8};
  static const float REACH[3] = {62, 30, 30};
  for (int y = 0; y < H; y++) {
    if (!(y & 7)) told(0.30f + 0.62f * y / H);
    for (int x = 0; x < W; x++) {
      const int i = y * W + x;
      const int xl = x ? i - 1 : i, xr = x < W - 1 ? i + 1 : i, yu = y ? i - W : i, yd = y < H - 1 ? i + W : i;
      const V3 n = unit({-(h[xr] - h[xl]) * 0.62f, -(h[yd] - h[yu]) * 0.62f, 1});
      const float hollow = hb[i] - h[i];
      const float depth = hollow > 0 ? hollow : 0;
      float open = clamp01(1 - depth * 0.30f);
      open = 0.12f + 0.88f * open;
      const float grain = cloud(x * 0.11f, y * 0.11f, 31), fine = noise(x * 0.9f, y * 0.9f, 41);
      const float crust = smooth(0.42f, 0.95f, grain * 0.85f + depth * 0.34f);
      // Rounded glass and falling light towards the edges.
      const float edge = slab(x + 0.5f - 86, y + 0.5f - 160, 86, 160, 26);
      const float fall = smooth(1.0f, -44.0f, edge) * 0.80f + 0.20f;
      const uint8_t part = this->part_[i];
      const float deep = part == HOLE ? 0.05f : part == CHANNEL ? 0.34f : part == PANEL ? 0.62f : 1;

      const float worn = smooth(0.25f, 1.7f, -hollow) * (part == PANEL ? 0.3f : 1);
      const V3 base = blend(blend(BRONZE * (0.70f + 0.60f * fine), GREEN * 0.80f, crust * 0.70f), WORN, worn * 0.85f);
      V3 b = metal(n, base, BRONZE_SHINE * (1 - crust * 0.80f * (1 - worn)), open, 0.42f + 0.25f * fine + 0.75f * worn);
      const V3 pale = blend(GREEN, V3{0.30f, 0.46f, 0.38f}, smooth(0.45f, 0.75f, cloud(x * 0.2f, y * 0.2f, 51)));
      V3 g = metal(n, pale * (0.70f + 0.6f * fine), GREEN_SHINE, open, 0.20f);
      this->bronze_[i] = pack(film(b * (fall * deep * 1.45f)));
      this->green_[i] = pack(film(g * (fall * deep * 1.5f)));

      // How this spot answers to each burning eye.
      for (int k = 0; k < 3; k++) {
        const Eye &e = this->eye_[k];
        const V3 l = {e.cx - (x + 0.5f), e.cy - (y + 0.5f), LIGHT_HEIGHT[k] - h[i] * 0.5f};
        const float len = sqrtf(dot(l, l));
        const V3 lu = l * (1 / len);
        const float d = dot(n, lu);
        const V3 hv = unit(lu + V3{0, 0, 1});
        const float s = powf(clamp01(dot(n, hv)), 18);
        const float fade = 1 / (1 + (len / REACH[k]) * (len / REACH[k]) * 1.6f);
        const float v = ((d > 0 ? d : 0) * (0.30f + 0.38f * worn) + s * (0.40f + 0.55f * worn)) * fade * open * (1 - crust * 0.35f) * (part == HOLE ? 0 : 1);
        this->lit_[k][i] = (uint8_t) clampi((int) (sqrtf(v) * 255), 0, 255);
      }

      // Red heat spreads from the great eye and shows first in the cracks.
      const float d0 = almond(x + 0.5f - e0.cx, y + 0.5f - e0.cy, e0.hw, e0.up, e0.dn);
      const float spread = expf(-(d0 > 0 ? d0 : 0) / 52);
      const float w1 = noise(x * 0.045f, y * 0.045f, 61) * 2.2f, w2 = noise(x * 0.045f, y * 0.045f, 62) * 2.2f;
      const float vein = 1 - fabsf(2 * noise(x * 0.075f + w1, y * 0.075f + w2, 63) - 1);
      const float hot = (0.13f + 0.50f * spread) * (0.72f + 0.42f * grain) + (0.10f + 0.16f * spread) * powf(vein, 12) + depth * 0.02f;
      this->hot_[i] = (uint8_t) clampi((int) (hot * 235), 0, 255);

      const float slow = cloud(x * 0.035f, y * 0.035f, 71) * 0.75f + grain * 0.35f - depth * 0.08f;
      this->creep_[i] = (uint8_t) clampi((int) ((slow - 0.18f) * 330), 0, 255);
    }
  }

  // The lids: the same metal, bent over the eyeball, with a bright edge and engraved lines.
  for (Eye &e : this->eye_) {
    const int w = e.x1 - e.x0;
    const float scale = e.hw / 68.0f, rb = e.hw * 1.02f;
    for (int lower = 0; lower < 2; lower++) {
      auto relief = [&](float x, float d) {
        float z = 2.6f * (1 - expf(-d / 1.3f));
        const float s1 = scale > 0.6f ? 5.5f : 3.2f, s2 = scale > 0.6f ? 8.5f : 99, s3 = scale > 0.6f ? (lower ? 99 : 33.0f) : 99;
        z -= 1.1f * gauss((d - s1) / 0.9f) + 1.0f * gauss((d - s2) / 0.8f) + 1.0f * gauss((d - s3) / 0.9f);
        if (scale > 0.6f && !lower) {  // short strokes fanning out between the lines
          const float fan = (x - e.cx) / (1 + d * 0.012f) / 8.5f + 0.5f;
          const float off = fan - floorf(fan) - 0.5f;
          z -= 1.0f * gauss(off * 8.5f / (0.55f + 0.05f * (d - 12))) * smooth(11.5f, 14, d) * smooth(29, 22, d);
        }
        z += (cloud(x * 0.3f, d * 0.3f, 81 + lower) - 0.5f) * 0.9f;
        return z;
      };
      for (int d = 0; d < e.lid_h; d++)
        for (int x = 0; x < w; x++) {
          const float px = e.x0 + x + 0.5f, dd = d + 0.5f;
          const float u = (px - e.cx) / e.hw, arch = fmaxf(0, 1 - u * u);
          const float sy = e.seam * arch + (lower ? dd : -dd);  // where it sits when shut
          const float gx = (relief(px + 0.5f, dd) - relief(px - 0.5f, dd));
          const float gd = (relief(px, dd + 0.5f) - relief(px, dd - 0.5f)) * (lower ? 1 : -1);
          const V3 ball = {(px - e.cx) / rb * 0.95f, sy / (rb * 0.62f), 0};
          const V3 n = unit({ball.x - gx * 0.9f, ball.y - gd * 0.9f, 0.85f});
          const float fine = noise(px * 0.9f, dd * 0.9f, 91 + lower), grain = cloud(px * 0.1f, dd * 0.1f, 95 + lower);
          const float dist = -almond(px - e.cx, sy, e.hw, e.up, e.dn);  // the rim shades what lies under it
          const float tuck = 0.30f + 0.70f * smooth(-1, scale > 0.6f ? 11 : 5, dist);
          const float line = 1 - 0.55f * gauss((dd - (scale > 0.6f ? 5.5f : 3.2f)) / 0.9f);
          const float crust = smooth(0.5f, 0.95f, grain) * 0.5f;
          const float worn = smooth(3.2f, 0.4f, dd) * 0.9f + smooth(0.55f, 0.9f, 1 - fabsf(u)) * 0.35f;
          const V3 base = blend(blend(BRONZE * (0.85f + 0.5f * fine), GREEN * 0.8f, crust), WORN, clamp01(worn) * 0.8f);
          V3 b = metal(n, base, BRONZE_SHINE, tuck * line, 0.60f + 0.25f * fine + 0.5f * clamp01(worn));
          V3 g = metal(n, blend(GREEN, V3{0.30f, 0.46f, 0.38f}, smooth(0.4f, 0.8f, grain)), GREEN_SHINE, tuck * line, 0.22f);
          e.lid_bronze[lower][d * w + x] = pack(film(b * (1.65f * tuck)));
          e.lid_green[lower][d * w + x] = pack(film(g * (1.4f * tuck)));
        }
    }
  }
  release(h); release(hb); release(tmp);
  told(1);
  return true;
}

// Eye shapes and textures

// Callers count pixels or entries. I work out the byte count here and check
// each allocation before any drawing code can use that table.
template<typename T>
static bool allocate_table(T *&table, size_t count, Face::Alloc allocate) {
  table = static_cast<T *>(allocate(count * sizeof(T)));
  return table != nullptr;
}

bool Face::make_eye_(Eye &e, Alloc big, Alloc fast) {
  e.x0 = (int) floorf(e.cx - e.hw) - 1; e.x1 = (int) ceilf(e.cx + e.hw) + 2;
  e.y0 = (int) floorf(e.cy - e.up) - 1; e.y1 = (int) ceilf(e.cy + e.dn) + 2;
  const int w = e.x1 - e.x0, h = e.y1 - e.y0;
  e.lid_h = (int) (e.up + e.seam + 4);
  const size_t pixels = w * h;
  if (!allocate_table(e.cover, pixels, big) || !allocate_table(e.ball, pixels, big) ||
      !allocate_table(e.glint, pixels, big))
    return false;

  const size_t lid_pixels = w * e.lid_h;
  for (int k = 0; k < 2; k++) {
    if (!allocate_table(e.lid_bronze[k], lid_pixels, big) ||
        !allocate_table(e.lid_green[k], lid_pixels, big) || !allocate_table(e.lid[k], lid_pixels, big))
      return false;
  }
  if (!allocate_table(e.edge_t, w, fast) || !allocate_table(e.edge_b, w, fast))
    return false;

  const float rb = e.hw * 1.05f, s = e.iris / 31.0f;
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) {
      const float px = e.x0 + x + 0.5f - e.cx, py = e.y0 + y + 0.5f - e.cy;
      const int i = y * w + x;
      e.cover[i] = (uint8_t) lroundf(clamp01(0.5f - almond(px, py, e.hw, e.up, e.dn)) * 255);
      const float nx = px / rb, ny = py / (rb * 0.8f), nn = nx * nx + ny * ny;
      const V3 n = {nx, ny, sqrtf(fmaxf(0.02f, 1 - nn))};
      const float lit = clamp01(dot(n, LAMP));
      e.ball[i] = (uint8_t) clampi((int) ((0.10f + 0.90f * lit * lit) * (0.35f + 0.65f * n.z) * 255), 0, 255);
      // A window mirrored in the wet surface, and its faint twin on the other side.
      const float ax = (px + 12.5f * s), ay = (py + 14.0f * s);
      const float qx = (ax * 0.94f + ay * 0.34f) / (7.4f * s), qy = (ay * 0.94f - ax * 0.34f) / (5.0f * s);
      const float pane = clamp01((1.0f - powf(powf(fabsf(qx), 2.6f) + powf(fabsf(qy), 2.6f), 1 / 2.6f)) * 5.0f * s + 0.1f);
      const float bx = (px - 12.0f * s) / (4.6f * s), by = (py - 14.5f * s) / (2.6f * s);
      const float twin = expf(-(bx * bx + by * by)) * 0.42f;
      e.glint[i] = (uint8_t) clampi((int) ((pane * (0.80f - 0.22f * qy) + twin) * 255), 0, 255);
    }
  // Polar table at half-pixel steps, so the iris can glide.
  const float out = e.iris * 1.42f;
  e.polar_n = (int) ceilf(out) * 2 + 2;  // reach on each side, in half pixels
  const int n = e.polar_n * 2;
  if (!allocate_table(e.polar_r, n * n, big) || !allocate_table(e.polar_t, n * n, big))
    return false;
  for (int y = 0; y < n; y++)
    for (int x = 0; x < n; x++) {
      const float dx = (x - e.polar_n) * 0.5f, dy = (y - e.polar_n) * 0.5f;
      const float r = sqrtf(dx * dx + dy * dy) / out;
      e.polar_r[y * n + x] = r >= 1 ? 255 : (uint8_t) (r * 255);
      e.polar_t[y * n + x] = (uint8_t) lroundf((atan2f(dy, dx) / 6.2831853f + 1) * 256);
    }
  return true;
}

// I store the iris in 256 steps around the eye and 64 from pupil to rim.
void Face::make_iris_() {
  for (int t = 0; t < 256; t++)
    for (int k = 0; k < 64; k++) {
      const float r = k / 63.0f, a = t / 256.0f;
      const float wave = (noise(a * 14, r * 2.2f, 101, 14) - 0.5f) * 0.05f + (noise(a * 40, r * 4, 102, 40) - 0.5f) * 0.012f;
      const float b = a + wave * (0.25f + r);
      float thread = noise(b * 46, r * 2.0f, 103, 46) * 0.55f + noise(b * 98, r * 3.0f, 104, 98) * 0.45f;
      thread = powf(smooth(0.22f, 0.84f, thread), 1.35f);
      const float ruff = 0.27f + 0.09f * (noise(a * 22, 0, 105, 22) - 0.5f);  // the frill around the pupil
      const float frill = gauss((r - ruff) / 0.055f);
      const float pits = smooth(0.60f, 0.86f, noise(a * 13, r * 4.2f, 106, 13)) * smooth(0.24f, 0.4f, r) * smooth(0.9f, 0.6f, r);
      const float inner = smooth(0.0f, 0.05f, r) * (1.15f - 0.55f * smooth(0.0f, 0.55f, r));
      const float rim = smooth(1.0f, 0.80f, r);
      const float side = 1 + 0.20f * cosf((a - 0.13f) * 6.2831853f);  // light gathers on the far side
      float v = (0.20f + 0.86f * thread) * inner * (0.30f + 0.70f * rim) * side;
      v += 0.42f * frill * (0.5f + 0.5f * thread) - 0.34f * pits * (1 - thread * 0.5f);
      this->iris_tex_[t << 6 | k] = (uint8_t) clampi((int) (v * 215), 0, 255);
    }
  for (int y = 0; y < 64; y++)
    for (int x = 0; x < 64; x++) {
      const float v = noise(x / 8.0f, y / 8.0f, 111, 8, 8) * 0.6f +
                      noise(x / 4.0f, y / 4.0f, 112, 16, 16) * 0.4f;
      this->flow_tex_[y << 6 | x] = (uint8_t) clampi((int) (smooth(0.2f, 0.8f, v) * 255), 0, 255);
    }
  for (int k = 0; k < 64; k++)
    this->swirl_[k] = (uint8_t) lroundf(k * 0.22f);
}

bool Face::begin(Alloc big, Alloc fast, Release release, Progress progress, void *who) {
  make_bend();
  Eye &a = this->eye_[0], &b = this->eye_[1], &c = this->eye_[2];
  a.cx = 86; a.cy = 97; a.hw = 68; a.up = 40; a.dn = 31; a.seam = 12; a.top = -37.5f; a.bottom = 29; a.iris = 33;
  b.cx = 41; b.cy = 172; b.hw = 27; b.up = 13.5f; b.dn = 11; b.seam = 4; b.top = -12; b.bottom = 10; b.iris = 11;
  c = b; c.cx = 131;
  const size_t n = W * H;
  if (!allocate_table(this->bronze_, n, big) || !allocate_table(this->green_, n, big) ||
      !allocate_table(this->metal_, n, big))
    return false;
  for (auto &light : this->lit_) {
    if (!allocate_table(light, n, big)) return false;
  }
  if (!allocate_table(this->hot_, n, big) || !allocate_table(this->creep_, n, big) ||
      !allocate_table(this->part_, n, big) || !allocate_table(this->far_, n, big) ||
      !allocate_table(this->iris_tex_, 256 * 64, fast) || !allocate_table(this->flow_tex_, 64 * 64, fast))
    return false;

  for (Eye &eye : this->eye_) {
    if (!this->make_eye_(eye, big, fast)) return false;
  }
  this->make_iris_();
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      const float dx = x + 0.5f - c.cx, dy = y + 0.5f - c.cy;
      this->far_[y * W + x] = (uint8_t) clampi((int) (sqrtf(dx * dx + dy * dy) / 2), 0, 127);
    }
  if (!this->forge_(big, release, progress, who)) return false;

  for (int i = 0; i < 256; i++) {
    const float t = i / 255.0f, l = t * t;  // the tables hold square roots, to keep the darks fine
    // Only the iris changes color with heat. The eyeball stays the same.
    this->ball_[i] = pack(film(V3{0.115f, 0.082f, 0.070f} * (l * 1.7f) + V3{0.004f, 0.002f, 0.002f}));
    this->warm_[i] = pack(film(V3{1.60f, 0.54f, 0.095f} * (l * 1.7f)));
    // Glowing metal: nothing, dull red, orange, yellow, white.
    const V3 g = {smooth(0.06f, 0.60f, t), smooth(0.30f, 1.02f, t) * 0.96f, smooth(0.62f, 1.06f, t) * 0.88f};
    this->glow_[i] = pack({g.x * g.x, g.y * g.y, g.z * g.z});
  }
  return true;
}

// What changes from one frame to the next

void Face::update_iris_colors_() {
  const float h = clamp01(this->heat_ / 255.0f * 1.2f);
  static const V3 GOLD[5] = {{0, 0, 0}, {0.085f, 0.022f, 0.006f}, {0.50f, 0.175f, 0.022f}, {1.0f, 0.52f, 0.10f}, {1.0f, 0.90f, 0.56f}};
  static const V3 RED[5] = {{0, 0, 0}, {0.10f, 0.004f, 0.002f}, {0.62f, 0.028f, 0.008f}, {1.0f, 0.20f, 0.035f}, {1.0f, 0.80f, 0.42f}};
  for (int i = 0; i < 256; i++) {
    const float t = i / 255.0f * 4;
    const int k = t >= 4 ? 3 : (int) t;
    this->fire_[i] = pack(blend(blend(GOLD[k], GOLD[k + 1], t - k), blend(RED[k], RED[k + 1], t - k), h));
  }
}

void Face::relight_(const Pose &p) {
  const uint32_t k = (uint32_t) clampi((int) (p.ambient * 256), 0, 256);
  const int front = (int) (p.cold * 300);
  const bool plain = p.cold <= 0.001f, dead = p.cold >= 0.999f;
  const int burn = (int) (p.burn * 256);
  for (int i = 0; i < W * H; i++) {
    uint32_t c;
    if (plain) c = this->bronze_[i];
    else if (dead) c = this->green_[i];
    else {
      const int m = (front - this->creep_[i]) * 7;
      c = m <= 0 ? this->bronze_[i] : m >= 256 ? this->green_[i] : mix(this->bronze_[i], this->green_[i], m);
    }
    c = dim(c, k);
    if (burn && !plain) {  // the edge of the green burns
      const int d = front - this->creep_[i];
      const int a = 26 - (d < 0 ? -d * 2 : d);
      if (a > 0) c = add(c, this->glow_[clampi(a * 9 * burn >> 8, 0, 255)]);
    }
    this->metal_[i] = c;
  }
  const uint32_t m = (uint32_t) clampi((int) (smooth(0.15f, 0.85f, p.cold) * 256), 0, 256);
  for (Eye &e : this->eye_) {
    const int n = (e.x1 - e.x0) * e.lid_h;
    for (int l = 0; l < 2; l++)
      for (int i = 0; i < n; i++)
        e.lid[l][i] = dim(m == 0 ? e.lid_bronze[l][i] : mix(e.lid_bronze[l][i], e.lid_green[l][i], m), k);
  }
}

void Face::place_words_(const Pose &p) {
  this->letters_ = 0;
  // In the same steps that prepare() looks at, so that nothing changes unseen.
  const float fade = (int) (clamp01(p.words_fade) * 60) / 60.0f, stay = (int) (clamp01(p.words_heat) * 40) / 40.0f * 0.62f;
  const float clock = p.words_age < 6.5f ? (int) (p.words_age * 30) / 30.0f : 1000;
  if (!p.words[0] || fade <= 0) return;
  struct Size { const Glyph *g; int n; const uint8_t *a; int cap, space, pitch, lines, room; };
  static const Size SIZE[2] = {
      {BIG_GLYPHS, (int) (sizeof(BIG_GLYPHS) / sizeof(Glyph)), BIG_ALPHA, BIG_CAP, BIG_SPACE4, 25, 2, 138},
      {SMALL_GLYPHS, (int) (sizeof(SMALL_GLYPHS) / sizeof(Glyph)), SMALL_ALPHA, SMALL_CAP, SMALL_SPACE4, 19, 3, 140}};
  auto find = [](const Size &s, char c) -> const Glyph * {
    if (c >= 'a' && c <= 'z') c -= 32;
    for (int i = 0; i < s.n; i++) if (s.g[i].c == c) return &s.g[i];
    return nullptr;
  };
  // Try the large letters first, then the small ones. '|' forces a new line.
  int from[8], to[8], width[8], lines = 0;
  const Size *use = nullptr;
  const int n = (int) strnlen(p.words, MAX_LINE);
  for (const Size &s : SIZE) {
    lines = 0;
    bool fits = true;
    int i = 0;
    while (i < n && lines < 8) {
      while (i < n && p.words[i] == ' ') i++;
      int start = i, end = i, w = 0, wend = 0;
      while (i < n && p.words[i] != '|') {
        int j = i, ww = 0;
        while (j < n && p.words[j] != ' ' && p.words[j] != '|') { const Glyph *g = find(s, p.words[j]); if (g) ww += g->adv4; j++; }
        if (w + ww > s.room * 4 && end > start) break;
        w += ww; end = j; wend = w;
        while (j < n && p.words[j] == ' ') { w += s.space; j++; }
        i = j;
      }
      if (i < n && p.words[i] == '|') i++;
      if (wend > s.room * 4) fits = false;
      from[lines] = start; to[lines] = end; width[lines] = wend; lines++;
    }
    use = &s;
    if (fits && lines <= s.lines) break;
  }
  if (lines > use->lines) lines = use->lines;
  int base = WORDS_Y + 1 - (use->cap + (lines - 1) * use->pitch) / 2 + use->cap;
  int count = 0;
  for (int l = 0; l < lines; l++, base += use->pitch) {
    int x4 = W * 2 - width[l] / 2;
    for (int i = from[l]; i < to[l] && this->letters_ < MAX_LETTERS; i++) {
      if (p.words[i] == ' ') { x4 += use->space; continue; }
      const Glyph *g = find(*use, p.words[i]);
      if (!g) continue;
      const float age = clock - count++ * 0.055f;
      if (age > 0) {
        Letter &t = this->letter_[this->letters_++];
        t.alpha = use->a + g->at;
        t.x = (int16_t) ((x4 + 2) / 4 + g->left); t.y = (int16_t) (base + g->top); t.w = g->w; t.h = g->h;
        t.heat = (uint8_t) (clamp01(fmaxf(expf(-age / 0.55f), stay) * fade) * 255);
        t.ink = (uint8_t) (clamp01(age * 14) * fade * 255);
      }
      x4 += g->adv4;
    }
  }
}

// A small sign over the border while the board only plays a story.
void Face::demo_row_(int y, uint32_t *line) {
  static const char SIGN[] = "DEMO";
  const int base = 24, top = base - SMALL_CAP;
  if (y < top - 6 || y > base + 5) return;
  for (int x = 86 - 31; x < 86 + 31; x++) {
    const float d = slab(x + 0.5f - 86, y + 0.5f - (top + base) * 0.5f, 31, 10.5f, 4);
    if (d < 0) line[x] = d > -1.4f ? this->fire_[150] : dim(line[x], 60);
  }
  int x4 = 0;
  for (const char *c = SIGN; *c; c++) for (const Glyph &g : SMALL_GLYPHS) if (g.c == *c) x4 += g.adv4;
  x4 = 86 * 4 - x4 / 2;
  for (const char *c = SIGN; *c; c++)
    for (const Glyph &g : SMALL_GLYPHS) {
      if (g.c != *c) continue;
      const int ry = y - (base + g.top), sx = (x4 + 2) / 4 + g.left;
      if (ry >= 0 && ry < g.h)
        for (int x = 0; x < g.w; x++) {
          const uint32_t a = SMALL_ALPHA[g.at + ry * g.w + x];
          if (a) line[sx + x] = mix(line[sx + x], this->fire_[205], a + (a >> 7));
        }
      x4 += g.adv4;
    }
}

void Face::place_sparks_(const Pose &p) {
  this->sparks_ = 0;
  for (int16_t &r : this->spark_row_) r = -1;
  auto put = [&](float fx, float fy, float power) {
    const int x = (int) floorf(fx), y = (int) floorf(fy);
    if (x < 0 || x >= W || y < 0 || y >= H || this->sparks_ >= MAX_SPARKS || power < 0.03f) return;
    Spark &s = this->spark_[this->sparks_];
    s.x = (int16_t) x; s.c = this->glow_[clampi((int) (power * 255), 0, 255)]; s.next = this->spark_row_[y];
    this->spark_row_[y] = (int16_t) this->sparks_++;
  };
  for (const Burst &b : p.burst) {
    if (b.age < 0 || !b.count) continue;
    for (int i = 0; i < b.count; i++) {
      auto r = [&](int k) { return (hash(b.seed * 977u + i * 31u + k * 7919u) & 0xFFFF) / 65535.0f; };
      const float born = b.sweep > 0 ? r(0) * (136 / b.sweep) : r(0) * 0.05f;
      const float life = 0.22f + 0.85f * r(1) * r(1), t = b.age - born;
      if (t < 0 || t > life) continue;
      const float dir = b.sweep > 0 ? -1.57f + (r(2) - 0.5f) * 2.5f : -2.4f + (r(2) - 0.5f) * 2.6f;
      const float v = 34 + 150 * r(3) * r(3);
      const float x0 = b.x + b.sweep * born, y0 = b.y + (b.sweep > 0 ? 12 * (1 - powf((x0 - 86) / 68, 2)) - 12 : 0);
      const float hot = powf(1 - t / life, 0.7f);
      for (int k = 0; k < 4; k++) {
        const float s = t - k * 0.011f;
        if (s < 0) break;
        const float fx = x0 + cosf(dir) * v * s, fy = y0 + sinf(dir) * v * s + 125 * s * s;
        put(fx, fy, 0.25f + 0.75f * hot * (1 - k * 0.20f));
        if (k == 0 && hot > 0.35f) { put(fx + 1, fy, 0.2f + hot * 0.5f); put(fx, fy + 1, 0.2f + hot * 0.5f); }
      }
    }
  }
}

static uint8_t quant(float v, int step) { return (uint8_t) (clampi((int) lroundf(v * 255 / step), 0, 255 / step) * step); }

void Face::prepare(const Pose &p) {
  bool all = this->full_;
  this->full_ = false;
  int lo = H, hi = -1;
  auto touch = [&](int a, int b) { if (a < lo) lo = a; if (b > hi) hi = b; };

  // Light on the metal.
  if (fabsf(p.ambient - this->lit_ambient_) > 0.012f || fabsf(p.cold - this->lit_cold_) > 0.004f ||
      (p.cold > 0 && fabsf(p.burn - this->lit_burn_) > 0.05f)) {
    this->lit_ambient_ = p.ambient; this->lit_cold_ = p.cold; this->lit_burn_ = p.burn;
    this->relight_(p);
    all = true;
  }
  const uint8_t heat = quant(p.heat, 3);
  if (heat != this->heat_ || all) { this->heat_ = heat; this->update_iris_colors_(); all = true; }
  const float alive = 1 - smooth(0.0f, 0.6f, p.cold);
  const uint8_t cold = quant(p.cold, 3);
  if (cold != this->cold_) { this->cold_ = cold; all = true; }
  for (int k = 0; k < 3; k++) {
    const float o = clamp01(p.eye[k].open);
    const uint8_t g = quant(sqrtf(clamp01(p.eye[k].fire * alive) * smooth(0, 0.55f, o)), 5);
    const int off = g > this->g_[k] ? g - this->g_[k] : this->g_[k] - g;
    if (off > 9 || (off && !g)) { this->g_[k] = g; all = true; }
  }

  const uint8_t phase = (uint8_t) ((int) (p.time * 9) & 63);
  const bool moved = phase != this->flow_phase_;
  this->flow_phase_ = phase;
  const uint8_t ember = quant(p.ember * alive, 6);
  const bool breath = ember != this->ember_;
  this->ember_ = ember;

  for (int k = 0; k < 3; k++) {
    Eye &e = this->eye_[k];
    const EyePose &q = p.eye[k];
    const float o = q.open;
    const int w = e.x1 - e.x0;
    const float st = lerp(e.seam, e.top, o), sb = lerp(e.seam, e.bottom, o);
    bool turn = false;
    for (int x = 0; x < w; x++) {
      const float u = (e.x0 + x + 0.5f - e.cx) / e.hw, arch = fmaxf(0, 1 - u * u);
      const int16_t t = (int16_t) lroundf((e.cy + st * arch) * 16), b = (int16_t) lroundf((e.cy + sb * arch) * 16);
      if (t != e.edge_t[x] || b != e.edge_b[x]) turn = true;
      e.edge_t[x] = t; e.edge_b[x] = b;
    }
    const int ox = (int) lroundf((e.cx + q.gx) * 2), oy = (int) lroundf((e.cy + q.gy) * 2);
    if (ox != e.ox || oy != e.oy) turn = true;
    e.ox = ox; e.oy = oy;
    e.shut = clampi((int) ((1 - smooth(0.0f, 0.10f, o)) * 32), 0, 32) * 8;
    e.fire = clampi((int) (q.fire * alive * 32), 0, 32) * 8;

    const float out = e.iris * 1.42f, pr = e.iris * (0.27f + 0.33f * clamp01(q.pupil)), soft = 0.55f + 0.02f * e.iris;
    uint32_t sum = (uint32_t) (e.shut * 1021 + (o > 0.02f ? e.fire : 0));
    for (int i = 0; i < 256; i++) {
      const float r = i / 255.0f * out;
      const float t = (r - pr) / (e.iris - pr);
      const float in = smooth(-soft, soft, r - pr), edge = smooth(e.iris * 1.02f, e.iris * 0.93f, r);
      float gain = in * edge;
      gain *= 1 + 0.55f * expf(-fmaxf(0, r - pr) / (e.iris * 0.10f));          // a bright ring around the pupil
      const float halo = (1 - edge) * 0.30f * expf(-(r - e.iris) / (e.iris * 0.13f)) * (r > e.iris * 0.9f ? 1 : 0);
      const uint8_t tex = (uint8_t) clampi((int) (t * 63), 0, 63), g8 = (uint8_t) clampi((int) ((gain + halo) * 172), 0, 255);
      const uint8_t b8 = (uint8_t) clampi((int) ((smooth(e.iris * 0.95f, e.iris * 1.16f, r) + 0.10f * (1 - in)) * 255), 0, 255);
      e.rtex[i] = tex; e.rgain[i] = g8; e.rball[i] = b8;
      sum = sum * 31 + tex * 7 + g8 + b8;
    }
    if (sum != this->shown_[k]) { this->shown_[k] = sum; turn = true; }
    if (turn || (moved && o > 0.02f && e.fire > 0) || (breath && o < 0.2f)) touch(e.y0, e.y1 - 1);
    if (k == 0 && breath) touch(KEYHOLE_Y - 8, KEYHOLE_Y + 18);
  }

  // The weld runs along the lids and cools behind itself.
  const bool weld = p.weld_age >= 0 && p.weld_age < 7;
  if (weld || this->welding_) touch(this->eye_[0].y0, this->eye_[0].y1 - 1);
  this->welding_ = weld;
  for (int x = 0; x < W; x++) {
    float v = 0;
    if (weld) {
      const float t = p.weld_age - (x - 18) / 390.0f;
      v = t > 0 ? 0.25f * expf(-t / 0.08f) + 0.80f * expf(-t / 1.45f) : 1.05f * expf(t / 0.012f);
    }
    this->weld_[x] = (uint8_t) (clamp01(v) * 255);
  }

  // The bell: rings of light run out over the bronze, close together for the high stroke, wider for the low.
  const bool ring = p.ring >= 0 && p.ring < RING_TIME;
  if (ring || this->ringing_) all = true;
  this->ringing_ = ring;
  if (ring) {
    for (int i = 0; i < 128; i++) {
      float v = 0;
      for (int low = 0; low < 2; low++) {
        const float t = p.ring - (low ? RING_LOW : 0);
        if (t < 0) continue;
        const float behind = 250 * t - i * 2;  // px behind the first ring
        if (behind < -7) continue;
        const float env = behind < 0 ? 1 + behind / 7 : expf(-behind / (low ? 78 : 60));
        v += cosf(behind * 6.2831853f / (low ? 38 : 25)) * env * expf(-t * 0.95f);
      }
      v *= smooth(RING_TIME, RING_TIME - 0.6f, p.ring);
      this->wave_[i] = (int16_t) clampi((int) (v * 256), -200, 256);
    }
  }

  const int bx = (int) lroundf(lerp(119, 24, clamp01(p.bolt)));
  const uint8_t bg = quant(p.bolt_glow, 4);
  if (bx != this->bolt_x_ || bg != this->bolt_glow_) touch(BOLT_Y - 14, BOLT_Y + 14);
  this->bolt_x_ = bx; this->bolt_glow_ = bg;

  // I only redraw the text when the message, glow, or fade changes.
  uint32_t key = 2166136261u;
  for (const char *c = p.words; *c; c++) key = (key ^ (uint8_t) *c) * 16777619u;
  key = (key ^ (uint32_t) (clamp01(p.words_fade) * 60)) * 16777619u;
  key = (key ^ (uint32_t) (clamp01(p.words_heat) * 40)) * 16777619u;
  key = (key ^ (uint32_t) (p.words_age < 6.5f ? p.words_age * 30 : 1000)) * 16777619u;
  if (key != this->last_key_ || all) {
    this->last_key_ = key;
    this->place_words_(p);
    touch(WORDS_TOP, WORDS_BOTTOM);
  }
  const V3 gold = {0.80f, 0.50f, 0.185f}, dead = {0.42f, 0.56f, 0.48f}, hot = {1.0f, 0.34f, 0.10f};
  this->ink_ = pack(blend(blend(gold, dead, smooth(0.2f, 0.9f, this->cold_ / 255.0f)), hot, clamp01(this->heat_ / 255.0f * 0.8f)) * (0.35f + 0.65f * this->lit_ambient_));

  if (p.demo != this->demo_) { this->demo_ = p.demo; all = true; }
  if (p.shake_x != this->shake_x_ || p.shake_y != this->shake_y_) all = true;
  this->shake_x_ = p.shake_x; this->shake_y_ = p.shake_y;

  const int had = this->sparks_;
  this->place_sparks_(p);
  if (had || this->sparks_) all = true;

  if (all) { lo = 0; hi = H - 1; }
  this->row0_ = lo; this->row1_ = hi;
}

// Drawing a row of pixels

void Face::eye_row_(const Eye &e, int y, uint32_t *line) {
  const int w = e.x1 - e.x0, r = (y - e.y0) * w;
  const uint8_t *cover = e.cover + r, *ball = e.ball + r, *glint = e.glint + r;
  const int yy = y * 16 + 8, n = e.polar_n * 2;
  const int py = y * 2 + 1 - e.oy + e.polar_n;
  const bool in_y = py >= 0 && py < n;
  const uint8_t *pr = in_y ? e.polar_r + py * n : nullptr, *pt = in_y ? e.polar_t + py * n : nullptr;
  const int big = &e == &this->eye_[0];
  const int glow = this->g_[&e - this->eye_];
  const int cold = this->cold_ * 257 >> 8;

  for (int x = 0; x < w; x++) {
    const int cv = cover[x];
    if (!cv) continue;
    uint32_t c;
    const int over = e.edge_t[x] - yy, under = yy - e.edge_b[x];  // how far behind each lid, 1/16 px
    if (over < 8 && under < 8 && e.edge_b[x] - e.edge_t[x] > 2) {  // some eyeball shows
      const int fall = clampi((-over) >> 3, 0, 31);               // the upper lid throws a shadow
      const int shade = 92 + fall * 164 / 31;
      const int brightness = ball[x] * shade >> 8;
      uint32_t f = 0;
      int rb = 255;
      const int px = (e.x0 + x) * 2 + 1 - e.ox + e.polar_n;
      if (in_y && px >= 0 && px < n && e.fire) {
        const int r8 = pr[px];
        if (r8 != 255) {
          const int t = pt[px], k = e.rtex[r8];
          const int v = this->iris_tex_[t << 6 | k];
          const int fl = this->flow_tex_[(((t >> 2) + this->swirl_[k]) & 63) << 6 | ((k - this->flow_phase_) & 63)];
          int s = v * (176 + (fl * 190 >> 8)) >> 8;
          s = s * e.rgain[r8] >> 7;
          s = s * (e.fire * shade >> 8) >> 8;
          if (r8 > 170) s += e.rgain[r8] * e.fire >> 10;
          f = this->fire_[s > 255 ? 255 : s];
          rb = e.rball[r8];
        }
      }
      c = add(this->ball_[brightness * rb >> 8], f);
      if (cold > 0) {  // a statue's eye: smooth, blank, green
        const uint32_t g = (uint32_t) clampi(40 + brightness * 300 / 255, 0, 420), rr = g * 150 >> 8, bb = g * 218 >> 8;
        c = mix(c, rr << 20 | g << 10 | bb, cold >= 252 ? 256 : cold);
      }
      const int gl = glint[x] * (cold > 128 ? 40 : 256) >> 8;
      if (gl) {
        const uint32_t s = (uint32_t) (gl * 2 * shade >> 8);
        c = add(c, (s * 226 >> 8) << 20 | (s * 240 >> 8) << 10 | (s > 511 ? 511 : s));
      }
    } else {
      c = 0;
    }
    // Lids. The upper one lies on top.
    for (int l = 1; l >= 0; l--) {
      const int behind = l ? under : over;
      if (behind <= -8) continue;
      const int d = clampi(behind >> 4, 0, e.lid_h - 1);
      uint32_t m = e.lid[l][d * w + x];
      if (glow && d < 12) m = add(m, this->warm_[glow * (l ? 170 : 210) * (12 - d) * (12 - d) / (144 * 256)]);
      c = behind >= 8 ? m : mix(c, m, (uint32_t) (behind + 8) * 16);
    }
    // The seam: fresh weld, or the breath of an ember behind it.
    if (e.shut) {
      int d = yy - ((e.edge_t[x] + e.edge_b[x]) >> 1);
      if (d < 0) d = -d;
      int t = 0;
      if (big && this->weld_[e.x0 + x] && d < 16 * 20) {
        const int far = 320 - d;
        const int core = d < 22 ? 255 : far * far * 172 / (320 * 320);
        t = this->weld_[e.x0 + x] * core >> 8;
      }
      if (this->ember_ && d < 40) {
        const int edge = x < w - x ? x : w - x;
        const int along = clampi(edge * (big ? 9 : 22), 0, 255);
        c = add(c, this->fire_[(this->ember_ * (40 - d) / 40 * along >> 8) * e.shut >> 8]);
      }
      if (t) c = add(c, this->glow_[t * e.shut >> 8]);
    }
    if (this->heat_ && (over > -8 || under > -8)) c = add(c, this->glow_[this->heat_ * 150 >> 8]);
    line[e.x0 + x] = cv == 255 ? c : mix(line[e.x0 + x], c, (uint32_t) (cv + (cv >> 7)));
  }
}

void Face::bolt_row_(int y, uint32_t *line) {
  const int d = y - (BOLT_Y - 5);
  if (d < 0 || d > 9) return;
  // A round bar of brighter bronze with turned rings that show it moving.
  static const uint8_t SHADE[10] = {70, 150, 250, 210, 150, 110, 84, 64, 46, 26};
  const uint8_t *part = this->part_ + y * W;
  const uint32_t *green = this->green_ + y * W;
  const int amb = clampi((int) (this->lit_ambient_ * 256), 0, 256);
  for (int x = this->bolt_x_; x < W; x++) {
    if (part[x] == KEEPER || part[x] == PLATE) continue;
    const int in = x - this->bolt_x_;
    if (in == 0 && (d == 0 || d == 9)) continue;
    int s = SHADE[d];
    if (in < 2) s = s * 5 >> 2;
    const int ring = in % 24;
    if (ring == 9 || ring == 12) s >>= 2; else if (ring == 10 || ring == 13) s = s * 5 >> 2;
    s = s * amb >> 8;
    if (s > 330) s = 330;
    uint32_t c = (uint32_t) (s * 372 >> 8 > 511 ? 511 : s * 372 >> 8) << 20 | (uint32_t) (s * 268 >> 8) << 10 | (uint32_t) (s * 150 >> 8);
    if (this->cold_) c = mix(c, add(green[x], (uint32_t) (s >> 2) << 20 | (uint32_t) (s >> 1) << 10 | (uint32_t) (s * 3 >> 3)), this->cold_ >= 252 ? 256 : this->cold_);
    if (this->g_[0]) c = add(c, this->warm_[this->g_[0] * SHADE[d] * 5 >> 12]);
    if (this->bolt_glow_) c = add(c, this->glow_[clampi(this->bolt_glow_ - in * 2, 0, 255)]);
    line[x] = c;
  }
}

void Face::ring_row_(int y, uint32_t *line) {
  const uint8_t *far = this->far_ + y * W;
  for (int x = 0; x < W; x++) {
    const int k = this->wave_[far[x]];
    if (k > 0) {
      const uint32_t c = dim(line[x], (uint32_t) k);
      line[x] = add(add(line[x], c), c);
    } else if (k < 0) {
      line[x] = dim(line[x], (uint32_t) (256 + k));
    }
  }
}

void Face::words_row_(int y, uint32_t *line) {
  if (y < WORDS_TOP || y > WORDS_BOTTOM) return;
  for (int i = 0; i < this->letters_; i++) {
    const Letter &t = this->letter_[i];
    const int ry = y - t.y;
    if (ry < -2 || ry >= t.h + 2) continue;
    auto at = [&](int x, int yy) -> int { return x < 0 || x >= t.w || yy < 0 || yy >= t.h ? 0 : t.alpha[yy * t.w + x]; };
    const uint32_t hot = this->glow_[t.heat];
    for (int x = -2; x < t.w + 2; x++) {
      const int sx = t.x + x;
      if (sx < 0 || sx >= W) continue;
      const int center = at(x, ry);
      const int a = center * t.ink >> 8;
      uint32_t c = line[sx];
      const int cut = (at(x + 1, ry + 1) - center) * t.ink >> 8;
      const int lip = (at(x - 1, ry - 1) - center) * t.ink >> 8;
      if (cut > 0) c = dim(c, (uint32_t) (256 - (cut * 190 >> 8)));
      if (lip > 0) c = add(c, (uint32_t) (lip * 52 >> 8) << 20 | (uint32_t) (lip * 44 >> 8) << 10 | (uint32_t) (lip * 34 >> 8));
      if (a) {
        const uint32_t ink = add(dim(this->ink_, (uint32_t) (clampi(290 - ry * 7, 150, 256) * (280 - t.heat) >> 8)), hot);
        c = mix(c, ink, (uint32_t) (a + (a >> 7)));
      }
      if (t.heat > 24) {
        const int near = (at(x - 2, ry) + at(x + 2, ry) + at(x, ry - 2) + at(x, ry + 2)) >> 2;
        if (near > a) c = add(c, this->glow_[clampi((near - a) * t.heat >> 9, 0, 255)]);
      }
      line[sx] = c;
    }
  }
}

static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

void Face::row(int screen_y, uint16_t *out, bool swap) {
  uint32_t line[W];
  const int y = clampi(screen_y + this->shake_y_, 0, H - 1);
  const uint32_t *m = this->metal_ + y * W;
  const uint8_t *a = this->lit_[0] + y * W, *b = this->lit_[1] + y * W, *c = this->lit_[2] + y * W;
  const uint32_t g0 = this->g_[0], g1 = this->g_[1], g2 = this->g_[2];
  if (g0 | g1 | g2) {
    for (int x = 0; x < W; x++) {
      uint32_t g = (a[x] * g0 + b[x] * g1 + c[x] * g2) >> 8;
      line[x] = add(m[x], this->warm_[g > 255 ? 255 : g]);
    }
  } else {
    memcpy(line, m, sizeof(line));
  }
  if (this->heat_) {
    const uint8_t *h = this->hot_ + y * W;
    const uint32_t k = this->heat_;
    for (int x = 0; x < W; x++) line[x] = add(line[x], this->glow_[h[x] * k >> 8]);
  }
  if (y > KEYHOLE_Y - 8 && y < KEYHOLE_Y + 18) {  // something glows behind the keyhole
    const uint8_t *part = this->part_ + y * W;
    const int e = this->ember_ > (this->g_[0] >> 1) ? this->ember_ : this->g_[0] >> 1;
    if (e) for (int x = 78; x < 95; x++)
      if (part[x] == HOLE) line[x] = add(line[x], this->fire_[clampi(e + e / 2 - abs(x - 86) * 10 - abs(y - KEYHOLE_Y - 2) * 4, 0, 255)]);
  }
  for (const Eye &e : this->eye_)
    if (y >= e.y0 && y < e.y1) this->eye_row_(e, y, line);
  this->bolt_row_(y, line);
  if (this->ringing_) this->ring_row_(y, line);
  this->words_row_(y, line);
  if (this->demo_) this->demo_row_(y, line);
  for (int i = this->spark_row_[y]; i >= 0; i = this->spark_[i].next)
    line[this->spark_[i].x] = add(line[this->spark_[i].x], this->spark_[i].c);

  // Down to 5, 6 and 5 bits, with a fine dither so dark metal has no steps in it.
  const uint8_t *d = BAYER[screen_y & 3];
  const int jolt = this->shake_x_;
  for (int x = 0; x < W; x++) {
    const uint32_t v = line[jolt ? clampi(x + jolt, 0, W - 1) : x], q = d[x & 3];
    uint32_t r = (v >> 20) + q, g = ((v >> 10) & 1023) + (q >> 1), l = (v & 1023) + q;
    if (r > 511) r = 511;
    if (g > 511) g = 511;
    if (l > 511) l = 511;
    const uint16_t p = (uint16_t) ((r >> 4) << 11 | (g >> 3) << 5 | (l >> 4));
    out[x] = swap ? (uint16_t) (p >> 8 | p << 8) : p;
  }
}

}  // namespace hound_core

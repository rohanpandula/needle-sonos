#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace playbar {

class Needle {
  using Color = esphome::Color;
  using Align = esphome::display::TextAlign;
  const Color paper_{246, 234, 204}, ink_{34, 31, 25}, red_{201, 64, 29};
  int previous_{-1};

  // Draw narrow strokes in the meter's radial coordinate system. Sample only
  // a short horizontal span per scan line, even for the longest stroke.
  template<typename Display>
  void stroke_(Display &it, int level, int from, int to, float width, Color color,
               bool erase = false) const {
    const float angle = (level - 50) * .0196f;
    const float s = sinf(angle), c = cosf(angle);
    const float half = width * .5f;
    const int start = std::max(0, int(140 - to * c - half - 2));
    const int stop = std::min(154, int(140 - from * c + half + 2));
    for (int y = start; y <= stop; ++y) {
      const float dy = 139.5f - y, center = 119.5f + dy * s / c;
      const int span = int((half + 1.f) / c) + 1;
      for (int x = int(center) - span; x <= int(center) + span; ++x) {
        const float dx = x - 119.5f, r = dx * s + dy * c;
        const float edge = std::min({r - from, to - r, half - fabsf(dx * c - dy * s)});
        if (edge <= -.5f) continue;
        if (erase || edge >= .5f) {
          it.draw_pixel_at(x, y, color);
        } else {
          const float a = edge + .5f;
          it.draw_pixel_at(x, y, Color(paper_.r + (color.r - paper_.r) * a,
                                       paper_.g + (color.g - paper_.g) * a,
                                       paper_.b + (color.b - paper_.b) * a));
        }
      }
    }
  }

  template<typename Display, typename Font>
  void scale_(Display &it, Font *font) const {
    for (int i = 0; i <= 100; i += 2) {
      const auto color = i >= 80 ? red_ : ink_;
      const bool major = i % 10 == 0;
      stroke_(it, i, major ? 100 : 108, 115, major ? 2.f : 1.f, color);
      if (i % 20 == 0) {
        const float a = (i - 50) * .0196f;
        it.printf(120 + lroundf(86 * sinf(a)), 144 - lroundf(86 * cosf(a)), font,
                  color, paper_, Align::BASELINE_CENTER, "%d", i);
      }
    }
  }

  // Font bitmaps are 4 bits per pixel, packed continuously across rows.
  template<typename Glyph>
  static int alpha_(const Glyph &g, int x, int y) {
    if (x < 0 || y < 0 || x >= g.width || y >= g.height) return 0;
    const int i = y * g.width + x;
    return (g.data[i / 2] >> ((i & 1) ? 0 : 4)) & 15;
  }

  // Rotate each glyph about its own centre and sample its coverage. This
  // keeps the text tangent to the bezel without jagged diagonal strokes.
  template<typename Display, typename Glyph>
  void letter_(Display &it, const Glyph &g, float angle, int baseline,
               float radius, Color color) const {
    if (!g.width || !g.height) return;
    const float s = sinf(angle), c = cosf(angle);
    const float u = g.offset_x + (g.width - g.advance) * .5f;
    const float v = radius - baseline + g.offset_y + g.height * .5f;
    const float x0 = 119.5f + u * c + v * s, y0 = 119.5f - u * s + v * c;
    const int w = int((fabsf(c) * g.width + fabsf(s) * g.height) * .5f) + 2;
    const int h = int((fabsf(s) * g.width + fabsf(c) * g.height) * .5f) + 2;
    for (int y = int(y0) - h; y <= int(y0) + h; ++y) {
      for (int x = int(x0) - w; x <= int(x0) + w; ++x) {
        const float fx = (x-x0)*c - (y-y0)*s + (g.width-1)*.5f;
        const float fy = (x-x0)*s + (y-y0)*c + (g.height-1)*.5f;
        if (fx <= -1 || fy <= -1 || fx >= g.width || fy >= g.height) continue;
        const int ix = int(floorf(fx)), iy = int(floorf(fy));
        const float dx = fx - ix, dy = fy - iy;
        const float top = alpha_(g, ix, iy)*(1-dx) + alpha_(g, ix+1, iy)*dx;
        const float bottom = alpha_(g, ix, iy+1)*(1-dx) + alpha_(g, ix+1, iy+1)*dx;
        const float a = (top*(1-dy) + bottom*dy) / 15.f;
        if (a <= 0) continue;
        it.draw_pixel_at(x, y, Color(paper_.r + (color.r - paper_.r) * a,
                                     paper_.g + (color.g - paper_.g) * a,
                                     paper_.b + (color.b - paper_.b) * a));
      }
    }
  }

  // Arc distances are measured along the middle of the capital letters.
  // The only multibyte character in these short labels is the degree sign.
  template<typename Display, typename Font>
  float arc_(Display &it, Font *font, const char *text, Color color, float radius,
             float center = 0, float tracking = 1.f) const {
    int width, offset, baseline, height;
    font->measure(text, &width, &offset, &baseline, &height);
    int count = 0;
    for (const char *p = text; *p; ++p)
      if ((uint8_t(*p) & 0xc0) != 0x80) ++count;
    const float half = (width + offset + (count-1)*tracking) * .5f;
    float at = center - half;
    while (*text) {
      unsigned cp = uint8_t(*text++);
      if (cp == 0xc2 && *text) cp = uint8_t(*text++);
      const auto *g = font->find_glyph(cp);
      if (!g) continue;
      const float angle = (at + g->advance*.5f) / (radius - 6);
      letter_(it, *g, angle, baseline, radius, color);
      at += g->advance + tracking;
    }
    return half;
  }

  template<typename Display, typename Font>
  void footer_(Display &it, Font *title, Font *room, const char *output,
               int temp, int humidity) const {
    const float half = arc_(it, title, output, ink_, 107, 0, 2);
    if (temp == -999 || humidity < 0) return;
    const Color muted(99, 87, 65);
    const float dot = (half + 12) / 101.f;
    for (int side : {-1, 1})
      it.filled_circle(120 + side * lroundf(101*sinf(dot)), 120 + lroundf(101*cosf(dot)), 2, red_);
    char text[20];
    std::snprintf(text, sizeof(text), "%d°", temp);
    arc_(it, room, text, muted, 107, -half - 43, .7f);
    std::snprintf(text, sizeof(text), "%d%%", humidity);
    arc_(it, room, text, muted, 107, half + 43, .7f);
  }

 public:
  template<typename Display, typename Font>
  void draw(Display &it, Font *ticks, Font *digits, Font *title, Font *room, Font *alert,
            const char *output, int volume, int temp, int humidity, bool unlocked) {
    // Restore only the moving pointer and number. The curved labels are static.
    const bool full = previous_ < 0 || volume < 0;
    if (full) {
      it.fill(paper_);
    } else {
      stroke_(it, previous_, -12, 117, 5, paper_, true);
    }
    if (volume >= 0) {
      scale_(it, ticks);
      stroke_(it, volume, -11, 116, 2.5f, red_);
      it.filled_circle(120, 140, 9, ink_);
      it.filled_circle(120, 140, 3, paper_);
      it.filled_rectangle(95, 156, 50, 31, ink_);
      it.filled_rectangle(91, 160, 58, 23, ink_);
      for (int x : {95, 144})
        for (int y : {160, 182}) it.filled_circle(x, y, 4, ink_);
      it.printf(120, 180, digits, paper_, ink_, Align::BASELINE_CENTER, "%d", volume);
    } else {
      it.print(120, 126, title, ink_, Align::BASELINE_CENTER, output, paper_);
    }
    previous_ = volume;
    if (!full) return;
    if (volume >= 0) footer_(it, title, room, output, temp, humidity);
    if (unlocked) arc_(it, alert, "Unlocked", red_, 88, 0, .5f);
  }

  // Room readings, lock state and output are static while turning.
  void invalidate() { previous_ = -1; }
};
}  // namespace playbar

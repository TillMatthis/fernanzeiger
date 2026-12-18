#include "fz/raster.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace fz::raster {

using fz::motion::EyePose;
using fz::motion::RigRuntime;

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr int kCapacity = detail::kPathCapacity - 8;

using detail::Part;
using detail::Path;
using detail::Vec2;

float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float deg_to_rad(float deg) { return deg * kPi / 180.0f; }

// ---- shapes: EyeGeometry.kt ----

void arc(Path& p, float cx, float cy, float rx, float ry, float start_deg, float sweep_deg, int steps) {
  int count = std::max(steps, 1);
  for (int i = 0; i <= count; ++i) {
    if (p.n >= kCapacity) return;
    float deg = start_deg + sweep_deg * static_cast<float>(i) / static_cast<float>(count);
    float rad = deg_to_rad(deg);
    p.add(cx + rx * std::cos(rad), cy + ry * std::sin(rad));
  }
}

void quad(Path& p, float x0, float y0, float cx, float cy, float x1, float y1) {
  constexpr int kSteps = 6;
  for (int i = 1; i <= kSteps; ++i) {
    if (p.n >= kCapacity) return;
    float t = static_cast<float>(i) / static_cast<float>(kSteps);
    float o = 1.0f - t;
    p.add(o * o * x0 + 2.0f * o * t * cx + t * t * x1, o * o * y0 + 2.0f * o * t * cy + t * t * y1);
  }
}

Path sample_shape(const std::string& shape, float w, float h, float radius) {
  w = std::max(w, 1.0f);
  h = std::max(h, 1.0f);
  Path p;
  if (shape == "oval" || shape == "circle") {
    constexpr int kN = 64;
    for (int i = 0; i < kN; ++i) {
      float t = 2.0f * kPi * static_cast<float>(i) / static_cast<float>(kN);
      p.add(w / 2.0f * std::cos(t), h / 2.0f * std::sin(t));
    }
  } else if (shape == "half") {
    float a = w / 2.0f, b = h / 2.0f, rr = std::min(w, h) * 0.18f, cy = b - rr;
    arc(p, 0, cy, a, std::max(h - rr, 1.0f), 180, 180, 24);
    quad(p, a, cy, a, b, a - rr, b);
    p.add(-a + rr, b);
    quad(p, -a + rr, b, -a, b, -a, cy);
  } else if (shape == "bowl") {
    float a = w / 2.0f, b = h / 2.0f;
    arc(p, 0, -b, a, std::max(h, 1.0f), 180, -180, 32);
  } else if (shape == "tri") {
    float a = w / 2.0f, b = h / 2.0f;
    p.add(0, -b);
    quad(p, 0, -b, a * 0.25f, -b, a, b * 0.7f);
    quad(p, a, b * 0.7f, a, b, a * 0.7f, b);
    p.add(-a * 0.7f, b);
    quad(p, -a * 0.7f, b, -a, b, -a, b * 0.7f);
    quad(p, -a, b * 0.7f, -a * 0.25f, -b, 0, -b);
  } else if (shape == "crescent") {
    float t = std::min(w, h) * 0.34f, cy = h / 2.0f - t / 2.0f;
    float rx = std::max(w / 2.0f - t / 2.0f, 0.5f), ry = std::max(h - t, 0.5f);
    arc(p, 0, cy, rx, ry, 180, 180, 24);
  } else {  // pill
    float cap = std::min(std::min(w, h) / 2.0f * clampf(radius, 0.05f, 1.0f), std::min(w, h) / 2.0f);
    if (h >= w) {
      float c = h / 2.0f - cap;
      arc(p, 0, -c, cap, cap, 180, 180, 24);
      arc(p, 0, c, cap, cap, 0, 180, 24);
    } else {
      float c = w / 2.0f - cap;
      arc(p, c, 0, cap, cap, 270, 180, 24);
      arc(p, -c, 0, cap, cap, 90, 180, 24);
    }
  }
  return p;
}

// Sutherland-Hodgman against a*x + b*y + c >= 0.
Path clip(const Path& in, float a, float b, float c) {
  Path out;
  if (in.n <= 0) return out;
  int limit = static_cast<int>(out.pts.size()) - 1;
  for (int i = 0; i < in.n && out.n < limit; ++i) {
    int j = i + 1 == in.n ? 0 : i + 1;
    Vec2 p = in.pts[static_cast<std::size_t>(i)];
    Vec2 q = in.pts[static_cast<std::size_t>(j)];
    float kp = a * p.x + b * p.y + c;
    float kq = a * q.x + b * q.y + c;
    if (kp >= 0.0f) out.add(p.x, p.y);
    if ((kp >= 0.0f) != (kq >= 0.0f) && out.n < limit) {
      float denom = kp - kq;
      float t = denom == 0.0f ? 0.0f : kp / denom;
      out.add(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t);
    }
  }
  return out;
}

float fill_radius(float outline, float inner_w, float full_w, float fill_height) {
  if (fill_height <= 0.0f) return 0.0f;
  float base = outline > 0.5f ? 0.3f * inner_w : 0.22f * full_w;
  return std::max(std::min(base, 0.45f * fill_height), 0.0f);
}

// EyeGeometry.kt: pill/oval below this squash are a straight rounded bar, not a squashed blob.
constexpr float kSlitSquash = 0.6f;

bool is_slit(const std::string& shape, float squash_y) {
  return squash_y < kSlitSquash && (shape == "pill" || shape == "oval");
}

// Device size of the bar. Matches EyeGeometry.slitSize.
void slit_size(float w, float h, float sx, float sy, float& bw, float& bh) {
  bw = w * sx;
  bh = std::max(h * sy, 2.0f);
}

// ---- distance ----

struct Hit {
  float d = 1e30f;    // signed: negative inside a closed path
  float nx = 0, ny = 1;  // unit normal in local space (direction of increasing distance)
};

Hit distance(const Path& path, float px, float py) {
  Hit hit;
  if (path.n <= 0) return hit;
  float best2 = 1e30f;
  float bx = 0, by = 0;  // vector from the nearest point to p
  int crossings = 0;
  int edges = path.closed ? path.n : path.n - 1;
  for (int i = 0; i < edges; ++i) {
    Vec2 a = path.pts[static_cast<std::size_t>(i)];
    Vec2 b = path.pts[static_cast<std::size_t>(i + 1 == path.n ? 0 : i + 1)];
    float ex = b.x - a.x, ey = b.y - a.y;
    float len2 = ex * ex + ey * ey;
    float t = len2 > 0.0f ? clampf(((px - a.x) * ex + (py - a.y) * ey) / len2, 0.0f, 1.0f) : 0.0f;
    float dx = px - (a.x + ex * t), dy = py - (a.y + ey * t);
    float d2 = dx * dx + dy * dy;
    if (d2 < best2) {
      best2 = d2;
      bx = dx;
      by = dy;
    }
    if (path.closed && ((a.y > py) != (b.y > py))) {
      float x_at = a.x + (py - a.y) / (b.y - a.y) * ex;
      if (px < x_at) ++crossings;
    }
  }
  float d = std::sqrt(best2);
  bool inside = path.closed && (crossings % 2 == 1);
  hit.d = inside ? -d : d;
  if (d > 1e-6f) {
    hit.nx = bx / d;
    hit.ny = by / d;
    if (inside) {
      hit.nx = -hit.nx;
      hit.ny = -hit.ny;
    }
  }
  return hit;
}

}  // namespace

void blend(Surface& surface, int x, int y, std::uint32_t color, float alpha) {
  if (x < 0 || y < 0 || x >= surface.width || y >= surface.height || alpha <= 0.0f) return;
  alpha = std::min(alpha, 1.0f);
  std::uint32_t& dst = surface.at(x, y);
  if (surface.transparent) {
    // Source-over on straight alpha: the eyes on their own, to be laid over a tile by the UI.
    float ad = static_cast<float>(dst >> 24) / 255.0f;
    float out_a = alpha + ad * (1.0f - alpha);
    if (out_a <= 0.0f) return;
    auto over = [&](int shift) {
      float s = static_cast<float>((color >> shift) & 0xFFu);
      float d = static_cast<float>((dst >> shift) & 0xFFu);
      float c = (s * alpha + d * ad * (1.0f - alpha)) / out_a;
      return static_cast<std::uint32_t>(std::lround(c)) & 0xFFu;
    };
    std::uint32_t a8 = static_cast<std::uint32_t>(std::lround(out_a * 255.0f)) & 0xFFu;
    dst = (a8 << 24) | (over(16) << 16) | (over(8) << 8) | over(0);
    return;
  }
  auto mix = [&](int shift) {
    float s = static_cast<float>((color >> shift) & 0xFFu);
    float d = static_cast<float>((dst >> shift) & 0xFFu);
    return static_cast<std::uint32_t>(std::lround(d + (s - d) * alpha)) & 0xFFu;
  };
  dst = 0xFF000000u | (mix(16) << 16) | (mix(8) << 8) | mix(0);
}

void fill_round_rect(Surface& surface, float left, float top, float right, float bottom, float radius,
                     std::uint32_t color) {
  if ((color >> 24) == 0) return;
  int x0 = std::max(static_cast<int>(std::floor(left)), 0);
  int y0 = std::max(static_cast<int>(std::floor(top)), 0);
  int x1 = std::min(static_cast<int>(std::ceil(right)), surface.width);
  int y1 = std::min(static_cast<int>(std::ceil(bottom)), surface.height);
  float cx = (left + right) / 2.0f, cy = (top + bottom) / 2.0f;
  float hx = (right - left) / 2.0f, hy = (bottom - top) / 2.0f;
  float r = std::min(radius, std::min(hx, hy));
  // Where both q are negative the distance is at most -r, so the pixel is covered whole once r is at
  // least half a pixel: write it without the square root and the blend.
  const bool whole_inside = r >= 0.5f;
  const std::uint32_t opaque = 0xFF000000u | (color & 0x00FFFFFFu);
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) {
      float qx = std::fabs(static_cast<float>(x) + 0.5f - cx) - (hx - r);
      float qy = std::fabs(static_cast<float>(y) + 0.5f - cy) - (hy - r);
      if (whole_inside && qx < 0.0f && qy < 0.0f) {
        surface.at(x, y) = opaque;
        continue;
      }
      float outside = std::sqrt(std::max(qx, 0.0f) * std::max(qx, 0.0f) + std::max(qy, 0.0f) * std::max(qy, 0.0f));
      float d = outside + std::min(std::max(qx, qy), 0.0f) - r;
      blend(surface, x, y, color, clampf(0.5f - d, 0.0f, 1.0f));
    }
  }
}

std::string tile_bucket(int width_px, int height_px, float density) {
  if (width_px <= 0 || height_px <= 0 || density <= 0.0f) return "2x2";
  float w = static_cast<float>(width_px) / density;
  float h = static_cast<float>(height_px) / density;
  if (h >= 640.0f) return "fullscreen";
  // Habitat strips are two rows tall. 4x2 is the home assistant tile.
  if (h >= 280.0f && h <= 520.0f && w >= 640.0f) return w >= 960.0f ? "6x2" : "4x2";
  if (w >= 900.0f) return "fullscreen";
  if (h < 240.0f && h < w * 0.65f) return "2x1";
  return "2x2";
}

TileScale tile_scale(const fz::motion::AssistantMotion& doc, int width_px, int height_px, float density) {
  TileScale out;
  if (width_px <= 0 || height_px <= 0 || density <= 0.0f) return out;
  std::string bucket = tile_bucket(width_px, height_px, density);
  float authored = doc.eye.w;
  auto size = doc.sizes.find(bucket);
  float size_w = size != doc.sizes.end() ? size->second.w : authored;
  float eye_scale = authored <= 0.0f ? 1.0f : size_w / authored;
  // The Android view measures every bucket but "fullscreen" and "2x1" against the 2x2 tile.
  float ref_w = bucket == "fullscreen" ? 1280.0f : 368.0f;
  float ref_h = bucket == "2x1" ? 176.0f : (bucket == "fullscreen" ? 800.0f : 368.0f);
  float fit = std::max(std::min(static_cast<float>(width_px) / (ref_w * density),
                                static_cast<float>(height_px) / (ref_h * density)),
                       0.0f);
  out.tile_px = density * fit;
  out.eye_px = eye_scale * out.tile_px;
  return out;
}

namespace {

// Draws one eye into `surface` (null: only measure) and returns the pixels it can touch, clipped to
// clip_w x clip_h. The empty rectangle when there is nothing to draw.
EyeShape shape_eye(const RigRuntime& rig, const EyePose& eye, float cx, float cy, float eye_px, std::int64_t now, int clip_w,
                   int clip_h) {
  EyeShape out;
  float w = eye.w.value() * eye_px;
  float h = eye.h.value() * eye_px;
  if (w < 1.0f || h < 1.0f) return out;
  const std::string& shape = eye.swap.shape();

  // local -> device: translate, rotate, scale (the scale applies first)
  float dx = (eye.offset_x.value() + rig.saccade_x.value()) * eye_px;
  float dy = (eye.offset_y.value() + rig.saccade_y.value()) * eye_px;
  float tx = cx + dx, ty = cy + dy;
  float angle = deg_to_rad(eye.rotation.value() + rig.saccade_r.value());
  float cs = std::cos(angle), sn = std::sin(angle);
  float sx = std::max(eye.squash_x.value(), 0.02f);
  float sy = std::max(rig.squash_y(eye, now), 0.02f);
  std::uint32_t color = fz::motion::hex_to_argb(rig.eye_color(eye));

  std::vector<Part> parts;

  // Android drawSlit: size the stadium in device space and skip the squash transform, otherwise a
  // tall pill flattened in Y keeps flat sides and elliptical caps instead of round left/right ends.
  if (is_slit(shape, sy)) {
    float bw = 0, bh = 0;
    slit_size(w, h, sx, sy, bw, bh);
    Part part;
    part.path = sample_shape("pill", bw, bh, 1.0f);
    parts.push_back(std::move(part));
    sx = 1.0f;
    sy = 1.0f;
  } else if (shape == "crescent") {
    float thickness = std::min(w, h) * 0.34f;
    Part part;
    part.path = sample_shape("crescent", w, h, 0);
    part.path.closed = false;
    part.grow = thickness / 2.0f;
    parts.push_back(std::move(part));
  } else {
    float outline = eye.outline.value() * eye_px;
    float ol = outline > 0.5f ? outline : 0.0f;
    float fill = rig.fill_of(eye);
    float cut = eye.fill_cut.value();
    bool solid = fill >= 0.999f && std::fabs(cut) < 0.01f;
    if (solid) {
      Part part;
      part.path = sample_shape(shape, w, h, eye.radius.value());
      parts.push_back(std::move(part));
    } else {
      float iw = ol > 0.0f ? w - 2.0f * ol : w;
      float ih = ol > 0.0f ? h - 2.0f * ol : h;
      if (fill > 0.0f && iw > 1.0f && ih > 1.0f) {
        float fill_height = fill * ih;
        float round = fill_radius(ol, iw, w, fill_height);
        float sample_w = std::max(iw - 2.0f * round, 1.0f);
        float sample_h = std::max(ih - 2.0f * round, 1.0f);
        Path sampled = sample_shape(shape, sample_w, sample_h, eye.radius.value());
        float slope = std::tan(deg_to_rad(cut));
        float shift = round * std::sqrt(1.0f + slope * slope);
        float a, b, c;
        if (rig.fill_from_of(eye) == "top") {
          float y0 = -ih / 2.0f + fill_height;
          a = slope;
          b = -1.0f;
          c = y0 - shift;
        } else {
          float y0 = ih / 2.0f - fill_height;
          a = -slope;
          b = 1.0f;
          c = -(y0 + shift);
        }
        Path clipped = clip(sampled, a, b, c);
        if (clipped.n > 2) {
          Part part;
          part.path = clipped;
          part.grow = round;
          parts.push_back(std::move(part));
        }
      }
      if (ol > 0.0f && iw > 1.0f && ih > 1.0f) {
        // The ring: inside the outer silhouette and outside the inner one.
        Part outer;
        outer.path = sample_shape(shape, w, h, eye.radius.value());
        Part inner;
        inner.path = sample_shape(shape, iw, ih, eye.radius.value());
        inner.hole = true;
        // Marked as a pair: the hole follows its outer part.
        parts.push_back(std::move(outer));
        parts.push_back(std::move(inner));
      }
    }
  }
  if (parts.empty()) return out;

  // device bounding box of the grown local bounds
  float min_x = 1e30f, min_y = 1e30f, max_x = -1e30f, max_y = -1e30f;
  for (const Part& part : parts) {
    for (int i = 0; i < part.path.n; ++i) {
      Vec2 q = part.path.pts[static_cast<std::size_t>(i)];
      for (float gx : {-1.0f, 1.0f}) {
        for (float gy : {-1.0f, 1.0f}) {
          float lx = (q.x + gx * (part.grow + 1.0f)) * sx;
          float ly = (q.y + gy * (part.grow + 1.0f)) * sy;
          float ux = tx + lx * cs - ly * sn;
          float uy = ty + lx * sn + ly * cs;
          min_x = std::min(min_x, ux);
          max_x = std::max(max_x, ux);
          min_y = std::min(min_y, uy);
          max_y = std::max(max_y, uy);
        }
      }
    }
  }
  int x0 = std::max(static_cast<int>(std::floor(min_x)) - 1, 0);
  int y0 = std::max(static_cast<int>(std::floor(min_y)) - 1, 0);
  int x1 = std::min(static_cast<int>(std::ceil(max_x)) + 1, clip_w);
  int y1 = std::min(static_cast<int>(std::ceil(max_y)) + 1, clip_h);
  if (x1 <= x0 || y1 <= y0) return out;
  out.parts = std::move(parts);
  out.tx = tx;
  out.ty = ty;
  out.cs = cs;
  out.sn = sn;
  out.sx = sx;
  out.sy = sy;
  out.color = color;
  out.box = {x0, y0, x1, y1};
  return out;
}

}  // namespace

void paint_eye(Surface& surface, const EyeShape& eye, int ox, int oy) {
  // the pixels of the eye's box that lie on the surface, in tile coordinates
  int x0 = std::max(eye.box.left, ox), y0 = std::max(eye.box.top, oy);
  int x1 = std::min(eye.box.right, ox + surface.width), y1 = std::min(eye.box.bottom, oy + surface.height);
  if (x1 <= x0 || y1 <= y0) return;
  const std::vector<Part>& parts = eye.parts;
  const float tx = eye.tx, ty = eye.ty, cs = eye.cs, sn = eye.sn, sx = eye.sx, sy = eye.sy;
  const std::uint32_t color = eye.color;

  // Coverage at a point of the device (px), and whether every part is at least `threshold` local
  // units away from its edge there, so that a whole block around the point is covered the same.
  const float min_scale = std::min(sx, sy);
  auto eval = [&](float px, float py, float threshold, bool* decisive) {
    // device -> local: undo translate, rotate, scale
    float ux = px - tx;
    float uy = py - ty;
    float lx = (ux * cs + uy * sn) / sx;
    float ly = (-ux * sn + uy * cs) / sy;
    float covered = 0.0f;     // union of the parts
    float ring_outer = 0.0f;  // coverage of the outer silhouette of a ring, for the hole
    for (std::size_t k = 0; k < parts.size(); ++k) {
      const Part& part = parts[k];
      Hit hit = distance(part.path, lx, ly);
      if (decisive != nullptr && std::fabs(hit.d - part.grow) < threshold) *decisive = false;
      // pixels per local unit along the gradient: |S^-1 n|
      float scale_back = std::sqrt((hit.nx / sx) * (hit.nx / sx) + (hit.ny / sy) * (hit.ny / sy));
      float dev = scale_back > 1e-6f ? (hit.d - part.grow) / scale_back : (hit.d - part.grow);
      float a = clampf(0.5f - dev, 0.0f, 1.0f);
      if (part.hole) {
        // ring = outer minus inner
        float ring = ring_outer * (1.0f - a);
        covered = 1.0f - (1.0f - covered) * (1.0f - ring);
      } else if (k + 1 < parts.size() && parts[k + 1].hole) {
        ring_outer = a;
      } else {
        covered = 1.0f - (1.0f - covered) * (1.0f - a);
      }
    }
    return covered;
  };
  // A block of n x n pixels is decided by its middle when the middle is further from every edge than
  // the block can reach: a pixel is at most (n/2 - 0.5) * sqrt(2) px from the middle, which is
  // 1/min(sx, sy) local units per px at most, and a pixel needs half a pixel more to be covered
  // whole or not at all.
  auto block_threshold = [&](int n) {
    float reach = (static_cast<float>(n) / 2.0f - 0.5f) * 1.4143f;
    return (reach + 0.5f + 0.3f) / min_scale;
  };
  const float threshold8 = block_threshold(8), threshold4 = block_threshold(4);
  auto paint_pixels = [&](int bx, int by, int bw, int bh) {
    for (int y = by; y < by + bh; ++y) {
      for (int x = bx; x < bx + bw; ++x) {
        blend(surface, x - ox, y - oy, color, eval(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, 0.0f, nullptr));
      }
    }
  };
  auto paint_block = [&](int bx, int by, int bw, int bh, float coverage) {
    if (coverage <= 0.0f) return;
    for (int y = by; y < by + bh; ++y) {
      for (int x = bx; x < bx + bw; ++x) blend(surface, x - ox, y - oy, color, coverage);
    }
  };
  for (int by = y0; by < y1; by += 8) {
    for (int bx = x0; bx < x1; bx += 8) {
      int bw = std::min(8, x1 - bx), bh = std::min(8, y1 - by);
      bool whole = bw == 8 && bh == 8;
      bool decisive = true;
      if (whole) {
        float c = eval(static_cast<float>(bx) + 4.0f, static_cast<float>(by) + 4.0f, threshold8, &decisive);
        if (decisive) {
          paint_block(bx, by, bw, bh, c);
          continue;
        }
      }
      for (int sy4 = by; sy4 < by + bh; sy4 += 4) {
        for (int sx4 = bx; sx4 < bx + bw; sx4 += 4) {
          int w4 = std::min(4, bx + bw - sx4), h4 = std::min(4, by + bh - sy4);
          if (w4 == 4 && h4 == 4) {
            decisive = true;
            float c = eval(static_cast<float>(sx4) + 2.0f, static_cast<float>(sy4) + 2.0f, threshold4, &decisive);
            if (decisive) {
              paint_block(sx4, sy4, w4, h4, c);
              continue;
            }
          }
          paint_pixels(sx4, sy4, w4, h4);
        }
      }
    }
  }
}

void draw_eye(Surface& surface, const RigRuntime& rig, const EyePose& eye, float cx, float cy,
              float eye_px, std::int64_t now) {
  paint_eye(surface, shape_eye(rig, eye, cx, cy, eye_px, now, surface.width, surface.height), 0, 0);
}

namespace {

struct Pair {
  float left_cx, right_cx, cy, eye_px;
};

Pair pair_layout(const RigRuntime& rig, float width, float height, const TileScale& scale) {
  float inset = rig.doc().pair.bounds_inset * scale.tile_px;
  float inner_w = std::max(width - 2.0f * inset, 1.0f);
  float inner_h = std::max(height - 2.0f * inset, 1.0f);
  float px = inset + rig.pair_x.value() * inner_w;
  float py = inset + rig.pair_y.value() * inner_h;
  float pair = clampf(rig.pair_scale.value(), 0.05f, 2.5f);
  float left_w = rig.left.w.value() * scale.eye_px * pair;
  float right_w = rig.right.w.value() * scale.eye_px * pair;
  float gap = rig.spacing.value() * left_w;
  return {px - gap / 2.0f - left_w / 2.0f, px + gap / 2.0f + right_w / 2.0f, py, scale.eye_px * pair};
}

}  // namespace

EyesFrame eyes_frame(const RigRuntime& rig, float width, float height, const TileScale& scale, std::int64_t now) {
  Pair p = pair_layout(rig, width, height, scale);
  int w = static_cast<int>(std::ceil(width)), h = static_cast<int>(std::ceil(height));
  EyesFrame f;
  f.left = shape_eye(rig, rig.left, p.left_cx, p.cy, p.eye_px, now, w, h);
  f.right = shape_eye(rig, rig.right, p.right_cx, p.cy, p.eye_px, now, w, h);
  f.area = f.left.box.united(f.right.box);
  return f;
}

EyesFrame scaled(const EyesFrame& frame, float k) {
  // device = t + R S local, so k * device = k t + R (k S) local: the parts stay as they are.
  auto box = [k](const IntRect& r) -> IntRect {
    if (r.empty()) return {};
    return {static_cast<int>(std::floor(static_cast<float>(r.left) * k)), static_cast<int>(std::floor(static_cast<float>(r.top) * k)),
            static_cast<int>(std::ceil(static_cast<float>(r.right) * k)), static_cast<int>(std::ceil(static_cast<float>(r.bottom) * k))};
  };
  auto eye = [&](const EyeShape& e) {
    EyeShape out = e;
    out.tx *= k;
    out.ty *= k;
    out.sx *= k;
    out.sy *= k;
    out.box = box(e.box);
    return out;
  };
  EyesFrame out;
  out.left = eye(frame.left);
  out.right = eye(frame.right);
  out.area = out.left.box.united(out.right.box);
  return out;
}

void paint_eyes(Surface& surface, const EyesFrame& frame) {
  paint_eye(surface, frame.left, frame.area.left, frame.area.top);
  paint_eye(surface, frame.right, frame.area.left, frame.area.top);
}

IntRect eyes_bounds(const RigRuntime& rig, float width, float height, const TileScale& scale, std::int64_t now) {
  return eyes_frame(rig, width, height, scale, now).area;
}

void draw_eyes_only(Surface& surface, const IntRect& area, const RigRuntime& rig, float width, float height,
                    const TileScale& scale, std::int64_t now) {
  EyesFrame f = eyes_frame(rig, width, height, scale, now);
  paint_eye(surface, f.left, area.left, area.top);
  paint_eye(surface, f.right, area.left, area.top);
}

void draw_assistant(Surface& surface, const RigRuntime& rig, float width, float height,
                    const TileScale& scale, std::int64_t now) {
  std::uint32_t background = fz::motion::hex_to_argb(rig.background());
  fill_round_rect(surface, 0, 0, width, height, 16.0f * scale.tile_px, background);
  Pair p = pair_layout(rig, width, height, scale);
  draw_eye(surface, rig, rig.left, p.left_cx, p.cy, p.eye_px, now);
  draw_eye(surface, rig, rig.right, p.right_cx, p.cy, p.eye_px, now);
}

}  // namespace fz::raster

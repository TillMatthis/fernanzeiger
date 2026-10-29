#include "fz/icons.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

extern "C" const char* const fz_icons_json;

namespace fz::icons {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr float kKappa = 0.55228475f;

class Scanner {
 public:
  explicit Scanner(std::string_view text) : text_(text) {}

  void skip() {
    while (i_ < text_.size() && (std::isspace(static_cast<unsigned char>(text_[i_])) || text_[i_] == ',')) ++i_;
  }
  bool eof() {
    skip();
    return i_ >= text_.size();
  }
  char peek() {
    skip();
    return i_ < text_.size() ? text_[i_] : '\0';
  }
  char read() { return text_[i_++]; }

  // A flag is one 0 or 1, so `00-2.4` is two flags and a number.
  bool flag(bool& ok) {
    skip();
    if (i_ >= text_.size() || (text_[i_] != '0' && text_[i_] != '1')) {
      ok = false;
      return false;
    }
    return text_[i_++] == '1';
  }

  float number(bool& ok) {
    skip();
    std::size_t start = i_;
    if (i_ < text_.size() && (text_[i_] == '+' || text_[i_] == '-')) ++i_;
    bool dot = false, digits = false;
    while (i_ < text_.size()) {
      char c = text_[i_];
      if (std::isdigit(static_cast<unsigned char>(c))) {
        digits = true;
        ++i_;
      } else if (c == '.' && !dot) {
        dot = true;
        ++i_;
      } else {
        break;
      }
    }
    if (!digits) {
      ok = false;
      return 0;
    }
    std::string piece(text_.substr(start, i_ - start));
    return std::strtof(piece.c_str(), nullptr);
  }

 private:
  std::string_view text_;
  std::size_t i_ = 0;
};

Op move(float x, float y) { return Op{Op::Kind::Move, 0, 0, 0, 0, x, y}; }
Op line(float x, float y) { return Op{Op::Kind::Line, 0, 0, 0, 0, x, y}; }
Op cubic(float c1x, float c1y, float c2x, float c2y, float x, float y) {
  return Op{Op::Kind::Cubic, c1x, c1y, c2x, c2y, x, y};
}
Op close() { return Op{Op::Kind::Close, 0, 0, 0, 0, 0, 0}; }

void quad(Icon& out, float x0, float y0, float qx, float qy, float x, float y) {
  const float k = 2.0f / 3.0f;
  out.push_back(cubic(x0 + k * (qx - x0), y0 + k * (qy - y0), x + k * (qx - x), y + k * (qy - y), x, y));
}

double angle_between(double ux, double uy, double vx, double vy) {
  double dot = ux * vx + uy * vy;
  double len = std::hypot(ux, uy) * std::hypot(vx, vy);
  if (len == 0.0) return 0.0;
  double a = std::acos(std::clamp(dot / len, -1.0, 1.0));
  return ux * vy - uy * vx < 0 ? -a : a;
}

void rotate(double x, double y, double phi, double cx, double cy, float& ox, float& oy) {
  ox = static_cast<float>(std::cos(phi) * x - std::sin(phi) * y + cx);
  oy = static_cast<float>(std::sin(phi) * x + std::cos(phi) * y + cy);
}

void cubic_arc(Icon& out, double cx, double cy, double rx, double ry, double phi, double a, double b) {
  double k = (4.0 / 3.0) * std::tan((b - a) / 4.0);
  double p0x = rx * std::cos(a), p0y = ry * std::sin(a);
  double p3x = rx * std::cos(b), p3y = ry * std::sin(b);
  double p1x = p0x + k * (-rx * std::sin(a)), p1y = p0y + k * (ry * std::cos(a));
  double p2x = p3x - k * (-rx * std::sin(b)), p2y = p3y - k * (ry * std::cos(b));
  Op op;
  op.kind = Op::Kind::Cubic;
  rotate(p1x, p1y, phi, cx, cy, op.c1x, op.c1y);
  rotate(p2x, p2y, phi, cx, cy, op.c2x, op.c2y);
  rotate(p3x, p3y, phi, cx, cy, op.x, op.y);
  out.push_back(op);
}

// The SVG arc as cubics of at most a quarter turn (the endpoint conversion of the SVG spec).
void arc(Icon& out, float x1, float y1, float rx_in, float ry_in, float angle_deg, bool large, bool sweep, float x2,
         float y2) {
  if (rx_in == 0.0f || ry_in == 0.0f || (x1 == x2 && y1 == y2)) {
    out.push_back(line(x2, y2));
    return;
  }
  double rx = std::fabs(rx_in), ry = std::fabs(ry_in);
  double phi = angle_deg * kPi / 180.0;
  double dx = (x1 - x2) / 2.0, dy = (y1 - y2) / 2.0;
  double x1p = std::cos(phi) * dx + std::sin(phi) * dy;
  double y1p = -std::sin(phi) * dx + std::cos(phi) * dy;
  double rx2 = rx * rx, ry2 = ry * ry;
  double lambda = x1p * x1p / rx2 + y1p * y1p / ry2;
  if (lambda > 1.0) {
    double s = std::sqrt(lambda);
    rx *= s;
    ry *= s;
    rx2 = rx * rx;
    ry2 = ry * ry;
  }
  double num = std::max(0.0, rx2 * ry2 - rx2 * y1p * y1p - ry2 * x1p * x1p);
  double den = rx2 * y1p * y1p + ry2 * x1p * x1p;
  double coef = den == 0.0 ? 0.0 : std::sqrt(num / den);
  if (large == sweep) coef = -coef;
  double cxp = coef * rx * y1p / ry;
  double cyp = coef * -ry * x1p / rx;
  double cx = std::cos(phi) * cxp - std::sin(phi) * cyp + (x1 + x2) / 2.0;
  double cy = std::sin(phi) * cxp + std::cos(phi) * cyp + (y1 + y2) / 2.0;
  double theta1 = angle_between(1.0, 0.0, (x1p - cxp) / rx, (y1p - cyp) / ry);
  double dtheta = angle_between((x1p - cxp) / rx, (y1p - cyp) / ry, (-x1p - cxp) / rx, (-y1p - cyp) / ry);
  if (!sweep && dtheta > 0) dtheta -= 2.0 * kPi;
  if (sweep && dtheta < 0) dtheta += 2.0 * kPi;
  double remaining = dtheta, start = theta1;
  const double max_step = kPi / 2.0;
  while (std::fabs(remaining) > 1e-4) {
    double step = std::clamp(remaining, -max_step, max_step);
    cubic_arc(out, cx, cy, rx, ry, phi, start, start + step);
    start += step;
    remaining -= step;
  }
  if (!out.empty() && out.back().kind == Op::Kind::Cubic) {
    out.back().x = x2;
    out.back().y = y2;
  }
}

bool is_command(char c) { return std::string_view("MmZzLlHhVvCcSsQqTtAa").find(c) != std::string_view::npos; }

}  // namespace

bool parse_path(std::string_view d, Icon& out, std::string* error) {
  Scanner s(d);
  bool ok = true;
  char cmd = ' ';
  float cx = 0, cy = 0, sx = 0, sy = 0, last_x = 0, last_y = 0;
  bool prev_curve = false, prev_quad = false;
  auto fail = [&](const char* why) {
    if (error != nullptr) *error = why;
    return false;
  };
  while (!s.eof()) {
    char c = s.peek();
    if (is_command(c)) {
      cmd = s.read();
    } else if (cmd == ' ') {
      return fail("path does not start with a command");
    }
    bool rel = std::islower(static_cast<unsigned char>(cmd)) != 0;
    auto coord = [&](float origin) { return rel ? origin + s.number(ok) : s.number(ok); };
    switch (std::tolower(static_cast<unsigned char>(cmd))) {
      case 'm': {
        float x = coord(cx), y = coord(cy);
        cx = x;
        cy = y;
        out.push_back(move(cx, cy));
        sx = cx;
        sy = cy;
        cmd = rel ? 'l' : 'L';
        prev_curve = prev_quad = false;
        break;
      }
      case 'l': {
        float x = coord(cx), y = coord(cy);
        cx = x;
        cy = y;
        out.push_back(line(cx, cy));
        prev_curve = prev_quad = false;
        break;
      }
      case 'h':
        cx = coord(cx);
        out.push_back(line(cx, cy));
        prev_curve = prev_quad = false;
        break;
      case 'v':
        cy = coord(cy);
        out.push_back(line(cx, cy));
        prev_curve = prev_quad = false;
        break;
      case 'c': {
        float c1x = coord(cx), c1y = coord(cy), c2x = coord(cx), c2y = coord(cy), x = coord(cx), y = coord(cy);
        out.push_back(cubic(c1x, c1y, c2x, c2y, x, y));
        cx = x;
        cy = y;
        last_x = c2x;
        last_y = c2y;
        prev_curve = true;
        prev_quad = false;
        break;
      }
      case 's': {
        float rx = prev_curve ? cx * 2.0f - last_x : cx;
        float ry = prev_curve ? cy * 2.0f - last_y : cy;
        float c2x = coord(cx), c2y = coord(cy), x = coord(cx), y = coord(cy);
        out.push_back(cubic(rx, ry, c2x, c2y, x, y));
        cx = x;
        cy = y;
        last_x = c2x;
        last_y = c2y;
        prev_curve = true;
        prev_quad = false;
        break;
      }
      case 'q': {
        float qx = coord(cx), qy = coord(cy), x = coord(cx), y = coord(cy);
        quad(out, cx, cy, qx, qy, x, y);
        last_x = qx;
        last_y = qy;
        cx = x;
        cy = y;
        prev_curve = false;
        prev_quad = true;
        break;
      }
      case 't': {
        float qx = prev_quad ? cx * 2.0f - last_x : cx;
        float qy = prev_quad ? cy * 2.0f - last_y : cy;
        float x = coord(cx), y = coord(cy);
        quad(out, cx, cy, qx, qy, x, y);
        last_x = qx;
        last_y = qy;
        cx = x;
        cy = y;
        prev_curve = false;
        prev_quad = true;
        break;
      }
      case 'a': {
        float rx = s.number(ok), ry = s.number(ok), angle = s.number(ok);
        bool large = s.flag(ok), sweep = s.flag(ok);
        float x = coord(cx), y = coord(cy);
        if (!ok) return fail("bad arc in path");
        arc(out, cx, cy, rx, ry, angle, large, sweep, x, y);
        cx = x;
        cy = y;
        prev_curve = prev_quad = false;
        break;
      }
      case 'z':
        out.push_back(close());
        cx = sx;
        cy = sy;
        prev_curve = prev_quad = false;
        break;
      default:
        return fail("unknown path command");
    }
    if (!ok) return fail("bad number in path");
  }
  return true;
}

Icon circle(float cx, float cy, float r) {
  float k = kKappa * r;
  return {move(cx + r, cy),
          cubic(cx + r, cy + k, cx + k, cy + r, cx, cy + r),
          cubic(cx - k, cy + r, cx - r, cy + k, cx - r, cy),
          cubic(cx - r, cy - k, cx - k, cy - r, cx, cy - r),
          cubic(cx + k, cy - r, cx + r, cy - k, cx + r, cy),
          close()};
}

Icon round_rect(float x, float y, float w, float h, float rx) {
  float r = std::min(rx, std::min(w, h) / 2.0f);
  if (r <= 0.0f) return {move(x, y), line(x + w, y), line(x + w, y + h), line(x, y + h), close()};
  float k = kKappa * r;
  return {move(x + r, y),
          line(x + w - r, y),
          cubic(x + w - r + k, y, x + w, y + r - k, x + w, y + r),
          line(x + w, y + h - r),
          cubic(x + w, y + h - r + k, x + w - r + k, y + h, x + w - r, y + h),
          line(x + r, y + h),
          cubic(x + r - k, y + h, x, y + h - r + k, x, y + h - r),
          line(x, y + r),
          cubic(x, y + r - k, x + r - k, y, x + r, y),
          close()};
}

const Icon* IconSet::get(const std::string& name) const {
  auto it = icons_.find(name);
  return it == icons_.end() ? nullptr : &it->second;
}

const Icon* IconSet::for_kind(const std::string& kind, const std::optional<std::string>& icon) const {
  if (icon) {
    if (const Icon* named = get(*icon)) return named;
  }
  auto it = kind_default_.find(kind);
  return it == kind_default_.end() ? nullptr : get(it->second);
}

std::vector<std::string> IconSet::names() const {
  std::vector<std::string> out;
  for (const auto& [name, icon] : icons_) out.push_back(name);
  return out;
}

std::optional<IconSet> IconSet::parse(const json::Value& doc, std::string* error) {
  auto fail = [&](std::string why) -> std::optional<IconSet> {
    if (error != nullptr) *error = std::move(why);
    return std::nullopt;
  };
  if (!doc.is_object()) return fail("not an object");
  IconSet set;
  if (const json::Value* v = doc.find("view_box"); v != nullptr && v->is_number()) set.view_box_ = static_cast<float>(v->as_double());
  if (const json::Value* v = doc.find("stroke"); v != nullptr && v->is_number()) set.stroke_ = static_cast<float>(v->as_double());
  const json::Value* icons = doc.find("icons");
  if (icons == nullptr || !icons->is_object()) return fail("missing icons");
  for (const auto& [name, parts] : icons->members()) {
    if (!parts.is_array()) return fail(name + ": not a list");
    Icon icon;
    for (const json::Value& part : parts.items()) {
      std::string why;
      if (part.is_string()) {
        if (!parse_path(fz::to_std(part.as_string()), icon, &why)) return fail(name + ": " + why);
        continue;
      }
      const json::Value* rect = part.is_object() ? part.find("rect") : nullptr;
      const json::Value* circ = part.is_object() ? part.find("circle") : nullptr;
      const json::Value* nums = rect != nullptr ? rect : circ;
      std::vector<float> n;
      if (nums != nullptr && nums->is_array()) {
        for (const json::Value& x : nums->items()) {
          if (!x.is_number()) return fail(name + ": bad number");
          n.push_back(static_cast<float>(x.as_double()));
        }
      }
      Icon piece;
      if (rect != nullptr && n.size() == 5) {
        piece = round_rect(n[0], n[1], n[2], n[3], n[4]);
      } else if (circ != nullptr && n.size() == 3) {
        piece = circle(n[0], n[1], n[2]);
      } else {
        return fail(name + ": unknown part");
      }
      icon.insert(icon.end(), piece.begin(), piece.end());
    }
    set.icons_[fz::to_std(name)] = std::move(icon);
  }
  if (const json::Value* defaults = doc.find("kind_default"); defaults != nullptr && defaults->is_object()) {
    for (const auto& [kind, name] : defaults->members()) {
      if (!name.is_string() || set.get(fz::to_std(name.as_string())) == nullptr) return fail(kind + ": unknown default icon");
      set.kind_default_[fz::to_std(kind)] = fz::to_std(name.as_string());
    }
  }
  return set;
}

const IconSet& IconSet::builtin() {
  static const IconSet set = [] {
    auto doc = json::parse(fz_icons_json);
    std::optional<IconSet> parsed = doc.ok ? IconSet::parse(doc.value) : std::nullopt;
    return parsed ? *parsed : IconSet{};
  }();
  return set;
}

namespace {

struct Segment {
  float ax, ay, bx, by;
};

// The icon as straight segments in mask pixels. Cubics are split by their control polygon length.
std::vector<Segment> flatten(const Icon& icon, float scale) {
  std::vector<Segment> out;
  float cx = 0, cy = 0, sx = 0, sy = 0;
  bool open = false;
  auto add = [&](float x, float y) {
    out.push_back({cx, cy, x, y});
    cx = x;
    cy = y;
  };
  for (const Op& op : icon) {
    switch (op.kind) {
      case Op::Kind::Move:
        cx = sx = op.x * scale;
        cy = sy = op.y * scale;
        open = true;
        // A lone move still draws a dot under a round cap (Lucide's `h.01`).
        break;
      case Op::Kind::Line:
        add(op.x * scale, op.y * scale);
        break;
      case Op::Kind::Cubic: {
        float x0 = cx, y0 = cy;
        float x1 = op.c1x * scale, y1 = op.c1y * scale, x2 = op.c2x * scale, y2 = op.c2y * scale;
        float x3 = op.x * scale, y3 = op.y * scale;
        float len = std::hypot(x1 - x0, y1 - y0) + std::hypot(x2 - x1, y2 - y1) + std::hypot(x3 - x2, y3 - y2);
        int steps = std::clamp(static_cast<int>(std::ceil(len / 1.5f)), 2, 64);
        for (int i = 1; i <= steps; ++i) {
          float t = static_cast<float>(i) / static_cast<float>(steps), u = 1.0f - t;
          float x = u * u * u * x0 + 3 * u * u * t * x1 + 3 * u * t * t * x2 + t * t * t * x3;
          float y = u * u * u * y0 + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * y3;
          add(x, y);
        }
        break;
      }
      case Op::Kind::Close:
        if (open) add(sx, sy);
        break;
    }
  }
  return out;
}

float distance(const Segment& s, float px, float py) {
  float dx = s.bx - s.ax, dy = s.by - s.ay;
  float len2 = dx * dx + dy * dy;
  float t = len2 > 0.0f ? std::clamp(((px - s.ax) * dx + (py - s.ay) * dy) / len2, 0.0f, 1.0f) : 0.0f;
  return std::hypot(px - (s.ax + t * dx), py - (s.ay + t * dy));
}

}  // namespace

Mask rasterize(const Icon& icon, int size, float view_box, float stroke) {
  Mask mask;
  if (size <= 0 || view_box <= 0.0f) return mask;
  mask.size = size;
  mask.alpha.assign(static_cast<std::size_t>(size) * static_cast<std::size_t>(size), 0);
  float scale = static_cast<float>(size) / view_box;
  float half = stroke * scale / 2.0f;
  std::vector<Segment> segments = flatten(icon, scale);
  for (const Segment& s : segments) {
    int x0 = std::max(0, static_cast<int>(std::floor(std::min(s.ax, s.bx) - half - 1.0f)));
    int x1 = std::min(size - 1, static_cast<int>(std::ceil(std::max(s.ax, s.bx) + half + 1.0f)));
    int y0 = std::max(0, static_cast<int>(std::floor(std::min(s.ay, s.by) - half - 1.0f)));
    int y1 = std::min(size - 1, static_cast<int>(std::ceil(std::max(s.ay, s.by) + half + 1.0f)));
    for (int y = y0; y <= y1; ++y) {
      for (int x = x0; x <= x1; ++x) {
        float d = distance(s, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f);
        float coverage = std::clamp(half + 0.5f - d, 0.0f, 1.0f);
        std::uint8_t& a = mask.alpha[static_cast<std::size_t>(y) * static_cast<std::size_t>(size) + static_cast<std::size_t>(x)];
        a = std::max(a, static_cast<std::uint8_t>(std::lround(coverage * 255.0f)));
      }
    }
  }
  return mask;
}

}  // namespace fz::icons

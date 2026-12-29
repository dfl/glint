#pragma once
// CSS gradients (CSS Images 3 and 4) as Skia shaders, and layered backgrounds:
//   linear-gradient()  radial-gradient()  conic-gradient()  and repeating-*
// with sizes, positions, two-position stops and calc().

#include "../glint_style.hpp"

#include "include/core/SkShader.h"
#include "include/effects/SkGradientShader.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace glint_gradient {

/** A length or angle: a share of the whole plus an absolute part (px, deg). */
struct amount
{
  float share = 0.f, abs = 0.f;
  float of(float whole) const { return share * whole + abs; }
};

inline std::string trim(const std::string& s)
{
  const size_t b = s.find_first_not_of(" \t\r\n\f"), e = s.find_last_not_of(" \t\r\n\f");
  return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

inline std::string lower(std::string s)
{
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

/** Split outside of parentheses at `sep` (' ': any white space, where empty
 *  parts are left out). */
inline std::vector<std::string> split_at(const std::string& s, char sep)
{
  const bool commas = sep != ' ';
  std::vector<std::string> out;
  std::string cur;
  int depth = 0;
  auto flush = [&] { std::string t = trim(cur); if (commas || !t.empty()) out.push_back(std::move(t)); cur.clear(); };
  for (const char c : s)
  {
    if (c == '(') ++depth;
    if (c == ')') --depth;
    if (depth == 0 && (commas ? c == sep : std::isspace(static_cast<unsigned char>(c)) != 0)) flush();
    else cur += c;
  }
  flush();
  return out;
}

inline std::vector<std::string> split(const std::string& s, bool commas) { return split_at(s, commas ? ',' : ' '); }

/** Reads `45%`, `3px`, `0.25turn`, `calc(100% - 3px)`. */
class amount_reader
{
public:
  static bool read(const std::string& s, amount& out)
  {
    if (s.empty()) return false;
    const char c = s[0];
    if (!std::isdigit(static_cast<unsigned char>(c)) && c != '-' && c != '+' && c != '.' && s.compare(0, 5, "calc(") != 0) return false;
    amount_reader r(s);
    value v;
    if (!r.term(v)) return false;
    r.space();
    if (r.mP != s.size()) return false;
    out = v.a;
    return true;
  }

private:
  struct value { amount a; bool number = false; };
  explicit amount_reader(const std::string& s) : mS(s) {}
  void space() { while (mP < mS.size() && std::isspace(static_cast<unsigned char>(mS[mP]))) ++mP; }
  bool take(char c) { space(); if (mP < mS.size() && mS[mP] == c) { ++mP; return true; } return false; }

  bool sum(value& v)
  {
    if (!product(v)) return false;
    for (;;)
    {
      const float sign = take('+') ? 1.f : take('-') ? -1.f : 0.f;
      if (sign == 0.f) return true;
      value w;
      if (!product(w)) return false;
      v.a.share += sign * w.a.share; v.a.abs += sign * w.a.abs;
      v.number = v.number && w.number;
    }
  }
  bool product(value& v)
  {
    if (!term(v)) return false;
    for (;;)
    {
      const bool times = take('*'), over = !times && take('/');
      if (!times && !over) return true;
      value w;
      if (!term(w)) return false;
      if (times && v.number) std::swap(v, w);
      if (!w.number || (over && w.a.abs == 0.f)) return false;
      const float f = over ? 1.f / w.a.abs : w.a.abs;
      v.a.share *= f; v.a.abs *= f;
    }
  }
  bool term(value& v)
  {
    space();
    if (mS.compare(mP, 5, "calc(") == 0) mP += 4;
    if (take('(')) return sum(v) && take(')');
    const char* from = mS.c_str() + mP;
    char* end = nullptr;
    const float n = std::strtof(from, &end);
    if (end == from || !std::isfinite(n)) return false;
    mP += static_cast<size_t>(end - from);
    std::string unit;
    while (mP < mS.size() && (std::isalpha(static_cast<unsigned char>(mS[mP])) || mS[mP] == '%')) unit += mS[mP++];
    unit = lower(unit);
    v = value{};
    if      (unit == "%")                    v.a.share = n / 100.f;
    else if (unit.empty())                   { v.a.abs = n; v.number = true; }
    else if (unit == "px" || unit == "deg")  v.a.abs = n;
    else if (unit == "turn")                 v.a.abs = n * 360.f;
    else if (unit == "grad")                 v.a.abs = n * 0.9f;
    else if (unit == "rad")                  v.a.abs = n * 57.29577951f;
    else return false;
    return true;
  }

  const std::string& mS;
  size_t mP = 0;
};

struct stop { SkColor color = 0; bool placed = false; amount at; };

struct gradient
{
  enum kind { LINEAR, RADIAL, CONIC } type = LINEAR;
  bool repeating = false;
  float angle = 180.f;              // linear: direction, conic: start
  int toX = 0, toY = 0;             // linear: `to right bottom` is 1, 1
  bool circle = false;
  std::string size = "farthest-corner";
  std::vector<amount> radii;        // explicit radial sizes
  amount cx{ 0.5f, 0.f }, cy{ 0.5f, 0.f };
  std::vector<stop> stops;
};

inline bool is_gradient(const std::string& s) { return lower(s.substr(0, 32)).find("-gradient(") != std::string::npos; }

/** Layers with a gradient and no picture. */
inline bool is_gradient_list(const std::string& s)
{
  const std::string l = lower(s);
  return l.find("-gradient(") != std::string::npos && l.find("url(") == std::string::npos;
}

/** More than one layer, or a gradient, with a picture among them. */
inline bool is_picture_list(const std::string& s)
{
  const std::string l = lower(s);
  return l.find("url(") != std::string::npos && (l.find("-gradient(") != std::string::npos || split_at(s, ',').size() > 1);
}

/** `at 20% 0%`, `at top right`, `at center`: tokens from `i`. */
inline void read_position(const std::vector<std::string>& t, size_t i, gradient& g)
{
  int n = 0;
  for (; i < t.size(); ++i, ++n)
  {
    amount a;
    if      (t[i] == "left")   g.cx = { 0.f, 0.f };
    else if (t[i] == "right")  g.cx = { 1.f, 0.f };
    else if (t[i] == "top")    g.cy = { 0.f, 0.f };
    else if (t[i] == "bottom") g.cy = { 1.f, 0.f };
    else if (amount_reader::read(t[i], a)) (n == 0 ? g.cx : g.cy) = a;
  }
}

inline bool parse(const std::string& css, gradient& g)
{
  const std::string src = trim(css);
  const size_t open = src.find('(');
  if (open == std::string::npos || src.back() != ')') return false;
  std::string name = lower(src.substr(0, open));
  if (name.compare(0, 8, "-webkit-") == 0) return false;   // other syntax
  if (name.compare(0, 10, "repeating-") == 0) { g.repeating = true; name = name.substr(10); }
  if      (name == "linear-gradient") g.type = gradient::LINEAR;
  else if (name == "radial-gradient") g.type = gradient::RADIAL;
  else if (name == "conic-gradient")  { g.type = gradient::CONIC; g.angle = 0.f; }
  else return false;

  const auto args = split(src.substr(open + 1, src.size() - open - 2), true);
  size_t first = 0;
  if (!args.empty())
  {
    const auto t = split(lower(args[0]), false);
    amount a;
    if (t.empty()) return false;
    if (g.type == gradient::LINEAR)
    {
      if (t[0] == "to")
      {
        for (const auto& w : t) { if (w == "left") g.toX = -1; if (w == "right") g.toX = 1; if (w == "top") g.toY = -1; if (w == "bottom") g.toY = 1; }
        if (g.toX == 0 || g.toY == 0) { g.angle = g.toX ? (g.toX > 0 ? 90.f : 270.f) : g.toY < 0 ? 0.f : 180.f; g.toX = g.toY = 0; }
        first = 1;
      }
      else if (t.size() == 1 && amount_reader::read(t[0], a)) { g.angle = a.abs; first = 1; }
    }
    else
    {
      for (size_t i = 0; i < t.size(); ++i)
      {
        if (t[i] == "at") { read_position(t, i + 1, g); first = 1; break; }
        if (g.type == gradient::CONIC)
        {
          if (t[i] == "from" && i + 1 < t.size() && amount_reader::read(t[i + 1], a)) { g.angle = a.abs; first = 1; }
          // Older glint pages give the angle alone.
          else if (i == 0 && t.size() == 1 && amount_reader::read(t[i], a)) { g.angle = a.abs; first = 1; }
        }
        else if (t[i] == "circle" || t[i] == "ellipse") { g.circle = t[i] == "circle"; first = 1; }
        else if (t[i].find("-side") != std::string::npos || t[i].find("-corner") != std::string::npos) { g.size = t[i]; first = 1; }
        else if (amount_reader::read(t[i], a)) { g.radii.push_back(a); first = 1; }
      }
      if (g.radii.size() == 1) g.circle = true;
    }
  }

  for (size_t i = first; i < args.size(); ++i)
  {
    auto t = split(args[i], false);
    std::vector<amount> at;
    amount a;
    while (!t.empty() && at.size() < 2 && amount_reader::read(lower(t.back()), a)) { at.insert(at.begin(), a); t.pop_back(); }
    if (t.empty()) continue;   // a colour hint: the midpoint stays halfway
    std::string color;
    for (const auto& w : t) color += (color.empty() ? "" : " ") + w;
    const glint_color c = sk_color(color.c_str()).value;
    stop s;
    s.color = SkColorSetARGB(c.A, c.R, c.G, c.B);
    if (at.empty()) g.stops.push_back(s);
    for (const auto& p : at) { s.placed = true; s.at = p; g.stops.push_back(s); }
  }
  if (g.stops.size() == 1) g.stops.push_back(g.stops[0]);
  return g.stops.size() >= 2;
}

/** Stop positions as shares of `whole` (CSS Images 3, 3.4.3). */
inline std::vector<float> positions(const gradient& g, float whole)
{
  const size_t n = g.stops.size();
  std::vector<float> p(n, 0.f);
  std::vector<char> known(n, 0);
  for (size_t i = 0; i < n; ++i)
    if (g.stops[i].placed) { p[i] = whole > 0.f ? g.stops[i].at.of(whole) / whole : 0.f; known[i] = 1; }
  if (!known[0]) { p[0] = 0.f; known[0] = 1; }
  if (!known[n - 1]) { p[n - 1] = 1.f; known[n - 1] = 1; }
  float most = p[0];
  for (size_t i = 0; i < n; ++i) if (known[i]) most = p[i] = std::max(p[i], most);
  for (size_t i = 0; i < n;)
  {
    size_t j = i + 1;
    while (j < n && !known[j]) ++j;
    for (size_t k = i + 1; k < j && j < n; ++k) p[k] = p[i] + (p[j] - p[i]) * static_cast<float>(k - i) / static_cast<float>(j - i);
    i = j;
  }
  return p;
}

/** Colour between two, mixed with alpha multiplied in, as CSS does. */
inline SkColor4f mix(const SkColor4f& a, const SkColor4f& b, float t)
{
  const float al = a.fA + (b.fA - a.fA) * t;
  if (al <= 0.f) return { 0.f, 0.f, 0.f, 0.f };
  auto ch = [&](float x, float y) { return (x * a.fA * (1.f - t) + y * b.fA * t) / al; };
  return { ch(a.fR, b.fR), ch(a.fG, b.fG), ch(a.fB, b.fB), al };
}

inline sk_sp<SkShader> shader(const gradient& g, const SkRect& box)
{
  const float W = box.width(), H = box.height();
  if (W <= 0.f || H <= 0.f || g.stops.size() < 2) return nullptr;

  SkMatrix local = SkMatrix::I();
  SkPoint from{}, to{};
  const SkPoint center{ box.left() + g.cx.of(W), box.top() + g.cy.of(H) };
  float whole = 360.f, rx = 0.f, ry = 0.f;
  if (g.type == gradient::LINEAR)
  {
    float dx, dy;
    if (g.toX && g.toY)
    {
      // The 50% line runs through the two other corners.
      const float t = (W * H) / (H * H + W * W);
      dx = static_cast<float>(g.toX) * H * t; dy = static_cast<float>(g.toY) * W * t;
    }
    else
    {
      const float r = g.angle * 3.14159265358979f / 180.f, s = std::sin(r), c = std::cos(r);
      const float half = (std::abs(s) * W + std::abs(c) * H) * 0.5f;
      dx = s * half; dy = -c * half;
    }
    from = { box.centerX() - dx, box.centerY() - dy };
    to   = { box.centerX() + dx, box.centerY() + dy };
    whole = 2.f * std::hypot(dx, dy);
  }
  else if (g.type == gradient::RADIAL)
  {
    const float l = std::abs(center.fX - box.left()), r = std::abs(box.right() - center.fX);
    const float t = std::abs(center.fY - box.top()), b = std::abs(box.bottom() - center.fY);
    const bool closest = g.size.compare(0, 7, "closest") == 0, corner = g.size.find("corner") != std::string::npos;
    if (!g.radii.empty())
    {
      rx = g.radii[0].of(W);
      ry = g.radii.size() > 1 ? g.radii[1].of(H) : rx;
    }
    else
    {
      const float x = closest ? std::min(l, r) : std::max(l, r), y = closest ? std::min(t, b) : std::max(t, b);
      if (g.circle) rx = ry = corner ? std::hypot(x, y) : closest ? std::min(x, y) : std::max(x, y);
      // A corner ellipse has the shape of the side one.
      else { const float k = corner ? 1.41421356f : 1.f; rx = x * k; ry = y * k; }
    }
    rx = std::max(rx, 1e-3f); ry = std::max(ry, 1e-3f);
    whole = rx;
    local.setScale(1.f, ry / rx, center.fX, center.fY);
  }
  else local.setRotate(g.angle - 90.f, center.fX, center.fY);

  std::vector<float> pos = positions(g, whole);
  std::vector<SkColor4f> colors;
  for (const auto& s : g.stops) colors.push_back(SkColor4f::FromColor(s.color));

  const float period = pos.back() - pos.front();
  const bool repeat = g.repeating && period > 0.f;
  if (g.repeating && !repeat) return SkShaders::Color(g.stops.back().color);
  if (repeat && g.type != gradient::LINEAR)
  {
    // Written out over the whole turn or radius.
    if (period < 1e-3f) return SkShaders::Color(g.stops.back().color);
    const float start = pos.front() - std::ceil(pos.front() / period) * period;
    const float end = g.type == gradient::CONIC ? 1.f : std::max(1.f, std::hypot(std::max(center.fX - box.left(), box.right() - center.fX) / rx,
                                                                                std::max(center.fY - box.top(), box.bottom() - center.fY) / ry));
    std::vector<float> p; std::vector<SkColor4f> c;
    for (int k = 0; start + static_cast<float>(k) * period < end && k < 1000; ++k)
      for (size_t i = 0; i < pos.size(); ++i) { p.push_back(start + static_cast<float>(k) * period + (pos[i] - pos.front())); c.push_back(colors[i]); }
    pos = std::move(p); colors = std::move(c);
  }

  if (g.type == gradient::LINEAR)
  {
    // Skia wants stops from 0 to 1: move the ends to the first and last.
    const float a = pos.front(), b = pos.back();
    if (b - a <= 1e-6f)
    {
      if (a <= 0.f) return SkShaders::Color(g.stops.back().color);
      if (a >= 1.f) return SkShaders::Color(g.stops.front().color);
      pos.insert(pos.begin(), 0.f); colors.insert(colors.begin(), colors.front());
    }
    else
    {
      const SkPoint d = to - from;
      to = from + d * b; from = from + d * a;
      for (float& p : pos) p = (p - a) / (b - a);
      pos.back() = 1.f;
    }
  }
  else
  {
    // Cut to 0..1; for a circle, the last stop sets the radius.
    const float end = g.type == gradient::RADIAL ? std::max(pos.back(), 1e-3f) : 1.f;
    for (float& p : pos) p /= end;
    if (g.type == gradient::RADIAL) local.preScale(end, end, center.fX, center.fY);
    auto at = [&](float t) {
      if (t <= pos.front()) return colors.front();
      for (size_t i = 1; i < pos.size(); ++i)
        if (t < pos[i]) return mix(colors[i - 1], colors[i], (t - pos[i - 1]) / (pos[i] - pos[i - 1]));
      return colors.back();
    };
    if (pos.front() < 0.f || pos.back() > 1.f)
    {
      const SkColor4f c0 = at(0.f), c1 = at(1.f);
      const bool cutEnd = pos.back() > 1.f;
      std::vector<float> p{ 0.f }; std::vector<SkColor4f> c{ c0 };
      for (size_t i = 0; i < pos.size(); ++i) if (pos[i] >= 0.f && pos[i] <= 1.f) { p.push_back(pos[i]); c.push_back(colors[i]); }
      if (cutEnd) { p.push_back(1.f); c.push_back(c1); }
      pos = std::move(p); colors = std::move(c);
    }
  }

  SkGradientShader::Interpolation how;
  how.fInPremul = SkGradientShader::Interpolation::InPremul::kYes;
  const int n = static_cast<int>(colors.size());
  if (g.type == gradient::LINEAR)
  {
    const SkPoint pts[2] = { from, to };
    return SkGradientShader::MakeLinear(pts, colors.data(), nullptr, pos.data(), n, repeat ? SkTileMode::kRepeat : SkTileMode::kClamp, how, &local);
  }
  if (g.type == gradient::RADIAL)
    return SkGradientShader::MakeRadial(center, rx, colors.data(), nullptr, pos.data(), n, SkTileMode::kClamp, how, &local);
  return SkGradientShader::MakeSweep(center.fX, center.fY, colors.data(), nullptr, pos.data(), n, SkTileMode::kClamp, 0.f, 360.f, how, &local);
}

/** The shader for a gradient in a box. Kept, so an unchanged one is the same
 *  object from frame to frame and compares fast. */
inline sk_sp<SkShader> cached(const std::string& css, const SkRect& box)
{
  thread_local std::unordered_map<std::string, sk_sp<SkShader>> made;
  std::string key = css;
  key.append(reinterpret_cast<const char*>(&box), sizeof box);
  const auto it = made.find(key);
  if (it != made.end()) return it->second;
  if (made.size() >= 512) made.clear();
  gradient g;
  sk_sp<SkShader> s = parse(css, g) ? shader(g, box) : nullptr;
  made.emplace(std::move(key), s);
  return s;
}

/** One layer of `background` or `mask`: a gradient with its boxes, or a colour. */
struct layer
{
  std::string image, color;
  std::string origin = "padding-box", clip = "border-box";
  bool boxes = false;   // named in the value
  // A tile smaller than the box: its place, its size (unset: the box's) and
  // whether it repeats.
  amount x, y, w{ 1.f, 0.f }, h{ 1.f, 0.f };
  bool sized = false, repeatX = true, repeatY = true;
  // A picture's (`url(...)`) place, size and repeat as written.
  std::string place, size, repeat = "repeat";

  bool picture() const { return lower(image.substr(0, 4)) == "url("; }
  /** The path in `url(...)`, without quotes. */
  std::string picture_path() const
  {
    const std::string in = trim(image.substr(4, image.size() > 5 ? image.size() - 5 : 0));
    return in.size() >= 2 && (in.front() == '"' || in.front() == '\'') ? in.substr(1, in.size() - 2) : in;
  }

  SkRect tile(const SkRect& box) const
  {
    const float tw = w.of(box.width()), th = h.of(box.height());
    return SkRect::MakeXYWH(box.left() + x.of(box.width() - tw), box.top() + y.of(box.height() - th), tw, th);
  }
};

/** background-position: one to four words. */
inline void read_place(const std::vector<std::string>& t, layer& l)
{
  if (t.empty()) return;
  // An edge, then how far from it.
  const auto from_edge = [](amount& to, bool end, const amount* by) {
    to = end ? amount{ 1.f, 0.f } : amount{};
    if (by) { to.share += end ? -by->share : by->share; to.abs += end ? -by->abs : by->abs; }
  };
  l.x = l.y = { 0.5f, 0.f };
  bool xDone = false;
  for (size_t i = 0; i < t.size(); ++i)
  {
    amount a;
    const bool next = t.size() > 2 && i + 1 < t.size() && amount_reader::read(t[i + 1], a);
    if (t[i] == "left" || t[i] == "right")       { from_edge(l.x, t[i] == "right", next ? &a : nullptr); xDone = true; i += next; }
    else if (t[i] == "top" || t[i] == "bottom")  { from_edge(l.y, t[i] == "bottom", next ? &a : nullptr); i += next; }
    else if (t[i] == "center")                   xDone = true;
    else if (amount_reader::read(t[i], a))       { (xDone ? l.y : l.x) = a; xDone = true; }
  }
}

/** Layers as written, the topmost first. */
inline std::vector<layer> layers(const std::string& css)
{
  std::vector<layer> out;
  for (const auto& part : split(css, true))
  {
    layer l;
    int boxes = 0;
    std::vector<std::string> place, size;
    bool sizes = false;
    std::string spaced;   // `center/10px` is three words
    int depth = 0;
    for (const char c : part) { depth += c == '('; depth -= c == ')'; if (c == '/' && depth == 0) spaced += " / "; else spaced += c; }
    for (const auto& word : split(spaced, false))
    {
      const std::string w = lower(word);
      amount a;
      if (is_gradient(word) || w.compare(0, 4, "url(") == 0) l.image = word;
      else if (w == "border-box" || w == "padding-box" || w == "content-box") { if (boxes++ == 0) l.origin = l.clip = w; else l.clip = w; l.boxes = true; }
      else if (w == "/") sizes = true;
      else if (w == "center" || w == "left" || w == "right" || w == "top" || w == "bottom" || amount_reader::read(w, a))
      {
        (sizes ? size : place).push_back(w);
        (sizes ? l.size : l.place) += (sizes ? l.size : l.place).empty() ? w : " " + w;
      }
      else if (w == "auto" || w == "cover" || w == "contain")
      {
        size.push_back("100%");   // a gradient fills the box
        l.size += l.size.empty() ? w : " " + w;
      }
      else if (w == "no-repeat") { l.repeatX = l.repeatY = false; l.repeat = w; }
      else if (w == "repeat-x")  { l.repeatY = false; l.repeat = w; }
      else if (w == "repeat-y")  { l.repeatX = false; l.repeat = w; }
      else if (w == "none" || w == "fixed" || w == "scroll" || w == "local" || w == "repeat" || w == "space" || w == "round") continue;
      else l.color = word;
    }
    read_place(place, l);
    if (!size.empty()) amount_reader::read(size[0], l.w);
    if (size.size() > 1) amount_reader::read(size[1], l.h);
    l.sized = !size.empty() && (l.w.share != 1.f || l.w.abs != 0.f || l.h.share != 1.f || l.h.abs != 0.f);
    out.push_back(std::move(l));
  }
  return out;
}

/** Layers with background-size, -position and -repeat written apart (a list, one
 *  per layer, repeated when shorter; "" = as in the layer) put into each. */
inline std::string with_longhands(const std::string& css, const std::string& size, const std::string& place, const std::string& repeat)
{
  if (size.empty() && place.empty() && repeat.empty()) return css;
  const auto sizes = split(size, true), places = split(place, true), repeats = split(repeat, true);
  const auto nth = [](const std::vector<std::string>& v, size_t i) { return v.empty() ? std::string() : v[i % v.size()]; };
  const auto parts = split(css, true);
  const auto ls = layers(css);
  std::string out;
  for (size_t i = 0; i < ls.size() && i < parts.size(); ++i)
  {
    const layer& l = ls[i];
    const std::string s = size.empty() ? l.size : nth(sizes, i), p = place.empty() ? l.place : nth(places, i);
    const std::string r = repeat.empty() ? l.repeat : nth(repeats, i);
    std::string one = l.image;
    if (l.boxes) one += " " + l.origin + " " + l.clip;
    if (!p.empty() || !s.empty()) one += " " + (p.empty() ? std::string("0 0") : p);
    if (!s.empty()) one += " / " + s;
    if (!r.empty()) one += " " + r;
    if (!l.color.empty()) one += " " + l.color;
    out += (i ? ", " : "") + one;
  }
  return out;
}

/** The same for a value that is asked for in each frame. */
inline std::shared_ptr<const std::vector<layer>> cached_layers(const std::string& css)
{
  thread_local std::unordered_map<std::string, std::shared_ptr<const std::vector<layer>>> made;
  const auto it = made.find(css);
  if (it != made.end()) return it->second;
  if (made.size() >= 512) made.clear();
  return made.emplace(css, std::make_shared<const std::vector<layer>>(layers(css))).first->second;
}

/** And for layers with longhands. */
inline std::shared_ptr<const std::vector<layer>> cached_layers(const std::string& css, const std::string& size,
                                                              const std::string& place, const std::string& repeat)
{
  if (size.empty() && place.empty() && repeat.empty()) return cached_layers(css);
  thread_local std::unordered_map<std::string, std::shared_ptr<const std::vector<layer>>> made;
  const std::string key = css + '\n' + size + '\n' + place + '\n' + repeat;
  const auto it = made.find(key);
  if (it != made.end()) return it->second;
  if (made.size() >= 512) made.clear();
  return made.emplace(key, std::make_shared<const std::vector<layer>>(layers(with_longhands(css, size, place, repeat)))).first->second;
}

} // namespace glint_gradient

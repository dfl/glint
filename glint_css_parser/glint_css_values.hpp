#pragma once
// CSS values that need work before GlintCssApply sees them: var(), color-mix()
// and calc()/min()/max()/clamp() whose terms share one unit. Sums that mix
// units or use percentages stay as they are; layout resolves those.

#include "../glint_style.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

/** Custom properties (--x) in effect on an element, inherited ones included. */
using GlintCssVars = std::map<std::string, std::string>;

class GlintCssValues
{
public:
  static bool isCustom(const std::string& prop) { return prop.compare(0, 2, "--") == 0; }
  static bool usesVars(const std::string& v)    { return findCall(v, "var") != std::string::npos; }
  static bool isDynamic(const std::string& v)
  {
    return v.find('(') != std::string::npos
        && (usesVars(v) || findCall(v, "color-mix") != std::string::npos || hasMath(v) || findCall(v, "env") != std::string::npos);
  }

  /** Parent's variables plus an element's own. A variable that refers to
   *  itself, or to one that isn't set, is not set (CSS: invalid). */
  static std::shared_ptr<const GlintCssVars> inherit(const std::shared_ptr<const GlintCssVars>& parent,
                                                     const GlintCssVars& own)
  {
    if (own.empty()) return parent;
    auto out = parent ? std::make_shared<GlintCssVars>(*parent) : std::make_shared<GlintCssVars>();
    std::map<std::string, int> state;   // 1: being resolved, 2: done
    std::function<const std::string*(const std::string&)> get = [&](const std::string& name) -> const std::string* {
      const auto o = own.find(name);
      if (o != own.end() && state[name] != 2)
      {
        if (state[name] == 1) return nullptr;
        state[name] = 1;
        std::string v = o->second;
        const bool ok = substitute(v, get);
        state[name] = 2;
        if (ok) (*out)[name] = v; else out->erase(name);
      }
      const auto it = out->find(name);
      return it == out->end() ? nullptr : &it->second;
    };
    for (const auto& kv : own) get(kv.first);
    return out;
  }

  /** Resolve `v` in place. False: invalid, the declaration doesn't count. */
  static bool resolve(std::string& v, const GlintCssVars* vars)
  {
    if (!substitute(v, [vars](const std::string& name) -> const std::string* {
          if (!vars) return nullptr;
          const auto it = vars->find(name);
          return it == vars->end() ? nullptr : &it->second;
        })) return false;
    replaceEnv(v);
    if (hasMath(v)) reduceMath(v);
    return mixColors(v);
  }

private:
  /** env(name, fallback): no environment values here (the safe-area insets
   *  of a notched screen are 0), so the fallback, else 0px. */
  static void replaceEnv(std::string& v)
  {
    for (size_t at = findCall(v, "env"); at != std::string::npos; at = findCall(v, "env", at))
    {
      const size_t open = at + 3, end = closing(v, open);
      if (end == std::string::npos) return;
      const std::string in = v.substr(open + 1, end - open - 1);
      const size_t comma = in.find(',');
      const std::string text = comma == std::string::npos ? "0px" : trim(in.substr(comma + 1));
      v.replace(at, end + 1 - at, text);
      at += text.size();
    }
  }

  using Lookup = std::function<const std::string*(const std::string&)>;

  static bool nameChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'; }

  /** Start of `name(` as a whole word, outside strings and url(). */
  static size_t findCall(const std::string& s, const char* name, size_t from = 0)
  {
    const std::string call = std::string(name) + "(";
    for (size_t i = s.find(call, from); i != std::string::npos; i = s.find(call, i + 1))
      if ((i == 0 || !nameChar(s[i - 1])) && !inString(s, i)) return i;
    return std::string::npos;
  }
  static bool inString(const std::string& s, size_t at)
  {
    char q = 0;
    for (size_t i = 0; i < at; ++i)
    {
      if (s[i] == '\\') { ++i; continue; }
      if (q) { if (s[i] == q) q = 0; }
      else if (s[i] == '"' || s[i] == '\'') q = s[i];
    }
    return q != 0;
  }
  /** Index of the ')' for the '(' at `open`. */
  static size_t closing(const std::string& s, size_t open)
  {
    int depth = 0;
    char q = 0;
    for (size_t i = open; i < s.size(); ++i)
    {
      if (q) { if (s[i] == q) q = 0; continue; }
      if (s[i] == '"' || s[i] == '\'') q = s[i];
      else if (s[i] == '(') ++depth;
      else if (s[i] == ')' && --depth == 0) return i;
    }
    return std::string::npos;
  }
  static std::string trim(const std::string& s)
  {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
  }
  static std::vector<std::string> splitTop(const std::string& s, char sep)
  {
    std::vector<std::string> out{ "" };
    int depth = 0;
    for (char c : s)
    {
      if (c == '(') ++depth;
      else if (c == ')') --depth;
      if (depth == 0 && (sep == ' ' ? std::isspace(static_cast<unsigned char>(c)) != 0 : c == sep)) out.emplace_back();
      else out.back() += c;
    }
    std::vector<std::string> r;
    for (auto& p : out) { p = trim(p); if (!p.empty()) r.push_back(p); }
    return r;
  }

  static bool substitute(std::string& v, const Lookup& get, int depth = 0)
  {
    if (depth > 32) return false;
    for (size_t at = findCall(v, "var"); at != std::string::npos; at = findCall(v, "var", at))
    {
      const size_t open = at + 3, end = closing(v, open);
      if (end == std::string::npos) return false;
      const std::string in = v.substr(open + 1, end - open - 1);
      const size_t comma = in.find(',');
      const std::string* found = get(trim(in.substr(0, comma)));
      std::string text;
      if (found) text = *found;
      else
      {
        if (comma == std::string::npos) return false;
        text = trim(in.substr(comma + 1));
        if (!substitute(text, get, depth + 1)) return false;
      }
      v.replace(at, end - at + 1, text);
      at += text.size();
      if (v.size() > 65536) return false;   // variables that double each other
    }
    return true;
  }

  // ── color-mix() ────────────────────────────────────────────────────────────
public:
  /** Whether sk_color reads s as a colour (it reads what it doesn't know as black). */
  static bool looksLikeColor(const std::string& s)
  {
    // sk_color reads what it doesn't know as black.
    if (s[0] == '#') return true;
    for (const char* f : { "rgb(", "rgba(", "hsl(", "hsla(" }) if (s.rfind(f, 0) == 0) return true;
    const auto c = sk_color(s.c_str()).value;
    return s == "black" || s == "transparent" || c.R || c.G || c.B;
  }
private:
  static bool mixPart(const std::string& s, glint_color& color, float& share)
  {
    std::string name;
    share = -1.f;
    for (const auto& t : splitTop(s, ' '))
      if (t.back() == '%') share = std::strtof(t.c_str(), nullptr) / 100.f;
      else name = t;
    if (name.empty() || !looksLikeColor(name)) return false;
    color = sk_color(name.c_str()).value;
    return true;
  }
  static bool mixColors(std::string& v)
  {
    // The last call has no other inside it.
    for (;;)
    {
      size_t at = std::string::npos;
      for (size_t i = findCall(v, "color-mix"); i != std::string::npos; i = findCall(v, "color-mix", i + 1)) at = i;
      if (at == std::string::npos) return true;
      const size_t open = at + 9, end = closing(v, open);
      if (end == std::string::npos) return false;
      const auto parts = splitTop(v.substr(open + 1, end - open - 1), ',');
      if (parts.size() != 3 || splitTop(parts[0], ' ') != std::vector<std::string>{ "in", "srgb" }) return false;
      glint_color a, b;
      float p = 0.f, q = 0.f;
      if (!mixPart(parts[1], a, p) || !mixPart(parts[2], b, q)) return false;
      if (p < 0.f && q < 0.f) p = q = 0.5f;
      else if (p < 0.f) p = 1.f - q;
      else if (q < 0.f) q = 1.f - p;
      const float sum = p + q;
      if (sum <= 0.f) return false;
      const float fade = std::min(1.f, sum);   // shares below 100% leave it see-through
      p /= sum;
      q /= sum;
      const float alpha = (a.A * p + b.A * q) / 255.f;
      auto mix = [&](int x, int y) {   // premultiplied
        return alpha <= 0.f ? 0L : std::lround((x * a.A * p + y * b.A * q) / 255.f / alpha);
      };
      char out[64];
      std::snprintf(out, sizeof out, "rgba(%ld, %ld, %ld, %.4f)", mix(a.R, b.R), mix(a.G, b.G), mix(a.B, b.B), alpha * fade);
      v.replace(at, end - at + 1, out);
    }
  }

  // ── Math on one unit ───────────────────────────────────────────────────────
  static bool hasMath(const std::string& v)
  {
    for (const char* f : { "calc", "min", "max", "clamp" }) if (findCall(v, f) != std::string::npos) return true;
    return false;
  }
  struct Num { bool ok = false; double v = 0; std::string unit; };
  struct Math
  {
    const std::string& s;
    size_t i = 0;
    void space() { while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i; }
    bool eat(char c) { space(); if (i < s.size() && s[i] == c) { ++i; return true; } return false; }
    Num sum()
    {
      Num a = product();
      while (a.ok)
      {
        space();
        if (i >= s.size() || (s[i] != '+' && s[i] != '-')) break;
        const double sign = s[i++] == '+' ? 1 : -1;
        const Num b = product();
        if (!b.ok || a.unit != b.unit) return {};
        a.v += sign * b.v;
      }
      return a;
    }
    Num product()
    {
      Num a = value();
      while (a.ok)
      {
        space();
        if (i >= s.size() || (s[i] != '*' && s[i] != '/')) break;
        const bool times = s[i++] == '*';
        const Num b = value();
        if (!b.ok) return {};
        if (times)
        {
          if (!a.unit.empty() && !b.unit.empty()) return {};
          a.v *= b.v;
          if (a.unit.empty()) a.unit = b.unit;
        }
        else
        {
          if (!b.unit.empty() || b.v == 0) return {};
          a.v /= b.v;
        }
      }
      return a;
    }
    Num value()
    {
      space();
      if (i >= s.size()) return {};
      if (s[i] == '(') { ++i; const Num a = sum(); return eat(')') ? a : Num{}; }
      if (s[i] == '-' && i + 1 < s.size() && s[i + 1] == '(') { ++i; Num a = value(); a.v = -a.v; return a; }
      if (std::isalpha(static_cast<unsigned char>(s[i])))
      {
        const size_t from = i;
        while (i < s.size() && nameChar(s[i])) ++i;
        const std::string f = s.substr(from, i - from);
        if (!eat('(')) return {};
        std::vector<Num> args;
        do
        {
          args.push_back(sum());
          if (!args.back().ok || args.back().unit != args[0].unit) return {};
        } while (eat(','));
        if (!eat(')')) return {};
        Num r = args[0];
        if (f == "calc") return args.size() == 1 ? r : Num{};
        if (f == "clamp")
        {
          if (args.size() != 3) return {};
          r.v = std::max(args[0].v, std::min(args[1].v, args[2].v));
          return r;
        }
        if (f != "min" && f != "max") return {};
        for (const auto& a : args) r.v = f == "min" ? std::min(r.v, a.v) : std::max(r.v, a.v);
        return r;
      }
      const char* b = s.c_str() + i;
      char* e = nullptr;
      Num n;
      n.v = std::strtod(b, &e);
      if (e == b) return {};
      i = static_cast<size_t>(e - s.c_str());
      const size_t from = i;
      while (i < s.size() && std::isalpha(static_cast<unsigned char>(s[i]))) ++i;
      n.unit = s.substr(from, i - from);
      if (i < s.size() && s[i] == '%') return {};   // needs the parent's size
      n.ok = true;
      return n;
    }
  };
  static void reduceMath(std::string& v)
  {
    for (size_t at = 0; at < v.size();)
    {
      size_t next = std::string::npos, open = 0;
      for (const char* f : { "calc", "min", "max", "clamp" })
        if (const size_t i = findCall(v, f, at); i < next) { next = i; open = i + std::string(f).size(); }
      if (next == std::string::npos) return;
      const size_t end = closing(v, open);
      if (end == std::string::npos) return;
      const std::string call = v.substr(next, end - next + 1);
      Math m{ call };
      const Num n = m.value();
      if (!n.ok) { at = open + 1; continue; }
      char out[48];
      std::snprintf(out, sizeof out, "%.6g", n.v);
      const std::string text = out + n.unit;
      v.replace(next, end - next + 1, text);
      at = next + text.size();
    }
  }
};

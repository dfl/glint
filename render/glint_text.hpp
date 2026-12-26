#pragma once
// Text as a style shows it: letter-spacing, text-transform, text-shadow.

#include "glint_gradient.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkTextBlob.h"

namespace glint_text_style {

inline float spacing(const glint_style& s) { return s.letterSpacing.empty() ? 0.f : std::strtof(s.letterSpacing.c_str(), nullptr); }

/** Upper or lower case for ASCII and Latin-1; lengths in bytes stay. */
inline std::string transformed(const std::string& text, const std::string& how)
{
  std::string out = text;
  const bool upper = how == "uppercase", lowerCase = how == "lowercase", words = how == "capitalize";
  bool start = true;
  for (size_t i = 0; i < out.size(); ++i)
  {
    const auto c = static_cast<unsigned char>(out[i]);
    if (c < 0x80)
    {
      if (upper || (words && start)) out[i] = static_cast<char>(std::toupper(c));
      else if (lowerCase) out[i] = static_cast<char>(std::tolower(c));
      start = std::isspace(c) != 0;
    }
    else if (c == 0xC3 && i + 1 < out.size())
    {
      const auto d = static_cast<unsigned char>(out[++i]);
      if ((upper || (words && start)) && d >= 0xA0 && d <= 0xBE && d != 0xB7) out[i] = static_cast<char>(d - 0x20);
      if (lowerCase && d >= 0x80 && d <= 0x9E && d != 0x97) out[i] = static_cast<char>(d + 0x20);
      start = false;
    }
    else start = false;
  }
  return out;
}

inline bool transforms(const glint_style& s) { return !s.textTransform.empty() && s.textTransform != "none"; }
inline std::string shown(const std::string& text, const glint_style& s) { return transforms(s) ? transformed(text, s.textTransform) : text; }

inline float width(const SkFont& f, const glint_style& s, const char* text, size_t n, SkRect* bounds = nullptr)
{
  float w = f.measureText(text, n, SkTextEncoding::kUTF8, bounds);
  if (const float sp = spacing(s); sp != 0.f)
    for (size_t i = 0; i < n; ++i) if ((static_cast<unsigned char>(text[i]) & 0xC0u) != 0x80u) w += sp;
  return w;
}

struct shadow { float x = 0.f, y = 0.f, blur = 0.f; std::string color; };

inline const std::vector<shadow>& shadows(const std::string& css)
{
  thread_local std::unordered_map<std::string, std::vector<shadow>> made;
  const auto it = made.find(css);
  if (it != made.end()) return it->second;
  if (made.size() >= 256) made.clear();
  std::vector<shadow> out;
  if (css != "none")
    for (const auto& part : glint_gradient::split(css, true))
    {
      shadow s;
      int n = 0;
      glint_gradient::amount a;
      for (const auto& w : glint_gradient::split(part, false))
        if (glint_gradient::amount_reader::read(w, a)) { (n == 0 ? s.x : n == 1 ? s.y : s.blur) = a.abs; ++n; }
        else s.color = w;
      if (n >= 2) out.push_back(s);
    }
  return made.emplace(css, std::move(out)).first->second;
}

inline void draw(SkCanvas* canvas, const std::string& text, float x, float y, const SkFont& f, const SkPaint& paint, const glint_style& s)
{
  sk_sp<SkTextBlob> blob;
  if (const float sp = spacing(s); sp != 0.f)
  {
    const int n = f.countText(text.data(), text.size(), SkTextEncoding::kUTF8);
    if (n <= 0) return;
    std::vector<SkGlyphID> glyphs(static_cast<size_t>(n));
    std::vector<SkScalar> at(static_cast<size_t>(n));
    f.textToGlyphs(text.data(), text.size(), SkTextEncoding::kUTF8, glyphs.data(), n);
    f.getWidths(glyphs.data(), n, at.data());
    float pen = 0.f;
    for (float& a : at) { const float w = a; a = pen; pen += w + sp; }
    blob = SkTextBlob::MakeFromPosTextH(glyphs.data(), glyphs.size() * sizeof(SkGlyphID), at.data(), 0.f, f, SkTextEncoding::kGlyphID);
  }
  else blob = SkTextBlob::MakeFromString(text.c_str(), f);
  if (!blob) return;
  if (!s.textShadow.empty())
  {
    const auto& all = shadows(s.textShadow);
    for (auto i = all.rbegin(); i != all.rend(); ++i)
    {
      SkPaint p = paint;
      if (!i->color.empty())
      {
        const glint_color c = sk_color(i->color.c_str()).value;
        p.setColor(SkColorSetARGB(c.A, c.R, c.G, c.B));
        p.setAlphaf(p.getAlphaf() * s.opacity);
      }
      if (i->blur > 0.f) p.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, i->blur * 0.5f));
      canvas->drawTextBlob(blob, x + i->x, y + i->y, p);
    }
  }
  canvas->drawTextBlob(blob, x, y, paint);
}

} // namespace glint_text_style

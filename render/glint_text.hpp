#pragma once
// Text as a style shows it: letter-spacing, text-transform, text-shadow.

#include "glint_gradient.hpp"
#include "../utils/glint_debug.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkBlurTypes.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkTextBlob.h"

#include <unordered_map>
#include <vector>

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

// ── Fallback fonts ─────────────────────────────────────────────────────────
// A character the style's font has no glyph for (an emoji, an arrow, a
// symbol) is drawn with a system font that has one, as browsers do.

/** Next code point of UTF-8 text, from i; a bad byte is U+FFFD. */
inline SkUnichar nextChar(const char* t, size_t n, size_t& i)
{
  const auto b = [&](size_t k) { return static_cast<unsigned char>(t[k]); };
  const unsigned c = b(i);
  const int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
  if (len == 0 || i + len > n) { ++i; return 0xFFFD; }
  SkUnichar u = len == 1 ? c : c & (0x7F >> len);
  for (int k = 1; k < len; ++k)
  {
    if ((b(i + k) & 0xC0u) != 0x80u) { ++i; return 0xFFFD; }
    u = (u << 6) | (b(i + k) & 0x3F);
  }
  i += len;
  return u;
}

/** Joins the character before it into one picture (emoji variation, joiner, skin tone, combining mark). */
inline bool joinsPrevious(SkUnichar c)
{
  return c == 0x200D || (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0x1F3FB && c <= 0x1F3FF)
      || (c >= 0x0300 && c <= 0x036F) || (c >= 0xE0020 && c <= 0xE007F) || c == 0x20E3;
}

/** A system typeface with a glyph for c in the style of `like`, or none. */
inline sk_sp<SkTypeface> fallbackFor(SkUnichar c, const SkTypeface* like)
{
  const SkFontStyle style = like ? like->fontStyle() : SkFontStyle();
  const uint64_t key = (uint64_t(uint32_t(c)) << 32) | (uint32_t(style.weight()) << 8) | uint32_t(style.slant());
  thread_local std::unordered_map<uint64_t, sk_sp<SkTypeface>> found;
  if (const auto it = found.find(key); it != found.end()) return it->second;
  if (found.size() >= 4096) found.clear();
  sk_sp<SkTypeface> tf;
  if (const auto mgr = glint_font_registry::systemFontMgr())
    tf = mgr->matchFamilyStyleCharacter(nullptr, style, nullptr, 0, c);
  if (tf && tf->unicharToGlyph(c) == 0) tf = nullptr;
  return found.emplace(key, std::move(tf)).first->second;
}

/** A piece of text, in bytes [from, to), and the font it is drawn with. */
struct run { size_t from, to; SkFont font; };

/** The runs of text: one, or more where a fallback font fills in. False if one is enough. */
inline bool runs(const SkFont& f, const char* text, size_t n, std::vector<run>& out)
{
  out.clear();
  bool ascii = true;
  for (size_t i = 0; i < n && ascii; ++i) ascii = static_cast<unsigned char>(text[i]) < 0x80;
  if (ascii) return false;
  const SkTypeface* own = f.getTypeface();
  const SkTypeface* current = nullptr;   // null: the style's font
  for (size_t i = 0; i < n;)
  {
    const size_t at = i;
    const SkUnichar c = nextChar(text, n, i);
    const SkTypeface* use = current;
    if (!joinsPrevious(c) || out.empty())
    {
      use = nullptr;
      if (c >= 0x20 && f.unicharToGlyph(c) == 0)
        if (const auto tf = fallbackFor(c, own)) use = tf.get();
    }
    if (out.empty() || use != current)
    {
      SkFont font = f;
      if (use) font.setTypeface(sk_ref_sp(const_cast<SkTypeface*>(use)));
      out.push_back({ at, i, font });
      current = use;
    }
    else out.back().to = i;
  }
  return out.size() > 1 || current != nullptr;
}

/** The font's metrics, or with fallback fonts in the text, the line they make
 *  together (each font's ascent and descent with half its leading). */
inline void lineMetrics(const SkFont& f, const char* text, size_t n, SkFontMetrics& m)
{
  f.getMetrics(&m);
  thread_local std::vector<run> parts;
  if (!runs(f, text, n, parts)) return;
  float top = -m.fAscent + std::max(0.f, m.fLeading) * 0.5f, bottom = m.fDescent + std::max(0.f, m.fLeading) * 0.5f;
  for (const auto& r : parts)
  {
    if (r.font.getTypeface() == f.getTypeface()) continue;
    SkFontMetrics o;
    r.font.getMetrics(&o);
    top = std::max(top, -o.fAscent + std::max(0.f, o.fLeading) * 0.5f);
    bottom = std::max(bottom, o.fDescent + std::max(0.f, o.fLeading) * 0.5f);
  }
  m.fAscent = -top;
  m.fDescent = bottom;
  m.fLeading = 0.f;
}

inline float width(const SkFont& f, const glint_style& s, const char* text, size_t n, SkRect* bounds = nullptr)
{
  thread_local std::vector<run> parts;
  float w = 0.f;
  if (!runs(f, text, n, parts)) w = f.measureText(text, n, SkTextEncoding::kUTF8, bounds);
  else
  {
    SkRect all = SkRect::MakeEmpty();
    for (const auto& r : parts)
    {
      SkRect b;
      const float adv = r.font.measureText(text + r.from, r.to - r.from, SkTextEncoding::kUTF8, &b);
      all.join(b.makeOffset(w, 0.f));
      w += adv;
    }
    if (bounds) *bounds = all;
  }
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
  thread_local std::vector<run> parts;
  if (runs(f, text.data(), text.size(), parts))
  {
    // One blob of several runs, each in its own font; letter-spacing after each character
    const float sp = spacing(s);
    SkTextBlobBuilder builder;
    float pen = 0.f;
    for (const auto& r : parts)
    {
      const char* t = text.data() + r.from;
      const size_t len = r.to - r.from;
      const int count = r.font.countText(t, len, SkTextEncoding::kUTF8);
      if (count <= 0) continue;
      const auto& made = builder.allocRunPosH(r.font, count, 0.f);
      r.font.textToGlyphs(t, len, SkTextEncoding::kUTF8, made.glyphs, count);
      std::vector<SkScalar> widths(static_cast<size_t>(count));
      r.font.getWidths(made.glyphs, count, widths.data());
      for (int k = 0; k < count; ++k) { made.pos[k] = pen; pen += widths[static_cast<size_t>(k)] + sp; }
    }
    blob = builder.make();
  }
  else if (const float sp = spacing(s); sp != 0.f)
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

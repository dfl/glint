#pragma once
// Inline <svg>: its shapes stay in the tree as elements that scripts can change
// and that get mouse events; the drawing is Skia's SVG module's.
// Of CSS, shapes take display, fill and stroke. Not covered: hit tests on
// shapes other than <rect> (they go to the <svg>).

#include "../glint_element.hpp"
#include "../render/glint_svg_cache.hpp"

#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

/** Anything inside an <svg>. Its <svg> lays it out and draws it. */
class glint_svg_shape : public glint_element
{
public:
  explicit glint_svg_shape(const std::string& tag) { typeNameOverride = tag; }
  void Layout(glint_canvas*) override {}
  void Draw(glint_canvas&) override {}
  void DrawToCanvas(SkCanvas*) override {}
};

class glint_inline_svg : public glint_element
{
public:
  const char* typeName() const override { return "svg"; }
  const char* tagName() const override { return "svg"; }

  bool sizesItself() const override { return true; }
  float preferredW() const override { return size("width", 2, 300.f); }
  float preferredH(float = 0.f) const override { return size("height", 3, 150.f); }

  void Layout(glint_canvas*) override
  {
    const auto r = getContent();
    float box[4] = { 0.f, 0.f, r.W(), r.H() };
    viewBox(box);
    float sx = box[2] > 0.f ? r.W() / box[2] : 1.f, sy = box[3] > 0.f ? r.H() / box[3] : 1.f;
    float x = r.L, y = r.T;
    bool found = false;
    if (getAttribute("preserveAspectRatio", found) != "none")
    {
      const float s = std::min(sx, sy);
      x += (r.W() - s * box[2]) * 0.5f;
      y += (r.H() - s * box[3]) * 0.5f;
      sx = sy = s;
    }
    place(*this, x - box[0] * sx, y - box[1] * sy, sx, sy);
  }

protected:
  void DrawContentToCanvas(SkCanvas* canvas) override
  {
    const auto r = getContent();
    if (!canvas || r.W() <= 0.f || r.H() <= 0.f) return;
    char head[160];
    std::snprintf(head, sizeof head, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%g\" height=\"%g\"", r.W(), r.H());
    std::string now = head;
    write(*this, now);
    if (now != mMarkup)
    {
      mMarkup = std::move(now);
      mPicture = nullptr;
      if (auto dom = glint_make_svg_dom_from_data(SkData::MakeWithCopy(mMarkup.data(), mMarkup.size())))
      {
        SkPictureRecorder recorder;
        dom->setContainerSize(SkSize::Make(r.W(), r.H()));
        dom->render(recorder.beginRecording(SkRect::MakeWH(r.W(), r.H())));
        mPicture = recorder.finishRecordingAsPicture();
      }
    }
    if (!mPicture) return;
    canvas->save();
    canvas->clipRect(skRect(r));
    canvas->translate(r.L, r.T);
    canvas->drawPicture(mPicture);
    canvas->restore();
  }

private:
  bool viewBox(float (&b)[4]) const
  {
    bool found = false;
    std::string v = getAttribute("viewBox", found);
    for (auto& c : v) if (c == ',') c = ' ';
    float n[4];
    if (std::sscanf(v.c_str(), "%f %f %f %f", n, n + 1, n + 2, n + 3) != 4) return false;
    std::copy(n, n + 4, b);
    return true;
  }
  float size(const char* attribute, int side, float otherwise) const
  {
    bool found = false;
    const auto v = getAttribute(attribute, found);
    if (found && !v.empty() && v.back() != '%') return std::strtof(v.c_str(), nullptr);
    float b[4];
    return viewBox(b) ? b[side] : otherwise;
  }

  static void place(glint_element& e, float x, float y, float sx, float sy)
  {
    for (auto& c : e.mChildren)
    {
      c->syncBeforeLayout();
      c->computedStyle = c->mergedStyleForLayout();
      glint_rect r;
      if (!std::strcmp(c->tagName(), "rect"))
      {
        const auto num = [&](const char* k) { bool f = false; return std::strtof(c->getAttribute(k, f).c_str(), nullptr); };
        const float l = x + num("x") * sx, t = y + num("y") * sy;
        r = glint_rect(l, t, l + num("width") * sx, t + num("height") * sy);
      }
      c->mRect = c->mPaintRECT = r;
      place(*c, x, y, sx, sy);
    }
  }

  static void escape(const std::string& s, std::string& out)
  {
    for (char c : s)
      if (c == '&') out += "&amp;"; else if (c == '<') out += "&lt;"; else if (c == '"') out += "&quot;"; else out += c;
  }
  void attribute(const std::string& name, const std::string& value, std::string& out) const
  {
    out += " " + name + "=\"";
    if (value == "currentColor" || value == "currentcolor")
    {
      const glint_color c = computedStyle.color.value;
      char hex[8];
      std::snprintf(hex, sizeof hex, "#%02x%02x%02x", c.R, c.G, c.B);
      out += hex;
    }
    else escape(value, out);
    out += '"';
  }
  /** The rest of e's start tag, its content and its end tag. */
  void write(const glint_element& e, std::string& out) const
  {
    const std::string& css = e.computedStyle.svgPaint;   // "fill:none;stroke:red;", over the attributes
    for (size_t i = 0; i < css.size();)
    {
      const size_t colon = css.find(':', i), end = css.find(';', colon);
      attribute(css.substr(i, colon - i), css.substr(colon + 1, end - colon - 1), out);
      i = end + 1;
    }
    for (const auto& a : e.attributes())
    {
      if (css.compare(0, a.first.size() + 1, a.first + ":") == 0 || css.find(";" + a.first + ":") != std::string::npos) continue;
      if (a.first.compare(0, 5, "data-") == 0 || a.first.compare(0, 5, "aria-") == 0 || a.first.compare(0, 5, "xmlns") == 0) continue;
      if (&e == this && (a.first == "width" || a.first == "height" || a.first == "style")) continue;
      attribute(a.first, a.second, out);
    }
    if (!e.id.empty()) { out += " id=\""; escape(e.id, out); out += '"'; }
    out += '>';
    escape(e.innerText, out);
    for (const auto& c : e.mChildren)
    {
      if (c->mPseudo || c->computedStyle.display == "none" || !std::strcmp(c->tagName(), "title")) continue;
      if (!dynamic_cast<const glint_svg_shape*>(c.get())) continue;
      out += std::string("<") + c->tagName();
      write(*c, out);
    }
    out += std::string("</") + e.tagName() + ">";
  }

  std::string mMarkup;
  sk_sp<SkPicture> mPicture;
};

// glint_partial_test - a partly repainted buffer must equal a full repaint, but
// for a stray pixel rounded the other way.
#include "glint/glint_standalone.hpp"
#include "glint/glint_html_parser/glint_html.hpp"
#include "glint/render/glint_partial_paint.hpp"
#include "glint/shaders/glint_shader_registry.hpp"

#include "include/core/SkBitmap.h"
#include "include/core/SkImage.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

static int gFailures = 0;
static void check(const char* what, bool ok)
{
  std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  gFailures += !ok;
}

static const char* kPage = R"(<style>
body { margin: 0; background: #17191d; color: #e8e6df; font-family: Helvetica; font-size: 13px; }
#app { display: flex; flex-direction: column; gap: 10px; padding: 20px; }
.row { display: flex; flex-direction: row; gap: 6px; }
.c { width: 32px; height: 32px; border-radius: 4px; background-color: #33373f; }
.on { background-color: #e8a13a; }
.now { box-shadow: 0 0 6px 1px #7cc4ff; }
.faded { opacity: 0.4; }
.soft { filter: blur(3px); }
.glass { backdrop-filter: blur(4px); position: absolute; left: 90px; top: 30px; width: 120px; height: 90px; background: rgba(255,255,255,0.1); }
.turned { transform: rotate(20deg); }
.grad { background: linear-gradient(90deg, #ff0000, #0000ff); }
.inset { box-shadow: inset 0 0 5px 2px #000000; }
.clip { overflow: hidden; width: 200px; height: 30px; border-radius: 10px; background: #224422; }
.wide { width: 300px; }
.knob { width: 60px; height: 60px; border-radius: 30px; background: #8899aa; border: 3px solid #ffffff; }
.dot { position: absolute; width: 14px; height: 9px; background: #ff3355; }
</style><div id="app"><div class="row">%CELLS%</div><div class="row soft">%CELLS%</div>
<div class="row">%CELLS%</div><div class="clip"><div class="row">%CELLS%</div></div>
<div class="row"><span class="t">Alpha</span><span class="t">Beta gamma</span><div class="knob"></div><div class="knob turned"></div>
<svg width="120" height="50" viewBox="0 0 120 50"><path d="M0 25 L10 5 L20 44 L30 12 L45 40 L60 3 L80 47 L100 20 L120 30" stroke="#5fd38a" stroke-width="2" fill="none"/><circle cx="60" cy="25" r="18" fill="#445566"/></svg></div>
<div class="dot"></div>GLASS</div>)";

static std::string page(bool glass)
{
  std::string s = kPage, cells;
  for (int i = 0; i < 8; ++i) cells += "<div class=\"c\"></div>";
  for (size_t p; (p = s.find("%CELLS%")) != s.npos;) s.replace(p, 7, cells);
  s.replace(s.find("GLASS"), 5, glass ? "<div class=\"glass\"></div>" : "");
  return s;
}

struct Fixture
{
  static constexpr int W = 400, H = 300;
  glint_document doc{ glint_rect(0, 0, W, H), nullptr, [] {} };
  glint_partial_painter painter;
  SkBitmap buffers[glint_partial_painter::kBuffers];
  float scale = 2.f;

  explicit Fixture(bool glass, bool asPage = false, const std::string& html = {})
  {
    if (asPage) glint_html_use_as_page(doc);
    glint_html_load_string(doc, html.empty() ? page(glass) : html);
    doc.devicePixelRatio = scale;
    for (auto& b : buffers) { alloc(b); b.eraseColor(SK_ColorMAGENTA); }
  }
  void alloc(SkBitmap& b) { b.allocPixels(SkImageInfo::Make(W * scale, H * scale, kBGRA_8888_SkColorType, kPremul_SkAlphaType)); }
  bool record() { return painter.record(W * scale, H * scale, scale, SK_ColorBLACK, [&](SkCanvas& c) { doc.DrawToCanvas(c); }); }
  void paint(int i) { SkCanvas c(buffers[i]); painter.paint(i, c); }
  struct Difference { int pixels = 0, most = 0; };   // most: largest difference of a channel
  static Difference compare(const SkBitmap& a, const SkBitmap& b)
  {
    Difference d;
    for (int y = 0; y < a.height(); ++y)
      for (int x = 0; x < a.width(); ++x)
      {
        const uint32_t p = *a.getAddr32(x, y), q = *b.getAddr32(x, y);
        if (p == q) continue;
        ++d.pixels;
        for (int s = 0; s < 32; s += 8) d.most = std::max(d.most, std::abs(int(p >> s & 255) - int(q >> s & 255)));
      }
    return d;
  }
  Difference fromDirect(int i)   // against a frame drawn straight to a bitmap
  {
    SkBitmap full;
    alloc(full);
    SkCanvas c(full);
    c.clear(SK_ColorBLACK);
    c.scale(scale, scale);
    const bool cache = glint_element::sPaintCache;
    glint_element::sPaintCache = false;   // every element drawn again
    doc.DrawToCanvas(c);
    glint_element::sPaintCache = cache;
    return compare(full, buffers[i]);
  }
  Difference fromWhole(int i)    // against the same recording painted whole
  {
    glint_partial_painter fresh;
    const bool cache = glint_element::sPaintCache;
    glint_element::sPaintCache = false;
    fresh.record(W * scale, H * scale, scale, SK_ColorBLACK, [&](SkCanvas& c) { doc.DrawToCanvas(c); });
    glint_element::sPaintCache = cache;
    SkBitmap full;
    alloc(full);
    SkCanvas c(full);
    fresh.paint(0, c);
    return compare(full, buffers[i]);
  }
  double damaged() const
  {
    double a = 0;
    for (SkRegion::Iterator i(painter.damage()); !i.done(); i.next()) a += double(i.rect().width()) * i.rect().height();
    return a / (W * scale * H * scale);
  }
};

// A procedural shader as grey as its param "level": what a page sets, the frame shows
struct level_fill : glint_shader_base
{
  level_fill() { isBackdrop = false; }
  const char* sksl() const override { return "uniform float level; half4 main(float2 p) { return half4(half3(level), 1); }"; }
  void setUniforms(SkRuntimeShaderBuilder& b, float, float, float) override { b.uniform("level") = getFloat("level"); }
};
static bool gLevelFill = glint_shader_registry::add("level_fill", [] { return std::make_unique<level_fill>(); });

static void toggle(glint_element* e, const std::string& cls)
{
  e->classList.toggle(cls);
}

int main()
{
  for (bool glass : { false, true })
  {
    Fixture f(glass);
    f.record();
    f.paint(0);
    check("first frame equals a direct one", f.fromDirect(0).pixels == 0);
    check("the same frame again needs no paint", !f.record());

    auto cells = f.doc.querySelectorAll(".c");
    auto dot = f.doc.querySelectorAll(".dot")[0];   // slides over everything
    auto words = f.doc.querySelectorAll(".t");
    std::mt19937 rng(7);
    const char* classes[] = { "on", "now", "faded", "turned", "grad", "inset", "wide" };
    int wrong = 0;
    Fixture::Difference whole, direct;
    double area = 0;
    int frames = 0;
    for (int frame = 0; frame < 300; ++frame)
    {
      for (int k = rng() % 3; k >= 0; --k)
        toggle(cells[rng() % cells.size()], classes[rng() % 7]);
      if (rng() % 2 == 0)
      {
        dot->style.left = std::to_string(rng() % 380) + "px";
        dot->style.top = std::to_string(rng() % 290) + "px";
      }
      if (rng() % 4 == 0) words[rng() % words.size()]->style.fontSize = std::to_string(10 + rng() % 8) + "px";
      if (!f.record() || rng() % 5 == 0) continue;   // some frames find no free buffer
      const int i = rng() % glint_partial_painter::kBuffers;
      f.paint(i);
      area += f.damaged();
      ++frames;
      const auto w = f.fromWhole(i), d = f.fromDirect(i);
      wrong += w.pixels > 0;
      whole = { std::max(whole.pixels, w.pixels), std::max(whole.most, w.most) };
      direct = { std::max(direct.pixels, d.pixels), std::max(direct.most, d.most) };
    }
    std::printf("      %s: mean damage %.1f%%; whole repaint: %d frames differ, up to %d pixels by %d; direct: up to %d pixels by %d\n",
                glass ? "glass" : "plain", 100 * area / frames, wrong, whole.pixels, whole.most, direct.pixels, direct.most);
    check("300 random changes", whole.pixels <= 2 && whole.most <= 1);   // rounding
    check("the recording looks like a direct frame", direct.most <= 2);
  }
  Fixture f(false);
  f.record();
  f.paint(0);
  toggle(f.doc.querySelectorAll(".c")[2], "now");
  check("a glow needs a paint", f.record());
  std::printf("      damage %.2f%%\n", 100 * f.damaged());
  check("and damages little", f.damaged() < 0.03);
  // A wide picture is compared by columns.
  for (const float size : { 1.f, 0.7f, 1.6f })
  {
    const int W = 800, H = 200;
    std::mt19937 rng(3);
    SkBitmap picture, buffer, full;
    picture.allocPixels(SkImageInfo::Make(600, 100, kBGRA_8888_SkColorType, kPremul_SkAlphaType));
    for (auto* b : { &buffer, &full }) b->allocPixels(SkImageInfo::Make(W, H, kBGRA_8888_SkColorType, kPremul_SkAlphaType));
    picture.eraseColor(SK_ColorTRANSPARENT);
    glint_partial_painter painter;
    int wrong = 0;
    double most = 0;
    for (int frame = 0; frame < 40; ++frame)
    {
      const int x = static_cast<int>(rng() % 590);
      SkCanvas(picture).drawRect(SkRect::MakeXYWH(x, 0, 1 + rng() % 9, 100), SkPaint(SkColor4f::FromColor(rng() | 0xff000000)));
      picture.notifyPixelsChanged();
      const auto image = SkImages::RasterFromBitmap(picture);
      const auto draw = [&](SkCanvas& c) {
        c.clear(SK_ColorDKGRAY);
        c.drawImageRect(image, SkRect::MakeXYWH(5, 7, 600 * size * 0.8f, 100 * size),
                        SkSamplingOptions(size == 1.f ? SkFilterMode::kNearest : SkFilterMode::kLinear));
      };
      painter.record(W, H, 1.f, SK_ColorBLACK, draw);
      SkCanvas part(buffer);
      painter.paint(0, part);
      glint_partial_painter fresh;
      fresh.record(W, H, 1.f, SK_ColorBLACK, draw);
      SkCanvas whole(full);
      fresh.paint(0, whole);
      wrong += Fixture::compare(full, buffer).most > 1;
      double area = 0;
      for (SkRegion::Iterator i(painter.damage()); !i.done(); i.next()) area += double(i.rect().width()) * i.rect().height();
      if (frame) most = std::max(most, area / (600 * size * 0.8 * 100 * size));
    }
    std::printf("      picture at %.1f: %d wrong, at most %.0f%% repainted\n", size, wrong, most * 100);
    check("a picture changed in one place repaints there", wrong == 0 && most < 0.2);
  }

  {
    // In a page, a frame draws only the elements that changed; the rest is
    // replayed from the last frame.
    Fixture p(false, true);
    const auto drawn = [&] {
      const auto before = glint_perf().elementsDrawn;
      p.record();
      p.paint(0);
      return static_cast<int>(glint_perf().elementsDrawn - before);
    };
    const int all = drawn();
    drawn();
    const int idle = drawn();
    toggle(p.doc.querySelectorAll(".c")[2], "on");
    const int one = drawn();
    std::printf("      page: %d elements, then %d idle, %d after one change\n", all, idle, one);
    check("an idle page frame draws next to nothing", idle * 10 < all);
    const auto oneDiff = p.fromWhole(0);
    std::printf("      after one change: %d pixels differ by %d\n", oneDiff.pixels, oneDiff.most);
    check("one change draws a few elements", one * 4 < all && oneDiff.pixels == 0);
    auto cells = p.doc.querySelectorAll(".c");
    auto dot = p.doc.querySelectorAll(".dot")[0];
    auto words = p.doc.querySelectorAll(".t");
    std::mt19937 rng(11);
    const char* classes[] = { "on", "now", "faded", "turned", "grad", "inset", "wide" };
    int worst = 0;
    for (int frame = 0; frame < 200; ++frame)
    {
      for (int k = rng() % 3; k >= 0; --k)
        toggle(cells[rng() % cells.size()], classes[rng() % 7]);
      if (rng() % 2 == 0)
      {
        dot->style.left = std::to_string(rng() % 380) + "px";
        dot->style.top = std::to_string(rng() % 290) + "px";
        dot->setDirty();
      }
      if (rng() % 4 == 0)
      {
        auto* w = words[rng() % words.size()];
        w->style.fontSize = std::to_string(10 + rng() % 8) + "px";
        w->setDirty();
      }
      p.record();
      p.paint(0);
      const auto d = p.fromWhole(0);
      if (d.most > 1 && worst <= 1) std::printf("      frame %d: %d pixels by %d\n", frame, d.pixels, d.most);
      worst = std::max(worst, d.most);
    }
    check("200 random changes in a page look as if drawn whole, without the cache", worst <= 1);
  }
  {
    // Scrolling by whole device pixels replays what scrolled.
    std::string rows;
    for (int i = 0; i < 60; ++i)
      rows += "<div class=\"row\"><span class=\"t\">Row " + std::to_string(i) + "</span><div class=\"c on\"></div><div class=\"c now\"></div></div>";
    Fixture p(false, true, std::string(kPage).substr(0, std::string(kPage).find("</style>") + 8)
                             + "<div id=\"s\" style=\"overflow:auto; height:260px\"><div style=\"margin:30px; height:500px; border-radius:30px;"
                             " background:#456; box-shadow:0 18px 40px rgba(0,0,0,.3)\"></div>" + rows + "</div>");
    const auto drawn = [&] {
      const auto before = glint_perf().elementsDrawn;
      p.record();
      p.paint(0);
      return static_cast<int>(glint_perf().elementsDrawn - before);
    };
    const int all = drawn();
    drawn();
    int most = 0, worst = 0;
    float scrolled = 0;
    double area = 0;
    for (int frame = 0; frame < 30; ++frame)
    {
      p.doc.OnMouseWheel(100, 100, 0, frame < 20 ? 1.5f : -2.f, {}, true);
      most = std::max(most, drawn());
      area = std::max(area, p.damaged());
      if (frame == 19) scrolled = p.doc.querySelectorAll("#s")[0]->mScrollTop;
      worst = std::max(worst, p.fromWhole(0).most);
    }
    std::printf("      scroller: %d elements, at most %d drawn a scroll frame, scrolled %g px\n", all, most, scrolled);
    check("a scroll draws few elements and looks drawn whole", scrolled > 10 && most * 10 < all && worst == 0);
    std::printf("      a scroll frame repaints at most %.1f%%\n", 100 * area);
    check("and moves what scrolled, repainting little", area < 0.15);
  }
  {
    // Controls replay too while nothing about them changes.
    std::string controls;
    for (int i = 0; i < 12; ++i)
      controls += "<div class=\"row\"><input type=\"range\" min=\"0\" max=\"100\" value=\"" + std::to_string(i * 8) +
                  "\"><select><option>One</option><option>Two</option></select><input type=\"checkbox\"><button>Go</button></div>";
    Fixture p(false, true, std::string(kPage).substr(0, std::string(kPage).find("</style>") + 8) + "<div id=\"app\">" + controls + "</div>");
    const auto drawn = [&] {
      const auto before = glint_perf().elementsDrawn;
      p.record();
      p.paint(0);
      return static_cast<int>(glint_perf().elementsDrawn - before);
    };
    const int all = drawn();
    drawn();
    const int idle = drawn();
    const auto checks = glint_perf().styleChecks;
    drawn();
    const int checked = static_cast<int>(glint_perf().styleChecks - checks);
    std::printf("      controls: %d elements, %d drawn idle, %d styles checked\n", all, idle, checked);
    check("idle controls replay and aren't restyled", idle * 10 < all && checked < 10);
    // What changes controls: each frame must look drawn whole, and no
    // style skipped may differ from a merge.
    glint_element::sVerifyIncrementalStyle = true;
    const auto failures = glint_perf().styleVerifyFailures;
    auto inputs = p.doc.querySelectorAll("input");
    auto selects = p.doc.querySelectorAll("select");
    int worst = 0;
    const auto frame = [&] { drawn(); worst = std::max(worst, p.fromWhole(0).pixels); };
    const auto click = [&](glint_element* e, float fx) {
      const float x = e->mRect.L + e->mRect.W() * fx, y = e->mRect.MH();
      p.doc.OnMouseOver(x, y, {});
      frame();
      p.doc.OnMouseDown(x, y, {});
      frame();
      p.doc.OnMouseUp(x, y, {});
      frame();
    };
    click(inputs[0], 0.8f);                 // a range
    click(inputs[1], 0.5f);                 // a checkbox
    click(inputs[3], 0.2f);
    p.doc.OnMouseOver(1, 1, {});
    frame();
    if (auto* s = dynamic_cast<glint_select*>(selects[2])) { s->selectedIndex = 1; s->setDirty(false); }
    frame();
    if (auto* i = dynamic_cast<glint_input*>(inputs[4])) { i->setValue("90"); i->setDirty(false); }
    frame();
    if (auto* i = dynamic_cast<glint_input*>(inputs[5])) i->setChecked(true);
    frame();
    p.doc.SetFocus(inputs[6]);
    frame();
    p.doc.SetFocus(nullptr);
    frame();
    std::printf("      controls changed: worst %d pixels, %d styles off\n", worst,
                static_cast<int>(glint_perf().styleVerifyFailures - failures));
    check("changed controls look drawn whole", worst == 0 && glint_perf().styleVerifyFailures == failures);
    glint_element::sVerifyIncrementalStyle = false;
  }
  {
    // A shader's param is a change like any other: repainted when it is new, not when it is the same
    Fixture s(false);
    auto* box = s.doc.querySelectorAll(".c")[0];
    box->style.filter = "shader(lv, level_fill)";
    box->notifyStyleChanged();
    s.record();
    s.paint(0);
    auto* sh = box->shaders.count("lv") ? box->shaders["lv"].get() : nullptr;
    check("a shader in filter is made", sh != nullptr);
    if (sh)
    {
      sh->params["level"] = 0.f;
      s.record();
      s.paint(0);
      check("the same param again needs no paint", !s.record());
      sh->params["level"] = 0.5f;
      const bool painted = s.record();
      s.paint(0);
      const double area = s.damaged();
      std::printf("      a new param: %.1f%% repainted\n", area * 100);
      check("a new param repaints the shader's box, and only that", painted && area > 0 && area < 0.5 && s.fromDirect(0).most <= 1);
    }
  }

  Fixture g(false);
  for (auto* c : g.doc.querySelectorAll(".c")) toggle(c, "now");
  g.record();
  g.paint(0);
  glint_shadow_cache::enabled = false;
  const auto shadows = g.fromDirect(0);
  glint_shadow_cache::enabled = true;
  std::printf("      cached shadows: %d pixels differ, by up to %d\n", shadows.pixels, shadows.most);
  check("cached shadows look like Skia's", shadows.most <= 3);
  {
    // A box larger than the cache keeps: nine slices of a narrower one.
    glint_document big{ glint_rect(0, 0, 700, 600), nullptr, [] {} };
    glint_html_load_string(big, "<style>body{margin:0;background:#c84}#b{margin:40px;width:600px;height:900px;border-radius:48px 48px 40px 40px;"
                                "background:#e96;box-shadow:0 18px 40px rgba(70,30,10,.28)}</style><div id=b></div>");
    big.devicePixelRatio = 2.f;
    SkBitmap a, b;
    for (auto* x : { &a, &b }) x->allocPixels(SkImageInfo::Make(1400, 1200, kBGRA_8888_SkColorType, kPremul_SkAlphaType));
    for (bool cached : { true, false })
    {
      glint_shadow_cache::enabled = cached;
      SkCanvas c(cached ? a : b);
      c.clear(SK_ColorBLACK);
      c.scale(2, 2);
      big.DrawToCanvas(c);
    }
    glint_shadow_cache::enabled = true;
    const auto d = Fixture::compare(a, b);
    std::printf("      a large cached shadow: %d pixels differ, by up to %d\n", d.pixels, d.most);
    check("a large cached shadow looks like Skia's", d.most <= 3);
  }
  std::printf(gFailures ? "%d failed\n" : "all passed\n", gFailures);
  return gFailures != 0;
}

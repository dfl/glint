// glint_css_test - layout and styles of web pages. Exits 1 on any failure.
#include "glint/glint_standalone.hpp"
#include "glint/glint_html_parser/glint_html.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>

namespace {

int gFailures = 0, gChecks = 0;

struct Page
{
  glint_document doc{ glint_rect(0, 0, 800.f, 600.f), nullptr, [] {} };

  explicit Page(const char* html = "")
  {
    glint_html_load_string(doc, html);
    doc.updateStyleAndLayout();
  }
  glint_element* el(const std::string& id) { return doc.querySelectorAll(("#" + id).c_str()).at(0); }
  void set(const char* id, const char* prop, const char* value)
  {
    glint_document::setInlineStyle(el(id), prop, value);
    doc.refreshInlineStyle(el(id));
    doc.updateStyleAndLayout();
  }
};

void check(Page&, const char* what, bool ok)
{
  ++gChecks;
  if (ok) return;
  ++gFailures;
  std::printf("FAIL  %s\n", what);
}

}  // namespace

int main()
{
  {
    // Variables, color-mix, ::before / ::after, grid.
    Page p(R"(<style>
      :root { --a: #ff0000; --w: 30px; --half: calc(var(--w) / 2); --loop: var(--loop); }
      #v { width: var(--w); height: var(--half); background: var(--a); }
      #v2 { width: var(--none, 12px); height: calc(var(--w) + 2px); }
      #bad { width: 50px; width: var(--none); height: 5px; color: var(--loop); }
      .blue { --a: #0000ff; }
      #mix { width: 10px; height: 10px; background: color-mix(in srgb, var(--a) 25%, #ffffff); }
      #clear { width: 10px; height: 10px; background: color-mix(in srgb, #00ff00 50%, transparent); }
      #min { width: min(var(--w), 3px); height: max(4px, 2px); }
      .turn { position: absolute; left: calc(6px + var(--t) * (100% - 12px)); top: 0; width: 4px; height: 4px; }
      #track { position: relative; width: 112px; height: 4px; }
      .box { position: relative; width: 20px; height: 20px; }
      .box::before { content: ''; position: absolute; inset: 0 0 50% 0; background: var(--a); }
      .box.on::after { content: "x"; position: absolute; inset: 0; background: #00ff00; }
      .box:not(.on):last-child { width: 24px; }
      .none::before { background: red; }
    </style><body style="margin:0">
      <div id=v></div><div id=v2></div><div id=bad></div>
      <div class=blue id=b><div id=mix></div></div><div id=clear></div><div id=min></div>
      <div id=track><div class=turn id=turn style="--t: 0.5"></div></div>
      <div><div class=box id=x></div><div class=box id=y></div></div><div class=none id=n>text</div></body>)");
    const auto size = [&](const char* what, const char* id, float w, float h) {
      p.doc.updateStyleAndLayout();
      check(p, what, p.el(id)->mRect.W() == w && p.el(id)->mRect.H() == h);
    };
    const auto color = [&](const char* id) {
      const auto c = p.el(id)->computedStyle.backgroundColor.value;
      char t[32];
      std::snprintf(t, sizeof t, "%d,%d,%d,%d", c.R, c.G, c.B, c.A);
      return std::string(t);
    };
    size("var() and a var() in calc()", "v", 30.f, 15.f);
    size("fallback", "v2", 12.f, 32.f);
    size("min() and max()", "min", 3.f, 4.f);
    check(p, "a color from a variable", color("v") == "255,0,0,255");
    check(p, "color-mix with an inherited override", color("mix") == "191,191,255,255");
    check(p, "color-mix with transparent keeps the hue", color("clear") == "0,255,0,128" || color("clear") == "0,255,0,127");
    const auto left = [&](const char* id) { return p.el(id)->mRect.L - p.el("track")->mRect.L; };
    check(p, "a variable from style=\"\" in calc with %", left("turn") == 56.f);
    p.set("turn", "--t", "1");
    check(p, "changing the variable moves it", left("turn") == 106.f);
    p.set("b", "--a", "#00ff00");
    check(p, "and reaches the elements below", color("mix") == "191,255,191,255");
    p.set("b", "--a", "");
    check(p, "removed, the class's value is back", color("mix") == "191,191,255,255");
    p.set("v", "width", "calc(var(--w) * 2)");
    size("var() set as an inline style", "v", 60.f, 15.f);

    const auto kids = [&](const char* id) {
      p.doc.updateStyleAndLayout();
      p.doc.updateStyleAndLayout();
      std::string s;
      for (const auto& c : p.el(id)->mChildren) s += std::string(c->tagName()) + " ";
      return s;
    };
    check(p, "::before is made, without content it isn't", kids("x") == "::before " && kids("n").find("::") == std::string::npos);
    const auto* before = p.el("x")->mChildren[0].get();
    check(p, "and laid out", before->mRect.W() == 20.f && before->mRect.H() == 10.f);
    size("generated boxes don't count for :last-child", "y", 24.f, 20.f);
    p.doc.setClass(*p.el("x"), "box on");
    check(p, "a class adds ::after", kids("x") == "::before ::after " && p.el("x")->mChildren[1]->innerText == std::string("x"));
    p.doc.setClass(*p.el("x"), "box");
    check(p, "and goes without the class", kids("x") == "::before ");
  }
  {
    Page p(R"(<style>
      body { margin: 0; } .g { display: grid; }
      #a { width: 310px; grid-template-columns: repeat(4, 1fr); gap: 4px 10px; } #a div { height: 10px; }
      #s { width: 230px; grid-template-columns: repeat(24, minmax(0, 1fr)); gap: 0 0; column-gap: 0; }
      #m { width: 200px; grid-template-columns: 14px minmax(0, 1fr) auto minmax(0, 1fr); gap: 6px; align-items: center; }
      #f { width: 250px; grid-template-columns: repeat(auto-fill, minmax(110px, 1fr)); gap: 10px; }
      #c { width: 100px; height: 60px; place-items: center; }
      #t { width: 100px; height: 100px; grid-template-rows: auto minmax(0, 1fr) 20px; }
    </style>
    <div class=g id=a><div></div><div></div><div></div><div></div><div></div><div style="grid-column: span 2" id=wide></div><div id=last></div><div id=next></div></div>
    <div class=g id=s><div style="grid-column: span 5; height: 30px" id=s1></div><div style="grid-column: span 11" id=s2></div><div style="grid-column: span 8" id=s3></div><div style="grid-column: 2 / -1; height: 8px" id=s4></div></div>
    <div class=g id=m><i></i><b id=m2></b><div id=m3 style="width: 40px; height: 20px"></div><div id=m4 style="height: 10px"></div></div>
    <div class=g id=f><div id=f1 style="height: 5px"></div><div id=f2></div><div id=f3></div></div>
    <div class=g id=c><div id=c1 style="width: 20px; height: 10px"></div></div>
    <div class=g id=t><div style="height: 15px"></div><div id=t2></div><div id=t3></div></div>)");
    const auto box = [&](const char* id) {
      const auto& r = p.el(id)->mRect;
      const auto& o = p.el(id)->mParent->mRect;
      char t[64];
      std::snprintf(t, sizeof t, "%g,%g %gx%g", r.L - o.L, r.T - o.T, r.W(), r.H());
      return std::string(t);
    };
    const auto at = [&](const char* what, const char* id, const std::string& want) {
      ++gChecks;
      if (box(id) == want) return;
      ++gFailures;
      std::printf("FAIL  grid: %s\n  want: %s\n  got:  %s\n", what, want.c_str(), box(id).c_str());
    };
    at("span and two gaps", "wide", "80,14 150x10");
    at("the rest of the row", "last", "240,14 70x10");
    at("a new row", "next", "0,28 70x10");
    check(p, "a grid is as high as its rows", p.el("a")->mRect.H() == 38.f);
    check(p, "24 columns", std::abs(p.el("s2")->mRect.W() - 230.f * 11 / 24) <= 1.f && p.el("s2")->mRect.H() == 30.f);
    check(p, "from line 2 to the last", std::abs(p.el("s4")->mRect.W() - 230.f * 23 / 24) <= 1.f);
    at("auto beside fr", "m3", "90,0 40x20");
    at("align-items: center", "m4", "136,5 64x10");
    at("auto-fill", "f2", "130,0 120x5");
    at("auto-fill wraps", "f3", "0,15 120x0");
    at("place-items: center", "c1", "40,25 20x10");
    at("rows with fr", "t2", "0,15 100x65");
    at("a fixed row", "t3", "0,80 100x20");
  }
  {
    // Flex as in CSS: items stretch, shrink and wrap; display: contents.
    glint_style::sCssFlexDefaults = true;
    Page p(R"(<style>
      body { margin: 0; } div { flex-shrink: 1; } .f { display: flex; }
      #w { width: 100px; flex-wrap: wrap; gap: 5px; } #w div { width: 40px; height: 10px; }
      #s { width: 100px; } #s div { width: 80px; } #s2 { height: 30px; }
      #g { width: 210px; display: grid; grid-template-columns: 1fr 1fr; gap: 10px; } #k { display: contents; background: red; padding: 9px; }
      #g section { height: 20px; } html .deep { height: 7px; }
      #u { font: italic 600 20px/30px Nowhere, Helvetica; letter-spacing: 0.1em; text-transform: uppercase; }
      #v { font: 10px Helvetica; } #x { font: inherit; } #n { font: 20px/30px Helvetica; }
    </style>
    <div class=f id=w><div></div><div></div><div id=w3></div></div>
    <div class=f id=s><div id=s1></div><div id=s2></div></div>
    <div id=g><div id=k><section></section><section id=k2></section></div><section id=k3></section></div>
    <div class=deep id=h></div>
    <div class=f><span id=u>ab</span><span id=n>AB</span></div>
    <div id=v><button id=x>x</button></div>)");
    const auto rel = [&](const char* id, const char* to) {
      const auto& r = p.el(id)->mRect; const auto& o = p.el(to)->mRect;
      char t[64]; std::snprintf(t, sizeof t, "%g,%g %gx%g", r.L - o.L, r.T - o.T, r.W(), r.H());
      return std::string(t);
    };
    check(p, "flex-wrap starts a line", rel("w3", "w") == "0,15 40x10" && p.el("w")->mRect.H() == 25.f);
    check(p, "items shrink and stretch", rel("s1", "s") == "0,0 50x30");
    check(p, "contents: its children are the grid's", rel("k2", "g") == "110,0 100x20" && rel("k3", "g") == "0,30 100x20");
    check(p, "html as an ancestor", p.el("h")->mRect.H() == 7.f);
    const auto& u = p.el("u")->computedStyle;
    check(p, "font shorthand", u.fontSize.toFloat() == 20.f && u.fontWeight == 600.f && u.fontStyle == "italic" && u.lineHeightPx == 30.f);
    check(p, "letter-spacing in em", u.letterSpacing == "2px" || std::abs(std::strtof(u.letterSpacing.c_str(), nullptr) - 2.f) < 0.01f);
    Page a(R"(<style>
      body { margin: 0; } #c { display: flex; flex-direction: column; align-items: flex-start; width: 100px; } #c div { height: 10px; } #c1 { width: 20px; }
      #c2 { align-self: stretch; } #c3 { width: 20px; align-self: flex-end; }
      #w { display: flex; flex-wrap: wrap; width: 100px; height: 100px; align-content: center; } #w div { width: 60px; height: 10px; }
    </style><div id=c><div id=c1></div><div id=c2></div><div id=c3></div></div><div id=w><div id=w1></div><div id=w2></div></div>)");
    check(a, "align-self", a.el("c2")->mRect.W() == 100.f && a.el("c3")->mRect.L == 80.f && a.el("c1")->mRect.L == 0.f);
    check(a, "align-content: center", a.el("w1")->mRect.T - a.el("w")->mRect.T == 40.f && a.el("w2")->mRect.T - a.el("w")->mRect.T == 50.f);
    check(p, "font: inherit", p.el("x")->computedStyle.fontSize.toFloat() == 10.f);
    Page q(R"(<style>
      body { margin: 0; } .b { position: relative; width: 100px; height: 40px; } .b i { position: absolute; width: 6px; height: 6px; }
      #m1 { left: 50%; margin-left: -3px; top: 4px; } #m2 { right: 0; bottom: 0; margin: 0 5px 4px 0; }
      #m3 { left: 50%; } .b #m3 { left: auto; right: 10px; }
      fieldset { border: 2px solid #fff; padding: 5px; margin: 0; width: 100px; } legend { height: 12px; width: 30px; } fieldset div { height: 10px; }
      .in legend { float: left; }
    </style>
    <div class=b id=b><i id=m1></i><i id=m2></i><i id=m3></i></div>
    <fieldset id=f1><legend id=l1></legend><div id=c1></div></fieldset>
    <fieldset id=f2 class=in><legend id=l2></legend><div id=c2></div></fieldset>)");
    const auto from = [&](const char* id, const char* to) {
      const auto& r = q.el(id)->mRect; const auto& o = q.el(to)->mRect;
      char t[64]; std::snprintf(t, sizeof t, "%g,%g %gx%g", r.L - o.L, r.T - o.T, r.W(), r.H());
      return std::string(t);
    };
    check(q, "margins move absolute boxes", from("m1", "b") == "47,4 6x6" && from("m2", "b") == "89,30 6x6");
    check(q, "left: auto is unset", from("m3", "b") == "84,0 6x6");
    check(q, "a legend sits on the border", from("l1", "f1") == "7,0 30x12" && from("c1", "f1") == "7,17 86x10" && q.el("f1")->mRect.H() == 34.f);
    check(q, "a floated legend stays inside", from("l2", "f2") == "7,7 30x12" && from("c2", "f2") == "7,19 86x10" && q.el("f2")->mRect.H() == 36.f);
    glint_style::sCssFlexDefaults = false;
  }
  {
    // Inline svg, inline-flex, a slider's own size, and classes that only repaint.
    Page p(R"(<style>
      body { margin: 0; } .row { display: inline-flex; } .row i { width: 10px; height: 10px; }
      .now { outline: 2px solid #fff; } .wide { width: 80px; } .lit + p { height: 33px; } p { margin: 0; height: 5px; }
    </style>
    <span class=row id=r><i></i><i id=i2></i></span><svg id=v width=40 height=20 viewBox="0 0 40 20"><rect x=10 y=0 width=10 height=20 /></svg>
    <div id=c></div><p id=n></p><div style="display: flex; align-items: center"><input id=t type=range min=60 max=200 value=160></div>)");
    check(p, "inline-flex lays out a row", p.el("i2")->mRect.L - p.el("r")->mRect.L == 10.f);
    check(p, "inline svg has its size", p.el("v")->mRect.W() == 40.f && p.el("v")->mRect.H() == 20.f);
    const auto t = p.el("t")->GetRECT();
    check(p, "a slider without a width gets a browser's 129 x 16", t.W() == 129.f && t.H() == 16.f);
    const auto thumb = p.el("t")->mChildren[0]->mChildren[1]->GetRECT();   // 160 of 60..200, 16 px in 129
    check(p, "its thumb shows the page's value", std::abs(thumb.L - t.L - 113.f * 100 / 140) < 1.f);
    const auto layouts = [&](const char* cls) {
      const auto before = glint_perf().layoutPasses;
      p.doc.setClass(*p.el("c"), cls);
      p.doc.updateStyleAndLayout();
      return static_cast<int>(glint_perf().layoutPasses - before);
    };
    check(p, "a class that repaints costs no layout", layouts("now") == 0);
    check(p, "a class that resizes lays out", layouts("now wide") == 1 && p.el("c")->mRect.W() == 80.f);
    check(p, "a class that resizes a sibling lays out", layouts("now wide lit") == 1 && p.el("n")->mRect.H() == 33.f);
  }
  {
    // glint's windows start as a flex column; a page's sections must not shrink into it.
    Page p("");
    p.doc.mCanvas.style.display = "flex";
    p.doc.mCanvas.style.flexDirection = "column";
    glint_html_use_as_page(p.doc);
    glint_html_load_string(p.doc, "<style>div { height: 5000px; }</style><div id=a></div><div id=b></div>");
    p.doc.updateStyleAndLayout();
    check(p, "a long page scrolls, its sections don't collide", p.el("a")->mRect.H() == 5000.f && p.el("b")->mRect.T >= p.el("a")->mRect.B);
    glint_style::sCssFlexDefaults = false;
  }
  {
    // Text straight in a grid or flex box is an item of it.
    Page p(R"(<style>body { margin: 0; } div { width: 300px; height: 100px; line-height: 20px; }
      #g { display: grid; place-items: center; } #f { display: flex; align-items: center; justify-content: center; }</style>
      <div id=g>Drop here</div><div id=f>Drop here</div>)");
    for (const char* id : { "g", "f" })
    {
      const auto& c = p.el(id)->computedStyle;
      const auto lines = p.el(id)->_buildRenderLines(glint_element::skFont(c.fontSize.toFloat(), c.fontFamily.c_str(), c.fontWeight, c.fontStyle.c_str()));
      const auto r = p.el(id)->mRect;
      check(p, (std::string("text straight in a box is centred: ") + id).c_str(), !lines.empty() && std::abs((lines[0].lineBoxTop + lines[0].lineBoxBottom) / 2 - r.MH()) < 2.f &&
        std::abs(lines[0].x + lines[0].width / 2 - r.MW()) < 2.f);
    }
  }
  {
    // A page wider and taller than its window scrolls both ways; one set in
    // the middle by auto margins starts at the left edge, none of it lost.
    for (const char* margin : { "0", "0 auto" })
    {
      Page p("");
      p.doc.mCanvas.style.display = "flex";
      p.doc.mCanvas.style.flexDirection = "column";
      glint_html_use_as_page(p.doc);
      glint_html_load_string(p.doc, (std::string("<style>body { width: 1100px; margin: ") + margin + "; } div { height: 900px; }</style><div id=a></div>").c_str());
      p.doc.updateStyleAndLayout();
      const std::string name = std::string(" (margin ") + margin + ")";
      check(p, ("a wide page starts at the left" + name).c_str(), p.el("a")->mRect.L == 0.f && p.el("a")->mRect.W() == 1100.f);
      p.doc.OnMouseWheel(400, 300, 5000.f, 0.f, glint_mouse_mod{});
      p.doc.updateStyleAndLayout();
      check(p, ("a wheel scrolls to its right edge" + name).c_str(), static_cast<float>(p.doc.mCanvas.scrollLeft) == 300.f);
      glint_style::sCssFlexDefaults = false;
    }
  }
  {
    // A page narrower than its window: in the middle with auto margins, else left.
    for (const auto& [margin, left] : { std::pair{ "0", 0.f }, std::pair{ "0 auto", 200.f } })
    {
      Page p("");
      glint_html_use_as_page(p.doc);
      glint_html_load_string(p.doc, (std::string("<style>body { width: 400px; margin: ") + margin + "; } div { height: 50px; }</style><div id=a></div>").c_str());
      p.doc.updateStyleAndLayout();
      check(p, (std::string("a narrow page keeps its width (margin ") + margin + ")").c_str(), p.el("a")->mRect.L == left && p.el("a")->mRect.W() == 400.f);
      glint_style::sCssFlexDefaults = false;
    }
  }
  {
    // Scrolled to the right, then a window wider than the page: back in the middle.
    Page p("");
    glint_html_use_as_page(p.doc);
    glint_html_load_string(p.doc, "<style>body { width: 1100px; padding: 12px 16px; margin: 0 auto; box-sizing: border-box; } div { height: 900px; } #v { height: 50vh; }</style><div id=a></div><div id=v></div>");
    p.doc.updateStyleAndLayout();
    p.doc.OnMouseWheel(400, 300, 5000.f, 0.f, glint_mouse_mod{});
    p.doc.updateStyleAndLayout();
    check(p, "scrolled right", static_cast<float>(p.doc.mCanvas.scrollLeft) == 300.f);
    // as glint_view_base::updateDocumentBounds()
    p.doc.mCanvas.mRect = p.doc.mCanvas.mPaintRECT = glint_rect(0, 0, 1400.f, 800.f);
    p.doc.mCanvas.mParentW = 1400.f;
    p.doc.mCanvas.mParentH = 800.f;
    p.doc.mLayoutDirty = true;
    p.doc.updateStyleAndLayout();
    check(p, "widened, the page is in the middle", static_cast<float>(p.doc.mCanvas.scrollLeft) == 0.f && p.el("a")->mRect.L == 166.f);
    check(p, "vh follows the window", p.el("v")->mRect.H() == 400.f);
    glint_style::sCssFlexDefaults = false;
  }
  {
    // A scroll repaints only, unless something fixed to the window shows.
    Page p("");
    glint_html_use_as_page(p.doc);
    glint_html_load_string(p.doc, "<style>div { height: 900px; } #f { position: fixed; top: 0; height: 20px; display: none; } #f.on { display: block; }</style>"
                                  "<div></div><div></div><section id=f></section>");
    p.doc.updateStyleAndLayout();
    const auto layoutsForScroll = [&] {
      const auto before = glint_perf().layoutPasses;
      p.doc.OnMouseWheel(400, 300, 0.f, 40.f, glint_mouse_mod{});
      p.doc.updateStyleAndLayout();
      return static_cast<int>(glint_perf().layoutPasses - before);
    };
    check(p, "a scroll with a hidden fixed box lays out nothing", layoutsForScroll() == 0);
    p.doc.setClass(*p.el("f"), "on");
    p.doc.updateStyleAndLayout();
    const int shown = layoutsForScroll();
    check(p, "with a fixed box showing it lays out", shown > 0 && p.el("f")->mRect.T == static_cast<float>(p.doc.mCanvas.scrollTop));
  }
  {
    // An idle frame looks only at the styles that may have changed.
    std::string html = "<style>.c { width: 10px; height: 10px; } .on { background: #ff0000; }</style><div id=x class=c></div>";
    for (int i = 0; i < 200; ++i) html += "<div class=c><span>a</span></div>";
    Page p("");
    glint_html_use_as_page(p.doc);
    glint_html_load_string(p.doc, html.c_str());
    p.doc.updateStyleAndLayout();
    const auto checks = [&] {
      const auto before = glint_perf().styleChecks;
      p.doc.updateStyleAndLayout();
      return static_cast<int>(glint_perf().styleChecks - before);
    };
    check(p, "an idle frame checks a few styles, not 400", checks() < 10);
    glint_document::setInlineStyle(p.el("x"), "width", "20px");
    p.el("x")->setDirty(false);
    check(p, "a changed element is checked", checks() < 15 && p.el("x")->mRect.W() == 20.f);
    p.el("x")->style.height = "30px";
    p.el("x")->setPaintOnlyDirty();
    p.doc.updateStyleAndLayout();
    check(p, "also when written directly", p.el("x")->computedStyle.height.raw == "30px");
    p.doc.setClass(*p.el("x"), "c on");
    p.doc.updateStyleAndLayout();
    check(p, "and after a class change", p.el("x")->computedStyle.backgroundColor.value.R == 255);
    p.doc.setDirty();
    check(p, "the document's setDirty() checks all", checks() > 400);
    glint_style::sCssFlexDefaults = false;
  }
  std::printf("%d/%d checks passed\n", gChecks - gFailures, gChecks);
  return gFailures ? 1 : 0;
}

// glint_js_test - checks for glint::js. Exits 1 on any failure.
#include "glint/glint_standalone.hpp"
#include "glint/glint_html_parser/glint_html.hpp"
#include "glint/glint_js/glint_js.hpp"
#include "glint/components/glint_select.hpp"
#include "include/core/SkBitmap.h"
#include "include/core/SkStream.h"
#include "include/encode/SkPngEncoder.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

int gFailures = 0, gChecks = 0;
const bool gTrace = std::getenv("GLINT_TEST_TRACE") != nullptr;   // each check's name, to find a crash

struct Page
{
  glint_document doc{ glint_rect(0, 0, 800.f, 600.f), nullptr, [] {} };
  std::string errors;
  std::unique_ptr<glint_js_runtime> js;

  explicit Page(const char* html = "")
  {
    glint_html_load_string(doc, html);
    js = std::make_unique<glint_js_runtime>(doc);
    js->onLog = [this](const std::string& level, const std::string& t) { if (level == "error") errors += t; };
    doc.updateStyleAndLayout();
  }
  glint_element* el(const std::string& id) { return doc.querySelectorAll(("#" + id).c_str()).at(0); }
  void click(float x, float y)
  {
    glint_mouse_mod mod{};
    mod.L = true;
    doc.OnMouseDown(x, y, mod);
    doc.OnMouseUp(x, y, mod);
  }
  void runFor(int ms)
  {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end)
    {
      js->pump();
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }
};

void expect(Page& p, const char* what, const char* script, const std::string& want)
{
  ++gChecks;
  if (gTrace) std::printf("..  %s\n", what);
  const auto got = p.js->evalToString(script);
  if (got == want && p.errors.empty()) return;
  ++gFailures;
  std::printf("FAIL  %s\n  want: %s\n  got:  %s\n  %s\n", what, want.c_str(), got.c_str(), p.errors.c_str());
  p.errors.clear();
}

void check(Page& p, const char* what, bool ok)
{
  ++gChecks;
  if (gTrace) std::printf("..  %s\n", what);
  if (ok && p.errors.empty()) return;
  ++gFailures;
  std::printf("FAIL  %s\n  %s\n", what, p.errors.c_str());
  p.errors.clear();
}

#define TRY(code) "var r; try { " code "; r = 'no error' } catch (x) { r = x.name } r"

// A procedural shader for the shader checks: it only keeps its params.
struct test_fill : glint_shader_base
{
  test_fill() { isBackdrop = false; }
  const char* sksl() const override { return "half4 main(float2 p) { return half4(1); }"; }
  void setUniforms(SkRuntimeShaderBuilder&, float, float, float) override {}
};
bool gTestFill = glint_shader_registry::add("test_fill", [] { return std::make_unique<test_fill>(); });

// The animation clock of the flash check. Not a static in its group: MSVC
// takes a lambda that reads one there for a capturing lambda.
std::chrono::steady_clock::time_point gFlashClock;

// Each group of checks is a function of its own. As blocks of main() they
// shared one frame, which MSVC made larger than the 1 MB stack of Windows.
void (*const kGroups[])() = {
  [] {
    // A page's own scripts: in order, sharing their global names; modules last.
    const std::string dir = "/tmp/glint_js_test_page/";
    std::filesystem::create_directories(dir);
    std::ofstream(dir + "app.js") << "log.push('app ' + theme + ' ' + document.querySelectorAll('p').length);";
    std::ofstream(dir + "late.js") << "log.push('late');";
    glint_document doc{ glint_rect(0, 0, 800.f, 600.f), nullptr, [] {} };
    const auto page = glint_html_load_string(doc, "<head><script>var log = []; const theme = 'day';</script>"
      "<script type=module src=late.js></script><script type='application/json'>{ no }</script></head>"
      "<body><p>x</p><script src='app.js'></script><script>log.push('last')</script></body>", nullptr, dir + "index.html");
    Page p;
    glint_js_runtime js(doc);
    std::string errors;
    js.onLog = [&](const std::string&, const std::string& t) { errors += t; };
    check(p, "a page's scripts run", js.runScripts(page) && errors.empty());
    check(p, "in order, modules last", js.evalToString("log.join()") == "app day 1,last,late");
  },
  [] {
    Page p;
    expect(p, "matchMedia", "matchMedia('(prefers-color-scheme: dark)').matches + ',' + matchMedia('(min-width: 700px)').matches", "false,true");
    p.js->eval("var log = []; const dark = matchMedia('(prefers-color-scheme: dark)');"
               "dark.addEventListener('change', (e) => log.push(e.matches + '' + dark.matches));"
               "matchMedia('(min-width: 1px)').addEventListener('change', () => log.push('no'));");
    p.doc.prefersDarkColorScheme = true;
    p.js->mediaChanged();
    p.js->mediaChanged();
    p.doc.prefersDarkColorScheme = false;
    p.js->mediaChanged();
    expect(p, "it says change when the answer does", "log.join()", "truetrue,falsefalse");
  },
  [] {
    // The host keeps what a page stores.
    Page p;
    int stored = 0;
    p.js->storage["old"] = "1";
    p.js->onStorage = [&] { ++stored; };
    expect(p, "localStorage", "localStorage.setItem('a.b', 2); [localStorage.getItem('old'), localStorage.getItem('a.b'), localStorage.getItem('no'), localStorage.length].join()", "1,2,,2");
    check(p, "the host hears of it", stored == 1 && p.js->storage["a.b"] == "2");
    expect(p, "removing", "localStorage.removeItem('old'); localStorage.removeItem('old'); localStorage.getItem('old')", "null");
    check(p, "once", stored == 2 && !p.js->storage.count("old"));
    expect(p, "sessionStorage", "sessionStorage.setItem('x', 'y'); sessionStorage.getItem('x') + localStorage.getItem('x')", "ynull");
  },
  [] {
    Page p;
    expect(p, "TextEncoder, TextDecoder", "const u = new TextEncoder().encode('\\u00c9t\\u00e9 \\u{1f600}'); u.length + new TextDecoder().decode(u)", "10\u00c9t\u00e9 \U0001f600");
    expect(p, "decoding a part of a buffer, and bad bytes", "new TextDecoder().decode(new Uint8Array([65, 66, 67]).subarray(1)) + new TextDecoder().decode(new Uint8Array([0xff, 65]))", "BC\ufffdA");
    expect(p, "base64 and back", "atob(btoa(String.fromCharCode(...u))) === String.fromCharCode(...u)", "true");
    expect(p, "localeCompare orders as people do", "['b', 'A', 'a', 'B', '\\u00e9', 'f', 'e'].sort((a, b) => a.localeCompare(b)).join('')", "aAbBe\u00e9f");
    expect(p, "and can leave case out", "['a', 'A', '\\u00e9', '\\u00c9', 'e'].map((x, i, l) => +(x.localeCompare(l[1], undefined, { sensitivity: 'accent' }) === 0) + '' + +(x.localeCompare(l[3], undefined, { sensitivity: 'accent' }) === 0)).join()", "10,10,01,01,00");
  },
  [] {
    // window.focus and window.blur are the window's, not those of its fields.
    Page p("<input id=n><div id=k tabindex=0 style='width:50px;height:50px'></div>");
    p.js->eval("var log = []; window.addEventListener('blur', () => log.push('blur')); window.addEventListener('focus', () => log.push('focus'));"
               "document.getElementById('n').focus(); document.getElementById('n').blur();");
    expect(p, "a field's focus is not the window's", "log.join()", "");
    expect(p, "the window has the focus", "document.hasFocus()", "true");
    p.doc.setWindowFocus(false);
    p.doc.setWindowFocus(false);
    expect(p, "leaving the window", "log.join() + document.hasFocus()", "blurfalse");
    p.doc.setWindowFocus(true);
    expect(p, "and coming back", "log.join()", "blur,focus");
  },
  [] {
    // A <select> filled by a script.
    Page p("<select id=s></select>");
    p.js->eval(R"(var s = document.getElementById('s');
      const edited = new Option('', ''), del = new Option('', 'delete');
      edited.hidden = true;
      const group = (label, options) => { const el = document.createElement('optgroup'); el.label = label; el.append(...options); return el; };
      const fill = () => s.replaceChildren(edited, group('Built in', [new Option('Default', 'd'), new Option('Choir', 'c')]), group('Edit', [new Option('Save as...', 'save'), del]));
      fill();)");
    auto* sel = dynamic_cast<glint_select*>(p.el("s"));
    expect(p, "the value picks an option", "s.value = 'c'; s.value + s.selectedIndex + s.selectedOptions[0].text", "c2Choir");
    expect(p, "or none shown in the list", "edited.text = 'Choir *'; s.value = ''; s.value + s.selectedIndex + s.selectedOptions[0].text", "0Choir *");
    check(p, "its text is what the box shows", sel->value() == "Choir *");
    p.js->eval("del.text = 'Delete Choir'; del.hidden = del.disabled = true;");
    check(p, "options can be hidden and disabled", sel->optionHidden.size() == 5 && sel->optionHidden[0] && !sel->optionHidden[1] && sel->optionHidden[4] && sel->optionDisabled[4]);
    expect(p, "finding an option", "[s.querySelector('[value=\"c\"]').text, s.querySelector('option[value=x]')].join()", "Choir,");
    expect(p, "changing after it was filled", "del.hidden = false; del.text", "Delete Choir");
    check(p, "reaches the list", sel->options[4] == "Delete Choir" && !sel->optionHidden[4]);
    {
      std::vector<int> off;
      std::string menu;
      p.js->eval("del.hidden = true");
      for (const auto& i : sel->menuItems(off)) menu += i.second + (std::count(off.begin(), off.end(), i.first) ? "- " : " ");
      check(p, "the menu has headings and leaves hidden ones out", menu == "Built in- Default Choir Edit- Save as... ");
    }
    p.js->eval("var said = 0; s.addEventListener('change', () => said++); s.value = 'd';");
    expect(p, "no event for the page's own change", "said", "0");
    sel->setValue(2);
    expect(p, "picking one says change", "said + s.value", "1c");
  },
  [] {
    // Grid and shorthands, transform-origin.
    Page p(R"(<style>body { margin: 0; } #g { width: 300px; height: 200px; display: grid; grid-template: 40px 60px auto 1fr / 50px 1fr 70px; gap: 10px 20px; }
      #a { grid-column: 1 / -1; } #h { grid-area: 2 / 2; place-self: start end; width: 30px; height: 20px; margin: 5px; } #c { grid-area: 2 / 2; }
      #o { position: absolute; left: 50px; top: 20px; width: 10px; height: 20px; transform-origin: 5px 40px; transform: rotate(90deg); }</style>
      <div id=g><div id=a></div><div id=b></div><canvas id=c style='width:100%;height:100%'></canvas><p id=h></p><div id=d></div></div><div id=o></div>)");
    p.doc.updateStyleAndLayout();
    p.js->eval("const at = (id) => { const r = document.getElementById(id).getBoundingClientRect(); return [r.left, r.top, r.width, r.height].join(' '); };");
    expect(p, "grid-template: rows / columns", "[at('a'), at('b'), at('d')].join()", "0 0 300 40,0 50 50 60,230 50 70 60");
    expect(p, "grid-area, and two in one cell", "at('c')", "70 50 140 60");
    expect(p, "place-self", "at('h')", "175 55 30 20");
  },
  [] {
    // Text keeps its line in a box of its own width, wherever that starts.
    Page p("<style>.r { display: flex; line-height: 20px; } .r span { overflow: hidden; text-overflow: ellipsis; } .r i { flex-shrink: 0; height: 5px; }</style><div id=all></div>");
    p.js->eval("document.getElementById('all').innerHTML = Array.from({ length: 40 }, (_, i) => `<div class=r><i style='width:${i * .37}px'></i><span>${'no loop, '.repeat(1 + i % 5)}x</span></div>`).join('')");
    p.doc.updateStyleAndLayout();
    expect(p, "no text of its own width wraps", "new Set([...document.querySelectorAll('.r')].map((r) => r.offsetHeight)).size", "1");
    p.js->eval("const w = []; const el = document.querySelector('.r span'); for (let i = 1; i < 400; ++i) { el.style.fontSize = 8 + i / 50 + 'px'; el.textContent = 'no loop '.repeat(6); w.push(el.offsetHeight > el.offsetWidth / 8); }");
    expect(p, "at any size", "w.filter(Boolean).length", "0");
    expect(p, "or lacks a pixel", "[...document.querySelectorAll('span')].filter((s) => s.scrollWidth > s.clientWidth).length", "0");
  },
  [] {
    // A script can focus a button: keys go to it and press it.
    Page p("<form id=f><button type=button id=no>Cancel</button><button id=yes>Go</button><button id=off disabled>x</button></form>");
    p.js->eval("var log = ''; const b = document.getElementById('no'), f = document.getElementById('f');"
               "b.addEventListener('click', () => log += 'no '); f.addEventListener('submit', (e) => { e.preventDefault(); log += 'submit '; });"
               "f.addEventListener('keydown', (e) => log += e.key + ' '); b.focus();");
    expect(p, "it has the focus", "document.activeElement.id + b.matches(':focus-visible')", "notrue");
    const auto press = [&](int vk, const char* text) {
      glint_key_press k; k.vk = vk; std::strcpy(k.key, text);
      p.doc.OnKeyDown(k); p.doc.OnKeyUp(k);
    };
    press(0x1B, "");
    press(0x0D, "");
    press(' ', " ");
    expect(p, "Enter and Space press it", "log.replace(/Escape|Enter/g, (x) => x[1])", "s n no   no ");
    p.js->eval("log = ''; document.getElementById('yes').focus();");
    press(0x0D, "");
    expect(p, "and submit a form", "log", "Enter submit ");
    p.js->eval("document.getElementById('off').focus()");
    expect(p, "a disabled one does not take it", "document.activeElement.id", "yes");
    p.js->eval("b.focus(); b.blur()");
    expect(p, "blur", "document.activeElement === document.body", "true");
  },
  [] {
    // Tab
    Page p("<style>.no { display: none; }</style><div class=no><input id=a></div><form hidden><input id=b></form>"
           "<input id=d><input id=e>");
    p.doc.updateStyleAndLayout();
    glint_key_press tab; tab.vk = 0x09;
    p.doc.OnKeyDown(tab);
    expect(p, "Tab skips what is not shown", "document.activeElement.id", "d");
  },
  [] {
    // Spaces in a container that was hidden when the page was parsed.
    Page p("<style>#f { display: flex; gap: 8px; width: 200px; } #f[hidden] { display: none; } i { width: 20px; height: 20px; }</style>"
           "<div id=f hidden><i></i> <i></i> <i></i></div>");
    p.doc.updateStyleAndLayout();
    p.js->eval("const f = document.getElementById('f'); f.hidden = false; const lefts = () => [...f.querySelectorAll('i')].map((i) => i.getBoundingClientRect().left - f.getBoundingClientRect().left).join()");
    expect(p, "are not items", "lefts()", "0,28,56");
  },
  [] {
    // A generated box after an element's own text, in a flex container.
    Page p("<style>button { display: flex; justify-content: space-between; align-items: center; width: 100px; height: 20px; padding: 0; background: #fff; }"
           "button::after { content: ''; width: 30px; height: 10px; background: #f00; }</style><button id=b>Ab</button><button id=n>Ab</button>");
    p.doc.updateStyleAndLayout();
    const auto* b = p.el("b");
    check(p, "the box goes to the end", b->mChildren.size() == 2 && b->mChildren.back()->mRect.R == b->mRect.R && b->mChildren.front()->mRect.L == b->mRect.L);
    expect(p, "the text stays the element's", "b = document.getElementById('b'); b.textContent + b.children.length", "Ab0");
    p.js->eval("b.textContent = 'Cd'");
    p.doc.updateStyleAndLayout();
    check(p, "and can change", b->mChildren.size() == 2 && b->mChildren.back()->mPseudo == 2 && b->mChildren.back()->mRect.R == b->mRect.R);
    expect(p, "to one text", "b.textContent", "Cd");
  },
  [] {
    // What a page paints with CSS alone; colours at points.
    Page p(R"(<style>body { margin: 0; } body > * { position: absolute; }
      #t { left: 45px; top: 0; width: 10px; height: 20px; background: #f00; transform-origin: 5px 50px; transform: rotate(var(--turn)); }
      #clip { left: 100px; top: 0; width: 20px; height: 100px; background: linear-gradient(to top, #00f 50%, #0f0 50%); clip-path: inset(100% 0 0); }
      select { left: 200px; top: 0; width: 100px; height: 30px; border: 0; padding: 0 18px 0 8px; font-size: 1px; appearance: none; color: #0f0;
        background: conic-gradient(from -45deg at 50% 100%, #fff 90deg, transparent 0) right 8px center / 10px 5px no-repeat #00f; }
      #sw { left: 300px; top: 0; width: 34px; height: 18px; box-sizing: border-box; border: 2px solid #111;
        background: radial-gradient(circle, #ff0 6px, transparent 6.5px) 8px 50% / 30px 14px no-repeat #111; }
      #rep { left: 400px; top: 0; width: 40px; height: 40px; background: linear-gradient(90deg, #f00 50%, #0f0 50%) 0 0 / 10px 10px; }
      svg { left: 500px; top: 0; width: 20px; height: 20px; color: #0f0; fill: none; stroke: currentColor; stroke-width: 4; } svg .f { fill: #00f; }
      #ring { left: 600px; top: 10px; width: 20px; height: 20px; } #ring:focus-visible { color: #f00; outline: 2px solid currentColor; outline-offset: 3px; }</style>
      <div id=t></div><div id=clip></div><select><option>x</select><div id=sw></div><div id=rep></div>
      <svg viewBox="0 0 20 20"><path d="M0 10h20"/><rect class=f x=0 y=16 width=20 height=4 stroke=none /></svg><div id=ring tabindex=0></div>)");
    const auto at = [&](int x, int y) {
      SkBitmap b;
      b.allocN32Pixels(800, 200);
      SkCanvas c(b);
      c.clear(SK_ColorWHITE);
      p.doc.DrawToCanvas(c);
      char hex[8];
      std::snprintf(hex, sizeof hex, "%06x", b.getColor(x, y) & 0xffffff);
      return std::string(hex);
    };
    check(p, "transform-origin: at rest", at(50, 10) == "ff0000");
    p.js->eval("document.getElementById('t').style.setProperty('--turn', '90deg')");
    check(p, "and turned about the point below", at(90, 50) == "ff0000" && at(50, 10) == "ffffff");
    check(p, "clip-path: inset(100%) hides", at(110, 90) == "ffffff");
    p.js->eval("document.getElementById('clip').style.clipPath = 'inset(20% 0 0)'");
    check(p, "a script opens it", at(110, 90) == "0000ff" && at(110, 30) == "00ff00" && at(110, 10) == "ffffff");
    check(p, "a gradient of its own size and place", at(287, 16) == "ffffff" && at(287, 8) == "0000ff" && at(270, 15) == "0000ff");
    check(p, "a slide switch", at(325, 9) == "ffff00" && at(309, 9) == "111111");
    check(p, "a gradient repeats", at(402, 5) == "ff0000" && at(407, 25) == "00ff00" && at(432, 35) == "ff0000");
    check(p, "CSS colours an svg", at(510, 10) == "00ff00" && at(510, 5) == "ffffff" && at(510, 18) == "0000ff");
    glint_key_press tab; tab.vk = 0x09;
    p.doc.OnKeyDown(tab);
    check(p, "the page's own focus ring, and no other", at(610, 6) == "ff0000" && at(601, 10) == "ffffff");
  },
  [] {
    // clip-path shapes: polygon(), circle(), ellipse(), path().
    Page p(R"(<style>body { margin: 0; } body > * { position: absolute; top: 0; width: 100px; height: 100px; background: #f00; }
      #tri { left: 0; clip-path: polygon(0 0, 100% 0, 0 100%); }
      #px { left: 100px; clip-path: polygon(50px 0, 100px 100px, 0 100px); }
      #pe { left: 200px; background: none; }
      #pe::before, #pe::after { content: ''; position: absolute; inset: 0; }
      #pe::before { clip-path: polygon(0 0, 100% 0, 100% 100%); background: radial-gradient(circle at 100% 0, #00f 20px, transparent 20px), linear-gradient(#f00, #f00); }
      #pe::after { clip-path: polygon(50% 0, 100% 0, 100% 50%); background: #0f0; mix-blend-mode: screen; }
      #eo { left: 300px; clip-path: polygon(evenodd, 0 0, 100% 0, 100% 100%, 0 100%, 0 0, 25% 25%, 75% 25%, 75% 75%, 25% 75%, 25% 25%); }
      #nz { left: 400px; clip-path: polygon(0 0, 100% 0, 100% 100%, 0 100%, 0 0, 25% 25%, 75% 25%, 75% 75%, 25% 75%, 25% 25%); }
      #c { left: 500px; clip-path: circle(30px at 50% 50%); }
      #e { left: 600px; clip-path: ellipse(50% 20px); }
      #pa { left: 700px; clip-path: path('M 0 0 L 100 0 L 0 100 Z'); }
      #pq { left: 800px; clip-path: path(evenodd, "M0 0H100V100H0Z M25 25H75V75H25Z"); }</style>
      <div id=tri></div><div id=px></div><div id=pe></div><div id=eo></div><div id=nz></div><div id=c></div><div id=e></div>
      <div id=pa></div><div id=pq></div>)");
    const auto at = [&](int x, int y) {
      SkBitmap b;
      b.allocN32Pixels(1000, 120);
      SkCanvas c(b);
      c.clear(SK_ColorWHITE);
      p.doc.DrawToCanvas(c);
      char hex[8];
      std::snprintf(hex, sizeof hex, "%06x", b.getColor(x, y) & 0xffffff);
      return std::string(hex);
    };
    check(p, "polygon() in percentages", at(10, 10) == "ff0000" && at(90, 90) == "ffffff");
    check(p, "polygon() in px", at(150, 80) == "ff0000" && at(105, 5) == "ffffff" && at(195, 5) == "ffffff");
    check(p, "on a ::before, over every background layer", at(295, 5) == "00ffff" && at(260, 30) == "ff0000" && at(220, 80) == "ffffff");
    check(p, "and a blended ::after", at(290, 30) == "ffff00" && at(230, 10) == "ff0000");
    check(p, "evenodd leaves a hole", at(350, 50) == "ffffff" && at(305, 50) == "ff0000");
    check(p, "nonzero fills it", at(450, 50) == "ff0000");
    check(p, "circle()", at(550, 50) == "ff0000" && at(575, 50) == "ff0000" && at(505, 5) == "ffffff" && at(585, 50) == "ffffff");
    check(p, "ellipse()", at(605, 50) == "ff0000" && at(650, 65) == "ff0000" && at(650, 25) == "ffffff");
    check(p, "path() in px from the box's corner", at(710, 10) == "ff0000" && at(790, 90) == "ffffff");
    check(p, "path() with evenodd", at(805, 5) == "ff0000" && at(850, 50) == "ffffff");
    p.js->eval("document.getElementById('tri').style.clipPath = 'polygon(100% 0, 100% 100%, 0 100%)'");
    check(p, "a script changes it", at(10, 10) == "ffffff" && at(90, 90) == "ff0000");
  },
  [] {
    // A transform on a box with a drop-shadow applies once.
    Page p(R"(<style>body { margin: 0; } body > * { position: absolute; top: 0; width: 20px; height: 40px; background: #f00;
        filter: drop-shadow(1px 2px 1px rgba(0, 0, 0, 0.5)); transform-origin: 50% 100%; }
      #f { left: 0; transform: perspective(40px) rotateX(180deg); }
      #t { left: 50px; transform: translateY(30px); }
      #s { left: 100px; transform: scaleY(-1); }
      #n { left: 150px; })</style>
      <div id=f></div><div id=t></div><div id=s></div><div id=n></div>)");
    const auto at = [&](int x, int y) {
      SkBitmap b;
      b.allocN32Pixels(200, 120);
      SkCanvas c(b);
      c.clear(SK_ColorWHITE);
      p.doc.DrawToCanvas(c);
      char hex[8];
      std::snprintf(hex, sizeof hex, "%06x", b.getColor(x, y) & 0xffffff);
      return std::string(hex);
    };
    check(p, "rotateX(180deg) flips it under its origin", at(10, 60) == "ff0000" && at(10, 20) == "ffffff");
    check(p, "translate moves it", at(60, 65) == "ff0000" && at(60, 10) == "ffffff");
    check(p, "scaleY(-1) flips it", at(110, 75) == "ff0000" && at(110, 20) == "ffffff");
    check(p, "with the shadow, in an rgba() colour", at(121, 50) == at(171, 20) && at(171, 20) != "ffffff" && at(171, 20) != "ff0000");
  },
  [] {
    // background-size, -position and -repeat as longhands, one per layer.
    Page p(R"(<style>body { margin: 0; } body > * { position: absolute; top: 0; width: 80px; height: 40px; background-color: #000; }
      #l { left: 0; background-image: linear-gradient(#ff0, #ff0), linear-gradient(90deg, #0f0 1px, transparent 1px);
        background-size: 2px 100%, 25% 100%; background-position: center, 0 0; background-repeat: no-repeat, repeat; }
      #s { left: 100px; background: linear-gradient(#f00, #f00) no-repeat #000; background-size: 10px 10px; }
      #o { left: 200px; background-size: 10px 10px; background: linear-gradient(#f00, #f00) no-repeat #000; })</style>
      <div id=l></div><div id=s></div><div id=o></div>)");
    const auto at = [&](int x, int y) {
      SkBitmap b;
      b.allocN32Pixels(300, 50);
      SkCanvas c(b);
      c.clear(SK_ColorWHITE);
      p.doc.DrawToCanvas(c);
      char hex[8];
      std::snprintf(hex, sizeof hex, "%06x", b.getColor(x, y) & 0xffffff);
      return std::string(hex);
    };
    check(p, "a line in the middle", at(40, 20) == "ffff00" && at(30, 20) == "000000" && at(10, 20) == "000000");
    check(p, "a grid that repeats", at(0, 20) == "00ff00" && at(20, 20) == "00ff00" && at(60, 20) == "00ff00");
    check(p, "a longhand after the shorthand sizes its layer", at(105, 5) == "ff0000" && at(115, 5) == "000000" && at(105, 15) == "000000");
    check(p, "the shorthand after a longhand resets it", at(250, 30) == "ff0000");
  },
  [] {
    // A slider's thumb and track from ::-webkit-slider-thumb and ::-webkit-slider-runnable-track.
    Page p(R"(<style>body { margin: 0; } input { position: absolute; left: 0; width: 200px; height: 8px; margin: 0; padding: 0; border: 0;
        appearance: none; background: #00f; }
      input::-webkit-slider-thumb { -webkit-appearance: none; width: 22px; height: 18px; background: #f00; border-radius: 4px; }
      #a { top: 20px; } #t { top: 60px; } #n { top: 100px; appearance: auto; }
      #t::-webkit-slider-runnable-track { height: 4px; background: #0f0; } div:has(.nothing) { color: red; })</style>
      <div><input id=a type=range min=0 max=100 value=0><input id=t type=range min=0 max=100 value=100><input id=n type=range min=0 max=100 value=0></div>)");
    p.doc.updateStyleAndLayout();
    const auto at = [&](int x, int y) {
      SkBitmap b;
      b.allocN32Pixels(220, 130);
      SkCanvas c(b);
      c.clear(SK_ColorWHITE);
      p.doc.DrawToCanvas(c);
      char hex[8];
      std::snprintf(hex, sizeof hex, "%06x", b.getColor(x, y) & 0xffffff);
      return std::string(hex);
    };
    check(p, "the page's thumb, its size", at(11, 24) == "ff0000" && at(11, 17) == "ff0000" && at(20, 31) == "ff0000" && at(24, 24) == "0000ff");
    check(p, "its corners", at(0, 15) != "ff0000");
    check(p, "the box is the track", at(100, 24) == "0000ff" && at(100, 19) == "ffffff");
    check(p, "a track of the page's", at(100, 64) == "00ff00" && at(100, 61) == "0000ff" && at(190, 64) == "ff0000");
    check(p, "without appearance: none, the thumb is glint's", at(8, 104) != "ff0000");
  },
  [] {
    // Forms: a page that answers submit itself.
    Page p("<style>form { position: absolute; left: 0; top: 0; } button { width: 50px; height: 20px; } input { width: 100px; height: 20px; }</style>"
           "<form id=f style='display:flex'><input id=n><button type=submit id=y>Yes</button><button type=button id=no>No</button></form>");
    p.js->eval("var log = []; f = document.getElementById('f'); f.addEventListener('submit', (e) => { e.preventDefault(); log.push('submit'); });"
               "document.getElementById('no').addEventListener('click', () => log.push('no')); n = document.getElementById('n'); n.value = 'abc'; n.focus(); n.select();");
    p.doc.updateStyleAndLayout();
    glint_key_press a; a.utf8[0] = 'x'; a.textOnly = true;
    p.doc.OnKeyDown(a);
    expect(p, "select() selects the text", "n.value", "x");
    glint_key_press k; k.vk = 0x0D;
    p.doc.OnKeyDown(k);
    expect(p, "Enter in a field submits", "log.join()", "submit");
    const auto y = p.el("y")->GetRECT(), no = p.el("no")->GetRECT();
    p.click(y.MW(), y.MH());
    p.click(no.MW(), no.MH());
    expect(p, "so does the submit button, not the other", "log.join()", "submit,submit,no");
    p.js->eval("document.getElementById('y').click()");
    expect(p, "or its click()", "log.length", "4");
    p.js->eval("document.getElementById('y').disabled = true");
    p.click(y.MW(), y.MH());
    expect(p, "a disabled one does not", "log.length", "4");
  },
  [] {
    // Keys: where they are on the keyboard, and which the page left alone.
    Page p("<input id=n><button id=b>B</button><div id=k tabindex=0>k</div>");
    p.js->eval("var log = []; window.addEventListener('keydown', (e) => { log.push(e.key + ' ' + e.code + (e.metaKey ? ' meta' : '')); if (e.code === 'KeyZ') e.preventDefault(); });");
    glint_key_press z; z.vk = 'Y'; std::snprintf(z.key, sizeof z.key, "y"); z.code = "KeyZ";   // a German keyboard
    check(p, "a key that was taken", p.doc.OnKeyDown(z));
    glint_key_press s; s.vk = ' '; std::snprintf(s.key, sizeof s.key, " "); s.code = "Space";
    check(p, "a key nobody wants is the host's", !p.doc.OnKeyDown(s));
    p.js->eval("document.getElementById('k').focus()");
    check(p, "also with a plain element focused", !p.doc.OnKeyDown(s));
    p.js->eval("document.getElementById('n').focus()");
    check(p, "a text field wants every key", p.doc.focusTakesText());
    glint_key_press m; m.vk = 'B'; std::snprintf(m.key, sizeof m.key, "b"); m.code = "KeyB"; m.ctrl = m.meta = true;
    p.js->eval("document.getElementById('n').blur()");
    p.doc.OnKeyDown(m);
    expect(p, "code is the key's place", "log[0] + ',' + log.at(-1)", "y KeyZ,b KeyB meta");
  },
  [] {
    // :focus-visible is for keys: a click leaves no ring, except on text fields.
    Page p("<style>div { width: 50px; height: 50px; } :focus-visible { opacity: .5; }</style><div id=a tabindex=0></div><div id=b tabindex=0></div><input id=n>");
    const auto seen = [&](const char* id) { p.doc.updateStyleAndLayout(); return static_cast<float>(p.el(id)->computedStyle.opacity) < 1.f; };
    const auto r = p.el("a")->GetRECT();
    p.click(r.MW(), r.MH());
    expect(p, "a click focuses", "document.activeElement.id", "a");
    check(p, "a click shows no ring", !seen("a"));
    glint_key_press tab; tab.vk = 0x09;
    p.doc.OnKeyDown(tab);
    check(p, "Tab does", seen("b") && !seen("a"));
    const auto n = p.el("n")->GetRECT();
    p.click(n.MW(), n.MH());
    check(p, "a field clicked does", seen("n"));
    p.click(r.MW(), r.MH());
    glint_key_press up; up.vk = 0x26;
    p.doc.OnKeyDown(up);
    check(p, "and any key after the click", seen("a"));
  },
  [] {
    // A theme switch: labels around hidden radios.
    Page p(R"(<style>body { margin: 0; } .t { display: flex; } label { position: relative; display: grid; place-items: center; width: 40px; height: 20px; }
      input { position: absolute; opacity: 0; pointer-events: none; } label:has(:checked) { opacity: .5; } input:checked { left: 1px; }</style>
      <div class=t><label id=l1><input type=radio name=t value=day>D</label><label id=l2><input type=radio name=t value=auto checked>A</label><label id=l3><input type=radio name=t value=night>N</label></div>)");
    const auto lit = [&] {
      p.doc.updateStyleAndLayout();
      std::string s;
      for (const char* id : { "l1", "l2", "l3" }) s += static_cast<float>(p.el(id)->computedStyle.opacity) < 1.f ? '1' : '0';
      return s;
    };
    p.js->eval("var log = []; for (const i of document.querySelectorAll('input')) i.addEventListener('change', () => log.push(i.value + i.checked));");
    check(p, ":has(:checked) from the markup", lit() == "010");
    p.click(100.f, 10.f);
    check(p, "a click on the label moves it", lit() == "001");
    expect(p, "and says change once", "log.join()", "nighttrue");
    p.js->eval("document.querySelector('[value=day]').checked = true");
    check(p, "so does a script", lit() == "100");
    expect(p, "the others let go", "[...document.querySelectorAll('input')].map(i => +i.checked).join('')", "100");
    p.click(100.f, 10.f);
    check(p, "and the label again", lit() == "001");
  },
  [] {
    Page p("<div id=a class='x y'><p>one</p><p class=k>two</p></div>");
    expect(p, "getElementById, identity", "document.getElementById('a') === document.querySelector('.x')", "true");
    expect(p, "querySelectorAll", "document.querySelectorAll('p').map(e => e.textContent).join()", "one,two");
    expect(p, "classList", "var a = document.getElementById('a'); a.classList.toggle('y'); a.classList.add('z'); a.className", "x z");
    expect(p, "dataset", "a.dataset.fooBar = 3; a.getAttribute('data-foo-bar') + a.dataset.fooBar + a.dataset.no", "33undefined");
    expect(p, "closest, matches", "document.querySelector('.k').closest('#a') === a && a.matches('div.z') && !a.matches('p')", "true");
    expect(p, "innerHTML", "a.innerHTML = '<b>q</b><i>r</i>'; a.children.length + a.textContent", "2qr");
    expect(p, "null for no match", "document.getElementById('nope')", "null");
  },
  [] {
    Page p("<div id=a></div><div id=b></div>");
    expect(p, "create and append",
      "var $ = i => document.getElementById(i); var e = document.createElement('span'); e.id = 'n'; e.textContent = 'hi';"
      "$('a').appendChild(e); $('n') === e && e.isConnected && e.parentElement === $('a')", "true");
    expect(p, "move between parents", "$('b').appendChild(e); $('a').children.length + ',' + $('b').children.length", "0,1");
    expect(p, "remove keeps the element", "e.remove(); e.isConnected + e.textContent + (e.parentElement === null)", "falsehitrue");
    expect(p, "append again", "$('a').appendChild(e); $('n') === e", "true");
    expect(p, "insertBefore", "var f = document.createElement('i'); $('a').insertBefore(f, e); $('a').children[0] === f", "true");
    expect(p, "cleared children survive", "$('a').textContent = ''; e.textContent + e.isConnected", "hifalse");
    expect(p, "cycle throws", "var r; try { $('b').appendChild(f); f.appendChild($('b')); r = 'no' } catch (x) { r = x.name } r", "TypeError");
    p.js->pump();
    p.doc.updateStyleAndLayout();
  },
  [] {
    Page p("<style>.w { width: 50px; }</style><div id=a style='position:absolute;left:10px;top:20px;width:100px;height:40px'></div>");
    expect(p, "getBoundingClientRect", "var a = document.getElementById('a'); var r = a.getBoundingClientRect(); [r.left, r.top, r.width, r.height].join()", "10,20,100,40");
    expect(p, "style write lays out", "a.style.width = '60px'; a.getBoundingClientRect().width + a.style.width", "6060px");
    expect(p, "clearing a style falls back to CSS", "a.classList.add('w'); a.style.width = ''; a.getBoundingClientRect().width", "50");
    expect(p, "clearing one style keeps the others from markup", "a.style.left + a.getBoundingClientRect().left", "10px10");
  },
  [] {
    Page p("<div id=o style='position:absolute;left:0;top:0;width:100px;height:100px'>"
           "<div id=i style='width:50px;height:50px'></div></div>");
    p.js->eval("var log = []; var $ = i => document.getElementById(i);"
               "for (const t of ['pointerdown', 'pointerup', 'click']) $('i').addEventListener(t, e => log.push(t + e.clientX));"
               "$('o').addEventListener('click', e => log.push('o' + e.target.id));"
               "document.addEventListener('click', e => log.push('doc'));"
               "window.addEventListener('click', e => log.push('win'), { once: true });");
    p.click(10, 10);
    expect(p, "native events bubble to window", "log.join()", "pointerdown10,pointerup10,click10,oi,doc,win");
    p.js->eval("log = []; $('o').addEventListener('click', e => e.stopPropagation());");
    p.click(10, 10);
    expect(p, "stopPropagation", "log.join()", "pointerdown10,pointerup10,click10,oi");
    p.js->eval("log = []; $('i').addEventListener('click', () => $('i').remove());");
    p.click(10, 10);
    p.click(10, 10);
    expect(p, "listener removes its element", "log.join() + $('i')", "pointerdown10,pointerup10,click10,oi,oonull");
  },
  [] {
    Page p("<div style='display:flex; flex-direction:row; align-items:center'><input id=t type=range min=60 max=200 value=160><span>160</span></div>");
    p.js->evalToString("var t = document.getElementById('t'), heard = 0; t.addEventListener('input', () => heard++)");
    const auto r = p.doc.querySelectorAll("#t")[0]->GetRECT();
    check(p, "a slider without a width gets a browser's 129 x 16", r.W() == 129.f && r.H() == 16.f);
    expect(p, "a slider keeps the page's value", "t.value", "160");
    // 160 of 60..200, for a 16 px thumb in 129 px
    const auto thumb = p.doc.querySelectorAll("#t")[0]->mChildren[0]->mChildren[1]->GetRECT();
    check(p, "its thumb shows it", std::abs(thumb.L - r.L - 113.f * 100 / 140) < 1.f);
    glint_mouse_mod mod{};
    mod.L = true;
    p.doc.OnMouseDown(r.L + 100.f, r.MH(), mod);
    p.doc.OnMouseDrag(r.L + 20.f, r.MH(), -80.f, 0.f, mod);
    p.doc.OnMouseUp(r.L + 20.f, r.MH(), mod);
    expect(p, "dragging a slider moves it in whole steps", "t.value + ',' + (heard > 0)", "75,true");
    Page plain("<input id=d type=range>");
    expect(plain, "a bare slider is 0 to 100, in the middle", "document.getElementById('d').value", "50");
  },
  [] {
    Page p("<input id=r type=range min=0 max=100 value=20><select id=s><option>one</option><option>two</option></select>");
    expect(p, "input value", "var r = document.getElementById('r'), n = 0; r.addEventListener('input', () => n++); r.value = 40; r.value + ',' + n", "40,0");
    expect(p, "select value", "var s = document.getElementById('s'); s.value = 'two'; s.value", "two");
  },
  [] {
    Page p;
    p.js->eval("var log = []; setTimeout(() => log.push('b'), 12); setTimeout(() => log.push('a'), 2);"
               "var n = 0, iv = setInterval(() => { if (++n === 3) clearInterval(iv); }, 3);"
               "clearTimeout(setTimeout(() => log.push('x'), 1));"
               "requestAnimationFrame(() => log.push('f'));"
               "Promise.resolve().then(() => log.unshift('p'));");
    p.runFor(60);
    expect(p, "timers", "log[0] + log.filter(x => x !== 'f').join('') + n + log.includes('f')", "ppab3true");
    ++gChecks;
    if (p.js->nextDelayMs() >= 0) { ++gFailures; std::printf("FAIL  idle page schedules nothing\n"); }
    p.js->expose("twice", [](const std::string& s) { return s + s; });
    expect(p, "host function", "host.twice('ab')", "abab");
    ++gChecks;
    if (p.js->eval("null.x") || p.errors.find("TypeError") == std::string::npos) { ++gFailures; std::printf("FAIL  errors are reported\n"); }
  },
  [] {
    Page p("<div id=a></div>");
    p.js->eval("document.getElementById('a').addEventListener('click', () => {})");
    p.js.reset();
    p.click(5, 5);   // the element's listener outlives the runtime
    ++gChecks;
  },
  [] {
    Page p;
    float gain = 0.5f; int steps = 4; bool on = false; std::string name = "saw"; uint8_t byte = 0;
    std::atomic<float> cutoff{ 100.f }; std::atomic<bool> gate{ false };
    std::atomic<float> level{ 0.25f };
    p.js->share("gain", &gain); p.js->share("steps", &steps); p.js->share("on", &on); p.js->share("name", &name);
    p.js->share("byte", &byte); p.js->share("cutoff", &cutoff); p.js->share("gate", &gate);
    p.js->share("level", static_cast<const std::atomic<float>*>(&level));
    expect(p, "JS reads C++ variables", "[host.gain, host.steps, host.on, host.name, host.cutoff].join()", "0.5,4,false,saw,100");
    gain = 2.f; name = "sine"; cutoff = 300.f;
    expect(p, "JS sees C++ writes", "[host.gain, host.name, host.cutoff].join()", "2,sine,300");
    p.js->eval("host.gain = 0.25; host.steps += 3; host.on = true; host.name += '!'; host.cutoff *= 2; host.gate = true");
    check(p, "C++ sees JS writes", gain == 0.25f && steps == 7 && on && name == "sine!" && cutoff == 600.f && gate);
    p.js->eval("host.byte = 999; host.steps = NaN");
    check(p, "integers clamp, NaN is 0", byte == 255 && steps == 0);
    expect(p, "wrong type throws", TRY("host.gain = 'loud'"), "TypeError");
    expect(p, "const variable is read-only", TRY("host.level = 1") " + host.level", "TypeError0.25");
    check(p, "rejected writes change nothing", gain == 0.25f && level == 0.25f);
    expect(p, "shared names enumerate", "Object.keys(host).includes('gain')", "true");
    int other = 9;
    p.js->share("steps", &other);
    expect(p, "sharing a name again replaces it", "host.steps", "9");
    p.js->eval("var getGain = Object.getOwnPropertyDescriptor(host, 'gain').get");
    p.js->unshare("gain");
    expect(p, "unshare removes the variable", "'gain' in host", "false");
    expect(p, "a kept getter throws after unshare", TRY("getGain()"), "ReferenceError");

    std::atomic<bool> stop{ false };
    std::thread audio([&] { while (!stop) cutoff.store(cutoff.load() == 1.f ? 2.f : 1.f); });
    expect(p, "atomic written by another thread",
      "var ok = true; for (let i = 0; i < 20000; i++) { const v = host.cutoff; ok = ok && (v === 1 || v === 2 || v === 600); } ok", "true");
    stop = true;
    audio.join();
  },
  [] {
    Page p;
    std::vector<float> scope(8, 0.f);
    const std::vector<int16_t> table{ 1, 2, 3 };
    p.js->shareBuffer("scope", scope.data(), scope.size());
    p.js->shareBuffer("table", table.data(), table.size());
    scope[3] = 0.5f;
    expect(p, "buffer type and contents", "[host.scope.constructor.name, host.scope.length, host.scope[3]].join()", "Float32Array,8,0.5");
    p.js->eval("var s = host.scope, part = s.subarray(4); s[0] = 7; part[1] = 9");
    check(p, "no copy, JS to C++", scope[0] == 7.f && scope[5] == 9.f);
    scope[1] = 3.f;
    expect(p, "no copy, C++ to JS", "s[1] + ',' + (host.scope === s)", "3,true");
    expect(p, "const buffer reads", "host.table.constructor.name + host.table.join()", "Int16Array1,2,3");
    p.js->eval("host.table[0] = 5; try { host.table.fill(5) } catch {}");
    check(p, "const buffer can't be written", table[0] == 1 && table[2] == 3);
    expect(p, "buffer can't be moved away", TRY("s.buffer.transfer()") " + s.length", "TypeError8");
    p.js->unshare("scope");
    std::vector<float>().swap(scope);
    expect(p, "kept views are empty after unshare", "s.length + ',' + s[0] + ',' + part.length + ',' + ('scope' in host)", "0,undefined,0,false");
    p.js->shareBuffer("table", table.data(), 2);
    expect(p, "sharing a buffer again replaces it", "host.table.length", "2");
    std::vector<float> none;
    p.js->shareBuffer("none", none.data(), 0);
    expect(p, "empty buffer", "host.none.length", "0");
  },
  [] {
    Page p;
    p.js->eval("var count = 3; let mode = 'poly'; const cfg = { osc: { mix: 0.5, on: true }, list: [4, 5] };");
    check(p, "C++ reads JS variables", p.js->get<int>("count") == 3 && p.js->get<std::string>("mode") == "poly"
      && p.js->get<double>("cfg.osc.mix") == 0.5 && p.js->get<bool>("cfg.osc.on") == true && p.js->get<float>("cfg.list[1]") == 5.f);
    p.js->eval("count++");
    check(p, "reads are live", p.js->get<int>("count") == 4);
    check(p, "missing or wrong type is empty", !p.js->get<int>("nope") && !p.js->get<int>("cfg.no.no") && !p.js->get<int>("mode")
      && !p.js->get<int>("cfg."));
    const bool ok = p.js->set("mode", "mono") && p.js->set("cfg.osc.mix", 0.75f) && p.js->set("cfg.osc.on", false) && p.js->set("fresh", 12);
    check(p, "set succeeds", ok);
    expect(p, "JS sees set", "[mode, cfg.osc.mix, cfg.osc.on, fresh].join()", "mono,0.75,false,12");
    ++gChecks;
    if (p.js->set("cfg", 1) || p.errors.find("TypeError") == std::string::npos) { ++gFailures; std::printf("FAIL  set on a const reports\n"); }
  },
  [] {
    Page p("<style>canvas { width: 40px; height: 20px; }</style><div><canvas id=c width=8 height=4></canvas></div>");
    const auto px = [&](const char* what, const char* code, const std::string& want) {
      p.js->eval("var c = document.getElementById('c'), g = c.getContext('2d');"
                 "c.width = 8; var at = (x, y) => [...g.getImageData(x, y, 1, 1).data].join();");
      expect(p, what, code, want);
    };
    px("canvas size", "c.width + ',' + c.height + ',' + c.clientWidth + ',' + (c.getContext('2d') === g) + ',' + c.getContext('webgl')", "8,4,40,true,null");
    px("fillRect, clearRect", "g.fillStyle = '#ff8000'; g.fillRect(0, 0, 8, 4); g.clearRect(4, 0, 4, 4); at(1, 1) + ' ' + at(5, 1)", "255,128,0,255 0,0,0,0");
    px("setting width clears and resets", "g.fillStyle = 'red'; g.fillRect(0, 0, 8, 4); c.width = 8; at(1, 1) + g.fillStyle", "0,0,0,0#000000");
    px("globalAlpha", "g.globalAlpha = 0.5; g.fillStyle = '#ffffff'; g.fillRect(0, 0, 8, 4); at(1, 1)", "255,255,255,128");
    px("gradient", "var f = g.createLinearGradient(0, 0, 8, 0); f.addColorStop(0, '#000'); f.addColorStop(1, '#fff'); g.fillStyle = f; g.fillRect(0, 0, 8, 4);"
                   "var l = +at(0, 0).split(',')[0], r = +at(7, 0).split(',')[0]; l < 30 && r > 225 && g.fillStyle === f", "true");
    px("path, clip, save and restore", "var o = new Path2D(); o.moveTo(0, 0); o.lineTo(4, 0); o.lineTo(4, 4); o.lineTo(0, 4); o.closePath();"
       "g.save(); g.clip(o); g.fillStyle = '#00f'; g.fillRect(0, 0, 8, 4); g.restore(); at(2, 2) + ' ' + at(6, 2) + g.fillStyle", "0,0,255,255 0,0,0,0#000000");
    px("the path is transformed as it is built", "g.beginPath(); g.save(); g.translate(4, 0); g.rect(0, 0, 4, 4); g.restore(); g.fill(); at(2, 2) + ' ' + at(6, 2)", "0,0,0,0 0,0,0,255");
    px("arc and stroke", "g.lineWidth = 2; g.strokeStyle = '#0f0'; g.beginPath(); g.moveTo(0, 2); g.lineTo(4, 2); g.stroke();"
       "g.beginPath(); g.arc(6, 2, 2, 0, Math.PI * 2); g.fill(); at(1, 1) + ' ' + at(6, 2) + ' ' + at(4, 0).split(',')[3].length", "0,255,0,255 0,0,0,255 2");
    px("putImageData, drawImage from a canvas outside the page", "var b = document.createElement('canvas'); b.width = 2; b.height = 2; var bg = b.getContext('2d');"
       "var im = bg.createImageData(2, 2); im.data.fill(255); im.data[0] = 9; bg.putImageData(im, 0, 0); g.drawImage(b, 3, 1);"
       "at(3, 1) + ' ' + at(4, 1) + ' ' + at(2, 1)", "9,255,255,255 255,255,255,255 0,0,0,0");
    px("text", "g.font = '600 12px Helvetica'; var w = g.measureText('MM').width; g.fillText('M', 0, 4);"
       "[w > 15 && w < 25, Array.from({ length: 8 }, (_, x) => +at(x, 2).split(',')[3]).some((v) => v > 0)].join()", "true,true");
    // The page shows it, scaled to its box
    p.js->eval("g.fillStyle = '#ff0000'; g.fillRect(0, 0, 8, 4)");
    SkBitmap shot;
    shot.allocPixels(SkImageInfo::Make(60, 40, kBGRA_8888_SkColorType, kPremul_SkAlphaType));
    SkCanvas sc(shot);
    sc.clear(SK_ColorBLACK);
    p.doc.DrawToCanvas(sc);
    check(p, "a canvas is drawn at its CSS size", shot.getColor(38, 18) == SK_ColorRED && shot.getColor(45, 10) == SK_ColorBLACK);
  },
  [] {
    // Styles a page of ours needs: variables, color-mix, ::before / ::after, grid.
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
    const auto size = [&](const char* what, const char* id, const std::string& want) {
      p.doc.updateStyleAndLayout();
      expect(p, what, ("var r = document.getElementById('" + std::string(id) + "').getBoundingClientRect(); [r.width, r.height].join()").c_str(), want);
    };
    const auto color = [&](const char* id) {
      const auto c = p.el(id)->computedStyle.backgroundColor.value;
      char t[32];
      std::snprintf(t, sizeof t, "%d,%d,%d,%d", c.R, c.G, c.B, c.A);
      return std::string(t);
    };
    size("var() and a var() in calc()", "v", "30,15");
    size("fallback", "v2", "12,32");
    size("min() and max()", "min", "3,4");
    check(p, "a color from a variable", color("v") == "255,0,0,255");
    check(p, "color-mix with an inherited override", color("mix") == "191,191,255,255");
    check(p, "color-mix with transparent keeps the hue", color("clear") == "0,255,0,128" || color("clear") == "0,255,0,127");
    const auto left = [&](const char* id) { return p.el(id)->mRect.L - p.el("track")->mRect.L; };
    check(p, "a variable from style=\"\" in calc with %", left("turn") == 56.f);
    p.js->eval("document.getElementById('turn').style.setProperty('--t', '1')");
    p.doc.updateStyleAndLayout();
    check(p, "setProperty('--t') moves it", left("turn") == 106.f);
    p.js->eval("document.getElementById('b').style.setProperty('--a', '#00ff00')");
    p.doc.updateStyleAndLayout();
    check(p, "and reaches the elements below", color("mix") == "191,255,191,255");
    p.js->eval("document.getElementById('b').style.setProperty('--a', '')");
    p.doc.updateStyleAndLayout();
    check(p, "removed, the class's value is back", color("mix") == "191,191,255,255");
    p.js->eval("document.getElementById('v').style.width = 'calc(var(--w) * 2)'");
    size("var() set as a style from JS", "v", "60,15");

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
    size("generated boxes don't count for :last-child", "y", "24,20");
    p.js->eval("var x = document.getElementById('x'); x.classList.add('on')");
    check(p, "a class adds ::after", kids("x") == "::before ::after " && p.el("x")->mChildren[1]->innerText == std::string("x"));
    p.js->eval("x.append(document.createElement('i')); x.insertBefore(document.createElement('b'), x.firstElementChild)");
    check(p, "children go between them", kids("x") == "::before b i ::after ");
    expect(p, "scripts don't see them", "[x.children.length, x.textContent, x.firstElementChild.tagName].join()", "2,,B");
    p.js->eval("x.textContent = 'hi'; x.classList.remove('on')");
    check(p, "after textContent and without the class", kids("x").find("::after") == std::string::npos && kids("x").find("::before") == 0);
  },
  [] {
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
  },
  [] {
    // A grid's min-content width: its tracks at their smallest; minmax(0, 1fr) gives none.
    Page p(R"(<style>body { margin: 0; } .g { display: grid; width: 300px; } .m { display: grid; grid-template-columns: minmax(0, 1fr) minmax(0, 1fr); gap: 8px; }
      .n { display: grid; grid-template-columns: 50px auto; } .w { height: 20px; width: 400px; } .s { height: 20px; width: 120px; })</style>
      <div class=g><div class=m id=m><div class=w></div><div></div></div></div>
      <div class=g style="grid-template-columns: min-content"><div class=n id=n><i></i><div class=s></div></div></div>)");
    check(p, "a grid of minmax(0, 1fr) fits the auto column", p.el("m")->mRect.W() == 300.f);
    check(p, "a grid's tracks at their least", p.el("n")->mRect.W() == 170.f);
  },
  [] {
    // env(): the safe-area insets are 0 here; else the fallback.
    Page p(R"(<style>body { margin: 0; } div { position: absolute; top: 0; left: 0; width: 100px; height: 10px; }
      #e { padding: max(10px, env(safe-area-inset-top)) env(safe-area-inset-right) 0 env(unknown, 7px); })</style><div id=e><i id=in></i></div>)");
    const auto& r = p.el("e")->mRect;
    const auto c = p.el("e")->getContent();
    check(p, "env() in padding", c.T - r.T == 10.f && c.L - r.L == 7.f && r.R - c.R == 0.f);
  },
  [] {
    // Siblings: a page puts an element back where it was.
    Page p("<div id=box><i id=a></i><i id=b></i><i id=c></i></div><div id=away></div>");
    expect(p, "next and previous", "const id = (e) => e ? e.id : 'null'; const b = document.getElementById('b');"
           "[id(b.nextSibling), id(b.previousSibling), id(b.nextElementSibling), id(b.previousElementSibling),"
           " id(document.getElementById('c').nextSibling), id(document.getElementById('a').previousSibling)].join()", "c,a,c,a,null,null");
    expect(p, "moved and back", "const next = b.nextSibling; document.getElementById('away').append(b);"
           "document.getElementById('box').insertBefore(b, next); [...document.getElementById('box').children].map((e) => e.id).join()", "a,b,c");
  },
  [] {
    // Named grid areas.
    Page p(R"(<style>body { margin: 0; } div { display: grid; width: 200px; grid-template-columns: 30px minmax(0, 1fr) 40px; gap: 10px;
        grid-template-areas: "switch set clear" "modes modes modes" "band band band"; }
      i { display: block; height: 10px; } #sw { grid-area: switch; } #cl { grid-area: clear; } #st { grid-area: set; }
      #mo { grid-area: modes; } #ba { grid-area: band; height: 20px; })</style>
      <div><i id=mo></i><i id=ba></i><i id=st></i><i id=cl></i><i id=sw></i></div>)");
    const auto box = [&](const char* id) {
      const auto& r = p.el(id)->mRect;
      char t[64];
      std::snprintf(t, sizeof t, "%g,%g %gx%g", r.L, r.T, r.W(), r.H());
      return std::string(t);
    };
    const std::string got = box("sw") + " " + box("st") + " " + box("cl") + " " + box("mo") + " " + box("ba");
    check(p, ("each in its area: " + got).c_str(), got == "0,0 30x10 40,0 110x10 160,0 40x10 0,20 200x10 0,40 200x20");
  },
  [] {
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
  },
  [] {
    // What a whole app's page and script need.
    Page p(R"(<style>
      body { margin: 0; --deep: 7px; } button { width: 50px; height: 20px; }
      .row { display: inline-flex; } .row i { width: 10px; height: 10px; }
      .now { outline: 2px solid #fff; } .wide { width: 80px; } .lit + p { height: 33px; } p { margin: 0; height: 5px; }
    </style>
    <select id=s><optgroup label=One><option value=a>A</option><option value=b selected>B</option></optgroup><option value=c>C</option></select>
    <div id=d>text</div><button id=b disabled>x</button><span class=row id=r><i></i><i id=i2></i></span>
    <svg id=v width=40 height=20 viewBox="0 0 40 20"><rect id=q x=10 y=0 width=10 height=20 fill=currentColor /></svg>
    <div id=c></div><p id=n></p>)");
    const auto is = [&](const char* what, const std::string& code) {
      expect(p, what, ("(() => { " + code + " })()").c_str(), "true");
    };
    is("select: option values and groups", "const s = document.getElementById('s'); if (s.value !== 'b') return false; s.value = 'c'; return s.selectedIndex === 2 && s.options.length === 3;");
    is("prepend goes before text", "const d = document.getElementById('d'), e = document.createElement('b'); d.prepend(e); return e.parentElement === d;");
    check(p, "before the text run", p.el("d")->mChildren.size() == 2 && std::string(p.el("d")->mChildren[0]->tagName()) == "b");
    is("insertAdjacentHTML", "const d = document.getElementById('d'); d.insertAdjacentHTML('beforeend', '<u id=z></u>'); return document.getElementById('z').parentElement === d;");
    is("getComputedStyle reads variables", "return getComputedStyle(document.body).getPropertyValue('--deep').trim() === '7px';");
    is("a disabled button", "return document.getElementById('b').disabled && document.querySelector(':disabled') === document.getElementById('b');");
    is("shapes in inline svg have boxes", "const v = document.getElementById('v').getBoundingClientRect(), q = document.getElementById('q').getBoundingClientRect(); return q.left - v.left === 10 && q.width === 10;");
    check(p, "inline-flex lays out a row", p.el("i2")->mRect.L - p.el("r")->mRect.L == 10.f);
    // setClass(): reflow only for classes that need it.
    p.doc.updateStyleAndLayout();
    const auto layouts = [&](const char* code) {
      const auto before = glint_perf().layoutPasses;
      p.js->eval(code);
      p.doc.updateStyleAndLayout();
      return static_cast<int>(glint_perf().layoutPasses - before);
    };
    check(p, "a class that repaints costs no layout", layouts("document.getElementById('c').classList.add('now')") == 0);
    check(p, "a class that resizes lays out", layouts("document.getElementById('c').classList.add('wide')") == 1 && p.el("c")->mRect.W() == 80.f);
    check(p, "a class that resizes a sibling lays out", layouts("document.getElementById('c').classList.add('lit')") == 1 && p.el("n")->mRect.H() == 33.f);
  },
  [] {
    // glint's windows start as a flex column; a page's sections must not shrink into it.
    Page p("");
    p.doc.mCanvas.style.display = "flex";
    p.doc.mCanvas.style.flexDirection = "column";
    glint_html_use_as_page(p.doc);
    glint_html_load_string(p.doc, "<style>div { height: 5000px; }</style><div id=a></div><div id=b></div>");
    p.doc.updateStyleAndLayout();
    check(p, "a long page scrolls, its sections don't collide", p.el("a")->mRect.H() == 5000.f && p.el("b")->mRect.T >= p.el("a")->mRect.B);
    glint_style::sCssFlexDefaults = false;
  },
  [] {
    // The end of a capture reaches pages that listen for nothing else.
    Page p(R"(<style>body { margin: 0; } div { width: 50px; height: 50px; } i { display: block; width: 50px; height: 50px; }</style>
      <div id=a><i id=in></i></div><div id=b></div>)");
    p.js->eval(R"(var log = []; const a = document.getElementById('a');
      a.addEventListener('pointerdown', (e) => a.setPointerCapture(e.pointerId));
      a.addEventListener('lostpointercapture', () => log.push('lost ' + a.hasPointerCapture(1)));)");
    glint_mouse_mod mod{};
    mod.L = true;
    const auto drag = [&] { p.doc.OnMouseDown(10, 10, mod); p.doc.OnMouseDrag(10, 80, 0, 70, mod); p.doc.OnMouseUp(10, 80, mod); };
    drag();
    expect(p, "lostpointercapture without a pointerup listener", "log.join()", "lost false");
    p.js->eval("a.addEventListener('pointerup', () => log.push('up'));");
    drag();
    expect(p, "pointerup comes before it, each once", "log.join()", "lost false,up,lost false");
    p.js->eval("document.getElementById('in').addEventListener('pointerup', (e) => e.stopPropagation());");
    drag();
    expect(p, "also when a child stops the pointerup", "log.join()", "lost false,up,lost false,lost false");
  },
  [] {
    // A capture taken away (the OS, a modal) cancels the pointer.
    Page p("<style>body { margin: 0; } div { width: 50px; height: 50px; }</style><div id=a></div>");
    p.js->eval(R"(var log = []; const a = document.getElementById('a');
      a.addEventListener('pointerdown', (e) => a.setPointerCapture(e.pointerId));
      for (const t of ['pointercancel', 'lostpointercapture']) a.addEventListener(t, (e) => log.push(t + ' ' + e.pointerId));)");
    glint_mouse_mod mod{};
    mod.L = true;
    p.doc.OnMouseDown(10, 10, mod);
    p.doc.OnMouseCaptureLost();
    expect(p, "pointercancel, then lostpointercapture", "log.join()", "pointercancel 1,lostpointercapture 1");
  },
  [] {
    // offsetX/Y from the padding box of the target; detail counts the clicks.
    Page p(R"(<style>body { margin: 0; } #a { margin: 20px 0 0 30px; width: 60px; height: 40px; border: 5px solid; padding: 3px; }
      #s { overflow: auto; height: 100px; } #s div { height: 300px; }</style>
      <div id=a tabindex=0></div><button id=b tabindex=0>b</button><div id=s><div id=in></div></div>)");
    p.js->eval(R"(var log = []; const a = document.getElementById('a');
      a.addEventListener('mousedown', (e) => log.push('down ' + e.offsetX + ' ' + e.offsetY));
      for (const t of ['click', 'dblclick']) a.addEventListener(t, (e) => log.push(t + ' ' + e.detail + ' ' + e.offsetX));
      document.getElementById('b').addEventListener('click', (e) => log.push('b ' + e.detail));
      document.getElementById('in').addEventListener('click', (e) => log.push('in ' + e.offsetY));)");
    p.click(40, 30);
    p.click(40, 30);
    expect(p, "offsets and detail", "log.join()", "down 5 5,click 1 5,down 5 5,click 2 5,dblclick 2 5");
    p.js->eval("log = []; document.getElementById('b').click(); document.getElementById('b').focus();");
    glint_key_press enter;
    enter.vk = 0x0D;
    p.doc.OnKeyDown(enter);
    expect(p, "0 from a script and from the keyboard", "log.join()", "b 0,b 0");
    p.js->eval("log = []; document.getElementById('s').scrollTop = 50;");
    const float top = p.el("s")->GetPaintRECT().T;
    p.click(10, top + 10);
    expect(p, "in a scrolled box", "log.join()", "in 60");
  },
  [] {
    // Right-click (ctrl-click on macOS) says contextmenu, not click; it can be cancelled.
    Page p("<style>body { margin: 0; } div { width: 50px; height: 50px; }</style><div id=a></div>");
    p.js->eval(R"(var log = [], stop = false; const a = document.getElementById('a');
      for (const t of ['mousedown', 'mouseup', 'click', 'contextmenu'])
        a.addEventListener(t, (e) => { log.push(t + ' ' + e.button + (e.cancelable ? '' : ' fixed')); if (stop && t === 'contextmenu') e.preventDefault(); });)");
    glint_mouse_mod right{};
    right.R = true;
    p.doc.OnMouseDown(10, 10, right);
    right.R = false;   // macOS says which button went up only by its call
    p.doc.OnMouseUp(10, 10, right);
    expect(p, "right-click", "log.join()", "mousedown 2,contextmenu 2,mouseup 2");
#ifdef __APPLE__
    p.js->eval("log = []; stop = true");
    glint_mouse_mod ctrl{};
    ctrl.L = ctrl.C = true;
    p.doc.OnMouseDown(10, 10, ctrl);
    p.doc.OnMouseUp(10, 10, ctrl);
    expect(p, "ctrl-click on macOS", "log.join()", "mousedown 0,contextmenu 2,mouseup 0");
#endif
    p.js->eval("log = []");
    p.click(10, 10);
    expect(p, "a left click after it", "log.join()", "mousedown 0,mouseup 0,click 0");
  },
  [] {
    // keypress for keys that type and for Enter, after keydown, unless that was prevented.
    Page p("<input id=i type=text>");
    p.js->eval(R"(var log = [];
      window.addEventListener('keydown', (e) => { if (e.key === 'x') e.preventDefault(); });
      window.addEventListener('keypress', (e) => { log.push(e.key + ' ' + e.target.tagName); if (e.key === 'q') e.preventDefault(); });)");
    const auto press = [&](int vk, const char* text, bool ctrl = false) {
      glint_key_press k;
      k.vk = vk;
      k.ctrl = ctrl;
      std::snprintf(k.key, sizeof k.key, "%s", text);
      p.doc.OnKeyDown(k);
      if (p.doc.mKeyPrevented) return;
      glint_key_press t;
      std::snprintf(t.utf8, sizeof t.utf8, "%s", text);
      t.textOnly = true;
      p.doc.OnKeyDown(t);
    };
    press('A', "a");
    press(0x0D, "\r");
    press(0x25, "");
    press('X', "x");
    press('C', "c", true);
    expect(p, "keys that type, and Enter", "log.join()", "a BODY,Enter BODY");
    p.js->eval("log = []; document.getElementById('i').focus();");
    press('B', "b");
    press('Q', "q");
    expect(p, "in a field; preventDefault keeps the text out", "log.join() + ' ' + document.getElementById('i').value", "b INPUT,q INPUT b");
  },
  [] {
    // window resize when the view's size changes.
    Page p;
    p.js->eval("var log = []; window.addEventListener('resize', () => log.push(innerWidth + 'x' + innerHeight));");
    p.js->mediaChanged();
    const glint_rect r(0, 0, 640.f, 480.f);
    p.doc.mCanvas.mRect = p.doc.mCanvas.mPaintRECT = r;
    p.doc.mCanvas.mParentW = 640.f;
    p.doc.mCanvas.mParentH = 480.f;
    p.doc.mLayoutDirty = true;
    p.js->mediaChanged();
    p.js->mediaChanged();
    expect(p, "resize, once per size", "log.join()", "640x480");
  },
  [] {
    // macOS sends a key, then its text. A page gets one keydown with both.
    Page p("<input id=i type=text>");
    p.js->eval(R"(var log = [], stop = false;
      window.addEventListener('keydown', (e) => { log.push(e.key + ' ' + e.code + (e.repeat ? ' again' : '')); if (stop) e.preventDefault(); });
      window.addEventListener('keyup', (e) => log.push('up ' + e.key));)");
    const auto press = [&](int vk, const char* text, bool repeat = false) {
      glint_key_press k;
      k.vk = vk;
      k.repeat = repeat;
      std::snprintf(k.key, sizeof k.key, "%s", text);
      p.doc.OnKeyDown(k);
      if (p.doc.mKeyPrevented) return;
      glint_key_press t;
      std::snprintf(t.utf8, sizeof t.utf8, "%s", text);
      t.textOnly = true;
      p.doc.OnKeyDown(t);
    };
    press('F', "f");
    press('5', "%");
    press(' ', " ");
    press('F', "f", true);
    glint_key_press up;
    up.vk = 'F';
    std::snprintf(up.key, sizeof up.key, "f");
    p.doc.OnKeyUp(up);
    expect(p, "one keydown per key, with key and code", "log.join()", "f KeyF,% Digit5,  Space,f KeyF again,up f");
    p.js->eval("log = []; document.getElementById('i').focus();");
    press('A', "a");
    expect(p, "a field gets the text once", "document.getElementById('i').value + log.length", "a1");
    p.js->eval("stop = true;");
    press('B', "b");
    expect(p, "preventDefault keeps the text out", "document.getElementById('i').value", "a");
  },
  [] {
    // A text field says input for each key and change when it is done.
    Page p("<input id=n type=number value=120><input id=t type=text>");
    p.js->eval(R"(var log = []; for (const id of ['n', 't']) for (const type of ['input', 'change'])
      document.getElementById(id).addEventListener(type, (e) => log.push(type + ' ' + e.target.value));
      // a page that clamps what it is given
      document.getElementById('n').addEventListener('change', (e) => { e.target.value = String(Math.max(20, e.target.value)); });)");
    const auto key = [&](int vk) { glint_key_press k; k.vk = vk; p.doc.OnKeyDown(k); };
    const auto type = [&](const char* s) {
      for (; *s; ++s) { glint_key_press k; k.utf8[0] = *s; k.textOnly = true; p.doc.OnKeyDown(k); }
    };
    p.js->eval("document.getElementById('n').focus()");
    key(0x23); key(0x08); key(0x08); key(0x08);
    type("98");
    expect(p, "typing says input only", "log.join()", "input 12,input 1,input ,input 9,input 98");
    p.js->eval("log = []");
    key(0x0D);
    expect(p, "Enter says change", "log.join()", "change 98");
    key(0x0D);
    p.js->eval("document.getElementById('t').focus()");
    expect(p, "nothing new: no change", "log.join()", "change 98");
    p.js->eval("log = []");
    type("a");
    p.js->eval("document.getElementById('n').focus()");
    expect(p, "leaving a field says change", "log.join()", "input a,change a");
    p.js->eval("log = []");
    key(0x08); key(0x08); type("5");
    p.js->eval("log = []");
    key(0x26);
    expect(p, "an arrow key says both", "log.join()", "input 6,change 6");
    p.js->eval("document.getElementById('n').value = '4'");
    key(0x23); key(0x08); type("5");
    p.js->eval("log = []; document.getElementById('t').focus()");
    expect(p, "the page can correct it", "log.join() + ' ' + document.getElementById('n').value", "change 5 20");
  },
  [] {
    // A number field's arrows step it within min and max.
    Page p(R"(<style>body { margin: 0; } input { position: absolute; left: 0; width: 100px; height: 24px; padding: 0; border: 0; font-size: 12px; }
      #n { top: 0; } #f { top: 40px; appearance: textfield; })</style>
      <input id=n type=number min=0 max=8 step=2 value=4><input id=f type=number value=1>)");
    p.js->eval(R"(var log = []; for (const type of ['input', 'change'])
      document.getElementById('n').addEventListener(type, (e) => log.push(type + ' ' + e.target.value));)");
    p.click(95, 5);
    expect(p, "the up arrow", "log.join()", "input 6,change 6");
    p.click(95, 5); p.click(95, 5);
    expect(p, "not over max", "document.getElementById('n').value", "8");
    p.click(95, 20);
    expect(p, "the down arrow", "document.getElementById('n').value", "6");
    p.click(95, 45);
    expect(p, "appearance: textfield has none", "document.getElementById('f').value", "1");
    SkBitmap b;
    b.allocN32Pixels(100, 70);
    SkCanvas c(b);
    c.clear(SK_ColorWHITE);
    p.doc.DrawToCanvas(c);
    bool drawn = false, plain = true;
    for (int y = 2; y < 22; ++y) for (int x = 86; x < 96; ++x) drawn |= b.getColor(x, y) != b.getColor(50, 10);
    for (int y = 42; y < 62; ++y) for (int x = 86; x < 96; ++x) plain &= b.getColor(x, y) == b.getColor(50, 50);
    check(p, "they are drawn", drawn && plain);
  },
  [] {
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
  },
  [] {
    // :focus-visible is for the keyboard: not after a click (or a page's
    // focus() during one).
    Page p(R"(<style>body { margin: 0; } button, input { position: absolute; left: 0; width: 100px; height: 20px; outline: none; border: 0; padding: 0; }
      #b { top: 0; } #c { top: 40px; } #d { position: absolute; top: 120px; width: 100px; height: 20px; }
      :focus-visible { opacity: 0.5; }</style>
      <button id=b>b</button><button id=c>c</button><div id=d></div>)");
    const auto ring = [&] {
      p.doc.updateStyleAndLayout();
      std::string on;
      for (const char* id : { "b", "c" }) if (static_cast<float>(p.el(id)->computedStyle.opacity) < 0.9f) on += id;
      return on;
    };
    const auto key = [&](int vk) { glint_key_press k; k.vk = vk; p.doc.OnKeyDown(k); };
    p.click(50, 10);
    check(p, "a click shows no focus ring", p.doc.getFocusedNode() == p.el("b") && ring().empty());
    key(0x27);
    check(p, "an arrow key shows it", ring() == "b");
    p.click(50, 10);
    check(p, "a click on the same button hides it", ring().empty());
    p.js->eval("document.getElementById('d').addEventListener('pointerdown', () => document.getElementById('b').focus())");
    p.click(50, 130);
    check(p, "focus() from a click doesn't", ring().empty());
  },
  [] {
    // text-align moves a line of text and inline elements together.
    Page p(R"(<style>body { margin: 0; } div { width: 200px; line-height: 20px; } i { display: inline-block; width: 30px; height: 10px; }</style>
      <div id=n>12 <i id=n1></i></div><div id=m style="text-align: center">12 <i id=m1></i></div><div id=r style="text-align: right">12 <i id=r1></i></div>)");
    const auto x = [&](const char* id) { return p.el(id)->mRect.L; };
    const float used = x("n1") + 30.f;
    check(p, "a mixed line at the left stays", used > 30.f && used < 100.f);
    check(p, "a mixed line is centred", std::abs(x("m1") + 30.f - (200.f + used) / 2) < 1.5f);
    check(p, "a mixed line at the right ends there", std::abs(x("r1") + 30.f - 200.f) < 1.5f);
  },
  [] {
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
      const auto right = p.js->evalToString("String(Math.round(document.getElementById('a').getBoundingClientRect().right))");
      check(p, ("a wheel shows its right edge" + name + " " + right).c_str(), right == "800");
      check(p, ("and it scrolled there" + name).c_str(), p.js->evalToString("String(document.body.scrollLeft)") == "300");
      glint_style::sCssFlexDefaults = false;
    }
  },
  [] {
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
  },
  [] {
    // A page's rem is 16px, unless its root says otherwise.
    for (const auto& [root, want] : { std::pair{ "", 160.f }, std::pair{ ":root { font-size: 10px; }", 100.f } })
    {
      Page p("");
      glint_html_use_as_page(p.doc);
      glint_html_load_string(p.doc, (std::string("<style>") + root + " body { margin: 0; } div { width: 10rem; height: 1rem; }</style><div id=a></div>").c_str());
      p.doc.updateStyleAndLayout();
      check(p, (std::string("rem with '") + root + "'").c_str(), p.el("a")->mRect.W() == want && p.el("a")->mRect.H() == want / 10.f);
      glint_style::sCssFlexDefaults = false;
    }
  },
  [] {
    // A line with an emoji is as tall as the emoji font's line, as in browsers.
    // Only where the emoji's font has a taller line than the text's font.
    // Each line on a page of its own, at y = 0: stacked, their fractional tops
    // round their heights differently.
    const auto height = [](const char* text) {
      Page p((std::string("<style>body { margin: 0; } b { display: block; font: 20px Arial; line-height: normal; }</style><b id=x>") + text + "</b>").c_str());
      p.doc.updateStyleAndLayout();
      return p.el("x")->mRect.H();
    };
    const float t = height("Ab"), e = height("\xF0\x9F\x8E\xB2"), m = height("A\xF0\x9F\x8E\xB2");
    Page p;
    const auto mgr = glint_font_registry::systemFontMgr();
    const auto emoji = mgr ? sk_sp<SkTypeface>(mgr->matchFamilyStyleCharacter(nullptr, SkFontStyle(), nullptr, 0, 0x1F3B2)) : nullptr;
    SkFontMetrics em{};
    if (emoji && emoji->unicharToGlyph(0x1F3B2) != 0) SkFont(emoji, 20.f).getMetrics(&em);
    const float emojiLine = -em.fAscent + em.fDescent + std::max(0.f, em.fLeading);
    if (emojiLine <= t + 2.f) std::printf("skipped  an emoji's line: no emoji font with a taller line (%.1f, text %.1f)\n", emojiLine, t);
    else
    {
      char got[160];
      std::snprintf(got, sizeof got, "an emoji's line is taller: text %.1f, emoji %.1f, mixed %.1f, emoji font's line %.1f", t, e, m, emojiLine);
      check(p, got, e > t + 2.f && m == e);
    }
  },
  [] {
    // position: fixed: out of the flow, against the window, and stays there when the page scrolls.
    Page p("");
    glint_html_use_as_page(p.doc);
    glint_html_load_string(p.doc, R"(<style>body { margin: 0; } #long { height: 2000px; } #in { position: relative; height: 100px; }
      #a { position: fixed; inset: 10px 20px; display: grid; grid-template-rows: auto minmax(0, 1fr) auto; }
      #b { position: fixed; left: 0; right: 0; bottom: 0; height: 100px; background: #f00; transform: translateY(calc(100% - 30px)); }
      #c { position: fixed; top: 5px; left: 5px; width: 50px; height: 20px; })</style>
      <div id=long></div><div id=a><i>top</i><i id=mid>mid</i><i>bottom</i></div><div id=b></div><div id=in><div id=c></div></div>)");
    const auto rects = [&] {
      p.doc.updateStyleAndLayout();
      return p.js->evalToString("['a', 'c', 'in'].map((id) => { const r = document.getElementById(id).getBoundingClientRect(); return [r.left, r.top, r.width, r.height].join(' '); }).join(', ')");
    };
    const auto at = [&](int x, int y) {
      SkBitmap b;
      b.allocN32Pixels(800, 600);
      SkCanvas c(b);
      c.clear(SK_ColorWHITE);
      p.doc.DrawToCanvas(c);
      return b.getColor(x, y) & 0xffffff;
    };
    check(p, ("against the window, out of the flow: " + rects()).c_str(), rects() == "20 10 760 580, 5 5 50 20, 0 2000 800 100");
    check(p, "a drawer at the bottom, moved by its transform", at(400, 580) == 0xff0000 && at(400, 560) == 0xffffff);
    p.doc.OnMouseWheel(400, 300, 0.f, 500.f, glint_mouse_mod{});
    check(p, ("and after a scroll: " + rects()).c_str(), rects() == "20 10 760 580, 5 5 50 20, 0 1500 800 100");
    check(p, "the drawer too", at(400, 580) == 0xff0000 && at(400, 560) == 0xffffff);
    glint_style::sCssFlexDefaults = false;
  },
  [] {
    // Scrolled to the right, then a window wider than the page: back in the middle.
    Page p("");
    glint_html_use_as_page(p.doc);
    glint_html_load_string(p.doc, "<style>body { width: 1100px; padding: 12px 16px; margin: 0 auto; box-sizing: border-box; } div { height: 900px; } #v { height: 50vh; }</style><div id=a></div><div id=v></div>");
    p.doc.updateStyleAndLayout();
    p.doc.OnMouseWheel(400, 300, 5000.f, 0.f, glint_mouse_mod{});
    const auto at = [&] {
      p.doc.updateStyleAndLayout();
      return p.js->evalToString("document.body.scrollLeft + ' ' + document.body.scrollWidth + ' ' + document.getElementById('a').getBoundingClientRect().left");
    };
    check(p, ("scrolled right " + at()).c_str(), at() == "300 1100 -284");
    // as glint_view_base::updateDocumentBounds()
    p.doc.mCanvas.mRect = p.doc.mCanvas.mPaintRECT = glint_rect(0, 0, 1400.f, 800.f);
    p.doc.mCanvas.mParentW = 1400.f;
    p.doc.mCanvas.mParentH = 800.f;
    p.doc.mLayoutDirty = true;
    check(p, ("widened, the page is in the middle " + at()).c_str(), at() == "0 1400 166");
    check(p, ("vh follows the window " + std::to_string(p.el("v")->mRect.H())).c_str(), p.el("v")->mRect.H() == 400.f);
    glint_style::sCssFlexDefaults = false;
  },
  [] {
    // Web fonts, packed as pages carry them. This one's A is 3 em wide.
    static const char* woff2 =
      "d09GMgABAAAAAAFUAAoAAAAAAqgAAAEMAAEAAAAAAAAAAAAAAAAAAAAAAAAAAAAABmAAPAowRAE2AiQDDAsIAAQgBXgHKBsFAgCeBU7ZPDqkU7"
      "TyclmQUcQPH5wzHt7G2Pt3h2o0WZdk1j27JnLRdS8Z1iGDOLgdYg4o9ZvkBgdJxlGgCQUyiCw2wQkQ/v/G8USD+LU8qA36er4/4IDn6w3bjsUn"
      "yuPHRrliLGoUhgGYboUes7nn3+QerwCAHpCQ0S4LtCtGUKkISY/Z/8kr7xUAZFCJhGrUAwoIRClR0cBn98VLX3j5GS9AIFj6urRp4o/IP/B9Lw"
      "Tq1tILsgSCydJ1D9itWxMAgBy/xG/XnEBWBEgAACjGBQhNCJBUaZJFqRG6dNZG0mh05+j89nSd9tT4rZTDslNHzt3qsWbPjc7YdGTXnhV7Dtw5"
      "teVaEjS7DAAAAA==";
    static const char* woff =
      "d09GRgABAAAAAAJ4AAoAAAAAAqgAAQAAAAAAAAAAAAAAAAAAAAAAAAAAAABPUy8yAAABZAAAAC4AAABgRQBHEmNtYXAAAAGgAAAAMQAAADwAdA"
      "BcZ2x5ZgAAAdwAAAAnAAAAME0WdnhoZWFkAAAA9AAAADYAAAA2ORYsAGhoZWEAAAEsAAAAHwAAACQOdgtYaG10eAAAAZQAAAAMAAAADA+gAABs"
      "b2NhAAAB1AAAAAgAAAAIAAwAJG1heHAAAAFMAAAAGAAAACAABQAGbmFtZQAAAgQAAABiAAAAeL2Va8Jwb3N0AAACaAAAABAAAAAoAAgAJAABAA"
      "AAAQAAVs3ZiV8PPPUAAwPoAAAAAOdV9DIAAAAA51X0MgAAAAALVAK8AAAAAwACAAAAAAAAeJxjYGRgYFb4b8HAwL2DgYEhhTuEASiCApgBSzcC"
      "5gB4nGNgZGBgYGZgYQDRDAxMDGgAAAEtAAx4nGNgZjVlnMDAysDCQBgwInPsgQBIKTA4Miv8t2BgYFZgOIGmXoGBAQCxwwSbAAAB9AAAAfQAAA"
      "u4AAB4nGNgYGBiYGBgBmIRIMkIplkYNIA0G5BmBMoqMDj+/w/kg+n/D/8fBKsCAgCMDQjKAAAAAAAADAAMABh4nGNgZAACxglMexiYGRgMBRUF"
      "Qey/Lgxgce4QhDiI/dcFAKTMCEsAeJwtijEKgDAUQ19rQVx0c5QeQrxCdxGcBUspFIe23t+vGEh4CQEMC4pXiuHLV5pWWoMynSwT48+antmleF"
      "W7+VLtHk+/+nCnI+NIRC4qlg1P+WiX7ZS2igO3fA7yA80bEXIAAHicY2BiwA+YwVgFAAC4AC0=";
    for (const auto& [format, file] : { std::pair{ "woff2", woff2 }, { "woff", woff } })
    {
      // Skia on Linux needs skia_use_freetype_woff2, which the prebuilt one was made without
      if (format == std::string("woff2") && std::getenv("GLINT_TEST_NO_WOFF2")) { std::printf("skipped  a woff2 font\n"); continue; }
      Page p("");
      glint_html_use_as_page(p.doc);
      glint_html_load_string(p.doc, (std::string("<style>span { font: 20px ") + format + ", sans-serif; }</style><span id=a>AA</span>").c_str());
      p.js->evalToString((std::string("new FontFace('") + format + "', 'url(data:font/" + format + ";base64," + file + ")').load().then((f) => document.fonts.add(f)); 0").c_str());
      p.js->evalToString("0");
      p.doc.updateStyleAndLayout();
      const auto width = p.js->evalToString("String(document.getElementById('a').getBoundingClientRect().width)");
      check(p, (std::string("a ") + format + " font: " + width).c_str(), width == "120");
      glint_style::sCssFlexDefaults = false;
    }
  },
  [] {
    // ResizeObserver: the first look, then each new size, after the page's layout.
    Page p("<div id=a style='width:50px;height:20px'></div><div id=b style='width:10px;height:10px'></div>");
    p.js->eval("var log = []; var ro = new ResizeObserver((es, o) => log.push(es.map((e) => e.target.id + ' ' + e.contentRect.width + 'x' + e.contentRect.height"
               " + ' ' + e.borderBoxSize[0].inlineSize).join(';') + (o === ro ? '' : ' wrong observer')));"
               "ro.observe(document.getElementById('a')); ro.observe(document.getElementById('b'));");
    p.js->pump();
    expect(p, "ResizeObserver: what it first sees", "log.join('|')", "a 50x20 50;b 10x10 10");
    p.js->pump();
    expect(p, "nothing more while nothing changes", "log.length", "1");
    p.js->eval("document.getElementById('a').style.width = '80px'");
    p.doc.updateStyleAndLayout();
    p.js->pump();
    expect(p, "a new size", "log.join('|')", "a 50x20 50;b 10x10 10|a 80x20 80");
    p.js->eval("ro.unobserve(document.getElementById('a')); document.getElementById('a').style.width = '90px'");
    p.doc.updateStyleAndLayout();
    p.js->pump();
    expect(p, "not once unobserved", "log.length", "2");
    p.js->eval("ro.disconnect(); document.getElementById('b').style.width = '30px'");
    p.doc.updateStyleAndLayout();
    p.js->pump();
    expect(p, "nor once disconnected", "log.length", "2");
  },
  [] {
    // Observed sizes are read after the page's layout: a click whose listeners
    // write the page lays out once, in its frame, not after each event.
    Page p("<button id=a style='width:80px;height:20px'>go</button><div id=b style='width:10px;height:10px'></div><span id=t>x</span>");
    p.js->eval("var seen = 0; var ro = new ResizeObserver(() => seen++); ro.observe(document.getElementById('b'));"
               "var a = document.getElementById('a'), n = 0;"
               "for (const k of ['pointerdown', 'mousedown', 'pointerup', 'mouseup', 'click'])"
               "  a.addEventListener(k, () => { document.getElementById('t').textContent = 'x' + n++; });");
    p.js->pump();
    p.doc.updateStyleAndLayout();
    const auto r = p.el("a")->mRect;
    const auto before = glint_perf().layoutPasses;
    p.click(r.MW(), r.MH());
    p.doc.updateStyleAndLayout();   // the frame
    const int layouts = static_cast<int>(glint_perf().layoutPasses - before);
    check(p, ("a click lays out once, not per event (" + std::to_string(layouts) + ")").c_str(), layouts <= 2);
    p.js->eval("document.getElementById('b').style.width = '30px'");
    p.doc.updateStyleAndLayout();
    p.js->pump();
    expect(p, "and the observer still sees a new size after the frame", "seen", "2");
  },
  [] {
    // A stretched item's cross size is definite (Flexbox 9.8): % sizes inside resolve against it.
    // A canvas whose % height can't resolve yet takes its bitmap's aspect ratio (CSS 2.1 10.6.2),
    // so a page that sizes the bitmap from the box never grows the box.
    Page p("");
    glint_html_use_as_page(p.doc);
    glint_html_load_string(p.doc, "<style>body { margin: 0; } canvas { display: block; width: 100%; height: 100%; }</style>"
           "<div style='display:flex;height:120px;width:300px'><div style='width:50px'><canvas id=c width=50 height=300></canvas></div>"
           "<div style='flex:1'><div id=d style='height:100%'></div></div></div>"
           "<div style='display:flex;flex-direction:column;width:200px;height:100px'><div><div id=e style='width:50%;height:10px'></div></div></div>"
           "<div style='display:flex;width:400px'><div style='width:100px;height:80px'></div><div style='flex:1 1 200px'><canvas id=k width=600 height=100></canvas></div></div>"
           "<div style='display:flex;flex-wrap:wrap;align-items:stretch;width:400px'><div style='width:100px;height:80px'></div>"
           "<div style='flex:1 1 200px;min-height:64px'><canvas id=m width=600 height=100></canvas></div></div>"
           "<div style='display:grid;height:48px;width:200px'><div><canvas id=n width=600 height=100></canvas></div></div>");
    p.js = std::make_unique<glint_js_runtime>(p.doc);   // reads the canvases' width and height
    p.doc.updateStyleAndLayout();
    p.js->eval("var size = (i) => { var r = document.getElementById(i).getBoundingClientRect(); return r.width + 'x' + r.height; }");
    expect(p, "a fixed-height row: the canvas in a stretched item is the row's height", "size('c')", "50x120");
    expect(p, "and a div with height 100%", "document.getElementById('d').getBoundingClientRect().height", "120");
    expect(p, "a column: width 50% of the stretched item", "document.getElementById('e').getBoundingClientRect().width", "100");
    expect(p, "an auto-height row: the canvas is the line's height", "size('k')", "300x80");
    expect(p, "a wrapping row", "size('m')", "300x80");
    expect(p, "a grid row", "size('n')", "200x48");
    p.js->eval("var ro = new ResizeObserver((es) => es.forEach((e) => { var c = e.target, r = c.getBoundingClientRect();"
               " c.width = r.width * 2; c.height = r.height * 2; }));"
               "['c', 'k', 'm', 'n'].forEach((i) => ro.observe(document.getElementById(i)));");
    for (int i = 0; i < 5; ++i) { p.js->pump(); p.doc.updateStyleAndLayout(); }
    expect(p, "sized from their boxes, the canvases keep their boxes", "['c', 'k', 'm', 'n'].map(size).join(' ')", "50x120 300x80 300x80 200x48");
    expect(p, "and their bitmaps follow", "['c', 'k', 'm', 'n'].map((i) => document.getElementById(i).width + 'x' + document.getElementById(i).height).join(' ')",
           "100x240 600x160 600x160 400x96");
    glint_style::sCssFlexDefaults = false;
  },
  [] {
    // MutationObserver: attribute changes made through the DOM, delivered after the script.
    Page p("<button id=a aria-pressed=false></button><div id=w><span id=c></span></div>");
    p.js->eval("var log = []; var a = document.getElementById('a');"
               "var mo = new MutationObserver((rs, o) => log.push(rs.map((r) => r.type + ' ' + r.target.id + ' ' + r.attributeName + ' ' + r.oldValue).join(';')"
               " + (o === mo ? '' : ' wrong observer')));"
               "mo.observe(a, { attributes: true, attributeFilter: ['aria-pressed', 'class'], attributeOldValue: true });"
               "a.setAttribute('aria-pressed', 'true'); a.setAttribute('title', 'x'); a.classList.add('on'); log.push('sync')");
    expect(p, "MutationObserver: after the script, together", "log.join('|')", "sync|attributes a aria-pressed false;attributes a class null");
    p.js->eval("a.removeAttribute('aria-pressed')");
    expect(p, "a removed attribute", "log.at(-1)", "attributes a aria-pressed true");
    p.js->eval("var deep = []; new MutationObserver((rs) => deep.push(rs.map((r) => r.target.id + ' ' + r.oldValue).join())).observe(document.getElementById('w'), { attributes: true, subtree: true });"
               "document.getElementById('c').dataset.x = '1'; document.getElementById('w').toggleAttribute('hidden')");
    expect(p, "subtree, without old values", "deep.join('|')", "c null,w null");
    p.js->eval("a.setAttribute('aria-pressed', 'false'); var taken = mo.takeRecords().length; mo.disconnect(); a.setAttribute('aria-pressed', 'true')");
    expect(p, "takeRecords, then disconnected", "taken + ' ' + log.length", "1 3");
  },
  [] {
    // <dialog>: hidden until open; a dialog form's buttons close it with their value.
    Page p("<dialog id=d><form method=dialog><input id=i required><button id=c value=cancel formnovalidate>C</button>"
           "<button id=s value=save>S</button><button id=n type=button>N</button></form></dialog><p id=after>x</p>");
    p.js->eval("var log = []; var d = document.getElementById('d'); d.addEventListener('close', () => log.push('close ' + d.returnValue));"
               "d.addEventListener('cancel', () => log.push('cancel'))");
    expect(p, "dialog: closed at first, and not drawn", "d.open + ' ' + getComputedStyle(d).display", "false none");
    p.js->eval("d.showModal()");
    p.doc.updateStyleAndLayout();
    expect(p, "showModal opens it", "d.open + ' ' + d.hasAttribute('open') + ' ' + getComputedStyle(d).display", "true true block");
    p.js->eval("document.getElementById('n').click(); document.getElementById('s').click()");
    expect(p, "a plain button, or a required field empty: it stays open", "d.open + ' ' + log.join()", "true ");
    p.js->eval("document.getElementById('i').value = 'x'; document.getElementById('s').click()");
    expect(p, "filled in, the button closes it with its value", "d.open + ' ' + log.join()", "false close save");
    p.js->eval("d.show(); d.returnValue = ''");
    p.doc.updateStyleAndLayout();
    const auto r = p.js->evalToString("var r = document.getElementById('c').getBoundingClientRect(); (r.left + r.width / 2) + ' ' + (r.top + r.height / 2)");
    float x = 0, y = 0;
    std::sscanf(r.c_str(), "%f %f", &x, &y);
    p.click(x, y);
    expect(p, "clicking a button that skips the checks", "d.open + ' ' + log.join()", "false close save,close cancel");
    p.js->eval("d.showModal(); d.dispatchEvent(new KeyboardEvent('keydown', { key: 'Escape', bubbles: true, cancelable: true }))");
    expect(p, "Escape cancels a modal one", "d.open + ' ' + log.join()", "false close save,close cancel,cancel,close cancel");
    p.js->eval("d.show(); d.close('done'); d.close('again')");
    expect(p, "close(value), once", "d.returnValue + ' ' + log.at(-1)", "done close done");
  },
  [] {
    // min(), max() and clamp() in lengths, also over units only layout knows (%, vh).
    Page p("");
    glint_html_use_as_page(p.doc);
    glint_html_load_string(p.doc, "<style>div { height: 10px; }</style>"
      "<div id=a style='max-height: max(320px, calc(100vh - 360px)); height: 900px'></div>"
      "<div id=b style='max-height: max(100px, calc(100vh - 100px)); height: 900px'></div>"
      "<div id=c style='width: min(50%, 100px)'></div><div id=d style='width: clamp(10px, 50%, 300px)'></div>"
      "<div id=e style='width: min(10px, 2vh)'></div>");
    p.doc.updateStyleAndLayout();
    expect(p, "max() over vh and px", "['a', 'b'].map((id) => document.getElementById(id).getBoundingClientRect().height).join()", "320,500");
    expect(p, "min() and clamp() over %", "['c', 'd', 'e'].map((id) => document.getElementById(id).getBoundingClientRect().width).join()", "100,300,10");
  },
  [] {
    // Characters the font has no glyph for come from a system font that has one.
    const auto mgr = glint_font_registry::systemFontMgr();
    const auto emoji = mgr ? sk_sp<SkTypeface>(mgr->matchFamilyStyleCharacter(nullptr, SkFontStyle(), nullptr, 0, 0x1F4BE)) : nullptr;
    if (!emoji) std::printf("skipped  fallback fonts: no font has an emoji here\n");
    else
    {
      Page p("<style>body { margin: 0 } span { position: absolute; top: 0; font: 40px sans-serif; color: #000 }</style>"
             "<span id=e style='left: 0'>\xF0\x9F\x92\xBE</span><span id=a style='left: 100px'>A\xE2\x86\x94</span><span id=b style='left: 300px'>A</span>");
      const auto w = [&](const char* id) { return std::stof(p.js->evalToString((std::string("document.getElementById('") + id + "').getBoundingClientRect().width").c_str())); };
      SkBitmap b;
      b.allocN32Pixels(400, 60);
      SkCanvas c(b);
      c.clear(SK_ColorWHITE);
      p.doc.DrawToCanvas(c);
      bool colored = false;
      for (int y = 0; y < 60 && !colored; ++y)
        for (int x = 0; x < 60 && !colored; ++x)
        {
          const SkColor k = b.getColor(x, y);
          colored = std::abs(int(SkColorGetR(k)) - int(SkColorGetB(k))) > 60 || std::abs(int(SkColorGetG(k)) - int(SkColorGetB(k))) > 60;
        }
      check(p, "an emoji is drawn in colour, from the emoji font", colored);
      SkFont ef(emoji, 40.f);
      const float want = ef.measureText("\xF0\x9F\x92\xBE", 4, SkTextEncoding::kUTF8);
      check(p, ("and measured with it: " + std::to_string(w("e")) + " for " + std::to_string(want)).c_str(), std::abs(w("e") - want) < 1.f);
      check(p, ("an arrow after a letter adds its own width: " + std::to_string(w("a")) + " vs " + std::to_string(w("b"))).c_str(), w("a") > w("b") + 10.f);
    }
  },
  [] {
    // A flex item's automatic minimum is its min-content width: nowrap text
    // and the span beside it don't shrink (CSS Flexbox 4.5).
    Page p("");
    glint_html_use_as_page(p.doc);
    std::string items;
    for (const char* tag : { "button", "div" })
      for (const char* name : { "Salt &amp; Pepper", "Bread &amp; Butter", "Rock &amp; Roll" })
        items += std::string("<") + tag + ">" + name + "<span class=n>(300)</span></" + tag + ">";
    glint_html_load_string(p.doc, "<style>body { margin: 0 } .t { display: flex; gap: 6px; overflow-x: auto; width: 200px }"
      ".t > * { font-size: 13px; padding: 7px 12px; border: none; white-space: nowrap } .n { font-size: 11px; margin-left: 4px }"
      "#wide { width: 2000px }</style><div class=t id=narrow>" + items + "</div><div class=t id=wide>" + items + "</div>");
    p.doc.updateStyleAndLayout();
    // Heights only show that nothing wrapped: each box's edges are rounded on
    // their own, so the two rows' heights can differ by a pixel.
    expect(p, "nowrap flex items keep their size in a narrow scroller",
           "const rs = (id) => [...document.getElementById(id).children].map((e) => e.getBoundingClientRect());"
           "const n = rs('narrow'), w = rs('wide');"
           "n.every((r, i) => r.width === w[i].width && Math.abs(r.height - w[i].height) <= 1) ? 'same'"
           ": n.map((r) => r.width + 'x' + r.height).join() + ' vs ' + w.map((r) => r.width + 'x' + r.height).join()", "same");
  },
  [] {
    // A run of nowrap text moves the line on by its own width, as wrapped words
    // do, not by its box's whole pixels.
    std::string off;
    for (int fs = 9; fs <= 24; ++fs)
    {
      Page p("");
      glint_html_use_as_page(p.doc);
      glint_html_load_string(p.doc, ("<style>body { margin: 0 } div { width: 300px; font-size: " + std::to_string(fs) + "px }</style>"
        "<div>AB<span id=r>CD</span></div><div style='white-space: nowrap'>AB<span id=n style='margin-left: 10px'>CD</span></div>").c_str());
      p.doc.updateStyleAndLayout();
      if (p.el("n")->mRect.L - p.el("r")->mRect.L != 10.f) off += " " + std::to_string(fs) + "px";
      glint_style::sCssFlexDefaults = false;
    }
    Page p;
    check(p, ("nowrap text is as wide as wrapped text:" + off).c_str(), off.empty());
  },
  [] {
    // Margins of inline boxes push the runs beside them apart, in blocks and buttons.
    Page p("");
    glint_html_use_as_page(p.doc);
    glint_html_load_string(p.doc, "<style>body { margin: 0 } div { width: 300px; font-size: 14px }</style>"
      "<div>AB<span id=r>CD</span><span id=r2>EF</span></div>"
      "<div>AB<span id=m style='margin-left: 10px; margin-right: 7px'>CD</span><span id=m2>EF</span></div>"
      "<div>AB<span id=p style='margin-left: 10px; padding-left: 5px; background: #9cf'>CD</span></div>"
      "<div style='white-space: nowrap'>AB<span id=n style='margin-left: 10px'>CD</span></div>"
      "<div><button id=b1 style='text-align: left'>AB<span id=br>CD</span></button></div>"
      "<div><button id=b2 style='text-align: left'>AB<span id=bm style='margin-left: 10px'>CD</span></button></div>");
    p.doc.updateStyleAndLayout();
    expect(p, "margin-left and margin-right of a span, with padding, nowrap, in a button",
           "const x = (id) => document.getElementById(id).getBoundingClientRect().left;"
           "const w = (id) => document.getElementById(id).getBoundingClientRect().width;"
           "[x('m') - x('r'), x('m2') - x('r2'), x('p') - x('r'), x('n') - x('r'), x('bm') - x('br'), w('b2') - w('b1')].join()", "10,17,10,10,10,10");
  },
  [] {
    // Container query units, against the nearest container's content box, else the viewport.
    Page p("");
    glint_html_use_as_page(p.doc);
    glint_html_load_string(p.doc, "<style>body { margin: 0 } p { margin: 0 }</style>"
      "<div style='container-type: inline-size; width: 400px'><p id=a style='font-size: min(2.1rem, 6cqi)'>X</p>"
      "<div id=b style='width: 50cqw; height: 10cqh'></div></div>"
      "<div style='width: 500px'><div style='container-type: inline-size; padding: 0 50px'>"
      "<p id=c style='font-size: max(10px, 5cqi)'>X</p><div id=d style='width: calc(50cqi + 10px)'></div></div></div>"
      "<div style='container-type: size; width: 200px; height: 100px'><div id=e style='width: 10cqmax; height: 10cqmin'></div></div>"
      "<div id=f style='width: 10cqw'></div>");
    p.doc.updateStyleAndLayout();
    const char* size = "['b', 'd', 'e', 'f'].map((id) => { const r = document.getElementById(id).getBoundingClientRect(); return r.width + 'x' + r.height }).join()";
    const float fa = p.el("a")->computedStyle.fontSize.toFloat(), fc = p.el("c")->computedStyle.fontSize.toFloat();
    check(p, ("cqi in a font size, in min() and max() with rem and px: " + std::to_string(fa) + " " + std::to_string(fc)).c_str(),
          fa == 24.f && fc == 20.f);
    expect(p, "cqw, cqh (inline-size: the viewport's height), calc(), size containers, no container", size, "200x60,210x0,20x10,80x0");
  },
  [] {
    // Background images: the longhands, the shorthand with a place and a size,
    // and a picture under a gradient, with a root-relative URL.
    const auto dir = std::filesystem::temp_directory_path() / "glint_js_test_bg";
    std::filesystem::create_directories(dir);
    {
      SkBitmap img;   // 40x20: red left half, blue right half
      img.allocN32Pixels(40, 20);
      img.eraseColor(SK_ColorBLUE);
      img.erase(SK_ColorRED, SkIRect::MakeWH(20, 20));
      SkFILEWStream out((dir / "img.png").string().c_str());
      SkPngEncoder::Encode(&out, img.pixmap(), {});
    }
    const bool wasAsync = gGlintAsyncImageDecode;
    gGlintAsyncImageDecode = false;
    {   // the page lets go of img.png before it is removed (Windows deletes no open file)
      Page p;
      glint_html_load_string(p.doc, R"(<style>body { margin: 0 } div { position: absolute; left: 0; width: 100px; height: 60px; }
        #a { top: 0; background-image: url(img.png); background-position: 0 0; }
        #b { top: 70px; background: url(img.png) -20px 0 / 80px auto no-repeat; }
        #c { top: 140px; background-image: url(img.png); background-size: 80px auto; background-position: -20px 0; }
        #d { top: 210px; background: linear-gradient(transparent, transparent), url('/img.png') -20px 0 / 80px auto no-repeat #0f0; }</style>
        <div id=a></div><div id=b></div><div id=c></div><div id=d></div>)", nullptr, (dir / "page.html").string());
      p.doc.updateStyleAndLayout();
      SkBitmap b;
      b.allocN32Pixels(200, 280);
      SkCanvas c(b);
      c.clear(SK_ColorWHITE);
      p.doc.DrawToCanvas(c);
      const auto at = [&](int x, int y) {
        char hex[8];
        std::snprintf(hex, sizeof hex, "%06x", b.getColor(x, y) & 0xffffff);
        return std::string(hex);
      };
      check(p, ("background-image: url() draws: " + at(10, 10) + " " + at(30, 10) + " " + at(60, 10)).c_str(),
            at(10, 10) == "ff0000" && at(30, 10) == "0000ff" && at(60, 10) == "ffffff");
      for (const int top : { 70, 140, 210 })
      {
        const std::string after = top == 210 ? "00ff00" : "ffffff";
        const std::string got = at(10, top + 10) + " " + at(40, top + 30) + " " + at(70, top + 10) + " " + at(40, top + 50);
        check(p, ("placed at -20px 0, 80px wide, its own height (" + std::to_string(top) + "): " + got).c_str(),
              got == "ff0000 0000ff " + after + " " + after);
      }
    }
    gGlintAsyncImageDecode = wasAsync;
    std::error_code ignored;
    std::filesystem::remove_all(dir, ignored);
  },
  [] {
    // A rejection nobody handles is reported once, with its stack; one handled
    // before the jobs run out is not.
    Page p;
    const auto taken = [&] { return std::exchange(p.errors, {}); };
    p.js->eval("async function init() { throw new Error('no init'); } init();");
    { const auto e = taken(); check(p, "an async function that throws", e.find("no init") != std::string::npos && e.find("init") != e.rfind("init")); }
    p.js->eval("Promise.reject(new Error('once'))");
    p.js->pump();
    { const auto e = taken(); check(p, "once", e.find("once") != std::string::npos && e.find("once") == e.rfind("once")); }
    p.js->eval("Promise.reject(1).catch(() => {}); const later = Promise.reject(2); Promise.resolve().then(() => later.catch(() => {}));");
    check(p, "handled ones are not", true);
    p.js->eval("setTimeout(() => Promise.reject(new Error('from a timer')), 0)");
    p.runFor(5);
    { const auto e = taken(); check(p, "from a timer", e.find("from a timer") != std::string::npos); }
  },
  [] {
    // A script that runs too long is stopped, and the page goes on.
    Page p("<div id=b style='width:50px;height:50px'></div>");
    const auto taken = [&] { return std::exchange(p.errors, {}); };
    p.js->scriptBudgetMs = 50;
    p.js->eval("var n = 0; while (true) {}");
    { const auto e = taken(); check(p, "an endless loop stops", e.find("script ran too long") != std::string::npos); }
    p.js->eval("document.getElementById('b').addEventListener('click', () => { if (n++ === 0) for (;;) {} });"
               "setTimeout(() => { for (;;) {} }, 0); try { for (;;) {} } catch (e) { n = 100 }");
    { const auto e = taken(); check(p, "a try block can't keep it", e.find("script ran too long") != std::string::npos); }
    p.runFor(5);
    { const auto e = taken(); check(p, "in a timer", e.find("script ran too long") != std::string::npos); }
    p.click(10, 10);
    { const auto e = taken(); check(p, "in a listener", e.find("script ran too long") != std::string::npos); }
    p.js->eval("const again = () => Promise.resolve().then(again); again();");
    { const auto e = taken(); check(p, "an endless chain of promise jobs", e.find("script ran too long") != std::string::npos); }
    p.click(10, 10);
    p.js->eval("setTimeout(() => n += 10, 0); for (let i = 0; i < 3; i++) Promise.resolve().then(() => n++)");
    p.runFor(5);
    expect(p, "the page keeps working", "n", "15");
  },
  [] {
    // var() in @keyframes takes the animated element's variables, also after they change.
    Page p;
    glint_html_load_string(p.doc, R"(<style>body { margin: 0 } #w { --c: #ff0000; --w: 40px; } #w.night { --c: #0000ff; --w: 70px; }
      @keyframes flash { from, to { background-color: var(--c); width: var(--w); } }
      div div { height: 20px; width: 10px; background-color: #00ff00; animation: flash 10s linear infinite; }</style>
      <div id=w><div id=a></div><div id=b></div></div>)");
    SkBitmap b;
    b.allocN32Pixels(100, 40);
    SkCanvas c(b);
    const auto draw = [&] { p.doc.updateStyleAndLayout(); c.clear(SK_ColorWHITE); p.doc.DrawToCanvas(c); };
    const auto at = [&](int x, int y) {
      char hex[8];
      std::snprintf(hex, sizeof hex, "%06x", b.getColor(x, y) & 0xffffff);
      return std::string(hex);
    };
    draw();
    const auto row = [&](int y) { return at(5, y) + " " + at(35, y) + " " + at(65, y); };
    check(p, ("a color and a length from variables: " + row(5)).c_str(), row(5) == "ff0000 ff0000 ffffff");
    p.js->eval("document.getElementById('w').classList.add('night')");
    draw();
    check(p, ("a theme switch: " + row(5)).c_str(), row(5) == "0000ff 0000ff 0000ff");
    p.js->eval("document.getElementById('b').style.setProperty('--c', '#ffff00')");
    draw();
    check(p, ("a variable of its own: " + row(25)).c_str(), row(25) == "ffff00 ffff00 ffff00" && row(5) == "0000ff 0000ff 0000ff");
    p.js->eval("document.getElementById('w').style.setProperty('--c', '#00ffff')");
    draw();
    check(p, ("set on the parent: " + row(5) + " " + row(25)).c_str(), row(5) == "00ffff 00ffff 00ffff" && row(25) == "ffff00 ffff00 ffff00");
  },
  [] {
    // A flash: one 0% stop, written with the background shorthand, fades to the element's own color.
    gFlashClock = std::chrono::steady_clock::now();
    gGlintAnimationClock = [] { return gFlashClock; };
    Page p;
    glint_html_load_string(p.doc, R"(<style>body { margin: 0 } #a { --c: #ff0000; width: 20px; height: 20px; background: #000000; }
      @keyframes hit { 0% { background: var(--c); color: var(--c); } } #a.on { animation: hit 400ms linear; }</style><div id=a></div>)");
    SkBitmap b;
    b.allocN32Pixels(40, 40);
    SkCanvas c(b);
    const auto red = [&] { p.doc.updateStyleAndLayout(); c.clear(SK_ColorWHITE); p.doc.DrawToCanvas(c); return static_cast<int>(SkColorGetR(b.getColor(5, 5))); };
    red();
    p.js->eval("document.getElementById('a').classList.add('on')");
    const int start = red();
    for (int i = 0; i < 2; ++i) { gFlashClock += std::chrono::milliseconds(100); red(); }
    const int half = red();
    for (int i = 0; i < 3; ++i) { gFlashClock += std::chrono::milliseconds(100); red(); }
    const int end = red();
    check(p, ("from the stop to its own: " + std::to_string(start) + " " + std::to_string(half) + " " + std::to_string(end)).c_str(),
          start > 230 && half > 100 && half < 155 && end == 0);
    gGlintAnimationClock = nullptr;
  },
  [] {
    // An empty inline-block ::before in currentColor, cut to a triangle, before a label in a
    // flex column; an ::after arrow after a button's label.
    Page p;
    p.doc.mCanvas.style.display = "flex";   // as glint's windows start
    p.doc.mCanvas.style.flexDirection = "column";
    glint_html_use_as_page(p.doc);
    glint_html_load_string(p.doc, R"(<style>body { margin: 0; color: #000; font-size: 16px; }
      .key { display: flex; flex-direction: column; align-items: center; width: 100px; padding: 0; border: 0; color: #0000ff; background: #fff; font-size: 16px; font-weight: 800; }
      .go::before { content: ''; display: inline-block; width: .7em; height: .8em; margin-right: .4em; background: currentColor; clip-path: polygon(0 0, 100% 50%, 0 100%); }
      .toggle { display: block; width: 200px; min-height: 36px; padding: 0; border: 0; text-align: left; font-size: 16px; }
      .toggle::after { content: " \25B2"; }</style>
      <button class=key id=k><span class=go id=go>GO</span><span id=sub>SPACE</span></button><button class=toggle id=t>EFFECTS</button>)");
    SkBitmap b;
    b.allocN32Pixels(200, 120);
    SkCanvas c(b);
    c.clear(SK_ColorWHITE);
    p.doc.DrawToCanvas(c);
    const auto* go = p.el("go");
    const glint_element* tri = nullptr;
    const glint_element* label = nullptr;
    for (const auto& ch : go->mChildren) (ch->mPseudo == 1 ? tri : label) = ch.get();
    const auto r = tri ? tri->GetPaintRECT() : glint_rect();
    const auto px = [&](float x, float y) { return b.getColor(static_cast<int>(x), static_cast<int>(y)) & 0xffffff; };
    check(p, ("the triangle is .7em x .8em and drawn in the color: " + std::to_string(r.W()) + " " + std::to_string(r.H())).c_str(),
          tri && std::fabs(r.W() - 11.2f) < 0.01f && std::fabs(r.H() - 12.8f) < 0.01f && px(r.L + 2, r.T + r.H() / 2) == 0x0000ff && px(r.R - 2, r.T + 2) == 0xffffff);
    check(p, "the label follows it on its line", label && label->GetPaintRECT().L >= r.R + 6.f && label->GetPaintRECT().T <= r.T);
    check(p, "the next line comes below", p.el("sub")->GetPaintRECT().T >= go->GetPaintRECT().B && go->GetPaintRECT().B >= r.B);
    const auto* t = p.el("t");
    const glint_element* arrow = nullptr;
    const glint_element* text = nullptr;
    for (const auto& ch : t->mChildren) (ch->mPseudo == 2 ? arrow : text) = ch.get();
    check(p, "the arrow comes after the label, on its line", arrow && text && arrow->GetPaintRECT().L >= text->GetPaintRECT().R - 1.f
          && arrow->GetPaintRECT().T == text->GetPaintRECT().T);
    const auto tr = text ? text->GetPaintRECT() : glint_rect();
    check(p, "in the middle of the button's height", std::fabs((tr.T + tr.B) * 0.5f - (t->GetPaintRECT().T + t->GetPaintRECT().B) * 0.5f) <= 1.f);
    expect(p, "the label stays the button's text", "document.getElementById('t').textContent", "EFFECTS");
  },
  [] {
    Page p;
    expect(p, "a script runs in a built document", "document.readyState", "complete");
    expect(p, "navigator: who, and no device features", "typeof navigator + ' ' + navigator.userAgent.includes('glint') + ' ' + navigator.language"
           " + ' ' + ('vibrate' in navigator) + ' ' + ('requestMIDIAccess' in navigator) + ' ' + ('mediaDevices' in navigator)", "object true en-US false false false");
  },
  [] {
    // A page drives a shader: its params from JS, and frames only while it moves
    Page p("<div id=s style='width:40px;height:40px;filter:shader(bowl, test_fill)'></div><div id=t></div>");
    auto* s = p.el("s");
    int redraws = 0;
    s->mRequestRedraw = [&] { ++redraws; };
    expect(p, "setShaderParam: a number, a pair and a colour",
      "var s = document.getElementById('s');"
      "[s.setShaderParam('bowl', 'ring', 0.5), s.setShaderParam('bowl', 'at', [3, 4]), s.setShaderParam('bowl', 'tint', '#ff8000')].join()",
      "true,true,true");
    auto* sh = s->shaders.count("bowl") ? s->shaders["bowl"].get() : nullptr;
    check(p, "the shader has them", sh && sh->getFloat("ring") == 0.5f && sh->getV2("at").x == 3.f && sh->getV2("at").y == 4.f
      && sh->getColor("tint").R == 255 && sh->getColor("tint").G == 128 && sh->getColor("tint").B == 0);
    check(p, ("a param asks for a frame (" + std::to_string(redraws) + ")").c_str(), redraws >= 3);
    expect(p, "false for a shader the element doesn't have", "s.setShaderParam('nope', 'ring', 1)", "false");
    expect(p, "a value that is no number, pair or colour throws", TRY("s.setShaderParam('bowl', 'ring', 'loud')"), "TypeError");
    expect(p, "setShaderAnimated", "s.setShaderAnimated('bowl', true)", "true");
    check(p, "animated: frames go on by themselves", sh && sh->animated);
    expect(p, "and off again", "s.setShaderAnimated('bowl', false) + ',' + s.setShaderAnimated('nope', true)", "true,false");
    check(p, "still: no frames of its own", sh && !sh->animated);
    expect(p, "a shader that a script puts in filter is there at once",
      "var t = document.getElementById('t'); t.style.filter = 'shader(glow, test_fill)'; t.setShaderParam('glow', 'ring', 2)", "true");
    check(p, "with its param", p.el("t")->shaders.count("glow") && p.el("t")->shaders["glow"]->getFloat("ring") == 2.f);
  },
};

}  // namespace

int main()
{
  std::setvbuf(stdout, nullptr, _IONBF, 0);   // a crash keeps what came before it
  for (const auto group : kGroups) group();
  std::printf("%d/%d checks passed\n", gChecks - gFailures, gChecks);
  return gFailures ? 1 : 0;
}

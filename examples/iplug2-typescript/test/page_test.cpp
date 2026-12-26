// page_test PAGE.html: the plugin's page in a hidden window, driven with the
// system's own mouse and key events and iPlug2's messages. Exits 1 on failure.
#include "glint_page.hpp"

#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#ifdef __APPLE__
#import <Cocoa/Cocoa.h>
static NSWindow* gWindow;
static void* makeParent(int w, int h)
{
  [NSApplication sharedApplication];
  // Never ordered in, so never seen
  gWindow = [[NSWindow alloc] initWithContentRect:NSMakeRect(-4000, -4000, w, h) styleMask:NSWindowStyleMaskBorderless
                                          backing:NSBackingStoreBuffered defer:NO];
  return (__bridge void*) gWindow.contentView;
}
static void place(glint_page& page) { [gWindow.contentView addSubview:(__bridge NSView*) page.nativeView()]; }
static void runOnce()
{
  @autoreleasepool {
    [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.005]];
  }
}
static void mouse(glint_page& page, char kind, int x, int y)   // d, m, u
{
  NSView* view = (__bridge NSView*) page.nativeView();
  const NSPoint p = [view convertPoint:NSMakePoint(x, y) toView:nil];
  const auto type = kind == 'd' ? NSEventTypeLeftMouseDown : kind == 'u' ? NSEventTypeLeftMouseUp : NSEventTypeLeftMouseDragged;
  NSEvent* e = [NSEvent mouseEventWithType:type location:p modifierFlags:0 timestamp:NSProcessInfo.processInfo.systemUptime
                              windowNumber:gWindow.windowNumber context:nil eventNumber:0 clickCount:1 pressure:1];
  if (kind == 'd') [view mouseDown:e];
  else if (kind == 'u') [view mouseUp:e];
  else [view mouseDragged:e];
}
static void press(glint_page& page, char kind)   // u: arrow up, t: Tab, s: Space
{
  const unichar ch = kind == 'u' ? NSUpArrowFunctionKey : kind == 't' ? '\t' : ' ';
  NSString* key = [NSString stringWithFormat:@"%C", ch];
  [(__bridge NSView*) page.nativeView() keyDown:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
    modifierFlags:kind == 'u' ? NSEventModifierFlagFunction : 0 timestamp:0 windowNumber:gWindow.windowNumber context:nil
    characters:key charactersIgnoringModifiers:key isARepeat:NO keyCode:kind == 'u' ? 126 : kind == 't' ? 48 : 49]];
}
#else
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cmath>
static void* makeParent(int w, int h)
{
  // Not visible
  return ::CreateWindowExW(0, L"STATIC", L"page_test", WS_OVERLAPPEDWINDOW, 0, 0, w + 40, h + 60, nullptr, nullptr,
                           ::GetModuleHandleW(nullptr), nullptr);
}
static void place(glint_page&) {}
static void runOnce()
{
  MSG msg;
  while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { ::TranslateMessage(&msg); ::DispatchMessageW(&msg); }
  ::Sleep(2);
}
static void mouse(glint_page& page, char kind, int x, int y)
{
  const auto view = static_cast<HWND>(page.nativeView());
  const double scale = std::stod(page.eval("String(window.devicePixelRatio)"));
  const LPARAM at = MAKELPARAM(std::lround(x * scale), std::lround(y * scale));
  ::SendMessageW(view, kind == 'd' ? WM_LBUTTONDOWN : kind == 'u' ? WM_LBUTTONUP : WM_MOUSEMOVE, kind == 'u' ? 0 : MK_LBUTTON, at);
}
static void press(glint_page& page, char kind)   // u: arrow up, t: Tab, s: Space
{
  ::SendMessageW(static_cast<HWND>(page.nativeView()), WM_KEYDOWN, kind == 'u' ? VK_UP : kind == 't' ? VK_TAB : VK_SPACE, 0);
}
#endif

static int failures = 0;
static void check(bool ok, const char* what, const std::string& got = {})
{
  std::printf("%s  %s%s%s\n", ok ? "ok  " : "FAIL", what, ok || got.empty() ? "" : ": ", ok ? "" : got.c_str());
  failures += !ok;
}
template <class Fn> static bool waitFor(Fn done, double seconds = 3)
{
  const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
  while (!done())
  {
    if (std::chrono::steady_clock::now() > end) return false;
    runOnce();
  }
  return true;
}

int main(int argc, char** argv)
{
  if (argc < 2) { std::fprintf(stderr, "page_test PAGE.html\n"); return 2; }
  std::vector<std::string> sent;
  std::string errors;
  auto page = glint_page::open(makeParent(640, 400), 640, 400, [&](const std::string& json) { sent.push_back(json); },
    [&](const std::string& level, const std::string& text) { if (level == "error") errors += text; });
  check(page != nullptr, "opens");
  if (!page) return 1;
  place(*page);
  check(page->load(argv[1]), "loads", errors);

  // As WebViewEditorDelegate::OnWebContentLoaded() and OnUIOpen() do
  page->eval(R"js({
    const p = (id, name, min, max, d) => ({ id, name, type: 'float', min, max, default: d });
    const json = JSON.stringify({ id: 'params', params: [p(0, 'Drive', 0, 36, 12), p(1, 'Cutoff', 40, 18000, 8000),
      p(2, 'Resonance', 0, 100, 20), p(3, 'Mix', 0, 100, 100), p(4, 'Output', -36, 6, -6), p(5, 'Mode', 0, 2, 0), p(6, 'Test tone', 0, 1, 0)] });
    SAMFD(-1, json.length, btoa(json));
    [0.5, 1, 0.2, 1, 0.5, 0, 0].forEach((v, i) => SPVFD(i, v));
  })js");
  const auto text = [&](const std::string& css) { return page->eval("document.querySelector('" + css + "').textContent"); };
  check(text("#knob-0 .value") == "18.0 dB", "shows the host's value", text("#knob-0 .value"));
  check(text("#knob-1 .value") == "18.0 kHz", "on the parameter's own scale", text("#knob-1 .value"));
  check(sent.empty(), "and doesn't send it back");

  const auto middle = [&](const std::string& css, int& x, int& y) {
    const auto at = page->eval("{ const r = document.querySelector('" + css + "').getBoundingClientRect(); "
                               "Math.round(r.left + r.width / 2) + ' ' + Math.round(r.top + r.height / 2) }");
    return std::sscanf(at.c_str(), "%d %d", &x, &y) == 2;
  };
  int x = 0, y = 0;
  check(middle("#knob-0", x, y), "a knob has a place");
  mouse(*page, 'd', x, y);
  mouse(*page, 'm', x, y - 20);
  mouse(*page, 'm', x, y - 45);
  mouse(*page, 'u', x, y - 45);
  waitFor([&] { return !sent.empty() && sent.back().find("EPCFUI") != std::string::npos; });
  check(sent.size() >= 3 && sent.front() == R"({"msg":"BPCFUI","paramIdx":0})" && sent.back() == R"({"msg":"EPCFUI","paramIdx":0})",
        "a drag is one gesture", sent.empty() ? "nothing sent" : sent.front() + " ... " + sent.back());
  check(text("#knob-0 .value") == "27.0 dB", "and turns the knob a quarter", text("#knob-0 .value"));

  sent.clear();
  press(*page, 'u');
  check(waitFor([&] { return sent.size() == 3; }), "an arrow key turns the knob that was clicked", std::to_string(sent.size()));

  sent.clear();
  check(middle("#mode-2", x, y), "a button has a place");
  mouse(*page, 'd', x, y);
  mouse(*page, 'u', x, y);
  check(waitFor([&] { return sent.size() == 3; }) && sent[1] == R"({"msg":"SPVFUI","paramIdx":5,"value":1})", "a mode button sends its value",
        sent.size() > 1 ? sent[1] : "nothing");

  sent.clear();
  page->eval("document.getElementById('mode-0').focus()");
  press(*page, 't');
  press(*page, 's');
  check(waitFor([&] { return sent.size() == 3; }) && sent[1] == R"({"msg":"SPVFUI","paramIdx":5,"value":0.5})", "Tab and Space press the next one",
        sent.size() > 1 ? sent[1] : "nothing");

  // The scope is drawn in an animation frame: the page's timers run
  page->eval("{ const a = new Float32Array(256).fill(0.5); let s = ''; for (const b of new Uint8Array(a.buffer)) s += String.fromCharCode(b); SAMFD(0, 1024, btoa(s)); }");
  const auto trace = [&] {
    return page->eval("{ const c = document.getElementById('scope'), d = c.getContext('2d').getImageData(c.width >> 1, 0, 1, c.height >> 1).data;"
                      "let n = 0; for (let i = 0; i < d.length; i += 4) if (d[i] > 200 && d[i + 2] < 120 && d[i + 3] > 200) n++; String(n > 0) }");
  };
  check(waitFor([&] { return trace() == "true"; }), "the scope draws the output");
  page->eval("setTimeout(() => {}, 5000); 0");
  waitFor([] { return false; }, 0.1);   // now it waits for that one
  page->eval("window.soon = 0; setTimeout(() => { window.soon = 1; }, 50); 0");
  check(waitFor([&] { return page->eval("String(window.soon)") == "1"; }, 1), "a timer runs in time while a longer one waits");

  page->resize(900, 500);
  check(page->eval("innerWidth + ' ' + innerHeight") == "900 500", "resizes", page->eval("innerWidth + ' ' + innerHeight"));
  check(errors.empty(), "no script errors", errors);
  page.reset();
  for (int i = 0; i < 20; ++i) runOnce();
  check(true, "closes");
  return failures ? 1 : 0;
}

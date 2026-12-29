// page_test PAGE.html: the plugin's page in a hidden window, driven with the
// system's own mouse and key events and iPlug2's messages. Exits 1 on failure.
#include "glint_page.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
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
  const auto event = [&](NSEventType type) {
    return [NSEvent keyEventWithType:type location:NSZeroPoint
      modifierFlags:kind == 'u' ? NSEventModifierFlagFunction : 0 timestamp:0 windowNumber:gWindow.windowNumber context:nil
      characters:key charactersIgnoringModifiers:key isARepeat:NO keyCode:kind == 'u' ? 126 : kind == 't' ? 48 : 49];
  };
  NSView* view = (__bridge NSView*) page.nativeView();
  [view keyDown:event(NSEventTypeKeyDown)];
  [view keyUp:event(NSEventTypeKeyUp)];
}

// As VoiceOver sees it: "role value", "" when there is none of that name
static id axFind(id in, NSString* name)
{
  for (id e in [in accessibilityChildren])
  {
    if ([[e accessibilityLabel] isEqual:name]) return e;
    if (id found = axFind(e, name)) return found;
  }
  return nil;
}
static id axNamed(glint_page& page, const char* name) { return axFind((__bridge NSView*) page.nativeView(), @(name)); }
static std::string axSee(glint_page& page, const char* name)
{
  id e = axNamed(page, name);
  if (!e) return {};
  NSString* role = [e accessibilityRole];
  if ([role isEqual:NSAccessibilitySliderRole]) return "slider " + std::string([[e accessibilityValueDescription] UTF8String]);
  const std::string state = [[e accessibilityValue] isEqual:@1] ? "on" : "off";
  if ([role isEqual:NSAccessibilityRadioButtonRole]) return "radio " + state;
  if ([role isEqual:NSAccessibilityCheckBoxRole]) return "toggle " + state;
  return [role UTF8String];
}
static bool axDo(glint_page& page, const char* name, char what)   // p: press, u: up, f: focus
{
  id e = axNamed(page, name);
  if (what == 'p') return [e accessibilityPerformPress];
  if (what == 'u') return [e accessibilityPerformIncrement];
  [e setAccessibilityFocused:YES];
  return [e isAccessibilityFocused] && [(__bridge NSView*) page.nativeView() accessibilityFocusedUIElement] == e;
}
static bool axPlace(glint_page& page, const char* name, double& x, double& y)
{
  NSView* view = (__bridge NSView*) page.nativeView();
  id e = axNamed(page, name);
  const NSRect r = [e accessibilityFrame];
  const NSPoint middle = NSMakePoint(NSMidX(r), NSMidY(r));
  const NSPoint p = [view convertPoint:[gWindow convertPointFromScreen:middle] fromView:nil];
  x = p.x; y = p.y;
  return e && [view accessibilityHitTest:middle] == e;
}
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <uiautomation.h>
#include <atomic>
#include <cmath>
#include <functional>
#include <thread>
static void* makeParent(int w, int h)
{
  ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);   // as hosts do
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
  for (const UINT message : { WM_KEYDOWN, WM_KEYUP })
    ::SendMessageW(static_cast<HWND>(page.nativeView()), message, kind == 'u' ? VK_UP : kind == 't' ? VK_TAB : VK_SPACE, 0);
}
#else
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <thread>
static Display* gX;
static void* makeParent(int w, int h)
{
  gX = XOpenDisplay(nullptr);
  if (!gX) return nullptr;
  const Window parent = XCreateSimpleWindow(gX, DefaultRootWindow(gX), 0, 0, w, h, 0, 0, 0);
  XMapWindow(gX, parent);
  XSync(gX, False);
  return reinterpret_cast<void*>(static_cast<uintptr_t>(parent));
}
static void place(glint_page&) {}
static void runOnce()
{
  glint_page::pump();   // the adapter does from the host's timer
  std::this_thread::sleep_for(std::chrono::milliseconds(2));
}
static void send(glint_page& page, XEvent& e)
{
  e.xany.display = gX;
  e.xany.window = static_cast<Window>(reinterpret_cast<uintptr_t>(page.nativeView()));
  XSendEvent(gX, e.xany.window, False, NoEventMask, &e);
  XSync(gX, False);
  for (int i = 0; i < 3; ++i) runOnce();
}
static void mouse(glint_page& page, char kind, int x, int y)
{
  const double scale = std::stod(page.eval("String(window.devicePixelRatio)"));
  const int px = static_cast<int>(std::lround(x * scale)), py = static_cast<int>(std::lround(y * scale));
  XEvent e{};
  if (kind == 'm') { e.type = MotionNotify; e.xmotion.x = px; e.xmotion.y = py; e.xmotion.state = Button1Mask; }
  else
  {
    e.type = kind == 'd' ? ButtonPress : ButtonRelease;
    e.xbutton.x = px; e.xbutton.y = py; e.xbutton.button = Button1; e.xbutton.state = kind == 'u' ? Button1Mask : 0;
  }
  send(page, e);
}
static void press(glint_page& page, char kind)   // u: arrow up, t: Tab, s: Space
{
  for (const int type : { KeyPress, KeyRelease })
  {
    XEvent e{};
    e.type = type;
    e.xkey.keycode = XKeysymToKeycode(gX, kind == 'u' ? XK_Up : kind == 't' ? XK_Tab : XK_space);
    send(page, e);
  }
}
#endif

#ifdef _WIN32
// As Narrator sees it, from a thread of its own: "role value", "" when there is none of that name
static bool axWith(glint_page& page, const char* name, const std::function<bool(IUIAutomationElement*)>& fn)
{
  const auto view = static_cast<HWND>(page.nativeView());
  std::atomic<bool> done{ false };
  bool ok = false;
  std::thread client([&] {
    ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    {
      IUIAutomation* uia = nullptr;
      IUIAutomationElement *root = nullptr, *e = nullptr;
      IUIAutomationCondition* named = nullptr;
      VARIANT v;
      v.vt = VT_BSTR;
      v.bstrVal = ::SysAllocString(std::wstring(name, name + std::strlen(name)).c_str());
      if (SUCCEEDED(::CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation), reinterpret_cast<void**>(&uia)))
          && SUCCEEDED(uia->ElementFromHandle(view, &root)) && root
          && SUCCEEDED(uia->CreatePropertyCondition(UIA_NamePropertyId, v, &named))
          && SUCCEEDED(root->FindFirst(TreeScope_Descendants, named, &e)) && e)
        ok = fn(e);
      ::VariantClear(&v);
      for (IUnknown* p : { static_cast<IUnknown*>(e), static_cast<IUnknown*>(named), static_cast<IUnknown*>(root), static_cast<IUnknown*>(uia) })
        if (p) p->Release();
    }
    ::CoUninitialize();
    done = true;
  });
  while (!done) runOnce();
  client.join();
  return ok;
}
template <class P> static P* axPattern(IUIAutomationElement* e, PATTERNID id)
{
  P* p = nullptr;
  return SUCCEEDED(e->GetCurrentPatternAs(id, __uuidof(P), reinterpret_cast<void**>(&p))) ? p : nullptr;
}
static std::string axSee(glint_page& page, const char* name)
{
  std::string seen;
  axWith(page, name, [&](IUIAutomationElement* e) {
    CONTROLTYPEID type = 0;
    e->get_CurrentControlType(&type);
    seen = std::to_string(type);
    if (type == UIA_ImageControlTypeId) seen = "AXImage";
    else if (auto* range = type == UIA_SliderControlTypeId ? axPattern<IUIAutomationRangeValuePattern>(e, UIA_RangeValuePatternId) : nullptr)
    {
      range->Release();
      seen = "slider ";
      if (auto* value = axPattern<IUIAutomationValuePattern>(e, UIA_ValuePatternId))
      {
        BSTR s = nullptr;
        value->get_CurrentValue(&s);
        for (const wchar_t* c = s; c && *c; ++c) seen += static_cast<char>(*c);
        ::SysFreeString(s);
        value->Release();
      }
    }
    else if (auto* toggle = axPattern<IUIAutomationTogglePattern>(e, UIA_TogglePatternId))
    {
      ToggleState on = ToggleState_Off;
      toggle->get_CurrentToggleState(&on);
      seen = on == ToggleState_On ? "toggle on" : "toggle off";
      toggle->Release();
    }
    else if (auto* item = axPattern<IUIAutomationSelectionItemPattern>(e, UIA_SelectionItemPatternId))
    {
      BOOL on = FALSE;
      item->get_CurrentIsSelected(&on);
      seen = on ? "radio on" : "radio off";
      item->Release();
    }
    return true;
  });
  return seen;
}
static bool axDo(glint_page& page, const char* name, char what)   // p: press, u: up, f: focus
{
  return axWith(page, name, [&](IUIAutomationElement* e) {
    bool ok = false;
    if (what == 'f')
    {
      e->SetFocus();   // the window isn't shown: no keyboard focus to ask about
      return true;
    }
    if (what == 'u')
    {
      if (auto* range = axPattern<IUIAutomationRangeValuePattern>(e, UIA_RangeValuePatternId))
      {
        double now = 0, step = 0;
        range->get_CurrentValue(&now);
        range->get_CurrentSmallChange(&step);
        ok = SUCCEEDED(range->SetValue(now + step));
        range->Release();
      }
      return ok;
    }
    if (auto* item = axPattern<IUIAutomationSelectionItemPattern>(e, UIA_SelectionItemPatternId)) { ok = SUCCEEDED(item->Select()); item->Release(); }
    else if (auto* toggle = axPattern<IUIAutomationTogglePattern>(e, UIA_TogglePatternId)) { ok = SUCCEEDED(toggle->Toggle()); toggle->Release(); }
    return ok;
  });
}
static bool axPlace(glint_page& page, const char* name, double& x, double& y)
{
  RECT r{};
  const bool ok = axWith(page, name, [&](IUIAutomationElement* e) { return SUCCEEDED(e->get_CurrentBoundingRectangle(&r)); });
  POINT at{};
  ::ClientToScreen(static_cast<HWND>(page.nativeView()), &at);
  const double scale = std::stod(page.eval("String(window.devicePixelRatio)"));
  x = ((r.left + r.right) / 2.0 - at.x) / scale;
  y = ((r.top + r.bottom) / 2.0 - at.y) / scale;
  return ok;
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

#if defined(__APPLE__) || defined(_WIN32)
  // A screen reader. glint doesn't speak to those on Linux yet.
  check(axSee(*page, "Scope") == "AXImage", "screen reader: the scope has a name", axSee(*page, "Scope"));
  check(axSee(*page, "Drive") == "slider " + text("#knob-0 .value"), "screen reader: a knob and its value", axSee(*page, "Drive"));
  check(axSee(*page, "Clip") == "radio on" && axSee(*page, "Fold") == "radio off", "screen reader: the modes", axSee(*page, "Clip"));
  check(axSee(*page, "Test tone") == "toggle off", "screen reader: the tone", axSee(*page, "Test tone"));
  double ax = 0, ay = 0;
  middle("#knob-0", x, y);
  check(axPlace(*page, "Drive", ax, ay) && std::abs(ax - x) <= 1 && std::abs(ay - y) <= 1, "screen reader: a knob's place",
        std::to_string(ax) + " " + std::to_string(ay));
  sent.clear();
  const auto before = text("#knob-0 .value");
  check(axDo(*page, "Drive", 'u') && waitFor([&] { return sent.size() == 3; }) && text("#knob-0 .value") > before,
        "screen reader: turns a knob, as one gesture", before + " to " + text("#knob-0 .value") + ", " + std::to_string(sent.size()));
  check(axSee(*page, "Drive") == "slider " + text("#knob-0 .value"), "screen reader: and hears its new value", axSee(*page, "Drive"));
  check(axDo(*page, "Test tone", 'p') && axSee(*page, "Test tone") == "toggle on", "screen reader: presses a button", axSee(*page, "Test tone"));
  check(axDo(*page, "Soft", 'p') && axSee(*page, "Soft") == "radio on" && axSee(*page, "Clip") == "radio off", "screen reader: chooses a mode");
  check(axDo(*page, "Mix", 'f') && page->eval("document.activeElement.id") == "knob-3", "screen reader: moves the focus", page->eval("document.activeElement.id"));
#endif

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

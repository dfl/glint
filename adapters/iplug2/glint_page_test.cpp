// glint_page without a plugin: files, scripts, messages and what it keeps.
// Exits 1 on failure. On Linux it needs a display (xvfb-run).
#include "glint_page.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <thread>

#ifdef __APPLE__
#import <Cocoa/Cocoa.h>
static NSWindow* gWindow;
static void* makeParent()
{
  [NSApplication sharedApplication];
  gWindow = [[NSWindow alloc] initWithContentRect:NSMakeRect(-4000, -4000, 300, 200) styleMask:NSWindowStyleMaskBorderless
                                          backing:NSBackingStoreBuffered defer:NO];
  return (__bridge void*) gWindow.contentView;
}
static void runOnce()
{
  @autoreleasepool { [NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.005]]; }
}
#elif defined(_WIN32)
#include <windows.h>
static void* makeParent()
{
  return ::CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW, 0, 0, 340, 260, nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);
}
static void runOnce()
{
  MSG msg;
  while (::PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) { ::TranslateMessage(&msg); ::DispatchMessageW(&msg); }
  ::Sleep(2);
}
#else
#include <X11/Xlib.h>
static void* makeParent()
{
  static Display* x = XOpenDisplay(nullptr);
  if (!x) return nullptr;
  const Window w = XCreateSimpleWindow(x, DefaultRootWindow(x), 0, 0, 300, 200, 0, 0, 0);
  XMapWindow(x, w);
  XSync(x, False);
  return reinterpret_cast<void*>(static_cast<uintptr_t>(w));
}
static void runOnce()
{
  glint_page::pump();
  std::this_thread::sleep_for(std::chrono::milliseconds(2));
}
#endif

namespace fs = std::filesystem;
static int gChecks = 0, gFailed = 0;
static void check(bool ok, const char* what, const std::string& seen = {})
{
  ++gChecks;
  if (!ok) { ++gFailed; std::printf("FAIL  %s: %s\n", what, seen.c_str()); }
}
static bool waitFor(const std::function<bool()>& done)
{
  for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(2); std::chrono::steady_clock::now() < end;)
  {
    if (done()) return true;
    runOnce();
  }
  return done();
}
static void write(const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }
static std::string utf8(const fs::path& path) { const auto s = path.u8string(); return { s.begin(), s.end() }; }

int main()
{
  const auto dir = fs::temp_directory_path() / (u8"glint page t\u00e9st " + fs::path(std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())).u8string());
  fs::create_directories(dir);
  void* parent = makeParent();
  std::string sent, errors;
  const auto open = [&] {
    return glint_page::open(parent, 300, 200, [&](const std::string& m) { sent += m; },
                            [&](const std::string& level, const std::string& text) { if (level == "error") errors += text + "\n"; });
  };

  // One script beside the page
  write(dir / "beside.html", "<p id=p>Hi</p><script>window.own = 1;</script>");
  write(dir / "beside.js", "window.x = 1; IPlugSendMsg({ msg: 'ready' }); setTimeout(() => { window.x = 2; }, 20);");
  {
    auto page = open();
    check(page != nullptr, "opens");
    if (!page) return 1;
    check(page->load(utf8(dir / "beside.html")), "loads the script beside it", errors);
    check(sent.empty(), "messages don't come from inside a script", sent);
    check(waitFor([&] { return !sent.empty(); }) && sent == R"({"msg":"ready"})", "but from the run loop", sent);
    check(waitFor([&] { return page->eval("x") == "2"; }), "timers run");
    check(page->eval("typeof own") == "undefined", "the page's own scripts don't run then");
  }

  // Its own scripts, and what they keep
  write(dir / "own.html", R"(<p id=p>Hi</p><script>const p = document.getElementById('p');</script>
    <script>p.textContent = localStorage.getItem('text') || 'none';</script>)");
  const auto kept = dir / "kept" / "localStorage.json";
  const std::string odd = "a \"b\" \\ \xc3\xa9 \n \xf0\x9f\x90\xb8";
  {
    auto page = open();
    check(page->load(utf8(dir / "own.html"), utf8(kept)), "runs the page's own scripts", errors);
    check(page->eval("p.textContent") == "none", "nothing kept yet", page->eval("p.textContent"));
    page->eval(R"(localStorage.setItem('text', 'a "b" \\ \u00e9 \n \u{1f438}'); localStorage.setItem('gone', '1'); localStorage.removeItem('gone'))");
    check(fs::exists(kept), "writes the file, in a new folder");
  }
  {
    auto page = open(), other = open();
    page->load(utf8(dir / "own.html"), utf8(kept));
    other->load(utf8(dir / "own.html"), utf8(kept));
    check(page->eval("localStorage.getItem('text')") == odd, "reads it back", page->eval("localStorage.getItem('text')"));
    check(page->eval("String(localStorage.getItem('gone'))") == "null", "without what was removed");
    page->eval("localStorage.setItem('one', '1')");
    other->eval("localStorage.setItem('two', '2'); localStorage.removeItem('text')");
  }
  {
    auto page = open();
    page->load(utf8(dir / "own.html"), utf8(kept));
    const auto all = page->eval("[localStorage.getItem('one'), localStorage.getItem('two'), localStorage.getItem('text')].join()");
    check(all == "1,2,", "two windows don't undo each other", all);
  }
  write(kept, "{\"text\": \"\\u00e9\\ud83d\\udc38\\/\", \"number\": 3, \"nested\": {\"a\": [1, \"}\"]}, \"last\": \"x\"} ");
  {
    auto page = open();
    page->load(utf8(dir / "own.html"), utf8(kept));
    check(page->eval("p.textContent + localStorage.getItem('last')") == "\xc3\xa9\xf0\x9f\x90\xb8/x", "JSON from elsewhere: its strings", page->eval("p.textContent"));
  }
  write(kept, "{\"text\": \"cut");
  {
    auto page = open();
    check(page->load(utf8(dir / "own.html"), utf8(kept)) && page->eval("p.textContent") == "none", "a broken file is an empty one");
  }
  // Files dragged over the page
  write(dir / "drop.html", R"(<style>body { margin: 0; } div { width: 100px; height: 50px; }</style><div id=a></div><div id=b></div>
    <script>var log = []; for (const id of ['a', 'b']) for (const t of ['dragenter', 'dragover', 'dragleave', 'drop'])
      document.getElementById(id).addEventListener(t, (e) => { if (e.target.id === id) log.push(t + ' ' + id); if (t === 'dragover') e.preventDefault(); });</script>)");
  {
    auto page = open();
    page->load(utf8(dir / "drop.html"));
    const auto seen = page->eval("__glintDrag('dragover', 10, 10, []); __glintDrag('dragover', 20, 20, []); __glintDrag('dragover', 10, 70, []);"
                                 "__glintDrag('drop', 10, 70, [{ name: 'x', path: '/x' }]); log.join()");
    check(seen == "dragenter a,dragover a,dragover a,dragenter b,dragleave a,dragover b,drop b", "dragenter before dragover, once per element", seen);
  }
  {
    auto page = open();
    errors.clear();
    write(dir / "none.html", "<p>Hi</p>");
    check(!page->load(utf8(dir / "none.html")) && !page->load(utf8(dir / "missing.html")), "no script, no page: false");
  }
  std::error_code ec;
  fs::remove_all(dir, ec);
  std::printf("%d/%d checks passed\n", gChecks - gFailed, gChecks);
  return gFailed ? 1 : 0;
}

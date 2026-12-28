// glint_shot PAGE.html OUT.png [WIDTH HEIGHT SCALE [SCRIPT.js ...]]: a page as
// glint draws it, to put beside a browser's screenshot. With scripts (glint::js),
// after they ran for a second. Among those, @page runs the page's own scripts
// at its place in the list, and @dark, given first, asks for the dark colours.
// @frames=N then times N frames as a window draws them (scripts, record and
// partial repaint), idle and while the wheel scrolls at the middle; with
// @click=X,Y also while clicking there every other frame.
#include "glint/glint_standalone.hpp"
#include "glint/glint_html_parser/glint_html.hpp"
#include "glint/render/glint_partial_paint.hpp"
#ifdef GLINT_SHOT_JS
#include "glint/glint_js/glint_js.hpp"
#endif
#include "include/core/SkStream.h"
#include "include/encode/SkPngEncoder.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>
#include <thread>
#ifdef __APPLE__
#include <libproc.h>
#include <unistd.h>
#endif

int main(int argc, char** argv)
{
  if (argc < 3) { std::fprintf(stderr, "glint_shot PAGE.html OUT.png [WIDTH HEIGHT SCALE]\n"); return 2; }
  const int w = argc > 3 ? std::atoi(argv[3]) : 1100, h = argc > 4 ? std::atoi(argv[4]) : 720;
  const float scale = argc > 5 ? std::strtof(argv[5], nullptr) : 1.f;
  auto read = [](const std::string& path) {
    std::ifstream in(path);
    return std::string(std::istreambuf_iterator<char>(in), {});
  };
  const std::string page = argv[1], dir = page.substr(0, page.rfind('/') + 1);
  std::string html = read(page);
  if (html.empty()) { std::fprintf(stderr, "can't read %s\n", argv[1]); return 1; }
  const bool ownScripts = std::find(argv, argv + argc, std::string("@page")) != argv + argc;
  // Local stylesheets go into the page.
  std::smatch m;
  const std::regex link(R"re(<link[^>]*href="([^"]+\.css)"[^>]*>)re");
  while (!ownScripts && std::regex_search(html, m, link))
    html = m.prefix().str() + "<style>" + read(dir + m[1].str()) + "</style>" + m.suffix().str();
  gGlintAsyncImageDecode = false;   // every img in the one frame drawn
  glint_document doc{ glint_rect(0, 0, static_cast<float>(w), static_cast<float>(h)), nullptr, [] {} };
  doc.mCanvas.style.display = "flex";   // as glint's windows start
  doc.mCanvas.style.flexDirection = "column";
  glint_html_use_as_page(doc);
  doc.prefersDarkColorScheme = std::find(argv, argv + argc, std::string("@dark")) != argv + argc;
  const auto loaded = glint_html_load_string(doc, html, nullptr, page);
#ifdef GLINT_SHOT_JS
  doc.devicePixelRatio = scale;
  glint_js_runtime js(doc);
  bool ok = true;
  js.onLog = [&](const std::string& level, const std::string& text) {
    ok = ok && level != "error";
    std::fprintf(stderr, "[%s] %s\n", level.c_str(), text.c_str());
  };
  // host.mouse("down 20 30"), also "move", "up" and "wheel": as from the window.
  js.expose("mouse", [&](const std::string& what) {
    char kind[8] = "";
    float x = 0, y = 0;
    static float lastX = 0, lastY = 0;
    static glint_mouse_mod mod{};
    std::sscanf(what.c_str(), "%7s %f %f", kind, &x, &y);
    const std::string k = kind;
    if (k == "down") { mod.L = true; doc.OnMouseDown(x, y, mod); }
    else if (k == "up") { doc.OnMouseUp(x, y, mod); mod.L = false; }
    else if (k == "wheel") doc.OnMouseWheel(lastX, lastY, 0.f, y, mod);
    else if (mod.L) doc.OnMouseDrag(x, y, x - lastX, y - lastY, mod);
    else doc.OnMouseOver(x, y, mod);
    if (k != "wheel") { lastX = x; lastY = y; }
    return std::string();
  });
  for (int i = 6; i < argc; ++i)
  {
    const std::string arg = argv[i];
    if (arg == "@page") js.runScripts(loaded);
    else if (arg.compare(0, 3, "js:") == 0) std::printf("%s\n", js.evalToString(arg.substr(3)).c_str());
    else if (arg[0] != '@') js.eval(read(arg), arg);
  }
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(argc > 6 ? 1 : 0);
  while (std::chrono::steady_clock::now() < end)
  {
    js.pump();
    std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(std::clamp(js.nextDelayMs(), 1.0, 20.0)));
  }
  if (argc > 6) std::fprintf(stderr, "JS heap %.1f MB, %d layouts\n", js.memoryUsed() / 1048576.0, static_cast<int>(glint_perf().layoutPasses));
  int frames = 0;
  for (int i = 6; i < argc; ++i)
    if (std::string(argv[i]).compare(0, 8, "@frames=") == 0) frames = std::atoi(argv[i] + 8);
  if (frames > 0)
  {
    const int pw = static_cast<int>(w * scale), ph = static_cast<int>(h * scale);
    glint_partial_painter painter;
    SkBitmap buffer;
    buffer.allocPixels(SkImageInfo::MakeN32Premul(pw, ph));
    using ms = std::chrono::duration<double, std::milli>;
    // Instructions: unlike times, they don't depend on the core the frame ran on.
    auto instructions = [] {
#ifdef __APPLE__
      rusage_info_v4 ri{};
      if (proc_pid_rusage(getpid(), RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*>(&ri)) == 0) return static_cast<double>(ri.ri_instructions);
#endif
      return 0.0;
    };
    auto run = [&](const char* what, float wheel, float clickX = 0.f, float clickY = 0.f) {
      double total = 0, scripts = 0, record = 0, instr = 0, damaged = 0;
      auto& perf = glint_perf();
      const auto layouts = perf.layoutPasses;
      const double styles = perf.tickMs, layout = perf.layoutMs;
      for (int f = 0; f < frames; ++f)
      {
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
        const double i0 = instructions();
        const auto t0 = std::chrono::steady_clock::now();
        if (wheel != 0.f) doc.OnMouseWheel(w * 0.5f, h * 0.5f, 0.f, wheel, glint_mouse_mod{});
        if (clickX > 0.f && f % 2 == 0)
        {
          glint_mouse_mod m{};
          m.L = true;
          doc.OnMouseOver(clickX, clickY, glint_mouse_mod{});
          doc.OnMouseDown(clickX, clickY, m);
          doc.OnMouseUp(clickX, clickY, m);
        }
        js.pump();
        const auto t1 = std::chrono::steady_clock::now();
        const bool changed = painter.record(pw, ph, scale, SK_ColorWHITE, [&](SkCanvas& c) { doc.DrawToCanvas(c); });
        const auto t2 = std::chrono::steady_clock::now();
        for (SkRegion::Iterator r(painter.damage()); !r.done(); r.next()) damaged += double(r.rect().width()) * r.rect().height();
        if (changed)
        {
          SkCanvas c(buffer);
          painter.paint(0, c);
        }
        scripts += ms(t1 - t0).count();
        record += ms(t2 - t1).count();
        total += ms(std::chrono::steady_clock::now() - t0).count();
        instr += instructions() - i0;
      }
      const int laidOut = static_cast<int>(perf.layoutPasses - layouts);
      std::printf("%s: %.2f ms/frame, %.1f M instructions (events and scripts %.2f, record %.2f, paint %.2f; styles %.2f), %d layouts of %.1f ms, %.1f%% damaged\n",
                  what, total / frames, instr / frames / 1e6, scripts / frames, record / frames, (total - scripts - record) / frames,
                  (perf.tickMs - styles) / frames, laidOut, laidOut ? (perf.layoutMs - layout) / laidOut : 0.0,
                  100 * damaged / frames / (double(pw) * ph));
    };
    run("idle", 0.f);
    run("scroll", 1.f);
    for (int i = 6; i < argc; ++i)
    {
      float x = 0, y = 0;
      if (std::sscanf(argv[i], "@click=%f,%f", &x, &y) == 2) run("click", 0.f, x, y);
    }
    // What the frames painted, against the last one drawn whole and afresh.
    painter.record(pw, ph, scale, SK_ColorWHITE, [&](SkCanvas& c) { doc.DrawToCanvas(c); });
    { SkCanvas c(buffer); painter.paint(0, c); }
    glint_element::sPaintCache = false;
    glint_partial_painter fresh;
    fresh.record(pw, ph, scale, SK_ColorWHITE, [&](SkCanvas& c) { doc.DrawToCanvas(c); });
    glint_element::sPaintCache = true;
    SkBitmap whole;
    whole.allocPixels(buffer.info());
    { SkCanvas c(whole); fresh.paint(0, c); }
    int differ = 0, most = 0;
    for (int y = 0; y < ph; ++y)
      for (int x = 0; x < pw; ++x)
      {
        const uint32_t a = *buffer.getAddr32(x, y), b = *whole.getAddr32(x, y);
        if (a == b) continue;
        ++differ;
        for (int k = 0; k < 32; k += 8) most = std::max(most, std::abs(int(a >> k & 255) - int(b >> k & 255)));
      }
    std::printf("frames against a whole paint: %d pixels differ, by up to %d\n", differ, most);
  }
#endif
  SkBitmap shot;
  shot.allocPixels(SkImageInfo::Make(static_cast<int>(w * scale), static_cast<int>(h * scale), kN32_SkColorType, kPremul_SkAlphaType));
  SkCanvas canvas(shot);
  for (int i = 0; i < 3; ++i)
  {
    canvas.save();
    canvas.clear(SK_ColorWHITE);
    canvas.scale(scale, scale);
    doc.DrawToCanvas(canvas);
    canvas.restore();
  }
  SkFILEWStream out(argv[2]);
#ifdef GLINT_SHOT_JS
  if (!ok) { SkPngEncoder::Encode(&out, shot.pixmap(), {}); return 1; }
#endif
  return SkPngEncoder::Encode(&out, shot.pixmap(), {}) ? 0 : 1;
}

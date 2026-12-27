// glint_shot PAGE.html OUT.png [WIDTH HEIGHT SCALE [SCRIPT.js ...]]: a page as
// glint draws it, to put beside a browser's screenshot. With scripts (glint::js),
// after they ran for a second. Among those, @page runs the page's own scripts
// at its place in the list, and @dark, given first, asks for the dark colours.
#include "glint/glint_standalone.hpp"
#include "glint/glint_html_parser/glint_html.hpp"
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

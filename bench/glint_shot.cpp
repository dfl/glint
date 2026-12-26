// glint_shot PAGE.html OUT.png [WIDTH HEIGHT SCALE]: a page as glint draws it, to
// put beside a browser's screenshot.
#include "glint/glint_standalone.hpp"
#include "glint/glint_html_parser/glint_html.hpp"
#include "include/core/SkStream.h"
#include "include/encode/SkPngEncoder.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>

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
  // Local stylesheets go into the page.
  std::smatch m;
  const std::regex link(R"re(<link[^>]*href="([^"]+\.css)"[^>]*>)re");
  while (std::regex_search(html, m, link))
    html = m.prefix().str() + "<style>" + read(dir + m[1].str()) + "</style>" + m.suffix().str();
  glint_document doc{ glint_rect(0, 0, static_cast<float>(w), static_cast<float>(h)), nullptr, [] {} };
  doc.mCanvas.style.display = "flex";   // as glint's windows start
  doc.mCanvas.style.flexDirection = "column";
  glint_html_use_as_page(doc);
  glint_html_load_string(doc, html);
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
  return SkPngEncoder::Encode(&out, shot.pixmap(), {}) ? 0 : 1;
}

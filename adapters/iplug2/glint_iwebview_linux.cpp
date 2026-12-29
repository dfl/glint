#include "glint_iwebview.hpp"

#include <algorithm>
#include <cstdlib>
#include <dlfcn.h>
#include <filesystem>

// iPlug2's formats call this from their timers on the UI thread.
extern "C" void IPlugLinuxWebViewPump() { glint_page::pump(); }

namespace glint_iwebview {

std::unique_ptr<frame> makeFrame(void*, iplug::IWebView*, std::function<glint_page*()> page)
{
#ifdef APP_API
  // The app's window has its menu bar inside; both are told by iPlug2's host.
  const auto number = [](const char* name, double least, double most, double otherwise) {
    const char* text = std::getenv(name);
    return text ? std::clamp(std::strtod(text, nullptr), least, most) : otherwise;
  };
  page()->place(0, static_cast<int>(number("IPLUG2_MENU_OFFSET", 0, 200, 0)),
                static_cast<float>(number("IPLUG2_SCREEN_SCALE", 1, 8, 1)));
#endif
  return nullptr;
}

// "Name.clap.resources/web", a VST3's "Contents/Resources/web", or beside the
// app "Resources/web".
bool findPage(const char* fileName, const char*, WDL_String& path)
{
  Dl_info info{};
  if (!dladdr(reinterpret_cast<void*>(&IPlugLinuxWebViewPump), &info)) return false;
  std::error_code ec;
  const auto self = std::filesystem::absolute(info.dli_fname, ec);
  auto folder = self.parent_path();
  if (self.extension() == ".clap") folder = self.string() + ".resources";
  else if (folder.parent_path().filename() == "Contents") folder = folder.parent_path() / "Resources";
  else folder /= "Resources";
  const auto page = folder / "web" / fileName;
  path.Set(page.string().c_str());
  return std::filesystem::exists(page, ec);
}

}  // namespace glint_iwebview

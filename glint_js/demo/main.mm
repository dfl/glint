// glint_js_demo <dir> [--play]: runs <dir>/index.html and page.js in a window.
#import <Cocoa/Cocoa.h>

#include "glint/glint_window.hpp"
#include "glint/glint_standalone.hpp"
#include "glint/glint_html_parser/glint_html.hpp"
#include "glint/glint_js/glint_js.hpp"

#include <fstream>
#include <iterator>

static std::string readFile(const std::string& path)
{
  std::ifstream f(path, std::ios::binary);
  return { std::istreambuf_iterator<char>(f), {} };
}

class demo_window final : public glint_window
{
public:
  demo_window(std::string dir, bool play) : mDir(std::move(dir)), mPlay(play) {}

protected:
  const wchar_t* windowClassName() const override { return L"glint_js_demo"; }
  const wchar_t* windowTitle() const override { return L"glint::js demo"; }
  int defaultWidth() const override { return 720; }
  int defaultHeight() const override { return 320; }
  bool useGpu() const override { return !std::getenv("GLINT_DEMO_CPU"); }

  void buildUI() override
  {
    glint_html_load_string(*mOwnRoot, readFile(mDir + "/index.html"));
    mJs = std::make_unique<glint_js_runtime>(*mOwnRoot);
    mJs->onSchedule = [this] { arm(); };
    mJs->eval(readFile(mDir + "/page.js"), "page.js");
    if (mPlay) mJs->eval("toggle()");
  }
  void onDestroyed() override { mJs.reset(); [NSApp terminate:nil]; }
  void onTimerFired(int) override
  {
    mArmed = false;
    if (!mJs) return;
    mJs->pump();
    arm();
    if (std::getenv("GLINT_DEMO_STATS") && ++mPumps % 240 == 0)
    {
      int count = 0;
      size_t bytes = 0;
      if (mGrContext) mGrContext->getResourceCacheUsage(&count, &bytes);
      std::fprintf(stderr, "skia gpu cache: %d resources, %.1f MB; js heap: %.2f MB\n",
                   count, bytes / 1048576.0, mJs->memoryUsed() / 1048576.0);
    }
  }

private:
  // One-shot wake-ups only: an idle page costs no timer.
  void arm()
  {
    if (mArmed || mBusy) return;
    mBusy = true;
    const double ms = mJs ? mJs->nextDelayMs() : -1;
    mBusy = false;
    if (ms < 0) return;
    mArmed = true;
    setTimer(1, std::max(ms, 1.0) / 1000.0, true);
  }

  std::string mDir;
  int mPumps = 0;
  bool mPlay = false, mArmed = false, mBusy = false;
  std::unique_ptr<glint_js_runtime> mJs;
};

int main(int argc, char** argv)
{
  @autoreleasepool
  {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    demo_window w(argc > 1 ? argv[1] : ".", argc > 2 && std::string(argv[2]) == "--play");
    w.startThread();
    [NSApp run];
  }
}

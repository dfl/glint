// uitest_host <binary in the .clap> <plugin index> <windows> [seconds] [reopen]
// Opens plugin windows without a DAW; reopen closes and opens them again.
// SNAP=<file.png>: saves what a CPU-drawn glint window shows after 4 seconds.
#import <Cocoa/Cocoa.h>
#import <CoreImage/CoreImage.h>
#import <IOSurface/IOSurface.h>
#include <clap/clap.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <vector>

struct open_window { const clap_plugin_t* p; const clap_plugin_gui_t* gui; NSWindow* w; };

int main(int argc, char** argv)
{
  if (argc < 4) return 2;
  void* lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
  if (!lib) { std::puts(dlerror()); return 1; }
  auto* entry = static_cast<const clap_plugin_entry_t*>(dlsym(lib, "clap_entry"));
  entry->init(argv[1]);
  auto* f = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
  static const clap_host_t host = { CLAP_VERSION, nullptr, "uitest", "", "", "1",
    [](const clap_host_t*, const char*) -> const void* { return nullptr; },
    [](const clap_host_t*) {}, [](const clap_host_t*) {}, [](const clap_host_t*) {} };
  [NSApplication sharedApplication];
  [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];

  static std::vector<open_window> open;
  const int which = std::atoi(argv[2]), windows = std::atoi(argv[3]);
  auto show = [=] {
    for (int i = 0; i < windows; ++i)
    {
      @autoreleasepool
      {
        const clap_plugin_t* p = f->create_plugin(f, &host, f->get_plugin_descriptor(f, which)->id);
        p->init(p);
        auto* gui = static_cast<const clap_plugin_gui_t*>(p->get_extension(p, CLAP_EXT_GUI));
        uint32_t w = 0, h = 0;
        gui->create(p, CLAP_WINDOW_API_COCOA, false);
        gui->get_size(p, &w, &h);
        NSWindow* win = [[NSWindow alloc] initWithContentRect:NSMakeRect(60 + 180 * i, 200 - 70 * i, w, h)
          styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
        win.releasedWhenClosed = NO;
        win.level = NSFloatingWindowLevel;
        [win orderFrontRegardless];
        clap_window_t cw{ CLAP_WINDOW_API_COCOA };
        cw.cocoa = (__bridge void*) win.contentView;
        gui->set_parent(p, &cw);
        gui->show(p);
        open.push_back({ p, gui, win });
      }
    }
  };
  auto hide = [] {
    for (auto& o : open) { o.gui->destroy(o.p); o.p->destroy(o.p); [o.w close]; }
    open.clear();
  };
  show();
  if (argc > 5)
    [NSTimer scheduledTimerWithTimeInterval:0.4 repeats:YES block:^(NSTimer*) { hide(); show(); }];
  if (const char* snap = std::getenv("SNAP"))
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 4 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
      id shown = open.front().w.contentView.subviews.firstObject.layer.contents;
      if (!shown || CFGetTypeID((__bridge CFTypeRef) shown) != IOSurfaceGetTypeID()) { std::puts("no surface"); return; }
      CIImage* image = [CIImage imageWithIOSurface:(__bridge IOSurfaceRef) shown];
      NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithCIImage:image];
      [[rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}] writeToFile:@(snap) atomically:YES];
    });
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t) ((argc > 4 ? std::atof(argv[4]) : 10) * NSEC_PER_SEC)),
    dispatch_get_main_queue(), ^{ hide(); std::puts("closed cleanly"); std::fflush(stdout); [NSApp stop:nil]; std::exit(0); });
  [NSApp run];
}

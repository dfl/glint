#include "glint_page_platform.hpp"

#import <Cocoa/Cocoa.h>

void glint_page_timer::start(double ms, std::function<void()> fn)
{
  cancel();
  NSTimer* timer = [NSTimer timerWithTimeInterval:ms / 1000.0 repeats:NO block:^(NSTimer*) {
    const auto run = fn;   // it may delete this timer's owner
    CFRelease(mTimer);
    mTimer = nullptr;
    run();
  }];
  mTimer = (void*) CFBridgingRetain(timer);
  [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
}

void glint_page_timer::cancel()
{
  if (!mTimer) return;
  NSTimer* timer = CFBridgingRelease(mTimer);
  mTimer = nullptr;
  [timer invalidate];
}

void glint_page_show(void* view, bool shown) { ((__bridge NSView*) view).hidden = !shown; }
void glint_page_print(const std::string& text) { NSLog(@"%s", text.c_str()); }

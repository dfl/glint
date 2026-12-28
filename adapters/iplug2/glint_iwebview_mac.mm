#if !__has_feature(objc_arc)
#error This file must be compiled with ARC (-fobjc-arc)
#endif

#import <AppKit/AppKit.h>

#include "glint_iwebview.hpp"
#include "IPlugEditorDelegate.h"

namespace iplug {
extern bool GetResourcePathFromBundle(const char* fileName, const char* searchExt, WDL_String& fullPath,
                                      const char* bundleID);
}

namespace glint_iwebview {
bool findPage(const char* fileName, const char* bundleID, WDL_String& path)
{
  WDL_String inWeb("web/");
  inWeb.Append(fileName);
  return iplug::GetResourcePathFromBundle(inWeb.Get(), inWeb.get_fileext() + 1, path, bundleID);
}
}  // namespace glint_iwebview

#ifndef AU_API

std::unique_ptr<glint_iwebview::frame> glint_iwebview::makeFrame(void*, iplug::IWebView*, std::function<glint_page*()>)
{
  return nullptr;
}

#else

#define GLINT_JOIN_(a, b) a##b
#define GLINT_JOIN(a, b) GLINT_JOIN_(a, b)
#define GlintResizeHandle GLINT_JOIN(GlintResizeHandle_, OBJC_PREFIX)   // classes are global to the process

// The corner of an AU's window. REAPER never resizes an AU's view, it follows
// the size the view gives itself. Its window may show less than the whole view:
// the handle is in the corner of what shows.
@interface GlintResizeHandle : NSView {
  iplug::IEditorDelegate *delegate;
  NSPoint grabbed;
  NSSize before;
  NSTimer *follow;
}
@end

@implementation GlintResizeHandle
- (instancetype)initIn:(NSView *)view delegate:(iplug::IEditorDelegate *)d {
  self = [super initWithFrame:NSMakeRect(NSMaxX(view.bounds) - 16, 0, 16, 16)];
  delegate = d;
  self.autoresizingMask = NSViewMinXMargin | NSViewMaxYMargin;
  self.toolTip = @"Drag to resize";
  self.wantsLayer = YES; // like the page's view, to be drawn above it
  [view addSubview:self];
  return self;
}
// No notification tells of every way a host crops or scrolls its plugins
- (void)viewDidMoveToWindow {
  [super viewDidMoveToWindow];
  [follow invalidate];
  follow = nil;
  if (!self.window)
    return;
  __weak GlintResizeHandle *weakSelf = self;
  follow = [NSTimer timerWithTimeInterval:0.1 repeats:YES block:^(NSTimer *) { [weakSelf toVisibleCorner]; }];
  [NSRunLoop.mainRunLoop addTimer:follow forMode:NSRunLoopCommonModes];
  [self toVisibleCorner];
}
// visibleRect may reach past a view that doesn't clip (macOS 14)
- (NSRect)shown {
  return NSIntersectionRect(self.superview.visibleRect, self.superview.bounds);
}
- (void)toVisibleCorner {
  const NSRect shown = [self shown];
  if (shown.size.width < 16 || shown.size.height < 16)
    return;
  const NSPoint corner = NSMakePoint(NSMaxX(shown) - 16, NSMinY(shown));
  if (!NSEqualPoints(corner, self.frame.origin))
    [self setFrameOrigin:corner];
}
- (BOOL)acceptsFirstMouse:(NSEvent *)event {
  return YES;
}
- (BOOL)mouseDownCanMoveWindow {
  return NO;
}
- (void)drawRect:(NSRect)dirty {
  NSBezierPath *lines = [NSBezierPath bezierPath];
  for (int i = 4; i <= 12; i += 4) {
    [lines moveToPoint:NSMakePoint(14 - i, 2)];
    [lines lineToPoint:NSMakePoint(14, 2 + i)];
  }
  lines.lineWidth = 1.5;
  [[NSColor colorWithWhite:1 alpha:0.5] setStroke];
  [lines stroke];
}
// On the screen: the window may move or grow under the mouse
- (NSPoint)at:(NSEvent *)event {
  return [self.window convertPointToScreen:event.locationInWindow];
}
- (void)mouseDown:(NSEvent *)event {
  grabbed = [self at:event];
  before = [self shown].size;
}
- (void)mouseDragged:(NSEvent *)event {
  const NSPoint now = [self at:event];
  int w = (int)std::lround(before.width + now.x - grabbed.x), h = (int)std::lround(before.height + grabbed.y - now.y);
  delegate->ConstrainEditorResize(w, h);
  delegate->SetEditorSize(w, h); // for the next window
  NSView *view = self.superview;
  NSRect frame = view.frame;
  if (!view.superview.isFlipped)
    frame.origin.y += frame.size.height - h; // its top stays
  frame.size = NSMakeSize(w, h);
  view.frame = frame;
}
- (void)mouseUp:(NSEvent *)event {
}
@end

namespace {

// An AU host sizes the plugin's view itself, if the view says that it may, and
// tells the plugin nothing. The other formats have calls for it.
struct au_frame final : glint_iwebview::frame
{
  au_frame(NSView* parent, iplug::IWebView* owner, std::function<glint_page*()> page) : owner(owner), page(page)
  {
    parent.autoresizingMask = NSViewWidthSizable | NSViewHeightSizable;
    parent.postsFrameChangedNotifications = YES;
    __weak NSView* weak = parent;
    resized = [NSNotificationCenter.defaultCenter
      addObserverForName:NSViewFrameDidChangeNotification object:parent queue:nil usingBlock:^(NSNotification*) {
        const NSSize size = weak.bounds.size;
        if (size.width >= 1 && size.height >= 1 && this->page())
          this->page()->resize((int) std::lround(size.width), (int) std::lround(size.height));
      }];
  }
  ~au_frame() override
  {
    [NSNotificationCenter.defaultCenter removeObserver:resized];
    [handle removeFromSuperview];
  }
  // Now, as iPlug2 puts the page in front once it is open.
  void pageLoading() override
  {
    auto* delegate = dynamic_cast<iplug::IEditorDelegate*>(owner);
    if (!handle && delegate && page())
      handle = [[GlintResizeHandle alloc] initIn:((__bridge NSView*) page()->nativeView()).superview delegate:delegate];
  }
  iplug::IWebView* owner;
  std::function<glint_page*()> page;
  id resized = nil;
  NSView* handle = nil;
};

}  // namespace

std::unique_ptr<glint_iwebview::frame> glint_iwebview::makeFrame(void* parent, iplug::IWebView* owner,
                                                                std::function<glint_page*()> page)
{
  return std::make_unique<au_frame>((__bridge NSView*) parent, owner, std::move(page));
}

#endif  // AU_API

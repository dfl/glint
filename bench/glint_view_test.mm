// What the macOS view tells a page: keys and their places, the window's focus,
// the system's appearance, tooltips; and which keys it leaves to the host.
// The window is never seen.
#import <Cocoa/Cocoa.h>
#include "glint/glint_view.hpp"
#include "glint/glint_standalone.hpp"
#include "glint/glint_html_parser/glint_html.hpp"
#include "glint/glint_js/glint_js.hpp"

#include <cstdio>
#include <string>

static int checks = 0, failures = 0;
static void expect(glint_js_runtime& js, const char* what, const char* code, const std::string& want)
{
  const auto got = js.evalToString(code);
  ++checks;
  if (got != want) { ++failures; std::printf("FAIL  %s: \"%s\", not \"%s\"\n", what, got.c_str(), want.c_str()); }
}

@interface TestWindow : NSWindow { @public BOOL key; }
@end
@implementation TestWindow
- (BOOL) isKeyWindow { return key; }
- (BOOL) canBecomeKeyWindow { return YES; }
- (void) setKey:(BOOL) on
{
  key = on;
  [NSNotificationCenter.defaultCenter postNotificationName:on ? NSWindowDidBecomeKeyNotification : NSWindowDidResignKeyNotification object:self];
}
@end

static std::string left;   // keys that came through to the host
@interface HostView : NSView
@end
@implementation HostView
- (BOOL) isFlipped { return YES; }
- (BOOL) acceptsFirstResponder { return YES; }
- (void) keyDown:(NSEvent*) e { left += "+"; left += e.characters.UTF8String; }
- (void) keyUp:(NSEvent*) e { left += "-"; left += e.characters.UTF8String; }
@end

int main()
{
  @autoreleasepool
  {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyProhibited];
    TestWindow* window = [[TestWindow alloc] initWithContentRect:NSMakeRect(-20000, -20000, 300, 200)
      styleMask:NSWindowStyleMaskBorderless backing:NSBackingStoreBuffered defer:NO];
    window.releasedWhenClosed = NO;
    window.alphaValue = 0;
    window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
    window.contentView = [[HostView alloc] initWithFrame:NSMakeRect(0, 0, 300, 200)];
    [window orderBack:nil];

    glint::glint_view_options o;
    o.parent = (__bridge void*) window.contentView;
    o.width = 300; o.height = 200;
    o.gpu = glint_backend::CPU;
    auto view = glint::createView(o);
    auto& doc = view->document();
    glint_html_use_as_page(doc);
    glint_html_load_string(doc, "<style>body{margin:0} div,input{position:absolute;left:0;width:100px;height:20px}</style>"
      "<div id=a title='Turn me' tabindex=0><b id=in>x</b></div><input id=t style='top:40px'><div id=n style='top:80px'>n</div>");
    glint_js_runtime js(doc);
    js.eval("let log = ''; const take = () => { const l = log; log = ''; return l; };"
      "for (const t of ['focus', 'blur']) window.addEventListener(t, () => { log += t + ' '; });"
      "window.addEventListener('keydown', (e) => { log += `${e.code}${e.metaKey ? ' meta' : ''}${e.ctrlKey ? ' ctrl' : ''} `; if (e.code === 'KeyZ') e.preventDefault(); });"
      "matchMedia('(prefers-color-scheme: dark)').addEventListener('change', (e) => { log += e.matches ? 'dark ' : 'light '; });");
    doc.updateStyleAndLayout();
    NSView* v = (__bridge NSView*) view->nativeHandle();
    auto key = [&](NSString* s, unsigned short code, NSEventModifierFlags flags = 0) {
      for (NSEventType t : { NSEventTypeKeyDown, NSEventTypeKeyUp })
      {
        NSEvent* e = [NSEvent keyEventWithType:t location:NSZeroPoint modifierFlags:flags timestamp:0 windowNumber:window.windowNumber
          context:nil characters:s charactersIgnoringModifiers:s isARepeat:NO keyCode:code];
        t == NSEventTypeKeyDown ? [v keyDown:e] : [v keyUp:e];
      }
    };
    auto came = [&](const char* what, const std::string& want) {
      ++checks;
      if (left != want) { ++failures; std::printf("FAIL  %s: the host got \"%s\", not \"%s\"\n", what, left.c_str(), want.c_str()); }
      left.clear();
    };

    expect(js, "not focused yet", "document.hasFocus()", "false");
    [window setKey:YES];
    expect(js, "a key window is not enough", "take()", "");
    [window makeFirstResponder:v];
    expect(js, "the view gets the keyboard", "take()", "focus ");
    [window setKey:NO];
    expect(js, "the window loses it", "take()", "blur ");
    [window setKey:YES];
    [window makeFirstResponder:window.contentView];
    expect(js, "another view takes it", "take()", "focus blur ");
    [window makeFirstResponder:v];
    js.eval("take()");

    key(@"z", 6);
    expect(js, "a key's place", "take()", "KeyZ ");
    came("a key the page took", "-z");
    key(@" ", 49);
    expect(js, "Space", "take()", "Space ");
    came("a key it did not", "+ - ");
    key(@"7", 26, NSEventModifierFlagCommand);
    expect(js, "Command", "take()", "Digit7 meta ");
    left.clear();
    js.eval("document.getElementById('t').focus()");
    key(@"q", 12); key(@" ", 49);
    expect(js, "typing", "document.getElementById('t').value", "q ");
    came("typing", "");
    js.eval("document.getElementById('t').blur(); take()");

    expect(js, "by day", "matchMedia('(prefers-color-scheme: dark)').matches", "false");
    window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameDarkAqua];
    [window.contentView layoutSubtreeIfNeeded];
    [NSRunLoop.currentRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    expect(js, "the system goes dark", "take()", "dark ");

    js.eval("window.addEventListener('resize', () => { log += 'resize ' + innerWidth + ' '; })");
    view->resize(320, 200);
    view->resize(320, 200);
    expect(js, "the view's new size", "take()", "resize 320 ");

    auto tip = [&](double x, double y, NSString* want, const char* what) {
      NSEvent* e = [NSEvent mouseEventWithType:NSEventTypeMouseMoved location:[v convertPoint:NSMakePoint(x, y) toView:nil]
        modifierFlags:0 timestamp:0 windowNumber:window.windowNumber context:nil eventNumber:0 clickCount:0 pressure:0];
      [v mouseMoved:e];
      NSString* got = [v respondsToSelector:@selector(view:stringForToolTip:point:userData:)]
        ? [(id<NSViewToolTipOwner>) v view:v stringForToolTip:0 point:NSMakePoint(x, y) userData:nil] : @"none at all";
      ++checks;
      if (!(got == want || [got isEqualToString:want])) { ++failures; std::printf("FAIL  %s: %s\n", what, got.UTF8String); }
    };
    tip(5, 5, @"Turn me", "a title is a tooltip");
    tip(5, 85, nil, "no title, no tooltip");

    [window close];
  }
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}

// webview_demo <dir> [--play]: the same page in WKWebView, for comparison.
#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>

int main(int argc, char** argv)
{
  @autoreleasepool
  {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    NSRect r = NSMakeRect(200, 200, 720, 320);
    NSWindow* w = [[NSWindow alloc] initWithContentRect:r
      styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];
    WKWebViewConfiguration* cfg = [WKWebViewConfiguration new];
    if (argc > 2 && !strcmp(argv[2], "--play"))
      [cfg.userContentController addUserScript:[[WKUserScript alloc] initWithSource:@"toggle()"
        injectionTime:WKUserScriptInjectionTimeAtDocumentEnd forMainFrameOnly:YES]];
    WKWebView* v = [[WKWebView alloc] initWithFrame:r configuration:cfg];
    NSURL* dir = [NSURL fileURLWithPath:@(argc > 1 ? argv[1] : ".") isDirectory:YES];
    [v loadFileURL:[dir URLByAppendingPathComponent:@"index.html"] allowingReadAccessToURL:dir];
    w.contentView = v;
    [w orderFrontRegardless];
    // Says whether macOS is drawing the page: a hidden one gets no animation frames.
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 4 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
      [v evaluateJavaScript:@"document.visibilityState + ' step=' + step" completionHandler:^(id r, NSError* e) {
        NSLog(@"page: %@ window visible: %d", r, (w.occlusionState & NSWindowOcclusionStateVisible) != 0);
      }];
    });
    [NSApp run];
  }
}

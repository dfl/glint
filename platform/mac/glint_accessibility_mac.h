#pragma once

// glint_accessibility_mac.h - a view's document for VoiceOver and other users
// of macOS' accessibility. The view answers accessibilityChildren,
// accessibilityFocusedUIElement and accessibilityHitTest: from it.

#import <Cocoa/Cocoa.h>

class glint_document;

@interface GlintAxHost : NSObject
- (instancetype) initWithView:(NSView*) view document:(glint_document*) document;   // neither retained
- (void) close;                               // before the document or the view goes
- (NSArray*) children;
- (id) focused;                               // nil: the view itself
- (id) hitTest:(NSPoint) screenPoint;         // nil: the view itself
- (void) poll;                                // on each frame: tells what changed
@end

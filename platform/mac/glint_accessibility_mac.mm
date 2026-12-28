#include "glint_accessibility_mac.h"
#include "../../glint_standalone.hpp"
#include "../../accessibility/glint_accessibility.hpp"

using role = glint_ax_role;

@class GlintAxElement;

@interface GlintAxHost ()
{
@public
  NSView*              mView;
  glint_document*      mDoc;
  glint_ax_state       mState;
  NSMutableDictionary<NSNumber*, GlintAxElement*>* mElements;
}
- (GlintAxElement*) elementFor:(uint64_t) nodeId;
- (NSArray*) elementsFor:(const std::vector<int>&) indices in:(const glint_ax_tree&) tree;
@end

@interface GlintAxElement : NSAccessibilityElement
{
@public
  GlintAxHost* mHost;   // nil once closed: a screen reader can hold on to the element
  uint64_t     mNode;
}
@end

static NSString* text(const std::string& s)
{
  NSString* t = [NSString stringWithUTF8String:s.c_str()];
  return t ? t : @"";
}

@implementation GlintAxElement

- (const glint_ax_node*) node
{
  return mHost && mHost->mDoc ? mHost->mState.find(*mHost->mDoc, mNode) : nullptr;
}

- (BOOL) isAccessibilityElement { return YES; }

- (NSAccessibilityRole) accessibilityRole
{
  const auto* n = [self node];
  if (!n) return NSAccessibilityUnknownRole;
  switch (n->role)
  {
    case role::text:       return NSAccessibilityStaticTextRole;
    case role::heading:    return @"AXHeading";
    case role::button:     return NSAccessibilityButtonRole;
    case role::checkbox:
    case role::toggle:     return NSAccessibilityCheckBoxRole;
    case role::radio:
    case role::tab:        return NSAccessibilityRadioButtonRole;
    case role::radiogroup: return NSAccessibilityRadioGroupRole;
    case role::slider:     return NSAccessibilitySliderRole;
    case role::spinbutton: return NSAccessibilityIncrementorRole;
    case role::progress:   return NSAccessibilityProgressIndicatorRole;
    case role::textbox:    return n->multiline ? NSAccessibilityTextAreaRole : NSAccessibilityTextFieldRole;
    case role::combobox:   return NSAccessibilityPopUpButtonRole;
    case role::link:       return NSAccessibilityLinkRole;
    case role::image:      return NSAccessibilityImageRole;
    case role::list:       return NSAccessibilityListRole;
    case role::tablist:    return NSAccessibilityTabGroupRole;
    case role::toolbar:    return NSAccessibilityToolbarRole;
    case role::menu:       return NSAccessibilityMenuRole;
    case role::menuitem:   return NSAccessibilityMenuItemRole;
    default:               return NSAccessibilityGroupRole;
  }
}

- (NSAccessibilitySubrole) accessibilitySubrole
{
  const auto* n = [self node];
  if (!n) return nil;
  if (n->role == role::toggle) return NSAccessibilityToggleSubrole;
  if (n->role == role::tab) return NSAccessibilityTabButtonSubrole;
  if (const auto* i = dynamic_cast<const glint_input*>(n->el); i && i->type == "password") return NSAccessibilitySecureTextFieldSubrole;
  return nil;
}

- (NSString*) accessibilityRoleDescription
{
  return NSAccessibilityRoleDescription([self accessibilityRole], [self accessibilitySubrole]);
}

- (NSString*) accessibilityLabel
{
  const auto* n = [self node];
  return !n || n->role == role::text || n->name.empty() ? nil : text(n->name);
}

- (id) accessibilityValue
{
  const auto* n = [self node];
  if (!n) return nil;
  if (n->role == role::text) return text(n->name);
  if (n->role == role::heading) return @(n->level);
  if (n->checked >= 0) return @(n->checked);
  if (n->hasRange) return @(n->now);
  return n->role == role::textbox || n->role == role::combobox ? text(n->value) : nil;
}

- (NSString*) accessibilityValueDescription
{
  const auto* n = [self node];
  return n && n->hasRange ? text(n->value) : nil;
}

- (id) accessibilityMinValue { const auto* n = [self node]; return n && n->hasRange ? @(n->min) : nil; }
- (id) accessibilityMaxValue { const auto* n = [self node]; return n && n->hasRange ? @(n->max) : nil; }
- (NSString*) accessibilityHelp { const auto* n = [self node]; return n && !n->description.empty() ? text(n->description) : nil; }
- (NSString*) accessibilityIdentifier { const auto* n = [self node]; return n ? text(n->el->id) : nil; }
- (BOOL) isAccessibilityEnabled { const auto* n = [self node]; return n && !n->disabled; }
- (BOOL) isAccessibilityExpanded { const auto* n = [self node]; return n && n->expanded == 1; }
- (BOOL) isAccessibilitySelected { const auto* n = [self node]; return n && n->checked == 1; }
- (NSInteger) accessibilityNumberOfCharacters { const auto* n = [self node]; return n ? (NSInteger) text(n->value).length : 0; }

- (BOOL) isAccessibilityFocused
{
  const auto* n = [self node];
  return n && n->focused && mHost->mView.window.firstResponder == mHost->mView;
}

- (void) setAccessibilityFocused:(BOOL) focused
{
  const auto* n = [self node];
  if (!focused || !n) return;
  const auto node = *n;
  [mHost->mView.window makeFirstResponder:mHost->mView];
  glint_ax_focus(*mHost->mDoc, node);
  if (mHost) mHost->mState.expire();
}

- (void) setAccessibilityValue:(id) value
{
  const auto* n = [self node];
  if (!n) return;
  if (n->hasRange && [value respondsToSelector:@selector(doubleValue)])
    mHost->mState.setNumber(*mHost->mDoc, mNode, [value doubleValue]);
  else if ([value isKindOfClass:NSString.class])
  {
    const auto node = *n;
    glint_ax_set(*mHost->mDoc, node, [value UTF8String]);
    if (mHost) mHost->mState.expire();
  }
}

- (NSRect) accessibilityFrame
{
  const auto* n = [self node];
  if (!n) return NSZeroRect;
  NSView* view = mHost->mView;
  const NSRect r = [view convertRect:NSMakeRect(n->rect.L, n->rect.T, n->rect.W(), n->rect.H()) toView:nil];
  return view.window ? [view.window convertRectToScreen:r] : r;
}

- (id) accessibilityParent
{
  const auto* n = [self node];
  if (!n) return nil;
  if (n->parent < 0) return NSAccessibilityUnignoredAncestor(mHost->mView);
  return [mHost elementFor:mHost->mState.tree(*mHost->mDoc).nodes[static_cast<size_t>(n->parent)].id];
}

- (NSArray*) accessibilityChildren
{
  const auto* n = [self node];
  return n ? [mHost elementsFor:n->children in:mHost->mState.tree(*mHost->mDoc)] : @[];
}

- (id) accessibilityWindow             { return mHost ? mHost->mView.window : nil; }
- (id) accessibilityTopLevelUIElement  { return mHost ? mHost->mView.window : nil; }

- (BOOL) isAccessibilitySelectorAllowed:(SEL) selector
{
  const auto* n = [self node];
  if (selector == @selector(accessibilityPerformPress)) return n && glint_ax_can_press(*n);
  if (selector == @selector(accessibilityPerformIncrement) || selector == @selector(accessibilityPerformDecrement))
    return n && glint_ax_can_step(*n);
  if (selector == @selector(setAccessibilityFocused:)) return n && n->focusable;
  if (selector == @selector(setAccessibilityValue:)) return n && (glint_ax_can_set(*n) || (n->hasRange && glint_ax_can_step(*n)));
  if (selector == @selector(isAccessibilityExpanded)) return n && n->expanded >= 0;
  return [super isAccessibilitySelectorAllowed:selector];
}

// The page's listeners may close the window, and the element with it.
- (BOOL) perform:(int) step
{
  const auto* n = [self node];
  if (!n) return NO;
  [[self retain] autorelease];
  const auto node = *n;
  const bool done = step ? glint_ax_step(*mHost->mDoc, node, step) : glint_ax_press(*mHost->mDoc, node);
  if (mHost) mHost->mState.expire();
  return done;
}
- (BOOL) accessibilityPerformPress     { return [self perform:0]; }
- (BOOL) accessibilityPerformIncrement { return [self perform:1]; }
- (BOOL) accessibilityPerformDecrement { return [self perform:-1]; }

@end

@implementation GlintAxHost

- (instancetype) initWithView:(NSView*) view document:(glint_document*) document
{
  if ((self = [super init]))
  {
    mView = view;
    mDoc = document;
    mElements = [[NSMutableDictionary alloc] init];
  }
  return self;
}

- (void) close
{
  for (GlintAxElement* e in mElements.allValues) e->mHost = nil;
  [mElements removeAllObjects];
  mDoc = nullptr;
  mView = nil;
}

- (void) dealloc
{
  [self close];
  [mElements release];
  [super dealloc];
}

- (GlintAxElement*) elementFor:(uint64_t) nodeId
{
  GlintAxElement* e = mElements[@(nodeId)];
  if (!e)
  {
    e = [[[GlintAxElement alloc] init] autorelease];
    e->mHost = self;
    e->mNode = nodeId;
    mElements[@(nodeId)] = e;
  }
  return e;
}

- (NSArray*) elementsFor:(const std::vector<int>&) indices in:(const glint_ax_tree&) tree
{
  NSMutableArray* all = [NSMutableArray arrayWithCapacity:indices.size()];
  for (const int i : indices) [all addObject:[self elementFor:tree.nodes[static_cast<size_t>(i)].id]];
  return all;
}

- (NSArray*) children
{
  if (!mDoc) return @[];
  const auto& tree = mState.tree(*mDoc);
  return [self elementsFor:tree.roots in:tree];
}

- (id) focused
{
  const auto* n = mDoc ? mState.tree(*mDoc).focused() : nullptr;
  return n ? [self elementFor:n->id] : nil;
}

- (id) hitTest:(NSPoint) screenPoint
{
  if (!mDoc || !mView.window) return nil;
  const NSPoint p = [mView convertPoint:[mView.window convertPointFromScreen:screenPoint] fromView:nil];
  const auto* n = mState.tree(*mDoc).at(static_cast<float>(p.x), static_cast<float>(p.y));
  return n ? [self elementFor:n->id] : nil;
}

- (void) poll
{
  if (!mDoc || !mState.active()) return;
  const auto c = mState.poll(*mDoc);
  if (c.layout)
  {
    const auto& tree = mState.tree(*mDoc);
    for (NSNumber* key in mElements.allKeys)
      if (!tree.find(key.unsignedLongLongValue))
      {
        GlintAxElement* gone = [[mElements[key] retain] autorelease];
        [mElements removeObjectForKey:key];
        gone->mHost = nil;
        NSAccessibilityPostNotification(gone, NSAccessibilityUIElementDestroyedNotification);
      }
    NSAccessibilityPostNotification(mView, NSAccessibilityLayoutChangedNotification);
  }
  for (const auto id : c.values) NSAccessibilityPostNotification([self elementFor:id], NSAccessibilityValueChangedNotification);
  if (c.focus && mView.window.firstResponder == mView)
    if (id e = [self focused]) NSAccessibilityPostNotification(e, NSAccessibilityFocusedUIElementChangedNotification);
  for (const auto& s : c.spoken)
    if (mView.window)
      NSAccessibilityPostNotificationWithUserInfo(mView.window, NSAccessibilityAnnouncementRequestedNotification,
        @{ NSAccessibilityAnnouncementKey : text(s.text),
           NSAccessibilityPriorityKey : @(s.assertive ? NSAccessibilityPriorityHigh : NSAccessibilityPriorityMedium) });
}

@end

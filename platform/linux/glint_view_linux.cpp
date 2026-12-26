// The embedded view on X11: see glint_view_linux.hpp.
#include "../../glint_standalone.hpp"
#include "glint_view_linux.hpp"
#include "../../render/glint_partial_paint.hpp"
#include "../glint_key_codes.hpp"
#include "../../components/glint_select.hpp"

#include "include/core/SkFont.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkFontMgr.h"
#include "include/ports/SkFontMgr_fontconfig.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkSurface.h"

#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>

#include <algorithm>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>

namespace {

using clock_type = std::chrono::steady_clock;

// A host may destroy the parent, and our window with it, at any moment, and
// Xlib's own answer to an error is to end the process. While one of these is
// alive, errors on our connections are ignored; others go to the host's handler.
std::vector<Display*> gDisplays;
int (*gHostHandler)(Display*, XErrorEvent*) = nullptr;
int gGuards = 0;

int onError(Display* d, XErrorEvent* e)
{
  if (std::find(gDisplays.begin(), gDisplays.end(), d) != gDisplays.end()) return 0;
  return gHostHandler ? gHostHandler(d, e) : 0;
}

struct error_guard
{
  explicit error_guard(Display* d) : display(d) { if (gGuards++ == 0) gHostHandler = XSetErrorHandler(onError); }
  ~error_guard()
  {
    if (display) XSync(display, False);   // errors of what was sent arrive here
    if (--gGuards == 0) XSetErrorHandler(gHostHandler);
  }
  Display* display;
};

// Windows' virtual key of a key, by its unshifted symbol
int virtualKey(KeySym s)
{
  if (s >= 'a' && s <= 'z') return static_cast<int>(s - 32);
  if ((s >= 'A' && s <= 'Z') || (s >= '0' && s <= '9') || s == ' ') return static_cast<int>(s);
  if (s >= XK_KP_0 && s <= XK_KP_9) return static_cast<int>(0x60 + s - XK_KP_0);
  if (s >= XK_F1 && s <= XK_F12) return static_cast<int>(0x70 + s - XK_F1);
  switch (s)
  {
    case XK_BackSpace: return 0x08;
    case XK_Tab: case XK_ISO_Left_Tab: return 0x09;
    case XK_Return: case XK_KP_Enter: return 0x0D;
    case XK_Shift_L: case XK_Shift_R: return 0x10;
    case XK_Control_L: case XK_Control_R: return 0x11;
    case XK_Alt_L: case XK_Alt_R: return 0x12;
    case XK_Escape: return 0x1B;
    case XK_Prior: case XK_KP_Prior: return 0x21;
    case XK_Next: case XK_KP_Next: return 0x22;
    case XK_End: case XK_KP_End: return 0x23;
    case XK_Home: case XK_KP_Home: return 0x24;
    case XK_Left: case XK_KP_Left: return 0x25;
    case XK_Up: case XK_KP_Up: return 0x26;
    case XK_Right: case XK_KP_Right: return 0x27;
    case XK_Down: case XK_KP_Down: return 0x28;
    case XK_Delete: case XK_KP_Delete: return 0x2E;
    case ';': return 0xBA;
    case '=': return 0xBB;
    case ',': return 0xBC;
    case '-': return 0xBD;
    case '.': return 0xBE;
    case '/': return 0xBF;
    case '`': return 0xC0;
    case '[': return 0xDB;
    case '\\': return 0xDC;
    case ']': return 0xDD;
    case '\'': return 0xDE;
    default: return 0;
  }
}

// The PC scan code of the keys that have an extended one; X counts them on from 96
unsigned xExtended(unsigned keycode)
{
  switch (keycode)
  {
    case 104: return 0x1C;
    case 105: return 0x1D;
    case 106: return 0x35;
    case 108: return 0x38;
    case 110: return 0x47;
    case 111: return 0x48;
    case 112: return 0x49;
    case 113: return 0x4B;
    case 114: return 0x4D;
    case 115: return 0x4F;
    case 116: return 0x50;
    case 117: return 0x51;
    case 118: return 0x52;
    case 119: return 0x53;
    case 133: return 0x5B;
    case 134: return 0x5C;
    default: return 0;
  }
}

// What a symbol types, as UTF-8; no input method, so no composed characters
std::string textOf(KeySym s)
{
  unsigned long c = 0;
  if ((s >= 0x20 && s <= 0x7E) || (s >= 0xA0 && s <= 0xFF)) c = s;
  else if ((s & 0xFF000000) == 0x01000000) c = s & 0x00FFFFFF;
  else if (s >= XK_KP_0 && s <= XK_KP_9) c = '0' + s - XK_KP_0;
  else if (s == XK_KP_Decimal) c = '.';
  else if (s == XK_KP_Add) c = '+';
  else if (s == XK_KP_Subtract) c = '-';
  else if (s == XK_KP_Multiply) c = '*';
  else if (s == XK_KP_Divide) c = '/';
  else if (s == XK_EuroSign) c = 0x20AC;
  std::string out;
  if (!c) return out;
  if (c < 0x80) out += static_cast<char>(c);
  else if (c < 0x800) { out += static_cast<char>(0xC0 | c >> 6); out += static_cast<char>(0x80 | (c & 63)); }
  else if (c < 0x10000)
  {
    out += static_cast<char>(0xE0 | c >> 12);
    out += static_cast<char>(0x80 | (c >> 6 & 63));
    out += static_cast<char>(0x80 | (c & 63));
  }
  else
  {
    out += static_cast<char>(0xF0 | (c >> 18 & 7));
    out += static_cast<char>(0x80 | (c >> 12 & 63));
    out += static_cast<char>(0x80 | (c >> 6 & 63));
    out += static_cast<char>(0x80 | (c & 63));
  }
  return out;
}

unsigned cursorShape(const std::string& css)
{
  static const std::map<std::string, unsigned> shapes = {
    { "pointer", XC_hand2 }, { "text", XC_xterm }, { "crosshair", XC_crosshair }, { "move", XC_fleur },
    { "all-scroll", XC_fleur }, { "grab", XC_hand1 }, { "grabbing", XC_fleur }, { "wait", XC_watch },
    { "progress", XC_watch }, { "help", XC_question_arrow }, { "not-allowed", XC_X_cursor },
    { "ns-resize", XC_sb_v_double_arrow }, { "row-resize", XC_sb_v_double_arrow }, { "n-resize", XC_sb_v_double_arrow },
    { "s-resize", XC_sb_v_double_arrow }, { "ew-resize", XC_sb_h_double_arrow }, { "col-resize", XC_sb_h_double_arrow },
    { "e-resize", XC_sb_h_double_arrow }, { "w-resize", XC_sb_h_double_arrow },
    { "nwse-resize", XC_bottom_right_corner }, { "se-resize", XC_bottom_right_corner },
    { "nesw-resize", XC_bottom_left_corner }, { "sw-resize", XC_bottom_left_corner },
  };
  const auto it = shapes.find(css);
  return it == shapes.end() ? XC_left_ptr : it->second;
}

std::vector<std::string> pathsOf(const std::string& uris)   // text/uri-list
{
  std::vector<std::string> out;
  for (std::size_t at = 0; at < uris.size();)
  {
    auto end = uris.find_first_of("\r\n", at);
    if (end == std::string::npos) end = uris.size();
    std::string line = uris.substr(at, end - at);
    at = end + 1;
    if (line.rfind("file://", 0) != 0) continue;
    line.erase(0, 7);
    line.erase(0, line.find('/'));   // a host name
    std::string path;
    for (std::size_t i = 0; i < line.size(); ++i)
      if (line[i] == '%' && i + 2 < line.size())
      {
        path += static_cast<char>(std::strtol(line.substr(i + 1, 2).c_str(), nullptr, 16));
        i += 2;
      }
      else path += line[i];
    if (!path.empty()) out.push_back(path);
  }
  return out;
}

}  // namespace

struct glint_view_linux::impl
{
  explicit impl(glint_view_linux& v) : view(v) {}

  glint_view_linux& view;
  Display*  display = nullptr;
  Window    window = 0, parent = 0;
  Visual*   visual = nullptr;
  int       depth = 24;
  Colormap  colors = 0;
  GC        gc = nullptr;
  SkBitmap  pixels;
  glint_partial_painter painter;
  bool      exposed = false;
  std::map<unsigned, Cursor> cursors;
  unsigned  cursor = 0;
  std::bitset<256> keysDown;
  bool      left = false;   // the button is held

  // A <select>'s list: a window of its own, over everything
  struct menu_state
  {
    Window window = 0;
    GC gc = nullptr;
    SkBitmap pixels;
    std::vector<std::pair<int, std::string>> items;
    std::vector<int> disabled;
    int selected = 0, over = -1, top = 0, shown = 0;
    int row = 0, width = 0;
    Time opened = 0;
    std::function<void(int)> picked;
  } menu;

  // title="...": shown where the pointer has rested
  struct
  {
    Window window = 0;
    GC gc = nullptr;
    SkBitmap pixels;
    std::string text;
    int x = 0, y = 0;   // on the screen
    clock_type::time_point due;
    bool waits = false;
  } tip;

  // A drag from another program (XDND)
  struct
  {
    Window source = 0;
    long version = 0;
    bool uris = false, taken = false, dropping = false;
    float x = 0.f, y = 0.f;
    Time time = CurrentTime;
    std::vector<std::string> paths;
  } drag;
  Atom XdndAware, XdndEnter, XdndPosition, XdndStatus, XdndLeave, XdndDrop, XdndFinished, XdndSelection,
       XdndTypeList, XdndActionCopy, uriList, dropped;

  static std::vector<glint_view_linux*>& all() { static std::vector<glint_view_linux*> v; return v; }

  // ── Drawing ────────────────────────────────────────────────────────────

  void put(Window to, GC with, const SkBitmap& from, const SkIRect& r)
  {
    XImage* image = XCreateImage(display, visual, static_cast<unsigned>(depth), ZPixmap, 0,
                                 static_cast<char*>(from.getPixels()), static_cast<unsigned>(from.width()),
                                 static_cast<unsigned>(from.height()), 32, static_cast<int>(from.rowBytes()));
    if (!image) return;
    image->byte_order = LSBFirst;
    XPutImage(display, to, with, image, r.fLeft, r.fTop, r.fLeft, r.fTop,
              static_cast<unsigned>(r.width()), static_cast<unsigned>(r.height()));
    image->data = nullptr;   // the bitmap's
    XDestroyImage(image);
  }

  void paint()
  {
    auto& doc = *view.mDocument;
    if (view.mWpx <= 0 || view.mHpx <= 0) return;
    if (pixels.width() != view.mWpx || pixels.height() != view.mHpx)
    {
      pixels.allocN32Pixels(view.mWpx, view.mHpx);
      painter.invalidate(0);
    }
    view.mRedrawRequested = false;
    if (!doc.mCanvas.mKeptBackground)
      doc.mCanvas.mKeptBackground = std::make_unique<glint_element::glint_kept_background>();
    if (!painter.record(view.mWpx, view.mHpx, view.mDpr, view.mOptions.clearColor,
                        [&](SkCanvas& canvas) { doc.DrawToCanvas(canvas); }))
      return;   // looks the same as what is on screen
    SkCanvas canvas(pixels);
    painter.paint(0, canvas);
    if (exposed) return;   // all of it goes out at the end
    for (SkRegion::Iterator it(painter.damage()); !it.done(); it.next()) put(window, gc, pixels, it.rect());
  }

  void tick()
  {
    auto& doc = *view.mDocument;
    doc.taskQueue()->drain();
    if (tip.waits && clock_type::now() >= tip.due) showTip();
    const auto* focused = doc.getFocusedNode();
    if (view.mRedrawRequested ||
        (focused && focused->wantsPeriodicRedraw() && clock_type::now() >= focused->nextPeriodicRedrawTime()))
      paint();
    if (exposed && !pixels.empty())
    {
      exposed = false;
      put(window, gc, pixels, SkIRect::MakeWH(pixels.width(), pixels.height()));
    }
  }

  // ── Input ──────────────────────────────────────────────────────────────

  float toCss(int px) const { return static_cast<float>(px) / view.mDpr; }

  static glint_mouse_mod modifiers(unsigned state)
  {
    glint_mouse_mod m{};
    m.L = state & Button1Mask;
    m.Mid = state & Button2Mask;
    m.R = state & Button3Mask;
    m.S = state & ShiftMask;
    m.C = state & ControlMask;
    m.A = state & Mod1Mask;
    m.M = state & Mod4Mask;
    return m;
  }

  void setCursor(const std::string& css)
  {
    const unsigned shape = cursorShape(css);
    if (shape == cursor) return;
    cursor = shape;
    auto& c = cursors[shape];
    if (!c) c = XCreateFontCursor(display, shape);
    XDefineCursor(display, window, c);
  }

  void key(XKeyEvent& e)
  {
    const bool press = e.type == KeyPress;
    KeySym typed = NoSymbol;
    char latin[8];
    XLookupString(&e, latin, sizeof latin, &typed, nullptr);
    const KeySym plain = XkbKeycodeToKeysym(display, static_cast<KeyCode>(e.keycode), 0, 0);
    const auto code = e.keycode & 255;

    glint_key_press k{};
    k.vk = virtualKey(typed >= XK_KP_Space && typed <= XK_KP_9 ? typed : plain);
    k.shift = e.state & ShiftMask;
    k.ctrl = e.state & ControlMask;
    k.alt = e.state & Mod1Mask;
    k.meta = e.state & Mod4Mask;
    k.code = glint_key_code(xExtended(e.keycode) ? xExtended(e.keycode) : e.keycode - 8, xExtended(e.keycode) != 0);
    k.repeat = press && keysDown[code];
    keysDown[code] = press;
    const std::string text = textOf(typed);
    if (press && !k.ctrl && !k.meta && !k.alt) std::strncpy(k.utf8, text.c_str(), sizeof k.utf8 - 1);
    else std::strncpy(k.key, text.c_str(), sizeof k.key - 1);

    if (press && menu.window) return menuKey(k.vk);
    auto& doc = *view.mDocument;
    const bool used = press ? doc.OnKeyDown(k) : doc.OnKeyUp(k);
    view.requestRedraw();
    if (used || doc.focusTakesText()) return;
    // The host's shortcuts, as Space for play
    XKeyEvent forward = e;
    forward.window = parent;
    forward.subwindow = None;
    XSendEvent(display, parent, True, press ? KeyPressMask : KeyReleaseMask, reinterpret_cast<XEvent*>(&forward));
  }

  void button(const XButtonEvent& e)
  {
    auto& doc = *view.mDocument;
    const float x = toCss(e.x), y = toCss(e.y);
    auto mod = modifiers(e.state);
    const bool press = e.type == ButtonPress;
    if (e.button >= 4 && e.button <= 7)
    {
      constexpr float notch = 53.f;   // as in browsers here
      if (press)
        doc.OnMouseWheel(x, y, e.button == 6 ? -notch : e.button == 7 ? notch : 0.f,
                         e.button == 4 ? -notch : e.button == 5 ? notch : 0.f, mod);
    }
    else if (e.button <= 3)
    {
      mod.L = e.button == Button1;
      mod.Mid = e.button == Button2;
      mod.R = e.button == Button3;
      if (e.button == Button1) left = press;   // before the page: a list it opens takes the release
      if (press)
      {
        XSetInputFocus(display, window, RevertToParent, e.time);
        menu.opened = e.time;
        view.mPrevX = x;
        view.mPrevY = y;
        doc.OnMouseDown(x, y, mod);
      }
      else doc.OnMouseUp(x, y, mod);
    }
    view.requestRedraw();
  }

  void motion(XEvent& e)
  {
    while (XCheckTypedWindowEvent(display, window, MotionNotify, &e)) {}
    auto& doc = *view.mDocument;
    const float x = toCss(e.xmotion.x), y = toCss(e.xmotion.y);
    const float dx = x - view.mPrevX, dy = y - view.mPrevY;
    view.mPrevX = x;
    view.mPrevY = y;
    const auto mod = modifiers(e.xmotion.state);
    if (mod.L) doc.OnMouseDrag(x, y, dx, dy, mod);
    else doc.OnMouseOver(x, y, mod, dx, dy);
    setCursor(doc.getCursorAtPoint(x, y));
    const auto title = left || menu.window ? std::string() : doc.titleAt(x, y);
    if (title != tip.text) hideTip();
    tip.text = title;
    if (!tip.window && !title.empty())
    {
      tip.waits = true;
      tip.due = clock_type::now() + std::chrono::milliseconds(700);
      tip.x = e.xmotion.x_root;
      tip.y = e.xmotion.y_root;
    }
    view.requestRedraw();
  }

  void handle(XEvent& e)
  {
    auto& doc = *view.mDocument;
    if (menu.window && e.xany.window == menu.window) return menuEvent(e);
    if (e.xany.window != window)
    {
      if (tip.window && e.xany.window == tip.window && e.type == Expose)
        put(tip.window, tip.gc, tip.pixels, SkIRect::MakeWH(tip.pixels.width(), tip.pixels.height()));
      return;   // or of a window that is gone
    }
    if (e.type == ButtonPress || e.type == KeyPress) hideTip();
    switch (e.type)
    {
      case Expose: exposed = true; break;
      case ButtonPress:
      case ButtonRelease: button(e.xbutton); break;
      case MotionNotify: motion(e); break;
      case LeaveNotify:
        hideTip();
        if (e.xcrossing.mode != NotifyNormal || left) break;
        doc.OnMouseOut();
        view.requestRedraw();
        break;
      case KeyPress:
      case KeyRelease: key(e.xkey); break;
      case FocusIn:
      case FocusOut:
        if (e.xfocus.mode == NotifyGrab || e.xfocus.mode == NotifyUngrab || e.xfocus.detail == NotifyPointer) break;
        if (e.type == FocusOut) keysDown.reset();
        doc.setWindowFocus(e.type == FocusIn);
        view.requestRedraw();
        break;
      case ClientMessage: dnd(e.xclient); break;
      case SelectionNotify: if (e.xselection.selection == XdndSelection) dragData(e.xselection); break;
      case DestroyNotify: if (e.xdestroywindow.window == window) window = 0; break;
      default: break;
    }
  }

  // ── title="..." ────────────────────────────────────────────────────────

  Window popup(int x, int y, int width, int height, long events)
  {
    XSetWindowAttributes a{};
    a.override_redirect = True;
    a.save_under = True;
    a.border_pixel = 0;
    a.colormap = colors;
    a.event_mask = events;
    const Window w = XCreateWindow(display, DefaultRootWindow(display), x, y, static_cast<unsigned>(width),
                                   static_cast<unsigned>(height), 0, depth, InputOutput, visual,
                                   CWOverrideRedirect | CWSaveUnder | CWBorderPixel | CWColormap | CWEventMask, &a);
    XMapRaised(display, w);
    return w;
  }

  void showTip()
  {
    tip.waits = false;
    const SkFont font = menuFont();
    const float s = view.mDpr;
    const auto measure = [&](const std::string& t) { return font.measureText(t.data(), t.size(), SkTextEncoding::kUTF8); };
    std::vector<std::string> lines(1);
    std::string word;
    const float widest = 320.f * s;
    for (std::size_t i = 0; i <= tip.text.size(); ++i)
    {
      const char c = i < tip.text.size() ? tip.text[i] : ' ';
      if (c != ' ' && c != '\n') { word += c; continue; }
      const std::string longer = lines.back().empty() ? word : lines.back() + " " + word;
      if (!lines.back().empty() && measure(longer) > widest) lines.push_back(word);
      else lines.back() = longer;
      if (c == '\n') lines.emplace_back();
      word.clear();
    }
    float w = 0.f;
    for (const auto& l : lines) w = std::max(w, measure(l));
    const float row = 18.f * s;
    const int width = static_cast<int>(std::ceil(w + 14.f * s)), height = static_cast<int>(std::ceil(row * static_cast<float>(lines.size()) + 8.f * s));
    tip.pixels.allocN32Pixels(width, height);
    SkCanvas canvas(tip.pixels);
    canvas.clear(SkColorSetRGB(0x2b, 0x2b, 0x2e));
    SkPaint p;
    p.setAntiAlias(true);
    p.setColor(SK_ColorWHITE);
    for (std::size_t i = 0; i < lines.size(); ++i)
      canvas.drawSimpleText(lines[i].data(), lines[i].size(), SkTextEncoding::kUTF8, 7.f * s, 4.f * s + row * static_cast<float>(i) + 13.f * s, font, p);
    const int screenW = DisplayWidth(display, DefaultScreen(display)), screenH = DisplayHeight(display, DefaultScreen(display));
    const int below = tip.y + static_cast<int>(20.f * s);
    tip.window = popup(std::clamp(tip.x, 0, std::max(0, screenW - width)), below + height <= screenH ? below : tip.y - height - 4, width, height, ExposureMask);
    tip.gc = XCreateGC(display, tip.window, 0, nullptr);
    put(tip.window, tip.gc, tip.pixels, SkIRect::MakeWH(width, height));
  }

  void hideTip()
  {
    if (tip.window)
    {
      XFreeGC(display, tip.gc);
      XDestroyWindow(display, tip.window);
    }
    tip = {};
  }

  // ── A <select>'s list ──────────────────────────────────────────────────

  SkFont menuFont() const
  {
    static const sk_sp<SkTypeface> face = SkFontMgr_New_FontConfig(nullptr)->matchFamilyStyle("sans-serif", SkFontStyle::Normal());
    SkFont font(face, 13.f * view.mDpr);
    font.setEdging(SkFont::Edging::kAntiAlias);
    return font;
  }

  bool menuEnabled(int i) const
  {
    return i >= 0 && i < static_cast<int>(menu.items.size()) &&
           std::find(menu.disabled.begin(), menu.disabled.end(), menu.items[i].first) == menu.disabled.end();
  }

  void openMenu(const glint_rect& r, std::vector<std::pair<int, std::string>> items, int selected,
                std::vector<int> disabled, std::function<void(int)> picked)
  {
    closeMenu(0);
    menu.items = std::move(items);
    menu.disabled = std::move(disabled);
    menu.selected = selected;
    menu.picked = std::move(picked);
    const SkFont font = menuFont();
    const float s = view.mDpr;
    float widest = r.W() * s;
    for (const auto& item : menu.items)
      widest = std::max(widest, font.measureText(item.second.data(), item.second.size(), SkTextEncoding::kUTF8) + 34.f * s);
    menu.width = static_cast<int>(std::ceil(widest));
    menu.row = static_cast<int>(std::lround(22.f * s));
    menu.top = 0;
    menu.over = -1;
    for (int i = 0; i < static_cast<int>(menu.items.size()); ++i) if (menu.items[i].first == selected) menu.over = i;

    // Under its box, above it where there is more room, never off the screen
    const Window root = DefaultRootWindow(display);
    int x = 0, y = 0;
    Window child = 0;
    XTranslateCoordinates(display, window, root, static_cast<int>(r.L * s), static_cast<int>(r.B * s), &x, &y, &child);
    const int screenW = DisplayWidth(display, DefaultScreen(display)), screenH = DisplayHeight(display, DefaultScreen(display));
    const int above = y - static_cast<int>(r.H() * s), count = static_cast<int>(menu.items.size());
    const bool below = screenH - y >= std::min(count * menu.row, above);
    menu.shown = std::clamp((below ? screenH - y : above) / menu.row, 1, std::max(count, 1));
    const int height = menu.shown * menu.row;
    if (!below) y = above - height;
    x = std::clamp(x, 0, std::max(0, screenW - menu.width));
    if (menu.over >= menu.shown) menu.top = menu.over - menu.shown + 1;

    hideTip();
    menu.window = popup(x, y, menu.width, height, ExposureMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask);
    menu.gc = XCreateGC(display, menu.window, 0, nullptr);
    menu.pixels.allocN32Pixels(menu.width, height);
    XSync(display, False);
    // A click anywhere comes here
    XGrabPointer(display, menu.window, False, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                 GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
    left = false;
    drawMenu();
  }

  void closeMenu(int result)
  {
    if (!menu.window) return;
    XUngrabPointer(display, CurrentTime);
    XFreeGC(display, menu.gc);
    XDestroyWindow(display, menu.window);
    auto picked = std::move(menu.picked);
    const auto opened = menu.opened;
    menu = {};
    menu.opened = opened;
    if (result && picked) picked(result);
    view.requestRedraw();
  }

  void drawMenu()
  {
    SkCanvas canvas(menu.pixels);
    const float s = view.mDpr;
    canvas.clear(SkColorSetRGB(0x2b, 0x2b, 0x2e));
    const SkFont font = menuFont();
    SkFontMetrics m;
    font.getMetrics(&m);
    SkPaint p;
    p.setAntiAlias(true);
    for (int i = menu.top; i < menu.top + menu.shown && i < static_cast<int>(menu.items.size()); ++i)
    {
      const float y = static_cast<float>((i - menu.top) * menu.row);
      const bool enabled = menuEnabled(i);
      if (i == menu.over && enabled)
      {
        p.setColor(SkColorSetRGB(0x3b, 0x6f, 0xd4));
        canvas.drawRect(SkRect::MakeXYWH(0, y, static_cast<float>(menu.width), static_cast<float>(menu.row)), p);
      }
      p.setColor(enabled ? SK_ColorWHITE : SkColorSetRGB(0x99, 0x99, 0x9e));
      const float base = y + (static_cast<float>(menu.row) - m.fDescent - m.fAscent) / 2.f;
      const auto& text = menu.items[i].second;
      canvas.drawSimpleText(text.data(), text.size(), SkTextEncoding::kUTF8, 24.f * s, base, font, p);
      if (menu.items[i].first == menu.selected)
      {
        SkPath check;
        const float cy = y + static_cast<float>(menu.row) / 2.f;
        check.moveTo(8 * s, cy);
        check.lineTo(11 * s, cy + 3.5f * s);
        check.lineTo(17 * s, cy - 4 * s);
        p.setStyle(SkPaint::kStroke_Style);
        p.setStrokeWidth(1.6f * s);
        canvas.drawPath(check, p);
        p.setStyle(SkPaint::kFill_Style);
      }
    }
    put(menu.window, menu.gc, menu.pixels, SkIRect::MakeWH(menu.pixels.width(), menu.pixels.height()));
  }

  void scrollMenu(int by)
  {
    menu.top = std::clamp(menu.top + by, 0, std::max(0, static_cast<int>(menu.items.size()) - menu.shown));
  }

  void menuKey(int vk)
  {
    if (vk == 0x1B) return closeMenu(0);
    if (vk == 0x0D || vk == ' ') return closeMenu(menuEnabled(menu.over) ? menu.items[menu.over].first : 0);
    if (vk != 0x26 && vk != 0x28) return;
    const int step = vk == 0x26 ? -1 : 1;
    for (int i = menu.over + step; i >= 0 && i < static_cast<int>(menu.items.size()); i += step)
      if (menuEnabled(i))
      {
        menu.over = i;
        if (i < menu.top) menu.top = i;
        if (i >= menu.top + menu.shown) menu.top = i - menu.shown + 1;
        break;
      }
    drawMenu();
  }

  void menuEvent(XEvent& e)
  {
    const auto at = [&](int x, int y) {
      if (x < 0 || y < 0 || x >= menu.pixels.width() || y >= menu.pixels.height()) return -1;
      return menu.top + y / menu.row;
    };
    switch (e.type)
    {
      case Expose: drawMenu(); break;
      case MotionNotify:
        if (const int i = at(e.xmotion.x, e.xmotion.y); i != menu.over && i >= 0) { menu.over = i; drawMenu(); }
        break;
      case ButtonPress:
        if (e.xbutton.button == Button4 || e.xbutton.button == Button5)
        {
          scrollMenu(e.xbutton.button == Button4 ? -1 : 1);
          drawMenu();
        }
        else if (at(e.xbutton.x, e.xbutton.y) < 0) closeMenu(0);
        break;
      case ButtonRelease:
      {
        // The click that opened it ends here too: only a slow one picks
        if (e.xbutton.button != Button1 || e.xbutton.time - menu.opened < 300) break;
        const int i = at(e.xbutton.x, e.xbutton.y);
        if (menuEnabled(i)) closeMenu(menu.items[i].first);
        break;
      }
      default: break;
    }
  }

  // ── Files from another program (XDND) ──────────────────────────────────

  void reply(Atom type, long a, long b, long c)
  {
    XEvent e{};
    e.xclient.type = ClientMessage;
    e.xclient.window = drag.source;
    e.xclient.message_type = type;
    e.xclient.format = 32;
    e.xclient.data.l[0] = static_cast<long>(window);
    e.xclient.data.l[1] = a;
    if (type == XdndStatus) e.xclient.data.l[4] = c;
    else e.xclient.data.l[2] = b;
    XSendEvent(display, drag.source, False, NoEventMask, &e);
  }

  bool files(glint_file_drag what)
  {
    const bool taken = view.mOptions.onFiles && view.mOptions.onFiles(what, drag.x, drag.y, drag.paths);
    view.requestRedraw();
    return taken;
  }

  void dnd(const XClientMessageEvent& m)
  {
    if (m.message_type == XdndEnter)
    {
      drag = {};
      drag.source = static_cast<Window>(m.data.l[0]);
      drag.version = m.data.l[1] >> 24 & 255;
      for (int i = 2; i < 5; ++i) drag.uris |= static_cast<Atom>(m.data.l[i]) == uriList;
      if (m.data.l[1] & 1)   // more than three types
      {
        Atom type;
        int format;
        unsigned long count = 0, rest;
        unsigned char* data = nullptr;
        if (XGetWindowProperty(display, drag.source, XdndTypeList, 0, 1024, False, XA_ATOM, &type, &format, &count, &rest, &data) == Success && data)
        {
          for (unsigned long i = 0; format == 32 && i < count; ++i) drag.uris |= reinterpret_cast<Atom*>(data)[i] == uriList;
          XFree(data);
        }
      }
    }
    else if (m.message_type == XdndPosition && static_cast<Window>(m.data.l[0]) == drag.source)
    {
      int x = 0, y = 0;
      Window child;
      XTranslateCoordinates(display, DefaultRootWindow(display), window, static_cast<int>(m.data.l[2] >> 16 & 0xFFFF),
                            static_cast<int>(m.data.l[2] & 0xFFFF), &x, &y, &child);
      drag.x = toCss(x);
      drag.y = toCss(y);
      if (drag.version >= 1) drag.time = static_cast<Time>(m.data.l[3]);
      if (drag.uris && drag.paths.empty()) XConvertSelection(display, XdndSelection, uriList, dropped, window, drag.time);
      // Before the names are here the page can't say
      drag.taken = drag.uris && (drag.paths.empty() || files(glint_file_drag::over));
      reply(XdndStatus, drag.taken ? 1 : 0, 0, drag.taken ? static_cast<long>(XdndActionCopy) : 0);
    }
    else if (m.message_type == XdndLeave) endDrag(glint_file_drag::leave);
    else if (m.message_type == XdndDrop && drag.source)
    {
      if (!drag.uris) { reply(XdndFinished, 0, 0, 0); drag = {}; }
      else if (drag.paths.empty()) drag.dropping = true;   // once the names are here
      else endDrag(glint_file_drag::drop);
    }
  }

  void endDrag(glint_file_drag how)
  {
    const bool taken = files(how);
    if (how == glint_file_drag::drop) reply(XdndFinished, taken ? 1 : 0, taken ? static_cast<long>(XdndActionCopy) : 0, 0);
    drag = {};
  }

  void dragData(const XSelectionEvent& s)
  {
    if (s.property != None)
    {
      Atom type;
      int format;
      unsigned long count = 0, rest;
      unsigned char* data = nullptr;
      if (XGetWindowProperty(display, window, dropped, 0, 1 << 18, True, AnyPropertyType, &type, &format, &count, &rest, &data) == Success && data)
      {
        if (format == 8) drag.paths = pathsOf(std::string(reinterpret_cast<char*>(data), count));
        XFree(data);
      }
    }
    if (drag.dropping) endDrag(glint_file_drag::drop);
  }

  // ── The window ─────────────────────────────────────────────────────────

  bool open()
  {
    parent = static_cast<Window>(reinterpret_cast<uintptr_t>(view.mOptions.parent));
    if (!parent || !(display = XOpenDisplay(nullptr))) return false;
    gDisplays.push_back(display);
    error_guard guard(display);
    const int screen = DefaultScreen(display);
    XVisualInfo info{};
    if (XMatchVisualInfo(display, screen, 24, TrueColor, &info)) { visual = info.visual; depth = info.depth; }
    else { visual = DefaultVisual(display, screen); depth = DefaultDepth(display, screen); }
    colors = XCreateColormap(display, DefaultRootWindow(display), visual, AllocNone);

    XWindowAttributes there{};
    if (!XGetWindowAttributes(display, parent, &there)) return false;   // no such window

    XSetWindowAttributes a{};
    a.colormap = colors;
    a.border_pixel = 0;   // needed where the parent has another depth
    a.event_mask = ExposureMask | StructureNotifyMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                   LeaveWindowMask | KeyPressMask | KeyReleaseMask | FocusChangeMask;
    window = XCreateWindow(display, parent, 0, 0, static_cast<unsigned>(std::max(1, view.mWpx)),
                           static_cast<unsigned>(std::max(1, view.mHpx)), 0, depth, InputOutput, visual,
                           CWColormap | CWBorderPixel | CWEventMask, &a);
    gc = XCreateGC(display, window, 0, nullptr);
    XkbSetDetectableAutoRepeat(display, True, nullptr);

    const auto atom = [&](const char* name) { return XInternAtom(display, name, False); };
    XdndAware = atom("XdndAware");       XdndEnter = atom("XdndEnter");
    XdndPosition = atom("XdndPosition"); XdndStatus = atom("XdndStatus");
    XdndLeave = atom("XdndLeave");       XdndDrop = atom("XdndDrop");
    XdndFinished = atom("XdndFinished"); XdndSelection = atom("XdndSelection");
    XdndTypeList = atom("XdndTypeList"); XdndActionCopy = atom("XdndActionCopy");
    uriList = atom("text/uri-list");     dropped = atom("GLINT_DROPPED");
    if (view.mOptions.onFiles)
    {
      const Atom version = 5;
      XChangeProperty(display, window, XdndAware, XA_ATOM, 32, PropModeReplace, reinterpret_cast<const unsigned char*>(&version), 1);
    }
    if (view.mOptions.visible) XMapWindow(display, window);
    return true;
  }

  void close()
  {
    if (!display) return;
    {
      error_guard guard(display);
      closeMenu(0);
      hideTip();
      for (const auto& c : cursors) XFreeCursor(display, c.second);
      if (gc) XFreeGC(display, gc);
      if (window) XDestroyWindow(display, window);
      if (colors) XFreeColormap(display, colors);
      XSync(display, False);
      XCloseDisplay(display);
      guard.display = nullptr;
    }
    gDisplays.erase(std::remove(gDisplays.begin(), gDisplays.end(), display), gDisplays.end());
    display = nullptr;
  }
};

glint_view_linux::glint_view_linux(const glint_view_options& options) : glint_view_base(options) {}

std::unique_ptr<glint_view_linux> glint_view_linux::create(const glint_view_options& options)
{
  auto view = std::unique_ptr<glint_view_linux>(new glint_view_linux(options));
  if (!view->open()) return nullptr;
  return view;
}

glint_view_linux::~glint_view_linux()
{
  auto& all = impl::all();
  all.erase(std::remove(all.begin(), all.end(), this), all.end());
  mDocument.reset();
  if (mImpl) mImpl->close();
}

bool glint_view_linux::open()
{
  mImpl = std::make_unique<impl>(*this);
  if (!mImpl->open()) return false;
  createDocument([this] { requestRedraw(); });
  mDocument->taskQueue()->setWake(nullptr);   // pump() looks; tasks come from other threads
  mDocument->mCanvas.style.display = "flex";
  mDocument->mCanvas.style.flexDirection = "column";
  mDocument->onShowMenu = [this](const glint_rect& r, std::vector<std::pair<int, std::string>> items, int selected,
                                 std::vector<int> disabled, std::function<void(int)> picked) {
    mImpl->openMenu(r, std::move(items), selected, std::move(disabled), std::move(picked));
  };
  updateDocumentBounds();
  if (mOptions.onDocumentCreated) mOptions.onDocumentCreated(*mDocument);
  impl::all().push_back(this);
  return true;
}

void* glint_view_linux::nativeHandle() const { return reinterpret_cast<void*>(static_cast<uintptr_t>(mImpl->window)); }

void glint_view_linux::resize(int width, int height)
{
  if (width <= 0 || height <= 0) return;
  mW = width;
  mH = height;
  mWpx = static_cast<int>(std::lround(static_cast<float>(width) * mDpr));
  mHpx = static_cast<int>(std::lround(static_cast<float>(height) * mDpr));
  mDocument->devicePixelRatio = mDpr;
  updateDocumentBounds();
  error_guard guard(mImpl->display);
  if (mImpl->window) XResizeWindow(mImpl->display, mImpl->window, static_cast<unsigned>(mWpx), static_cast<unsigned>(mHpx));
  mImpl->exposed = mRedrawRequested = true;
}

void glint_view_linux::place(int x, int y, float scale)
{
  mDpr = scale > 0.f ? scale : 1.f;
  {
    error_guard guard(mImpl->display);
    if (mImpl->window) XMoveWindow(mImpl->display, mImpl->window, x, y);
  }
  resize(mW, mH);
}

void glint_view_linux::show(bool shown)
{
  error_guard guard(mImpl->display);
  if (!mImpl->window) return;
  if (shown) XMapWindow(mImpl->display, mImpl->window);
  else XUnmapWindow(mImpl->display, mImpl->window);
}

void glint_view_linux::pump()
{
  // An event's script may close its view, or open another.
  const auto views = impl::all();
  const auto open = [](glint_view_linux* v) {
    const auto& all = impl::all();
    return std::find(all.begin(), all.end(), v) != all.end();
  };
  error_guard guard(nullptr);
  for (auto* v : views)
  {
    XEvent e;
    while (open(v) && v->mImpl->window && XPending(v->mImpl->display))
    {
      XNextEvent(v->mImpl->display, &e);
      v->mImpl->handle(e);
    }
    if (!open(v) || !v->mImpl->window) continue;
    v->mImpl->tick();
    if (open(v)) XFlush(v->mImpl->display);
  }
}

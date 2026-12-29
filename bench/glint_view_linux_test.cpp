// The embedded X11 view in a parent window of its own, driven with X events.
// Needs a display: xvfb-run glint_view_linux_test. Exits 1 on failure.
#include "glint/glint_view.hpp"
#include "glint/glint_standalone.hpp"
#include "glint/glint_html_parser/glint_html.hpp"
#include "glint/glint_js/glint_js.hpp"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/Xatom.h>
#include <X11/keysym.h>

#include <cstdio>
#include <functional>
#include <unistd.h>

static int gChecks = 0, gFailed = 0;
static void check(bool ok, const char* what)
{
  ++gChecks;
  if (!ok) { ++gFailed; std::printf("FAIL  %s\n", what); }
}

static Display* X;
static Window parent;

static void settle(int rounds = 6)
{
  for (int i = 0; i < rounds; ++i) { XSync(X, False); glint_view_linux::pump(); ::usleep(4000); }
}

static unsigned long pixel(Window w, int x, int y)
{
  settle(2);
  XImage* i = XGetImage(X, w, x, y, 1, 1, AllPlanes, ZPixmap);
  if (!i) return ~0ul;
  const auto p = XGetPixel(i, 0, 0) & 0xFFFFFF;
  XDestroyImage(i);
  return p;
}

static void send(Window w, XEvent e, long mask) { e.xany.window = w; e.xany.display = X; XSendEvent(X, w, False, mask, &e); settle(); }
static void mouse(Window w, char kind, int x, int y, unsigned button = 1, Time t = 1000)
{
  XEvent e{};
  e.type = kind == 'd' ? ButtonPress : kind == 'u' ? ButtonRelease : MotionNotify;
  if (kind == 'm') { e.xmotion.x = x; e.xmotion.y = y; e.xmotion.state = button ? Button1Mask : 0; e.xmotion.time = t; }
  else { e.xbutton.x = x; e.xbutton.y = y; e.xbutton.button = button; e.xbutton.time = t; e.xbutton.state = kind == 'u' ? Button1Mask : 0; }
  send(w, e, NoEventMask);
}
static void key(Window w, bool press, KeySym s, unsigned state = 0)
{
  XEvent e{};
  e.type = press ? KeyPress : KeyRelease;
  e.xkey.keycode = XKeysymToKeycode(X, s);
  e.xkey.state = state;
  send(w, e, NoEventMask);
}

struct page
{
  std::unique_ptr<glint_view> view;
  std::unique_ptr<glint_js_runtime> js;
  std::vector<std::string> files;
  glint_file_drag last = glint_file_drag::leave;

  page(const char* html, int w, int h)
  {
    glint_view_options o;
    o.parent = reinterpret_cast<void*>(static_cast<uintptr_t>(parent));
    o.width = w;
    o.height = h;
    o.gpu = glint_backend::CPU;
    o.onFiles = [this](glint_file_drag what, float, float, const std::vector<std::string>& f) { last = what; files = f; return true; };
    view = createView(o);
    if (!view) return;
    glint_html_use_as_page(view->document());
    const auto loaded = glint_html_load_string(view->document(), html);
    js = std::make_unique<glint_js_runtime>(view->document());
    js->runScripts(loaded);
    settle();
  }
  ~page() { js.reset(); }
  Window window() const { return static_cast<Window>(reinterpret_cast<uintptr_t>(view->nativeHandle())); }
  std::string eval(const char* s) { return js->evalToString(s); }
};

int main()
{
  X = XOpenDisplay(nullptr);
  if (!X) { std::printf("no display\n"); return 1; }
  parent = XCreateSimpleWindow(X, DefaultRootWindow(X), 20, 20, 500, 400, 0, 0, 0x112233);
  XSelectInput(X, parent, KeyPressMask);
  XMapWindow(X, parent);
  settle();

  const char* html = R"(<style>body { margin: 0; background: #ff0000; }
    #a { position: absolute; left: 0; top: 0; width: 50px; height: 50px; background: #0000ff; }
    select { position: absolute; left: 100px; top: 0; width: 80px; height: 20px; }
    input { position: absolute; left: 100px; top: 100px; width: 80px; height: 20px; }</style>
    <div id=a title="A tip"></div><select id=s><option value=x>One</option><option value=y>Two</option><option value=z>Three</option></select><input id=t>
    <script>var log = []; const a = document.getElementById('a');
      a.addEventListener('pointerdown', e => { a.setPointerCapture(e.pointerId); log.push('down'); a.style.background = '#00ff00'; });
      a.addEventListener('pointermove', e => { if (e.buttons) log.push('move' + Math.round(e.clientX)); });
      a.addEventListener('pointerup', e => log.push('up'));
      a.addEventListener('wheel', e => log.push('wheel' + Math.sign(e.deltaY)));
      window.addEventListener('keydown', e => { log.push(e.code + (e.repeat ? '+' : '') + ':' + e.key); if (e.code === 'KeyZ') e.preventDefault(); });
      window.addEventListener('keyup', e => log.push('-' + e.code));
      document.getElementById('s').addEventListener('change', e => log.push('=' + e.target.value));
    </script>)";
  {
    page p(html, 300, 200);
    check(p.view != nullptr, "opens in a parent");
    if (!p.view) return 1;
    const Window w = p.window();
    check(pixel(w, 200, 150) == 0xff0000, "draws the page");
    check(pixel(w, 25, 25) == 0x0000ff, "draws its parts");

    mouse(w, 'd', 25, 25);
    mouse(w, 'm', 200, 30);
    mouse(w, 'u', 200, 30);
    check(p.eval("log.join(' ')") == "down move200 up", "a drag leaves the element and stays with it");
    check(pixel(w, 25, 25) == 0x00ff00, "a change is drawn");
    p.eval("log.length = 0");
    mouse(w, 'd', 25, 25, 5);
    check(p.eval("log.join(' ')") == "wheel1", "button 5 is the wheel, down");

    p.eval("log.length = 0");
    key(w, true, XK_z);
    key(w, true, XK_z);
    key(w, false, XK_z);
    check(p.eval("log.join(' ')") == "KeyZ:z KeyZ+:z -KeyZ", "a key: place, text, repeat, release");
    XEvent got;
    while (XCheckTypedWindowEvent(X, parent, KeyPress, &got)) {}
    key(w, true, XK_space);
    check(XCheckTypedWindowEvent(X, parent, KeyPress, &got) && XLookupKeysym(&got.xkey, 0) == XK_space, "a key the page doesn't use goes to the host");
    key(w, false, XK_space);

    mouse(w, 'd', 140, 110);
    mouse(w, 'u', 140, 110);
    key(w, true, XK_a);
    key(w, true, XK_period);
    key(w, true, XK_a, ShiftMask);
    check(p.eval("document.getElementById('t').value") == "a.A", "typing in a field");
    check(!XCheckTypedWindowEvent(X, parent, KeyPress, &got), "typed text stays here");

    // The list: a window of the root, over the others
    const auto listWindow = [&]() -> Window {
      Window r, up, *kids = nullptr, out = 0;
      unsigned n = 0;
      settle();
      XQueryTree(X, DefaultRootWindow(X), &r, &up, &kids, &n);
      for (unsigned i = 0; i < n; ++i)
      {
        XWindowAttributes a{};
        if (XGetWindowAttributes(X, kids[i], &a) && a.override_redirect && a.map_state == IsViewable) out = kids[i];
      }
      if (kids) XFree(kids);
      return out;
    };
    p.eval("log.length = 0");
    mouse(w, 'd', 140, 10, 1, 5000);
    mouse(w, 'u', 140, 10, 1, 5050);
    Window list = listWindow();
    check(list != 0, "a select opens its list");
    if (list)
    {
      XWindowAttributes a{}, b{};
      XGetWindowAttributes(X, list, &a);
      XGetWindowAttributes(X, parent, &b);
      check(a.x == b.x + 100 && a.y == b.y + 20 && a.height == 66, "under its box, a row for each");
      mouse(list, 'm', 20, 30, 0);
      mouse(list, 'u', 20, 30, 1, 6000);
      check(p.eval("log.join(' ')") == "=y", "a click picks");
      check(listWindow() == 0, "and closes it");
    }
    mouse(w, 'd', 140, 10, 1, 7000);
    mouse(w, 'u', 140, 10, 1, 7050);
    key(w, true, XK_Down);
    key(w, true, XK_Return);
    check(p.eval("document.getElementById('s').value") == "z", "arrow and Enter pick");
    mouse(w, 'd', 140, 10, 1, 8000);
    mouse(w, 'u', 140, 10, 1, 8050);
    check(listWindow() != 0, "opens again");
    key(w, true, XK_Escape);
    check(listWindow() == 0 && p.eval("document.getElementById('s').value") == "z", "Escape closes it");

    // title: after resting there
    mouse(w, 'm', 20, 40, 0);
    check(listWindow() == 0, "no tip at once");
    ::usleep(750000);
    check(listWindow() != 0, "a tip after a while");
    key(w, true, XK_Shift_L);
    check(listWindow() == 0, "a key takes it away");

    p.eval("log.length = 0");
    key(w, true, XK_Left);
    key(w, true, XK_KP_Enter);
    check(p.eval("log.join(' ')").rfind("ArrowLeft:ArrowLeft NumpadEnter:", 0) == 0, "the keys that aren't in the main block");

    // A file from another program
    const auto atom = [](const char* n) { return XInternAtom(X, n, False); };
    XSetSelectionOwner(X, atom("XdndSelection"), parent, CurrentTime);
    const auto tell = [&](const char* type, long b, long c, long d, long e4) {
      XEvent e{};
      e.xclient.type = ClientMessage;
      e.xclient.message_type = atom(type);
      e.xclient.format = 32;
      e.xclient.data.l[0] = static_cast<long>(parent);
      e.xclient.data.l[1] = b; e.xclient.data.l[2] = c; e.xclient.data.l[3] = d; e.xclient.data.l[4] = e4;
      send(w, e, NoEventMask);
    };
    tell("XdndEnter", 5l << 24, static_cast<long>(atom("text/uri-list")), 0, 0);
    tell("XdndPosition", 0, (60l << 16) | 60, 0, static_cast<long>(atom("XdndActionCopy")));
    XEvent ask;
    const bool asked = XCheckTypedWindowEvent(X, parent, SelectionRequest, &ask);
    check(asked, "asks for the files");
    if (asked)
    {
      const char uris[] = "file:///tmp/a%20loop.wav\r\n";
      const auto& r = ask.xselectionrequest;
      XChangeProperty(X, r.requestor, r.property, r.target, 8, PropModeReplace, reinterpret_cast<const unsigned char*>(uris), sizeof uris - 1);
      XEvent s{};
      s.xselection.type = SelectionNotify;
      s.xselection.selection = r.selection;
      s.xselection.target = r.target;
      s.xselection.property = r.property;
      send(w, s, NoEventMask);
      tell("XdndDrop", 0, 0, 0, 0);
      check(p.last == glint_file_drag::drop && p.files == std::vector<std::string>{ "/tmp/a loop.wav" }, "a dropped file, by its path");
      XEvent done;
      bool finished = false;
      while (XCheckTypedWindowEvent(X, parent, ClientMessage, &done)) finished |= done.xclient.message_type == atom("XdndFinished") && done.xclient.data.l[1] == 1;
      check(finished, "and says it took it");
    }

    p.view->resize(400, 300);
    check(pixel(w, 390, 290) == 0xff0000, "resized, it fills the new size");
    p.view->place(10, 30, 1.5f);
    XWindowAttributes a{};
    XGetWindowAttributes(X, w, &a);
    check(a.x == 10 && a.y == 30 && a.width == 600 && a.height == 450, "placed and scaled");
    check(pixel(w, 70, 70) == 0x00ff00 && pixel(w, 80, 80) == 0xff0000, "drawn at that scale");
  }
  {
    page one(html, 100, 100);
    page two(html, 100, 100);
    check(one.view && two.view, "two at once");
  }
  // The host destroys its window first
  {
    page p(html, 100, 100);
    XDestroyWindow(X, parent);
    settle();
    p.eval("a.style.background = '#123456'");
    settle();
    check(true, "outlives its parent");
  }
  std::printf("%d/%d checks passed\n", gChecks - gFailed, gChecks);
  return gFailed ? 1 : 0;
}

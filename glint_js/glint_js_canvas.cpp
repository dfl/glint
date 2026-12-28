#include "glint_js_canvas.hpp"

#include "include/core/SkBitmap.h"
#include "include/core/SkFontMetrics.h"
#include "include/effects/SkDashPathEffect.h"
#include "include/effects/SkGradientShader.h"

#include <quickjs.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

// ── Drawing ──────────────────────────────────────────────────────────────────

sk_sp<SkShader> glint_canvas2d::gradient::shader() const
{
  if (colors.empty()) return nullptr;
  std::vector<size_t> order(stops.size());
  for (size_t i = 0; i < order.size(); ++i) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return stops[a] < stops[b]; });
  std::vector<SkColor4f> c;
  std::vector<float> s;
  for (size_t i : order) { c.push_back(colors[i]); s.push_back(stops[i]); }
  const int n = static_cast<int>(c.size());
  if (radial) return SkGradientShader::MakeTwoPointConical(from, r0, to, r1, c.data(), nullptr, s.data(), n, SkTileMode::kClamp);
  const SkPoint pts[2] = { from, to };
  return SkGradientShader::MakeLinear(pts, c.data(), nullptr, s.data(), n, SkTileMode::kClamp);
}

SkCanvas* glint_canvas2d::canvas()
{
  if (!mSurface) mSurface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(std::max(1, mW), std::max(1, mH)));
  return mSurface->getCanvas();
}

SkCanvas* glint_canvas2d::drawing()
{
  auto* c = canvas();
  if (!mChanged)
  {
    mChanged = true;
    if (onChange) onChange();
  }
  return c;
}

void glint_canvas2d::resize(int w, int h)
{
  w = std::clamp(w, 0, 16384);
  h = std::clamp(h, 0, 16384);
  now = {};
  mSaved.clear();
  path.reset();
  if (mSurface && w == mW && h == mH)   // pages do this to clear: keep the memory
  {
    auto* c = drawing();
    c->restoreToCount(1);
    c->resetMatrix();
    c->clear(SK_ColorTRANSPARENT);
    return;
  }
  mW = w;
  mH = h;
  mSurface.reset();
  drawing();
}

sk_sp<SkImage> glint_canvas2d::image()
{
  mChanged = false;
  return mSurface ? mSurface->makeImageSnapshot() : nullptr;
}

void glint_canvas2d::save() { canvas()->save(); mSaved.push_back(now); }
void glint_canvas2d::restore()
{
  if (mSaved.empty()) return;
  canvas()->restore();
  now = std::move(mSaved.back());
  mSaved.pop_back();
}

SkPaint glint_canvas2d::paint(bool stroke) const
{
  const ink& i = stroke ? now.stroke : now.fill;
  SkPaint p;
  p.setAntiAlias(true);
  if (i.grad) p.setShader(i.grad->shader());
  else p.setColor(i.color);
  if (i.grad && !p.getShader()) p.setColor(SK_ColorTRANSPARENT);   // no stops: paints nothing
  p.setAlphaf(p.getAlphaf() * now.alpha);
  if (stroke)
  {
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(now.lineWidth);
    p.setStrokeMiter(now.miterLimit);
    p.setStrokeCap(now.cap == "round" ? SkPaint::kRound_Cap : now.cap == "square" ? SkPaint::kSquare_Cap : SkPaint::kButt_Cap);
    p.setStrokeJoin(now.join == "round" ? SkPaint::kRound_Join : now.join == "bevel" ? SkPaint::kBevel_Join : SkPaint::kMiter_Join);
    if (!now.dash.empty())
      p.setPathEffect(SkDashPathEffect::Make(now.dash.data(), static_cast<int>(now.dash.size()), now.dashOffset));
  }
  return p;
}

void glint_canvas2d::clear(const SkRect& r)
{
  SkPaint p;
  p.setBlendMode(SkBlendMode::kClear);
  p.setAntiAlias(true);
  drawing()->drawRect(r, p);
}

void glint_canvas2d::rect(const SkRect& r, bool stroke)
{
  drawing()->drawRect(r, paint(stroke));
}

void glint_canvas2d::draw(const SkPath* user, bool stroke, bool evenOdd)
{
  auto* c = drawing();
  SkPath p = user ? *user : path;
  if (!user && !c->getTotalMatrix().isIdentity())
  {
    SkMatrix back;
    if (!c->getTotalMatrix().invert(&back)) return;
    p.transform(back);
  }
  p.setFillType(evenOdd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding);
  c->drawPath(p, paint(stroke));
}

void glint_canvas2d::clip(const SkPath* user, bool evenOdd)
{
  auto* c = canvas();
  SkPath p = user ? user->makeTransform(c->getTotalMatrix()) : path;
  p.setFillType(evenOdd ? SkPathFillType::kEvenOdd : SkPathFillType::kWinding);
  const SkMatrix m = c->getTotalMatrix();
  c->resetMatrix();
  c->clipPath(p, true);
  c->setMatrix(m);
}

namespace {
// skFont() with glint's font lookup is a protected static of glint_element.
struct fonts : glint_element
{
  static SkFont get(float size, const std::string& family, int weight, const char* style)
  {
    return skFont(size, family.c_str(), weight, style);
  }
};
}  // namespace

// "[italic] [600 | bold] 12px family, fallback"
SkFont glint_canvas2d::font() const
{
  float size = 10;
  int weight = 400;
  const char* style = "normal";
  size_t i = 0;
  const std::string& f = now.font;
  while (i < f.size())
  {
    const size_t end = std::min(f.find(' ', i), f.size());
    const std::string word = f.substr(i, end - i);
    i = end + 1;
    if (word == "italic" || word == "oblique") style = "italic";
    else if (word == "bold") weight = 700;
    else if (!word.empty() && std::isdigit(static_cast<unsigned char>(word[0])))
    {
      if (word.find("px") == std::string::npos) { weight = std::atoi(word.c_str()); continue; }
      size = std::strtof(word.c_str(), nullptr);
      break;   // the rest is the family
    }
  }
  return fonts::get(size, i < f.size() ? f.substr(i) : "sans-serif", weight, style);
}

float glint_canvas2d::textWidth(const std::string& s) const
{
  return font().measureText(s.data(), s.size(), SkTextEncoding::kUTF8);
}

void glint_canvas2d::text(const std::string& s, float x, float y, bool stroke)
{
  const SkFont f = font();
  if (now.align == "center") x -= textWidth(s) / 2;
  else if (now.align == "right" || now.align == "end") x -= textWidth(s);
  if (now.baseline != "alphabetic")
  {
    SkFontMetrics m;
    f.getMetrics(&m);
    if (now.baseline == "top" || now.baseline == "hanging") y -= m.fAscent;
    else if (now.baseline == "middle") y -= (m.fAscent + m.fDescent) / 2;
    else y -= m.fDescent;
  }
  drawing()->drawSimpleText(s.data(), s.size(), SkTextEncoding::kUTF8, x, y, f, paint(stroke));
}

void glint_canvas2d::drawImage(const sk_sp<SkImage>& img, const SkRect& src, const SkRect& dst)
{
  if (!img) return;
  SkPaint p;
  p.setAntiAlias(true);
  p.setAlphaf(now.alpha);
  const bool same = src.width() == dst.width() && src.height() == dst.height();
  const SkSamplingOptions how(now.smooth && !same ? SkFilterMode::kLinear : SkFilterMode::kNearest);
  drawing()->drawImageRect(img, src, dst, how, &p, SkCanvas::kStrict_SrcRectConstraint);
}

static SkImageInfo rgba(int w, int h) { return SkImageInfo::Make(w, h, kRGBA_8888_SkColorType, kUnpremul_SkAlphaType); }
void glint_canvas2d::putPixels(const void* px, int w, int h, int x, int y)
{
  drawing();
  mSurface->writePixels(SkPixmap(rgba(w, h), px, static_cast<size_t>(w) * 4), x, y);
}
void glint_canvas2d::getPixels(void* px, int w, int h, int x, int y)
{
  canvas();
  mSurface->readPixels(rgba(w, h), px, static_cast<size_t>(w) * 4, x, y);
}

// ── Element ──────────────────────────────────────────────────────────────────

glint_canvas_element::glint_canvas_element()
{
  bitmap->onChange = [this] { setPaintOnlyDirty(); };
}
glint_canvas_element::~glint_canvas_element() { bitmap->onChange = nullptr; }   // a script may keep the context

void glint_canvas_element::DrawContentToCanvas(SkCanvas* canvas)
{
  const auto img = bitmap->image();
  const auto r = getContent();
  if (!img || !canvas || r.W() <= 0 || r.H() <= 0) return;
  const SkRect dst = SkRect::MakeLTRB(r.L, r.T, r.R, r.B);
  // One bitmap pixel per screen pixel, as pages arrange with devicePixelRatio: copy.
  const SkRect onScreen = canvas->getTotalMatrix().mapRect(dst);
  const bool same = std::abs(onScreen.width() - img->width()) < 0.01f && std::abs(onScreen.height() - img->height()) < 0.01f;
  canvas->drawImageRect(img, dst, SkSamplingOptions(same ? SkFilterMode::kNearest : SkFilterMode::kLinear));
}

// ── JavaScript ───────────────────────────────────────────────────────────────

namespace {

using context = std::shared_ptr<glint_canvas2d>;
using gradientPtr = std::shared_ptr<glint_canvas2d::gradient>;

JSClassID kPath, kContext, kGradient;
glint_element* (*findElement)(JSContext*, int);

template <class T> T* get(JSValueConst v, JSClassID id) { return static_cast<T*>(JS_GetOpaque(v, id)); }
glint_canvas2d* ctx2d(JSValueConst v) { auto* p = get<context>(v, kContext); return p ? p->get() : nullptr; }

std::string str(JSContext* c, JSValueConst v)
{
  size_t n = 0;
  const char* s = JS_ToCStringLen(c, &n, v);
  std::string out(s ? s : "", s ? n : 0);
  JS_FreeCString(c, s);
  return out;
}
JSValue jstr(JSContext* c, const std::string& s) { return JS_NewStringLen(c, s.data(), s.size()); }

// Numbers from arguments; NaN or infinity anywhere means the call does nothing.
struct numbers
{
  double v[8] = {};
  bool ok = true;
  numbers(JSContext* c, int n, int argc, JSValueConst* a, int from = 0)
  {
    for (int i = 0; i < n; ++i)
    {
      if (from + i >= argc || JS_ToFloat64(c, &v[i], a[from + i])) v[i] = NAN;
      ok = ok && std::isfinite(v[i]);
    }
  }
  float operator[](int i) const { return static_cast<float>(v[i]); }
};
SkRect box(const numbers& n, int i = 0) { return SkRect::MakeXYWH(n[i], n[i + 1], n[i + 2], n[i + 3]).makeSorted(); }

// Path building, shared by Path2D and the context.
enum { MoveTo, LineTo, QuadTo, CubicTo, Arc, Ellipse, Rect, RoundRect, Close, AddPath };
JSValue pathOp(JSContext* c, JSValueConst self, int argc, JSValueConst* a, int op)
{
  auto* own = get<SkPath>(self, kPath);
  auto* g = own ? nullptr : ctx2d(self);
  if (!own && !g) return JS_ThrowTypeError(c, "not a path");
  SkPath& path = own ? *own : g->path;
  const SkMatrix m = own ? SkMatrix::I() : g->canvas()->getTotalMatrix();
  const auto at = [&](float x, float y) { return m.isIdentity() ? SkPoint{ x, y } : m.mapXY(x, y); };
  const auto need = [&](SkPoint p) { if (path.isEmpty()) path.moveTo(p); };
  static const int counts[] = { 2, 2, 4, 6, 5, 7, 4, 4, 0, 0 };
  const numbers n(c, counts[op], argc, a);
  if (!n.ok) return JS_UNDEFINED;
  switch (op)
  {
    case MoveTo: path.moveTo(at(n[0], n[1])); break;
    case LineTo: { const auto p = at(n[0], n[1]); if (path.isEmpty()) path.moveTo(p); else path.lineTo(p); break; }
    case QuadTo: need(at(n[0], n[1])); path.quadTo(at(n[0], n[1]), at(n[2], n[3])); break;
    case CubicTo: need(at(n[0], n[1])); path.cubicTo(at(n[0], n[1]), at(n[2], n[3]), at(n[4], n[5])); break;
    case Close: path.close(); break;
    case Rect:
    {
      SkPath r;
      r.moveTo(n[0], n[1]);
      r.lineTo(n[0] + n[2], n[1]);
      r.lineTo(n[0] + n[2], n[1] + n[3]);
      r.lineTo(n[0], n[1] + n[3]);
      r.close();
      path.addPath(r, m);
      break;
    }
    case RoundRect:
    {
      double radius = 0;
      if (argc > 4 && JS_IsNumber(a[4])) JS_ToFloat64(c, &radius, a[4]);
      SkPath r;
      r.addRoundRect(box(n), static_cast<float>(radius), static_cast<float>(radius));
      path.addPath(r, m);
      break;
    }
    case AddPath:
      if (auto* p = argc ? get<SkPath>(a[0], kPath) : nullptr) path.addPath(SkPath(*p));
      break;
    case Arc:
    case Ellipse:
    {
      const bool e = op == Ellipse;
      const float rx = n[2], ry = e ? n[3] : n[2], turn = e ? n[4] : 0;
      if (rx < 0 || ry < 0) return JS_ThrowRangeError(c, "negative radius");
      const double from = n.v[e ? 5 : 3], to = n.v[e ? 6 : 4], full = 2 * M_PI;
      const int last = e ? 7 : 5;
      const bool back = argc > last && JS_ToBool(c, a[last]);
      double sweep = to - from;
      if (!back) sweep = sweep >= full ? full : std::fmod(std::fmod(sweep, full) + full, full);
      else       sweep = sweep <= -full ? -full : -std::fmod(std::fmod(-sweep, full) + full, full);
      const SkRect oval = SkRect::MakeLTRB(-rx, -ry, rx, ry);
      const float a0 = static_cast<float>(from * 180 / M_PI), half = static_cast<float>(sweep * 90 / M_PI);
      SkPath arc;
      arc.arcTo(oval, a0, half, true);   // in halves: arcTo drops a full circle
      arc.arcTo(oval, a0 + half, half, false);
      SkMatrix place = SkMatrix::Translate(n[0], n[1]);
      place.preRotate(turn * 180 / static_cast<float>(M_PI));
      place.postConcat(m);
      path.addPath(arc, place, path.isEmpty() ? SkPath::kAppend_AddPathMode : SkPath::kExtend_AddPathMode);
      break;
    }
  }
  return JS_UNDEFINED;
}

#define GLINT_G auto* g = ctx2d(self); if (!g) return JS_ThrowTypeError(c, "not a canvas context")

enum { Save, Restore, BeginPath, Fill, Stroke, Clip };
JSValue simple(JSContext* c, JSValueConst self, int argc, JSValueConst* a, int op)
{
  GLINT_G;
  const SkPath* p = argc ? get<SkPath>(a[0], kPath) : nullptr;
  const int rule = p ? 1 : 0;
  const bool evenOdd = argc > rule && JS_IsString(a[rule]) && str(c, a[rule]) == "evenodd";
  switch (op)
  {
    case Save:      g->save(); break;
    case Restore:   g->restore(); break;
    case BeginPath: g->path.rewind(); break;
    case Fill:      g->draw(p, false, evenOdd); break;
    case Stroke:    g->draw(p, true, false); break;
    case Clip:      g->clip(p, evenOdd); break;
  }
  return JS_UNDEFINED;
}

enum { ClearRect, FillRect, StrokeRect };
JSValue rects(JSContext* c, JSValueConst self, int argc, JSValueConst* a, int op)
{
  GLINT_G;
  const numbers n(c, 4, argc, a);
  if (!n.ok) return JS_UNDEFINED;
  if (op == ClearRect) g->clear(box(n));
  else g->rect(box(n), op == StrokeRect);
  return JS_UNDEFINED;
}

enum { Scale, Rotate, Translate, Transform, SetTransform, ResetTransform };
JSValue matrix(JSContext* c, JSValueConst self, int argc, JSValueConst* a, int op)
{
  GLINT_G;
  static const int counts[] = { 2, 1, 2, 6, 6, 0 };
  const numbers n(c, counts[op], argc, a);
  if (!n.ok) return JS_UNDEFINED;
  auto* k = g->canvas();
  switch (op)
  {
    case Scale:     k->scale(n[0], n[1]); break;
    case Rotate:    k->rotate(n[0] * 180 / static_cast<float>(M_PI)); break;
    case Translate: k->translate(n[0], n[1]); break;
    case ResetTransform: k->resetMatrix(); break;
    default:
    {
      const auto m = SkMatrix::MakeAll(n[0], n[2], n[4], n[1], n[3], n[5], 0, 0, 1);
      if (op == Transform) k->concat(m); else k->setMatrix(m);
    }
  }
  return JS_UNDEFINED;
}

JSValue textOp(JSContext* c, JSValueConst self, int argc, JSValueConst* a, int stroke)
{
  GLINT_G;
  const numbers n(c, 2, argc, a, 1);
  if (n.ok) g->text(str(c, a[0]), n[0], n[1], stroke);
  return JS_UNDEFINED;
}
JSValue measureText(JSContext* c, JSValueConst self, int, JSValueConst* a)
{
  GLINT_G;
  JSValue o = JS_NewObject(c);
  JS_SetPropertyStr(c, o, "width", JS_NewFloat64(c, g->textWidth(str(c, a[0]))));
  return o;
}

JSValue setLineDash(JSContext* c, JSValueConst self, int, JSValueConst* a)
{
  GLINT_G;
  int64_t n = 0;
  if (JS_GetLength(c, a[0], &n)) return JS_EXCEPTION;
  std::vector<float> dash;
  for (int64_t i = 0; i < std::min<int64_t>(n, 64); ++i)
  {
    double d = 0;
    JSValue v = JS_GetPropertyInt64(c, a[0], i);
    JS_ToFloat64(c, &d, v);
    JS_FreeValue(c, v);
    if (!std::isfinite(d) || d < 0) return JS_UNDEFINED;
    dash.push_back(static_cast<float>(d));
  }
  if (dash.size() % 2) dash.insert(dash.end(), dash.begin(), dash.end());
  if (std::all_of(dash.begin(), dash.end(), [](float d) { return d == 0; })) dash.clear();
  g->now.dash = std::move(dash);
  return JS_UNDEFINED;
}

// drawImage(image, dx, dy [, dw, dh]) or (image, sx, sy, sw, sh, dx, dy, dw, dh); the script passes a handle.
JSValue drawImage(JSContext* c, JSValueConst self, int argc, JSValueConst* a)
{
  GLINT_G;
  int32_t h = 0;
  JS_ToInt32(c, &h, a[0]);
  auto* el = findElement(c, h);
  sk_sp<SkImage> img;
  if (auto* k = dynamic_cast<glint_canvas_element*>(el)) img = k->bitmap->image();
  else if (auto* i = dynamic_cast<glint_image*>(el)) { if (auto* b = i->bitmap.GetAPIBitmap()) img = b->img(); }
  if (!img) return JS_UNDEFINED;
  const int given = argc >= 9 ? 8 : argc >= 5 ? 4 : 2;
  const numbers n(c, given, argc, a, 1);
  if (!n.ok) return JS_UNDEFINED;
  const float w = static_cast<float>(img->width()), ht = static_cast<float>(img->height());
  if (given == 8) g->drawImage(img, box(n), box(n, 4));
  else g->drawImage(img, SkRect::MakeWH(w, ht), given == 4 ? box(n) : SkRect::MakeXYWH(n[0], n[1], w, ht));
  return JS_UNDEFINED;
}

// The script wraps these two into ImageData: (Uint8Array, w, h, x, y).
JSValue pixels(JSContext* c, JSValueConst self, int argc, JSValueConst* a, int put)
{
  GLINT_G;
  size_t size = 0;
  auto* data = JS_GetUint8Array(c, &size, a[0]);
  const numbers n(c, 4, argc, a, 1);
  const int w = static_cast<int>(n[0]), h = static_cast<int>(n[1]);
  if (!data || !n.ok || w <= 0 || h <= 0 || size < static_cast<size_t>(w) * h * 4) return JS_ThrowTypeError(c, "bad ImageData");
  if (put) g->putPixels(data, w, h, static_cast<int>(n[2]), static_cast<int>(n[3]));
  else     g->getPixels(data, w, h, static_cast<int>(n[2]), static_cast<int>(n[3]));
  return JS_UNDEFINED;
}

JSValue gradientObject(JSContext* c, const gradientPtr& g)
{
  if (g->object) return JS_DupValue(c, JS_MKPTR(JS_TAG_OBJECT, g->object));
  JSValue o = JS_NewObjectClass(c, kGradient);
  if (JS_IsException(o)) return o;
  g->object = JS_VALUE_GET_PTR(o);
  JS_SetOpaque(o, new gradientPtr(g));
  return o;
}
JSValue createGradient(JSContext* c, JSValueConst, int argc, JSValueConst* a, int radial)
{
  const numbers n(c, radial ? 6 : 4, argc, a);
  if (!n.ok) return JS_ThrowTypeError(c, "bad gradient");
  auto g = std::make_shared<glint_canvas2d::gradient>();
  g->radial = radial;
  g->from = { n[0], n[1] };
  g->to = radial ? SkPoint{ n[3], n[4] } : SkPoint{ n[2], n[3] };
  if (radial) { g->r0 = n[2]; g->r1 = n[5]; }
  return gradientObject(c, g);
}
JSValue addColorStop(JSContext* c, JSValueConst self, int argc, JSValueConst* a)
{
  auto* g = get<gradientPtr>(self, kGradient);
  const numbers n(c, 1, argc, a);
  if (!g || !n.ok || n[0] < 0 || n[0] > 1) return JS_ThrowRangeError(c, "bad color stop");
  (*g)->stops.push_back(n[0]);
  (*g)->colors.push_back(SkColor4f::FromColor(glint_filter::ParseSkColor(str(c, a[1]))));
  return JS_UNDEFINED;
}

JSValue getInk(JSContext* c, JSValueConst self, int stroke)
{
  GLINT_G;
  const auto& i = stroke ? g->now.stroke : g->now.fill;
  return i.grad ? gradientObject(c, i.grad) : jstr(c, i.text);
}
JSValue setInk(JSContext* c, JSValueConst self, JSValueConst v, int stroke)
{
  GLINT_G;
  auto& i = stroke ? g->now.stroke : g->now.fill;
  if (auto* gr = get<gradientPtr>(v, kGradient)) { i.grad = *gr; return JS_UNDEFINED; }
  auto s = str(c, v);
  if (!i.grad && s == i.text) return JS_UNDEFINED;
  i.grad = nullptr;
  i.color = glint_filter::ParseSkColor(s);
  i.text = std::move(s);
  return JS_UNDEFINED;
}

enum { Alpha, LineWidth, MiterLimit, DashOffset, Smooth };
JSValue getNumber(JSContext* c, JSValueConst self, int which)
{
  GLINT_G;
  if (which == Smooth) return JS_NewBool(c, g->now.smooth);
  const float v[] = { g->now.alpha, g->now.lineWidth, g->now.miterLimit, g->now.dashOffset };
  return JS_NewFloat64(c, v[which]);
}
JSValue setNumber(JSContext* c, JSValueConst self, JSValueConst v, int which)
{
  GLINT_G;
  if (which == Smooth) { g->now.smooth = JS_ToBool(c, v); return JS_UNDEFINED; }
  const numbers n(c, 1, 1, &v);
  if (!n.ok) return JS_UNDEFINED;
  if (which == Alpha && n[0] >= 0 && n[0] <= 1) g->now.alpha = n[0];
  if (which == LineWidth && n[0] > 0) g->now.lineWidth = n[0];
  if (which == MiterLimit && n[0] > 0) g->now.miterLimit = n[0];
  if (which == DashOffset) g->now.dashOffset = n[0];
  return JS_UNDEFINED;
}

std::string glint_canvas2d::state::* const kWords[] = {
  &glint_canvas2d::state::font, &glint_canvas2d::state::align, &glint_canvas2d::state::baseline,
  &glint_canvas2d::state::cap, &glint_canvas2d::state::join,
};
JSValue getWord(JSContext* c, JSValueConst self, int which) { GLINT_G; return jstr(c, g->now.*kWords[which]); }
JSValue setWord(JSContext* c, JSValueConst self, JSValueConst v, int which) { GLINT_G; g->now.*kWords[which] = str(c, v); return JS_UNDEFINED; }

JSValue newPath(JSContext* c, JSValueConst, int argc, JSValueConst* a)
{
  JSValue o = JS_NewObjectClass(c, kPath);
  if (JS_IsException(o)) return o;
  auto* from = argc ? get<SkPath>(a[0], kPath) : nullptr;
  JS_SetOpaque(o, from ? new SkPath(*from) : new SkPath());
  return o;
}

glint_canvas_element* element(JSContext* c, JSValueConst v)
{
  int32_t h = 0;
  JS_ToInt32(c, &h, v);
  return dynamic_cast<glint_canvas_element*>(findElement(c, h));
}
JSValue context2d(JSContext* c, JSValueConst, int, JSValueConst* a)
{
  auto* e = element(c, a[0]);
  if (!e) return JS_NULL;
  JSValue o = JS_NewObjectClass(c, kContext);
  if (!JS_IsException(o)) JS_SetOpaque(o, new context(e->bitmap));
  return o;
}
JSValue canvasSize(JSContext* c, JSValueConst, int, JSValueConst* a)
{
  auto* e = element(c, a[0]);
  if (!e) return JS_UNDEFINED;
  return JS_NewInt32(c, JS_ToBool(c, a[1]) ? e->bitmap->height() : e->bitmap->width());
}
JSValue resizeCanvas(JSContext* c, JSValueConst, int, JSValueConst* a)
{
  auto* e = element(c, a[0]);
  if (!e) return JS_UNDEFINED;
  int32_t w = 0, h = 0;
  JS_ToInt32(c, &w, a[1]);
  JS_ToInt32(c, &h, a[2]);
  const bool other = w != e->bitmap->width() || h != e->bitmap->height();
  e->bitmap->resize(w, h);
  if (other) e->setDirty(false);   // its natural size
  return JS_UNDEFINED;
}

#define GLINT_PATH_OPS \
  JS_CFUNC_MAGIC_DEF("moveTo", 2, pathOp, MoveTo), JS_CFUNC_MAGIC_DEF("lineTo", 2, pathOp, LineTo), \
  JS_CFUNC_MAGIC_DEF("quadraticCurveTo", 4, pathOp, QuadTo), JS_CFUNC_MAGIC_DEF("bezierCurveTo", 6, pathOp, CubicTo), \
  JS_CFUNC_MAGIC_DEF("arc", 5, pathOp, Arc), JS_CFUNC_MAGIC_DEF("ellipse", 7, pathOp, Ellipse), \
  JS_CFUNC_MAGIC_DEF("rect", 4, pathOp, Rect), JS_CFUNC_MAGIC_DEF("roundRect", 5, pathOp, RoundRect), \
  JS_CFUNC_MAGIC_DEF("closePath", 0, pathOp, Close)

const JSCFunctionListEntry kPathProto[] = { GLINT_PATH_OPS, JS_CFUNC_MAGIC_DEF("addPath", 1, pathOp, AddPath) };
const JSCFunctionListEntry kGradientProto[] = { JS_CFUNC_DEF("addColorStop", 2, addColorStop) };
const JSCFunctionListEntry kContextProto[] = {
  GLINT_PATH_OPS,
  JS_CFUNC_MAGIC_DEF("save", 0, simple, Save), JS_CFUNC_MAGIC_DEF("restore", 0, simple, Restore),
  JS_CFUNC_MAGIC_DEF("beginPath", 0, simple, BeginPath), JS_CFUNC_MAGIC_DEF("fill", 0, simple, Fill),
  JS_CFUNC_MAGIC_DEF("stroke", 0, simple, Stroke), JS_CFUNC_MAGIC_DEF("clip", 0, simple, Clip),
  JS_CFUNC_MAGIC_DEF("clearRect", 4, rects, ClearRect), JS_CFUNC_MAGIC_DEF("fillRect", 4, rects, FillRect),
  JS_CFUNC_MAGIC_DEF("strokeRect", 4, rects, StrokeRect),
  JS_CFUNC_MAGIC_DEF("scale", 2, matrix, Scale), JS_CFUNC_MAGIC_DEF("rotate", 1, matrix, Rotate),
  JS_CFUNC_MAGIC_DEF("translate", 2, matrix, Translate), JS_CFUNC_MAGIC_DEF("transform", 6, matrix, Transform),
  JS_CFUNC_MAGIC_DEF("setTransform", 6, matrix, SetTransform), JS_CFUNC_MAGIC_DEF("resetTransform", 0, matrix, ResetTransform),
  JS_CFUNC_MAGIC_DEF("fillText", 3, textOp, 0), JS_CFUNC_MAGIC_DEF("strokeText", 3, textOp, 1),
  JS_CFUNC_DEF("measureText", 1, measureText), JS_CFUNC_DEF("setLineDash", 1, setLineDash),
  JS_CFUNC_DEF("_drawImage", 9, drawImage),
  JS_CFUNC_MAGIC_DEF("_get", 5, pixels, 0), JS_CFUNC_MAGIC_DEF("_put", 5, pixels, 1),
  JS_CFUNC_MAGIC_DEF("createLinearGradient", 4, createGradient, 0), JS_CFUNC_MAGIC_DEF("createRadialGradient", 6, createGradient, 1),
  JS_CGETSET_MAGIC_DEF("fillStyle", getInk, setInk, 0), JS_CGETSET_MAGIC_DEF("strokeStyle", getInk, setInk, 1),
  JS_CGETSET_MAGIC_DEF("globalAlpha", getNumber, setNumber, Alpha), JS_CGETSET_MAGIC_DEF("lineWidth", getNumber, setNumber, LineWidth),
  JS_CGETSET_MAGIC_DEF("miterLimit", getNumber, setNumber, MiterLimit), JS_CGETSET_MAGIC_DEF("lineDashOffset", getNumber, setNumber, DashOffset),
  JS_CGETSET_MAGIC_DEF("imageSmoothingEnabled", getNumber, setNumber, Smooth),
  JS_CGETSET_MAGIC_DEF("font", getWord, setWord, 0), JS_CGETSET_MAGIC_DEF("textAlign", getWord, setWord, 1),
  JS_CGETSET_MAGIC_DEF("textBaseline", getWord, setWord, 2), JS_CGETSET_MAGIC_DEF("lineCap", getWord, setWord, 3),
  JS_CGETSET_MAGIC_DEF("lineJoin", getWord, setWord, 4),
};

template <size_t N>
void addClass(JSContext* c, JSClassID* id, const char* name, JSClassFinalizer* finalizer, const JSCFunctionListEntry (&list)[N])
{
  JSRuntime* rt = JS_GetRuntime(c);
  JS_NewClassID(rt, id);
  JSClassDef def{};
  def.class_name = name;
  def.finalizer = finalizer;
  JS_NewClass(rt, *id, &def);
  JSValue proto = JS_NewObject(c);
  JS_SetPropertyFunctionList(c, proto, list, static_cast<int>(N));
  JS_SetClassProto(c, *id, proto);
}

}  // namespace

void glint_js_add_canvas(JSContext* c, void* natives, glint_element* (*find)(JSContext*, int))
{
  findElement = find;
  addClass(c, &kPath, "Path2D", [](JSRuntime*, JSValueConst v) { delete get<SkPath>(v, kPath); }, kPathProto);
  addClass(c, &kContext, "CanvasRenderingContext2D", [](JSRuntime*, JSValueConst v) { delete get<context>(v, kContext); }, kContextProto);
  addClass(c, &kGradient, "CanvasGradient", [](JSRuntime*, JSValueConst v) {
    auto* g = get<gradientPtr>(v, kGradient);
    if (g) (*g)->object = nullptr;
    delete g;
  }, kGradientProto);

  JSValue& n = *static_cast<JSValue*>(natives);
  JS_SetPropertyStr(c, n, "context2d", JS_NewCFunction(c, context2d, "context2d", 1));
  JS_SetPropertyStr(c, n, "canvasSize", JS_NewCFunction(c, canvasSize, "canvasSize", 2));
  JS_SetPropertyStr(c, n, "resizeCanvas", JS_NewCFunction(c, resizeCanvas, "resizeCanvas", 3));

  JS_SetPropertyStr(c, n, "contextProto", JS_GetClassProto(c, kContext));

  JSValue path = JS_NewCFunction2(c, newPath, "Path2D", 0, JS_CFUNC_constructor, 0);
  JSValue proto = JS_GetClassProto(c, kPath);
  JS_SetConstructor(c, path, proto);
  JS_FreeValue(c, proto);
  JSValue global = JS_GetGlobalObject(c);
  JS_SetPropertyStr(c, global, "Path2D", path);
  JS_FreeValue(c, global);
}

namespace {
const bool kRegistered = (glint_element::registerElement("canvas", [] { return new glint_canvas_element(); }), true);
}

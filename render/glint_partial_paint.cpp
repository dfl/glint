// Compiled without RTTI, like Skia: it subclasses SkCanvas.
#include "glint_partial_paint.hpp"

#include "include/core/SkBBHFactory.h"
#include "include/core/SkBlender.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkData.h"
#include "include/core/SkFlattenable.h"
#include "include/core/SkImage.h"
#include "include/core/SkImageFilter.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPaint.h"
#include "include/core/SkPath.h"
#include "include/core/SkPathEffect.h"
#include "include/core/SkPictureRecorder.h"
#include "include/core/SkPixmap.h"
#include "include/core/SkRRect.h"
#include "include/core/SkSerialProcs.h"
#include "include/core/SkShader.h"
#include "include/core/SkTextBlob.h"
#include "include/core/SkTypeface.h"
#include "include/core/SkVertices.h"
#include "include/utils/SkNoDrawCanvas.h"

#include <cstdint>
#include <cstring>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace {

struct hasher
{
  uint64_t h = 0x9e3779b97f4a7c15ull;
  void word(uint64_t v)
  {
    h ^= v;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 32;
  }
  void bytes(const void* data, size_t n)
  {
    word(n);
    auto p = static_cast<const char*>(data);
    if (n >= 64)   // pixels: four at a time
    {
      uint64_t lane[4] = { h, h ^ 0x9e3779b97f4a7c15ull, h + 0xc2b2ae3d27d4eb4full, ~h };
      for (; n >= 32; p += 32, n -= 32)
      {
        uint64_t v[4];
        std::memcpy(v, p, 32);
        for (int i = 0; i < 4; ++i)
        {
          lane[i] = (lane[i] ^ v[i]) * 0xff51afd7ed558ccdull;
          lane[i] ^= lane[i] >> 32;
        }
      }
      for (uint64_t l : lane) word(l);
    }
    for (; n >= 8; p += 8, n -= 8)
    {
      uint64_t v;
      std::memcpy(&v, p, 8);
      word(v);
    }
    uint64_t v = 0;
    std::memcpy(&v, p, n);
    word(v);
  }
  template <class T> void pod(const T& v)
  {
    static_assert(std::is_trivially_copyable_v<T>);
    bytes(&v, sizeof v);
  }
};

sk_sp<SkData> idData(uint32_t id) { return SkData::MakeWithCopy(&id, sizeof id); }

// Content hashes of immutable Skia objects by address. An entry keeps its
// object alive, so an address can't come to mean another object.
class object_hashes
{
public:
  uint64_t of(const SkFlattenable* f) { return !f ? 0 : lookup(f, [&] { return f->serialize(&mProcs); }); }
  uint64_t of(const SkTextBlob* b) { return !b ? 0 : lookup(b, [&] { return b->serialize(mProcs); }); }
  // By pixels: glint renders filtered elements into a new image every frame.
  uint64_t of(const SkImage* i)
  {
    return lookup(i, [&] {
      SkPixmap px;
      if (!i->peekPixels(&px)) return idData(i->uniqueID());
      hasher h;
      h.word(px.width());
      h.word(px.colorType() << 8 | px.alphaType());
      for (int y = 0; y < px.height(); ++y) h.bytes(px.addr(0, y), px.info().minRowBytes());
      return SkData::MakeWithCopy(&h.h, sizeof h.h);
    });
  }
  /** Pixel hashes of an image's columns, kStrip wide; empty when it has no
   *  pixels to read or is small. */
  static constexpr int kStrip = 32;
  const std::vector<uint64_t>& strips(const SkImage* i)
  {
    static const std::vector<uint64_t> none;
    SkPixmap px;
    if (i->width() < 4 * kStrip || !i->peekPixels(&px) || px.info().bytesPerPixel() != 4) return none;
    auto& s = mStrips[i->uniqueID()];
    s.frame = mFrame;
    if (!s.hashes.empty()) return s.hashes;
    std::vector<hasher> h(static_cast<size_t>((px.width() + kStrip - 1) / kStrip));
    for (int y = 0; y < px.height(); ++y)
      for (size_t k = 0; k < h.size(); ++k)
      {
        const int x = static_cast<int>(k) * kStrip;
        h[k].bytes(px.addr(x, y), static_cast<size_t>(std::min(kStrip, px.width() - x)) * 4);
      }
    for (const auto& one : h) s.hashes.push_back(one.h);
    return s.hashes;
  }
  object_hashes()
  {
    mProcs.fImageProc    = [](SkImage* i, void*) { return idData(i->uniqueID()); };
    mProcs.fTypefaceProc = [](SkTypeface* t, void*) { return idData(t->uniqueID()); };
    mProcs.fPictureProc  = [](SkPicture* p, void*) { return idData(p->uniqueID()); };
  }
  ~object_hashes() { sweep(true); }
  void sweep(bool all = false)
  {
    for (auto it = mMap.begin(); it != mMap.end();)
      if (all || it->second.frame != mFrame)
      {
        it->second.unref(it->first);
        it = mMap.erase(it);
      }
      else
        ++it;
    std::erase_if(mStrips, [&](const auto& s) { return s.second.frame != mFrame; });
    ++mFrame;
  }

private:
  struct entry { uint64_t hash; uint64_t frame; void (*unref)(const void*); };
  template <class T, class F> uint64_t lookup(const T* object, F serialize)
  {
    if (auto it = mMap.find(object); it != mMap.end())
    {
      it->second.frame = mFrame;
      return it->second.hash;
    }
    hasher h;
    if (auto data = serialize()) h.bytes(data->data(), data->size());
    object->ref();
    mMap[object] = { h.h, mFrame, [](const void* p) { static_cast<const T*>(p)->unref(); } };
    return h.h;
  }
  SkSerialProcs mProcs;
  std::unordered_map<const void*, entry> mMap;
  struct columns { std::vector<uint64_t> hashes; uint64_t frame = 0; };
  std::unordered_map<uint32_t, columns> mStrips;
  uint64_t mFrame = 0;
};

struct op
{
  uint64_t hash;
  SkIRect bounds;            // pixels it may touch
  uint64_t moved = 0;        // the hash but for whole device pixels of translation; 0: can't move
  SkIRect solid = SkIRect::MakeEmpty();   // pixels it fills with one color
  bool layer = false;        // a layer without filters: what it holds is compared op by op
  SkIRect full = SkIRect::MakeEmpty();    // bounds before the clip
  bool cut = false;          // the clip cuts a blur or a curve: there it may look different
  uint32_t wholeFrom = 0, wholeTo = 0;   // its areas in the list of those to paint whole
  bool dither = false;       // Skia dithers in 8 x 8 device pixels: moves only by those
};

// The ops of a picture drawn under the same matrix, clip and layers as in the
// frame before: a page replays most of itself from pictures (paint cache).
struct picture_ops
{
  sk_sp<SkPicture> picture;
  std::vector<op> ops;
  std::vector<SkIRect> whole;
  uint64_t frame = 0;
};
struct picture_memo
{
  std::unordered_map<uint64_t, picture_ops> map;
  uint64_t frame = 0;
  void sweep() { std::erase_if(map, [&](const auto& e) { return e.second.frame != frame; }); ++frame; }
};

// Lists the draw calls played into it, each hashed with the matrix, clip and
// layers it is drawn under.
class op_lister final : public SkNoDrawCanvas
{
public:
  op_lister(int w, int h, object_hashes& objects, uint64_t& serial, picture_memo& memo)
    : SkNoDrawCanvas(w, h), mObjects(objects), mSerial(serial), mMemo(memo) {}

  std::vector<op> ops;
  std::vector<SkIRect> whole;   // areas to paint whole or not at all

private:
  object_hashes& mObjects;
  uint64_t& mSerial;               // for what can't be compared: never equal
  picture_memo& mMemo;
  uint64_t mContext = 0;           // clips and layers in force
  bool mSlanted = false;           // clipped by an edge that isn't upright
  // The same without whole device pixels of translation: what an op that only
  // moved by some (a scroll) has in common with the frame before. A clip that
  // isn't a rectangle anchors what is drawn inside it to where it is.
  uint64_t mContextMoved = 0;
  bool mAnchored = false;
  SkIPoint mAnchor{ 0, 0 };
  SkIRect mSolidRect = SkIRect::MakeEmpty();   // set by a solid rectangle for add()
  bool mInFilter = false;   // inside a layer with a filter
  bool mFixed = false;      // the op being listed can't move
  struct saved { uint64_t context, contextMoved; bool slanted, anchored, inFilter; SkIPoint anchor; };
  std::vector<saved> mSaved;

  SkIPoint whole_pixels() const
  {
    const SkM44 m = getLocalToDevice();
    return { static_cast<int32_t>(std::floor(m.rc(0, 3))), static_cast<int32_t>(std::floor(m.rc(1, 3))) };
  }
  bool flat() const
  {
    const SkM44 m = getLocalToDevice();
    return m.rc(3, 0) == 0 && m.rc(3, 1) == 0 && m.rc(3, 2) == 0 && m.rc(3, 3) == 1;
  }
  void hash_moved(hasher& t)
  {
    SkM44 m = getLocalToDevice();
    if (!flat()) { t.pod(m); t.word(0x51ull); return; }
    const SkIPoint w = whole_pixels();
    m.setRC(0, 3, m.rc(0, 3) - static_cast<float>(w.fX));
    m.setRC(1, 3, m.rc(1, 3) - static_cast<float>(w.fY));
    t.pod(m);
    if (mAnchored) { t.word(static_cast<uint32_t>(w.fX - mAnchor.fX)); t.word(static_cast<uint32_t>(w.fY - mAnchor.fY)); }
  }
  void save_state() { mSaved.push_back({ mContext, mContextMoved, mSlanted, mAnchored, mInFilter, mAnchor }); }
  void enter(hasher& h, bool anchors = false)
  {
    hasher t = h;
    hash_moved(t);
    t.word(mContextMoved);
    mContextMoved = t.h;
    if (anchors) { mAnchored = true; mAnchor = whole_pixels(); }
    h.pod(getLocalToDevice());
    h.word(mContext);
    mContext = h.h;
  }
  void add(hasher& h, const SkRect* local, const SkPaint* paint, bool smooth = false)
  {
    SkIRect clip = getDeviceClipBounds();
    if (clip.isEmpty()) return;
    if (paint)
    {
      hash(h, *paint);
      // A blur cut by a clip looks a little different for each place the cut
      // falls: such an op moves only if what is cut off moves with it.
      mCutMatters = mCutMatters || paint->getMaskFilter() || paint->getImageFilter();
      mDither = paint->isDither();
      if (paint->getShader() && paint->getShader()->isAImage()) mFixed = true;   // sampled, as an image
      SkRect storage;
      if (!paint->canComputeFastBounds()) local = nullptr;
      else if (local) local = &paint->computeFastBounds(*local, &storage);
      add(h, local, clip, smooth);
    }
    else
      add(h, local, clip, smooth);
  }
  void add(hasher& h, const SkRect* local, SkIRect clip, bool smooth)
  {
    SkIRect full = clip;
    if (local)
    {
      const SkIRect b = getTotalMatrix().mapRect(*local).makeOutset(2, 2).roundOut();
      full = b;
      if (!clip.intersect(b)) return;
    }
    hasher t = h;
    h.pod(getLocalToDevice());
    h.word(mContext);
    // Skia smooths slanted and curved edges a little differently when a clip
    // cuts through them, which would show as a seam: paint these whole.
    // So do curved edges (painted whole when damaged) the clip cuts through.
    const bool curved = smooth || !getTotalMatrix().rectStaysRect() || mSlanted;
    if (curved) whole.push_back(clip);
    op o{ h.h, clip };
    o.full = full;
    o.dither = mDither;
    o.cut = mCutMatters || (curved && !clip.contains(full));
    o.wholeFrom = static_cast<uint32_t>(mWholeFrom);
    o.wholeTo = static_cast<uint32_t>(whole.size());
    mCutMatters = false;
    if (mMovable && !mInFilter && !mFixed)
    {
      hash_moved(t);
      t.word(mContextMoved);
      o.moved = t.h | 1;
    }
    if (!mSolidRect.isEmpty() && !mSlanted && !mAnchored) { o.solid = mSolidRect; if (!o.solid.intersect(clip)) o.solid.setEmpty(); }
    ops.push_back(o);
  }
  bool mMovable = true;   // false for what can't be compared or depends on its place
  bool mCutMatters = false;
  bool mDither = false;
  size_t mWholeFrom = 0;
  void unknown()
  {
    hasher h;
    h.word(++mSerial);
    mMovable = false;
    add(h, nullptr, nullptr);
    mMovable = true;
  }
  /** Device pixels a plain fill covers whole, for a scroll to keep. */
  void solid(const SkRect* r, const SkPaint& p)
  {
    if (p.getShader() || p.getColorFilter() || p.getMaskFilter() || p.getImageFilter() || p.getPathEffect()
        || p.getStyle() != SkPaint::kFill_Style || p.isDither() || !getTotalMatrix().rectStaysRect())
      return;
    const auto mode = p.asBlendMode();
    if (!mode || (*mode != SkBlendMode::kSrcOver && *mode != SkBlendMode::kSrc)) return;
    SkIRect in;
    if (r) getTotalMatrix().mapRect(*r).roundIn(&in);
    else in = getDeviceClipBounds();
    mSolidRect = in;
  }
  void hash(hasher& h, const SkPaint& p)
  {
    h.pod(p.getColor4f());
    h.pod(p.getStrokeWidth());
    h.pod(p.getStrokeMiter());
    h.word(p.getStyle() | p.getStrokeCap() << 4 | p.getStrokeJoin() << 8 | p.isAntiAlias() << 12 | p.isDither() << 13);
    h.word(mObjects.of(p.getShader()));
    h.word(mObjects.of(p.getMaskFilter()));
    h.word(mObjects.of(p.getColorFilter()));
    h.word(mObjects.of(p.getPathEffect()));
    h.word(mObjects.of(p.getImageFilter()));
    if (auto mode = p.asBlendMode()) h.word(static_cast<uint64_t>(*mode));
    else h.word(mObjects.of(p.getBlender()));
  }
  static void hash(hasher& h, const SkPath& path)
  {
    const size_t n = path.writeToMemory(nullptr);
    std::vector<char> bytes(n);
    path.writeToMemory(bytes.data());
    h.bytes(bytes.data(), n);
  }
  static void hash(hasher& h, const SkSamplingOptions& s)
  {
    h.word(s.maxAniso);
    h.word(s.useCubic);
    h.pod(s.cubic.B);
    h.pod(s.cubic.C);
    h.word(static_cast<uint64_t>(s.filter) << 8 | static_cast<uint64_t>(s.mipmap));
  }
  /** A curved part the clip's edge goes through: the op can't just move. */
  void cut(const SkIRect& part, const SkIRect& clip)
  {
    if (SkIRect::Intersects(part, clip) && !clip.contains(part)) mCutMatters = true;
  }
  /** A filtered image: Skia samples it a little differently where it moved. */
  void filtered(const SkSamplingOptions& s)
  {
    if (s.useCubic || s.filter != SkFilterMode::kNearest || s.mipmap != SkMipmapMode::kNone) mFixed = true;
  }
  hasher start(uint64_t kind)
  {
    mFixed = false;
    mCutMatters = false;
    mDither = false;
    mWholeFrom = whole.size();
    hasher h;
    h.word(kind);
    return h;
  }

  // ── State ──
  void willSave() override { save_state(); }
  SaveLayerStrategy getSaveLayerStrategy(const SaveLayerRec& rec) override
  {
    save_state();
    auto h = start(1);
    if (rec.fBounds) h.pod(*rec.fBounds);
    h.word(rec.fSaveLayerFlags);
    if (rec.fPaint) hash(h, *rec.fPaint);
    h.word(mObjects.of(rec.fBackdrop));
    const SkIRect clip = getDeviceClipBounds();
    if (!clip.isEmpty())
    {
      op o{ h.h ^ mContext, clip };
      o.full = clip;
      const bool filtered = rec.fBackdrop || (rec.fPaint && rec.fPaint->getImageFilter());
      if (!filtered && !mInFilter) { hasher t = h; hash_moved(t); o.moved = (t.h ^ mContextMoved) | 1; }
      o.layer = !filtered;
      ops.push_back(o);
      if (rec.fBackdrop || (rec.fPaint && rec.fPaint->getImageFilter())) whole.push_back(clip);
    }
    enter(h);
    // Skia's filters don't give quite the same pixels for what moved.
    if (rec.fBackdrop || (rec.fPaint && rec.fPaint->getImageFilter())) mInFilter = true;
    return kNoLayer_SaveLayerStrategy;
  }
  bool onDoSaveBehind(const SkRect*) override { save_state(); unknown(); return false; }
  void willRestore() override
  {
    if (mSaved.empty()) return;
    const auto& b = mSaved.back();
    mContext = b.context;
    mContextMoved = b.contextMoved;
    mSlanted = b.slanted;
    mAnchored = b.anchored;
    mInFilter = b.inFilter;
    mAnchor = b.anchor;
    mSaved.pop_back();
  }
  /** Only the corners of an upright rounded box are curved: paint those
   *  whole. False when that isn't all, as for a blurred one. */
  bool corners(const SkRRect& r, const SkPaint* p)
  {
    if (!getTotalMatrix().rectStaysRect() || (p && (p->getMaskFilter() || p->getPathEffect() || p->getImageFilter()))) return false;
    const float pad = p && p->getStyle() != SkPaint::kFill_Style ? p->getStrokeWidth() : 0.f;
    const SkRect& b = r.getBounds();
    const SkIRect clip = getDeviceClipBounds();
    for (int c = 0; c < 4; ++c)
    {
      const SkVector v = r.radii(static_cast<SkRRect::Corner>(c));   // clockwise from the top left
      if (v.fX <= 0.f || v.fY <= 0.f) continue;
      const bool right = c == 1 || c == 2, below = c >= 2;
      const SkRect at = SkRect::MakeXYWH(right ? b.right() - v.fX : b.left(), below ? b.bottom() - v.fY : b.top(), v.fX, v.fY);
      SkIRect d = getTotalMatrix().mapRect(at.makeOutset(pad, pad)).makeOutset(1, 1).roundOut();
      cut(d, clip);
      if (d.intersect(clip)) whole.push_back(d);
    }
    return true;
  }
  void onClipRect(const SkRect& r, SkClipOp o, ClipEdgeStyle e) override
  {
    const bool upright = getTotalMatrix().rectStaysRect();
    if (!upright) mSlanted = true;
    auto h = start(2); h.pod(r); h.word(static_cast<int>(o) << 1 | e); enter(h, !upright || o != SkClipOp::kIntersect);
    SkNoDrawCanvas::onClipRect(r, o, e);
  }
  void onClipRRect(const SkRRect& r, SkClipOp o, ClipEdgeStyle e) override
  {
    auto h = start(3); rrect(h, r); h.word(static_cast<int>(o) << 1 | e);
    enter(h, !(r.isRect() && getTotalMatrix().rectStaysRect() && o == SkClipOp::kIntersect));
    if (!corners(r, nullptr)) mSlanted = true;
    SkNoDrawCanvas::onClipRRect(r, o, e);
  }
  void onClipPath(const SkPath& p, SkClipOp o, ClipEdgeStyle e) override
  {
    auto h = start(4); hash(h, p); h.word(static_cast<int>(o) << 1 | e);
    enter(h, !(getTotalMatrix().rectStaysRect() && path_is_rect(p) && o == SkClipOp::kIntersect));
    SkRRect round;
    if (!(getTotalMatrix().rectStaysRect() && path_is_rect(p)) && !(p.isRRect(&round) && corners(round, nullptr))) mSlanted = true;
    SkNoDrawCanvas::onClipPath(p, o, e);
  }
  void onClipShader(sk_sp<SkShader> s, SkClipOp o) override
  {
    auto h = start(5); h.word(mObjects.of(s.get())); h.word(static_cast<int>(o)); enter(h, true);
    mSlanted = true;
    SkNoDrawCanvas::onClipShader(std::move(s), o);
  }
  void onClipRegion(const SkRegion& r, SkClipOp o) override
  {
    auto h = start(6); region(h, r); h.word(static_cast<int>(o)); enter(h, true);
    mAnchor = { 0, 0 };   // in device pixels: it stays where it is
    SkNoDrawCanvas::onClipRegion(r, o);
  }
  void onResetClip() override { auto h = start(7); enter(h); SkNoDrawCanvas::onResetClip(); }

  static bool path_is_rect(const SkPath& p) { return !p.isInverseFillType() && p.isRect(nullptr); }
  static void rrect(hasher& h, const SkRRect& r)
  {
    char bytes[SkRRect::kSizeInMemory];
    r.writeToMemory(bytes);
    h.bytes(bytes, sizeof bytes);
  }
  static void region(hasher& h, const SkRegion& r)
  {
    for (SkRegion::Iterator i(r); !i.done(); i.next()) h.pod(i.rect());
  }

  // ── Drawing ──
  void onDrawPaint(const SkPaint& p) override
  {
    auto h = start(20);
    solid(nullptr, p);
    add(h, nullptr, &p);
    mSolidRect.setEmpty();
  }
  void onDrawBehind(const SkPaint&) override { unknown(); }
  void onDrawRect(const SkRect& r, const SkPaint& p) override
  {
    auto h = start(21);
    h.pod(r);
    solid(&r, p);
    add(h, &r, &p);
    mSolidRect.setEmpty();
  }
  void onDrawOval(const SkRect& r, const SkPaint& p) override { auto h = start(22); h.pod(r); add(h, &r, &p, true); }
  void onDrawRRect(const SkRRect& r, const SkPaint& p) override
  {
    auto h = start(23);
    rrect(h, r);
    // Its inside without the corners is a plain fill.
    float rx = 0, ry = 0;
    for (int c = 0; c < 4; ++c)
    {
      const SkVector v = r.radii(static_cast<SkRRect::Corner>(c));
      rx = std::max(rx, v.fX);
      ry = std::max(ry, v.fY);
    }
    const SkRect in = r.getBounds().makeInset(rx, ry);
    if (!in.isEmpty()) solid(&in, p);
    add(h, &r.getBounds(), &p, !corners(r, &p));
    mSolidRect.setEmpty();
  }
  void onDrawDRRect(const SkRRect& a, const SkRRect& b, const SkPaint& p) override
  {
    auto h = start(24); rrect(h, a); rrect(h, b); add(h, &a.getBounds(), &p, !(corners(a, &p) & corners(b, &p)));
  }
  void onDrawArc(const SkRect& r, SkScalar from, SkScalar sweep, bool center, const SkPaint& p) override
  {
    auto h = start(25); h.pod(r); h.pod(from); h.pod(sweep); h.word(center); add(h, &r, &p, true);
  }
  void onDrawPath(const SkPath& path, const SkPaint& p) override
  {
    auto h = start(26); hash(h, path);
    add(h, path.isInverseFillType() ? nullptr : &path.getBounds(), &p, !path.isRect(nullptr));
  }
  void onDrawRegion(const SkRegion& r, const SkPaint& p) override
  {
    auto h = start(27); region(h, r);
    const SkRect b = SkRect::Make(r.getBounds());
    add(h, &b, &p);
  }
  void onDrawPoints(PointMode mode, size_t n, const SkPoint pts[], const SkPaint& p) override
  {
    auto h = start(28); h.word(mode); h.bytes(pts, n * sizeof(SkPoint));
    SkRect b;
    b.setBounds(pts, static_cast<int>(n));
    // Points are stroked whatever the paint's style says.
    b.outset(p.getStrokeWidth() * 2, p.getStrokeWidth() * 2);
    add(h, &b, &p, true);
  }
  void onDrawTextBlob(const SkTextBlob* blob, SkScalar x, SkScalar y, const SkPaint& p) override
  {
    auto h = start(29); h.word(mObjects.of(blob)); h.pod(x); h.pod(y);
    const SkRect b = blob->bounds().makeOffset(x, y);
    add(h, &b, &p);
  }
  void onDrawImage2(const SkImage* i, SkScalar x, SkScalar y, const SkSamplingOptions& s, const SkPaint* p) override
  {
    auto h = start(30); h.word(mObjects.of(i)); h.pod(x); h.pod(y); hash(h, s);
    filtered(s);
    const SkRect b = SkRect::MakeXYWH(x, y, i->width(), i->height());
    add(h, &b, p);
  }
  void onDrawImageRect2(const SkImage* i, const SkRect& src, const SkRect& dst, const SkSamplingOptions& s,
                        const SkPaint* p, SrcRectConstraint c) override
  {
    filtered(s);
    // A wide picture, such as a canvas with a waveform, usually changes in a
    // few places: compare it column by column.
    if (getTotalMatrix().isScaleTranslate() && getTotalMatrix().getScaleX() > 0 && src.width() > 0
        && !s.useCubic && !s.isAniso() && s.mipmap == SkMipmapMode::kNone
        && (!p || p->isSrcOver()) && !(p && p->getImageFilter()))
      if (const auto& strips = mObjects.strips(i); !strips.empty())
      {
        const float scale = dst.width() / src.width();
        for (size_t k = 0; k < strips.size(); ++k)
        {
          const float x = static_cast<float>(k * object_hashes::kStrip);
          // Smoothing reads the pixels beside the strip: grow it by one.
          const float l = std::max(src.left(), x - 1), r = std::min(src.right(), x + object_hashes::kStrip + 1);
          if (r <= l) continue;
          auto h = start(33); h.word(strips[k]); h.word(k); h.pod(src); h.pod(dst); hash(h, s); h.word(c);
          const SkRect b = SkRect::MakeLTRB(dst.left() + (l - src.left()) * scale, dst.top(),
                                            dst.left() + (r - src.left()) * scale, dst.bottom());
          add(h, &b, p);
        }
        return;
      }
    auto h = start(31); h.word(mObjects.of(i)); h.pod(src); h.pod(dst); hash(h, s); h.word(c);
    add(h, &dst, p);
  }
  void onDrawPicture(const SkPicture* picture, const SkMatrix* m, const SkPaint* p) override
  {
    if (p) return unknown();
    const int n = save();
    if (m) concat(*m);
    hasher k;
    k.word(picture->uniqueID());
    k.pod(getLocalToDevice());
    k.word(mContext);
    k.word(mSlanted);
    k.pod(getDeviceClipBounds());
    auto& e = mMemo.map[k.h];
    if (e.picture.get() == picture)
    {
      const auto base = static_cast<uint32_t>(whole.size());   // its areas are kept from 0
      for (op o : e.ops)
      {
        o.wholeFrom += base;
        o.wholeTo += base;
        ops.push_back(o);
      }
      whole.insert(whole.end(), e.whole.begin(), e.whole.end());
      e.frame = mMemo.frame;
    }
    else
    {
      const size_t from = ops.size(), wholeFrom = whole.size();
      const uint64_t serial = mSerial;
      picture->playback(this);
      if (serial == mSerial)   // nothing in it that is never equal
      {
        e.picture = sk_ref_sp(picture);
        e.ops.assign(ops.begin() + static_cast<long>(from), ops.end());
        for (op& o : e.ops)
        {
          o.wholeFrom -= static_cast<uint32_t>(wholeFrom);
          o.wholeTo -= static_cast<uint32_t>(wholeFrom);
        }
        e.whole.assign(whole.begin() + static_cast<long>(wholeFrom), whole.end());
        e.frame = mMemo.frame;
      }
    }
    restoreToCount(n);
  }
  // Not used by glint's own drawing: always painted again.
  void onDrawAnnotation(const SkRect&, const char[], SkData*) override {}
  void onDrawDrawable(SkDrawable*, const SkMatrix*) override { unknown(); }
  void onDrawPatch(const SkPoint[12], const SkColor[4], const SkPoint[4], SkBlendMode, const SkPaint&) override { unknown(); }
  void onDrawImageLattice2(const SkImage*, const Lattice&, const SkRect&, SkFilterMode, const SkPaint*) override { unknown(); }
  void onDrawAtlas2(const SkImage*, const SkRSXform[], const SkRect[], const SkColor[], int, SkBlendMode,
                    const SkSamplingOptions&, const SkRect*, const SkPaint*) override { unknown(); }
  void onDrawVerticesObject(const SkVertices*, SkBlendMode, const SkPaint&) override { unknown(); }
  void onDrawMesh(const SkMesh&, sk_sp<SkBlender>, const SkPaint&) override { unknown(); }
  void onDrawShadowRec(const SkPath&, const SkDrawShadowRec&) override { unknown(); }
  void onDrawSlug(const sktext::gpu::Slug*, const SkPaint&) override { unknown(); }
  void onDrawGlyphRunList(const sktext::GlyphRunList&, const SkPaint&) override { unknown(); }
  void onDrawEdgeAAQuad(const SkRect&, const SkPoint[4], QuadAAFlags, const SkColor4f&, SkBlendMode) override { unknown(); }
  void onDrawEdgeAAImageSet2(const ImageSetEntry[], int, const SkPoint[], const SkMatrix[], const SkSamplingOptions&,
                             const SkPaint*, SrcRectConstraint) override { unknown(); }
};

// The bounds of every op that isn't in both lists in the same order. Any
// common subsequence is correct; a longer one damages less.
void diff(const std::vector<op>& was, const std::vector<op>& now, SkRegion& damage)
{
  auto same = [](const op& a, const op& b) { return a.hash == b.hash && a.bounds == b.bounds; };
  std::vector<SkIRect> rects;
  size_t a = 0, b = 0, aEnd = was.size(), bEnd = now.size();
  while (a < aEnd && b < bEnd && same(was[a], now[b])) ++a, ++b;
  while (aEnd > a && bEnd > b && same(was[aEnd - 1], now[bEnd - 1])) --aEnd, --bEnd;

  std::unordered_map<uint64_t, std::vector<size_t>> later;   // hash -> places in was, last first
  for (size_t i = aEnd; i-- > a;) later[was[i].hash].push_back(i);
  for (; b < bEnd; ++b)
  {
    bool found = false;
    if (auto it = later.find(now[b].hash); it != later.end())
    {
      auto& places = it->second;
      while (!places.empty() && places.back() < a) places.pop_back();
      if (!places.empty() && same(was[places.back()], now[b]))
      {
        for (; a < places.back(); ++a) rects.push_back(was[a].bounds);
        ++a;
        found = true;
      }
    }
    if (!found) rects.push_back(now[b].bounds);
  }
  for (; a < aEnd; ++a) rects.push_back(was[a].bounds);
  if (!rects.empty()) damage.setRects(rects.data(), static_cast<int>(rects.size()));
}

double region_area(const SkRegion& r)
{
  double a = 0;
  for (SkRegion::Iterator i(r); !i.done(); i.next()) a += double(i.rect().width()) * i.rect().height();
  return a;
}

// The most common whole-pixel move of ops that look the same but moved: a
// scroll.
bool find_move(const std::vector<op>& was, const std::vector<op>& now, SkIPoint& d)
{
  std::unordered_map<uint64_t, size_t> first;   // moved hash -> an op in was
  for (size_t i = 0; i < was.size(); ++i)
    if (was[i].moved) first.emplace(was[i].moved, i);
  std::unordered_map<uint64_t, int> votes;
  int best = 0;
  for (const op& o : now)
  {
    if (!o.moved) continue;
    auto it = first.find(o.moved);
    if (it == first.end()) continue;
    if (o.layer) continue;
    const SkIRect& w = was[it->second].full;
    if (w.width() != o.full.width() || w.height() != o.full.height()) continue;
    const int dx = o.full.left() - w.left(), dy = o.full.top() - w.top();
    if (dx == 0 && dy == 0) continue;
    const uint64_t key = static_cast<uint64_t>(static_cast<uint32_t>(dx)) << 32 | static_cast<uint32_t>(dy);
    if (const int n = ++votes[key]; n > best) { best = n; d = { dx, dy }; }
  }
  return best > 0;   // a wrong guess costs only time: it is used if it paints less
}

// The damage if the pixels of `area` move by d first (paint() does that), and
// that area. Ops that moved by d, inside it, need nothing; ops that stayed need
// painting where they are and where their pixels moved to, but for a plain
// fill's inside; all else as in diff().
bool diff_moved(const std::vector<op>& was, const std::vector<SkIRect>& wasWhole, const std::vector<op>& now,
                const std::vector<SkIRect>& nowWhole, SkIPoint d, const SkIRect& size, SkRegion& damage, SkIRect& area)
{
  std::unordered_map<uint64_t, std::vector<size_t>> byMoved, byHash;   // places in was, last first
  for (size_t i = was.size(); i-- > 0;)
  {
    if (was[i].moved) byMoved[was[i].moved].push_back(i);
    byHash[was[i].hash].push_back(i);
  }
  // The area: where ops that moved by d were and are.
  SkIRect a = SkIRect::MakeEmpty();
  for (const op& o : now)
    if (o.moved && !o.layer)
      if (auto it = byMoved.find(o.moved); it != byMoved.end())
        for (size_t i : it->second)
          if (was[i].full.makeOffset(d.fX, d.fY) == o.full) { a.join(o.bounds); a.join(was[i].bounds); break; }
  if (!a.intersect(size)) return false;
  area = a;
  SkIRect core = a;
  if (!core.intersect(a.makeOffset(d.fX, d.fY))) core.setEmpty();
  const auto moved = [&](const op& w, const op& n) {
    if (!n.moved || w.moved != n.moved) return false;
    if (n.layer || w.layer) return n.layer && w.layer;
    if (n.dither && (d.fX % 8 || d.fY % 8)) return false;
    return w.full.makeOffset(d.fX, d.fY) == n.full;
  };
  const auto stayed = [](const op& w, const op& n) { return w.hash == n.hash && w.bounds == n.bounds; };
  SkRegion out;
  const auto add = [&](const SkIRect& r) { if (!r.isEmpty()) out.op(r, SkRegion::kUnion_Op); };
  const auto addIn = [&](SkIRect r) { if (r.intersect(a)) add(r); };
  const auto keep = [&](const op& o) {   // an op that stayed
    const SkIRect b = o.bounds, bd = b.makeOffset(d.fX, d.fY);
    if (!SkIRect::Intersects(b, a) && !SkIRect::Intersects(bd, a)) return;
    SkRegion r(b);
    r.op(bd, SkRegion::kUnion_Op);
    SkIRect in = o.solid;
    if (!in.isEmpty() && in.intersect(o.solid.makeOffset(d.fX, d.fY))) r.op(in, SkRegion::kDifference_Op);
    r.op(a, SkRegion::kIntersect_Op);
    out.op(r, SkRegion::kUnion_Op);
  };
  const auto lost = [&](const op& o) { add(o.bounds); addIn(o.bounds.makeOffset(d.fX, d.fY)); };
  size_t i = 0;
  for (const op& n : now)
  {
    // The first op of was at or after i that this one matches, moved or not.
    size_t at = SIZE_MAX;
    bool wasMoved = false;
    for (auto* m : { &byMoved, &byHash })
    {
      const uint64_t key = m == &byMoved ? n.moved : n.hash;
      if (m == &byMoved && !key) continue;
      auto it = m->find(key);
      if (it == m->end()) continue;
      auto& places = it->second;
      while (!places.empty() && places.back() < i) places.pop_back();
      for (auto p = places.rbegin(); p != places.rend() && *p < at; ++p)
        if (m == &byMoved ? moved(was[*p], n) : stayed(was[*p], n)) { at = *p; wasMoved = m == &byMoved; break; }
    }
    if (at == SIZE_MAX) { add(n.bounds); continue; }
    for (; i < at; ++i) lost(was[i]);
    const op& w = was[i];
    ++i;
    if (!wasMoved) { keep(n); continue; }
    if (n.layer) continue;
    // Where the pixels that moved don't cover it, or clips cut it differently.
    const SkIRect wd = w.bounds.makeOffset(d.fX, d.fY);
    if ((n.cut || w.cut) && wd != n.bounds)
    {
      // A cut blur or curve: its curved parts, or all of it if it has none.
      if (n.wholeFrom == n.wholeTo || w.wholeFrom == w.wholeTo) { add(n.bounds); addIn(wd); add(w.bounds); continue; }
      for (uint32_t k = n.wholeFrom; k < n.wholeTo; ++k) add(nowWhole[k]);
      for (uint32_t k = w.wholeFrom; k < w.wholeTo; ++k) { add(wasWhole[k]); addIn(wasWhole[k].makeOffset(d.fX, d.fY)); }
    }
    if (wd == n.bounds && core.contains(n.bounds) && a.contains(w.bounds)) continue;
    SkRegion r(n.bounds);
    r.op(wd, SkRegion::kUnion_Op);
    SkIRect good = n.bounds;
    if (good.intersect(wd) && good.intersect(core)) r.op(good, SkRegion::kDifference_Op);
    SkRegion left(w.bounds);
    left.op(a, SkRegion::kDifference_Op);
    r.op(left, SkRegion::kUnion_Op);
    out.op(r, SkRegion::kUnion_Op);
  }
  for (; i < was.size(); ++i) lost(was[i]);
  // What moved in from outside the area.
  SkRegion strip(a);
  strip.op(a.makeOffset(d.fX, d.fY), SkRegion::kDifference_Op);
  out.op(strip, SkRegion::kUnion_Op);
  damage = out;
  return true;
}

// The region in parts whose bounds don't meet, at most 8.
std::vector<SkRegion> separate(const SkRegion& region)
{
  std::vector<SkRegion> parts;
  for (SkRegion::Iterator i(region); !i.done(); i.next()) parts.emplace_back(i.rect());
  const auto meet = [](const SkRegion& a, const SkRegion& b) { return SkIRect::Intersects(a.getBounds().makeOutset(1, 1), b.getBounds()); };
  if (parts.size() > 256) return { region };
  for (size_t a = 0; a < parts.size();)
  {
    bool grew = false;
    for (size_t b = parts.size(); b-- > a + 1;)
      if (meet(parts[a], parts[b]))
      {
        parts[a].op(parts[b], SkRegion::kUnion_Op);
        parts.erase(parts.begin() + static_cast<long>(b));
        grew = true;
      }
    if (grew) a = 0; else ++a;   // a larger part may meet an earlier one
  }
  if (parts.size() > 8) return { region };
  return parts;
}

}  // namespace

struct glint_partial_painter::impl
{
  object_hashes objects;
  uint64_t serial = 0;
  std::vector<op> last;
  std::vector<SkIRect> lastWhole;
  picture_memo pictures;
};

glint_partial_painter::glint_partial_painter() : mImpl(std::make_unique<impl>()) {}
glint_partial_painter::~glint_partial_painter() = default;

void glint_partial_painter::invalidate(int i)
{
  mStale[i].setRect(mSize);
  mMoves[i].clear();
}

bool glint_partial_painter::record(int width, int height, float scale, SkColor clear,
                                   const std::function<void(SkCanvas&)>& draw)
{
  SkRTreeFactory tree;   // lets playback skip what is outside the damage
  SkPictureRecorder recorder;
  SkCanvas* canvas = recorder.beginRecording(SkRect::MakeIWH(width, height), &tree);
  canvas->clear(clear);
  canvas->scale(scale, scale);
  draw(*canvas);
  mPicture = recorder.finishRecordingAsPicture();

  op_lister now(width, height, mImpl->objects, mImpl->serial, mImpl->pictures);
  mPicture->playback(&now);

  const SkIRect size = SkIRect::MakeWH(width, height);
  mDamage.setEmpty();
  if (size != mSize)
  {
    mSize = size;
    for (auto& s : mStale) s.setRect(size);
    for (auto& m : mMoves) m.clear();
    mDamage.setRect(size);
  }
  else
  {
    diff(mImpl->last, now.ops, mDamage);
    // A scroll: move the pixels, paint what that leaves.
    SkIPoint d;
    SkRegion movedDamage;
    SkIRect where;
    if (region_area(mDamage) > 0.05 * width * height && find_move(mImpl->last, now.ops, d)
        && diff_moved(mImpl->last, mImpl->lastWhole, now.ops, now.whole, d, size, movedDamage, where) && region_area(movedDamage) < 0.7 * region_area(mDamage))
    {
      mDamage = movedDamage;
      SkIRect core = where;
      if (!core.intersect(where.makeOffset(d.fX, d.fY))) core.setEmpty();
      for (int i = 0; i < kBuffers; ++i)
      {
        // What was stale moves with the pixels.
        SkRegion inside(mStale[i]), moved;
        inside.op(where, SkRegion::kIntersect_Op);
        inside.translate(d.fX, d.fY, &moved);
        moved.op(core, SkRegion::kIntersect_Op);
        mStale[i].op(where, SkRegion::kDifference_Op);
        mStale[i].op(moved, SkRegion::kUnion_Op);
        mMoves[i].push_back({ where, d });
      }
    }
    // Areas that can't be painted in part, such as a filter's.
    for (bool grew = true; grew;)
    {
      grew = false;
      for (const auto& f : now.whole)
        if (mDamage.intersects(f) && !mDamage.contains(f)) grew = mDamage.op(f, SkRegion::kUnion_Op);
    }
    for (auto& s : mStale) s.op(mDamage, SkRegion::kUnion_Op);
  }
  mImpl->last = std::move(now.ops);
  mImpl->lastWhole = std::move(now.whole);
  mImpl->objects.sweep();
  mImpl->pictures.sweep();
  if (!mDamage.isEmpty()) mShown = false;
  return !mShown;
}

void glint_partial_painter::paint(int i, SkCanvas& canvas)
{
  if (!mPicture) return;
  if (!mMoves[i].empty())
  {
    SkPixmap px;
    if (!canvas.peekPixels(&px) || px.info().bytesPerPixel() != 4) mStale[i].setRect(mSize);
    else
      for (const auto& m : mMoves[i])
      {
        SkIRect to = m.area;
        if (!to.intersect(m.area.makeOffset(m.by.fX, m.by.fY)) || !to.intersect(SkIRect::MakeWH(px.width(), px.height()))) continue;
        const size_t bytes = static_cast<size_t>(to.width()) * 4;
        for (int k = 0; k < to.height(); ++k)
        {
          const int y = m.by.fY > 0 ? to.bottom() - 1 - k : to.top() + k;
          std::memmove(px.writable_addr(to.left(), y), px.addr(to.left() - m.by.fX, y - m.by.fY), bytes);
        }
      }
    mMoves[i].clear();
  }
  if (!mStale[i].isEmpty())
  {
    // Playback runs every op that touches the bounds of the clip, blurs
    // included, so areas that lie apart are painted one by one.
    for (const auto& part : separate(mStale[i]))
    {
      canvas.save();
      canvas.clipRegion(part);
      mPicture->playback(&canvas);
      canvas.restore();
    }
    mStale[i].setEmpty();
  }
  mShown = true;
}

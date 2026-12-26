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
  SkIRect bounds;   // pixels it may touch
};

// Lists the draw calls played into it, each hashed with the matrix, clip and
// layers it is drawn under.
class op_lister final : public SkNoDrawCanvas
{
public:
  op_lister(int w, int h, object_hashes& objects, uint64_t& serial)
    : SkNoDrawCanvas(w, h), mObjects(objects), mSerial(serial) {}

  std::vector<op> ops;
  std::vector<SkIRect> whole;   // areas to paint whole or not at all

private:
  object_hashes& mObjects;
  uint64_t& mSerial;               // for what can't be compared: never equal
  uint64_t mContext = 0;           // clips and layers in force
  bool mSlanted = false;           // clipped by an edge that isn't upright
  struct saved { uint64_t context; bool slanted; };
  std::vector<saved> mSaved;

  void enter(hasher& h)
  {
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
    if (local)
    {
      const SkIRect b = getTotalMatrix().mapRect(*local).makeOutset(2, 2).roundOut();
      if (!clip.intersect(b)) return;
    }
    h.pod(getLocalToDevice());
    h.word(mContext);
    // Skia smooths slanted and curved edges a little differently when a clip
    // cuts through them, which would show as a seam: paint these whole.
    if (smooth || !getTotalMatrix().rectStaysRect() || mSlanted) whole.push_back(clip);
    ops.push_back({ h.h, clip });
  }
  void unknown()
  {
    hasher h;
    h.word(++mSerial);
    add(h, nullptr, nullptr);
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
  static hasher start(uint64_t kind) { hasher h; h.word(kind); return h; }

  // ── State ──
  void willSave() override { mSaved.push_back({ mContext, mSlanted }); }
  SaveLayerStrategy getSaveLayerStrategy(const SaveLayerRec& rec) override
  {
    mSaved.push_back({ mContext, mSlanted });
    auto h = start(1);
    if (rec.fBounds) h.pod(*rec.fBounds);
    h.word(rec.fSaveLayerFlags);
    if (rec.fPaint) hash(h, *rec.fPaint);
    h.word(mObjects.of(rec.fBackdrop));
    const SkIRect clip = getDeviceClipBounds();
    if (!clip.isEmpty())
    {
      ops.push_back({ h.h ^ mContext, clip });
      if (rec.fBackdrop || (rec.fPaint && rec.fPaint->getImageFilter())) whole.push_back(clip);
    }
    enter(h);
    return kNoLayer_SaveLayerStrategy;
  }
  bool onDoSaveBehind(const SkRect*) override { mSaved.push_back({ mContext, mSlanted }); unknown(); return false; }
  void willRestore() override
  {
    if (mSaved.empty()) return;
    mContext = mSaved.back().context;
    mSlanted = mSaved.back().slanted;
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
      if (d.intersect(clip)) whole.push_back(d);
    }
    return true;
  }
  void onClipRect(const SkRect& r, SkClipOp o, ClipEdgeStyle e) override
  {
    if (!getTotalMatrix().rectStaysRect()) mSlanted = true;
    auto h = start(2); h.pod(r); h.word(static_cast<int>(o) << 1 | e); enter(h);
    SkNoDrawCanvas::onClipRect(r, o, e);
  }
  void onClipRRect(const SkRRect& r, SkClipOp o, ClipEdgeStyle e) override
  {
    auto h = start(3); rrect(h, r); h.word(static_cast<int>(o) << 1 | e); enter(h);
    if (!corners(r, nullptr)) mSlanted = true;
    SkNoDrawCanvas::onClipRRect(r, o, e);
  }
  void onClipPath(const SkPath& p, SkClipOp o, ClipEdgeStyle e) override
  {
    auto h = start(4); hash(h, p); h.word(static_cast<int>(o) << 1 | e); enter(h);
    SkRRect round;
    if (!(getTotalMatrix().rectStaysRect() && path_is_rect(p)) && !(p.isRRect(&round) && corners(round, nullptr))) mSlanted = true;
    SkNoDrawCanvas::onClipPath(p, o, e);
  }
  void onClipShader(sk_sp<SkShader> s, SkClipOp o) override
  {
    auto h = start(5); h.word(mObjects.of(s.get())); h.word(static_cast<int>(o)); enter(h);
    mSlanted = true;
    SkNoDrawCanvas::onClipShader(std::move(s), o);
  }
  void onClipRegion(const SkRegion& r, SkClipOp o) override
  {
    auto h = start(6); region(h, r); h.word(static_cast<int>(o)); enter(h);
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
  void onDrawPaint(const SkPaint& p) override { auto h = start(20); add(h, nullptr, &p); }
  void onDrawBehind(const SkPaint&) override { unknown(); }
  void onDrawRect(const SkRect& r, const SkPaint& p) override { auto h = start(21); h.pod(r); add(h, &r, &p); }
  void onDrawOval(const SkRect& r, const SkPaint& p) override { auto h = start(22); h.pod(r); add(h, &r, &p, true); }
  void onDrawRRect(const SkRRect& r, const SkPaint& p) override { auto h = start(23); rrect(h, r); add(h, &r.getBounds(), &p, !corners(r, &p)); }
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
    const SkRect b = SkRect::MakeXYWH(x, y, i->width(), i->height());
    add(h, &b, p);
  }
  void onDrawImageRect2(const SkImage* i, const SkRect& src, const SkRect& dst, const SkSamplingOptions& s,
                        const SkPaint* p, SrcRectConstraint c) override
  {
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
    picture->playback(this);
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
};

glint_partial_painter::glint_partial_painter() : mImpl(std::make_unique<impl>()) {}
glint_partial_painter::~glint_partial_painter() = default;

void glint_partial_painter::invalidate(int i) { mStale[i].setRect(mSize); }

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

  op_lister now(width, height, mImpl->objects, mImpl->serial);
  mPicture->playback(&now);

  const SkIRect size = SkIRect::MakeWH(width, height);
  mDamage.setEmpty();
  if (size != mSize)
  {
    mSize = size;
    for (auto& s : mStale) s.setRect(size);
    mDamage.setRect(size);
  }
  else
  {
    diff(mImpl->last, now.ops, mDamage);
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
  mImpl->objects.sweep();
  if (!mDamage.isEmpty()) mShown = false;
  return !mShown;
}

void glint_partial_painter::paint(int i, SkCanvas& canvas)
{
  if (!mPicture) return;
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

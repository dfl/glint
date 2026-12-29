#pragma once
// Blurred boxes for box-shadow on the CPU. Skia blurs a box again for every
// draw unless it is large next to its blur; buttons rarely are. Keep the
// blurred masks and draw them in the shadow's color.

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkImage.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkPaint.h"
#include "include/core/SkRRect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>

struct glint_shadow_cache
{
  static inline bool enabled = true;   // for tests
  static constexpr int    kMaxSide  = 1024;             // pixels
  static constexpr size_t kMaxBytes = 4 * 1024 * 1024;
  static constexpr int    kStretch  = 256;              // larger boxes keep nine slices

  /** Draw `box`, blurred by sigma, in the paint's color. */
  static void draw(SkCanvas* canvas, const SkRRect& box, SkPaint paint, float sigma)
  {
    if (sigma > 0.f && enabled && !canvas->recordingContext() && drawCached(canvas, box, paint, sigma)) return;
    if (sigma > 0.f) paint.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, sigma));
    canvas->drawRRect(box, paint);
  }

private:
  using key = std::array<float, 13>;
  struct entry { sk_sp<SkImage> image; uint64_t used; };
  struct store
  {
    std::map<key, entry> map;
    size_t bytes = 0;
    uint64_t clock = 0;
  };

  static bool drawCached(SkCanvas* canvas, const SkRRect& box, const SkPaint& paint, float sigma)
  {
    const SkMatrix m = canvas->getTotalMatrix();
    if (!m.isScaleTranslate() || m.getScaleX() <= 0.f || m.getScaleX() != m.getScaleY()) return false;
    SkRRect px;
    if (!box.transform(m, &px)) return false;
    const float scale = m.getScaleX(), blur = sigma * scale;
    const SkIRect area = px.getBounds().makeOutset(blur * 3 + 1, blur * 3 + 1).roundOut();
    if (area.isEmpty()) return false;
    px.offset(static_cast<float>(-area.x()), static_cast<float>(-area.y()));
    // A large box: away from its corners, each row (column) of the blur is the
    // same, so keep a narrower one and stretch its middle (nine slices).
    float rx = 0, ry = 0;
    for (int c = 0; c < 4; ++c)
    {
      rx = std::max(rx, px.radii(static_cast<SkRRect::Corner>(c)).fX);
      ry = std::max(ry, px.radii(static_cast<SkRRect::Corner>(c)).fY);
    }
    const auto narrower = [&](int size, float r) {
      const int keep = static_cast<int>(std::ceil(2 * (r + 6 * blur) + 16));
      return size > kStretch && size > keep + 16 ? size - keep : 0;
    };
    const int cutX = narrower(area.width(), rx), cutY = narrower(area.height(), ry);
    const int w = area.width() - cutX, h = area.height() - cutY;
    if (w > kMaxSide || h > kMaxSide) return false;
    if (cutX || cutY)
    {
      SkVector radii[4];
      for (int c = 0; c < 4; ++c) radii[c] = px.radii(static_cast<SkRRect::Corner>(c));
      const SkRect& r = px.getBounds();
      px.setRectRadii(SkRect::MakeLTRB(r.fLeft, r.fTop, r.fRight - cutX, r.fBottom - cutY), radii);
    }

    const SkRect& b = px.getBounds();
    key k{ b.fLeft, b.fTop, b.fRight, b.fBottom, blur };
    for (int c = 0; c < 4; ++c)
    {
      const SkVector r = px.radii(static_cast<SkRRect::Corner>(c));
      k[5 + c * 2] = r.fX;
      k[6 + c * 2] = r.fY;
    }

    static thread_local store s;
    auto it = s.map.find(k);
    if (it == s.map.end())
    {
      SkBitmap bits;
      if (!bits.tryAllocPixels(SkImageInfo::MakeA8(w, h))) return false;
      bits.eraseColor(SK_ColorTRANSPARENT);
      SkCanvas into(bits);
      SkPaint p;
      p.setAntiAlias(true);
      p.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, blur));
      into.drawRRect(px, p);
      bits.setImmutable();
      s.bytes += bits.computeByteSize();
      it = s.map.emplace(k, entry{ bits.asImage(), 0 }).first;
      it->second.used = ++s.clock;
      while (s.bytes > kMaxBytes && s.map.size() > 1)
      {
        auto oldest = s.map.begin();
        for (auto j = s.map.begin(); j != s.map.end(); ++j)
          if (j->second.used < oldest->second.used) oldest = j;
        s.bytes -= oldest->second.image->imageInfo().computeMinByteSize();
        s.map.erase(oldest);
      }
    }
    it->second.used = ++s.clock;

    SkMatrix back;
    if (!m.invert(&back)) return false;
    SkPaint flat = paint;
    flat.setAntiAlias(false);   // the image lies on whole pixels
    const auto& image = it->second.image;
    if (!cutX && !cutY)
    {
      canvas->drawImageRect(image, back.mapRect(SkRect::Make(area)), SkSamplingOptions(SkFilterMode::kNearest), &flat);
      return true;
    }
    // Slices: before the middle, the middle row / column stretched, after it.
    const int mx = w / 2, my = h / 2;
    const int srcX[4] = { 0, mx, mx + 1, w }, dstX[4] = { 0, mx, mx + 1 + cutX, w + cutX };
    const int srcY[4] = { 0, my, my + 1, h }, dstY[4] = { 0, my, my + 1 + cutY, h + cutY };
    for (int j = 0; j < 3; ++j)
      for (int i = 0; i < 3; ++i)
      {
        const SkRect src = SkRect::MakeLTRB(srcX[i], srcY[j], srcX[i + 1], srcY[j + 1]);
        if (src.isEmpty()) continue;
        const SkIRect dst = SkIRect::MakeLTRB(dstX[i], dstY[j], dstX[i + 1], dstY[j + 1]).makeOffset(area.x(), area.y());
        canvas->drawImageRect(image, src, back.mapRect(SkRect::Make(dst)), SkSamplingOptions(SkFilterMode::kNearest), &flat,
                              SkCanvas::kStrict_SrcRectConstraint);
      }
    return true;
  }
};

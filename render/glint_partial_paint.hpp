#pragma once
// Repaints only what changed, for views drawn on the CPU.
//
// Each frame is recorded, then compared with the previous one draw call by
// draw call: what differs, wherever the change came from, is the damage. Only
// that part of a buffer is drawn again. No help from setDirty() is needed.
// When most of what changed only moved by whole pixels (a scroll), the pixels
// are moved in the buffer and only what that leaves is drawn.

#include "include/core/SkCanvas.h"
#include "include/core/SkColor.h"
#include "include/core/SkPicture.h"
#include "include/core/SkRegion.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

class glint_partial_painter
{
public:
  static constexpr int kBuffers = 3;

  glint_partial_painter();
  ~glint_partial_painter();

  /** Record a frame of width x height pixels; draw() paints it.
   *  Returns true if a buffer has to be painted to show it. */
  bool record(int width, int height, float scale, SkColor clear, const std::function<void(SkCanvas&)>& draw);

  /** Bring buffer i, which holds what paint() last left there, up to date. */
  void paint(int i, SkCanvas& canvas);

  /** Buffer i is new: its next paint() draws everything. */
  void invalidate(int i);

  /** What the last record() changed, in pixels. */
  const SkRegion& damage() const { return mDamage; }

private:
  struct impl;
  std::unique_ptr<impl> mImpl;
  sk_sp<SkPicture> mPicture;
  SkRegion mDamage;
  std::array<SkRegion, kBuffers> mStale;   // per buffer: not painted since
  struct move { SkIRect area; SkIPoint by; };
  std::array<std::vector<move>, kBuffers> mMoves;   // per buffer: pixels to move first (scrolls)
  SkIRect mSize = SkIRect::MakeEmpty();
  bool mShown = true;                      // the last frame has been painted
};

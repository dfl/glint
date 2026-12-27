#pragma once
// <canvas> with a 2D context for glint::js, drawn by Skia into a bitmap.
// Not covered: composite operations, shadows, patterns, filters.

#include "glint/glint_standalone.hpp"

#include "include/core/SkFont.h"
#include "include/core/SkPath.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

/** The bitmap and drawing state of one canvas. */
class glint_canvas2d
{
public:
  struct gradient
  {
    bool radial = false;
    SkPoint from{}, to{};
    float r0 = 0, r1 = 0;
    std::vector<SkColor4f> colors;
    std::vector<float> stops;
    void* object = nullptr;   // its JS object, while there is one
    sk_sp<SkShader> shader() const;
  };
  struct ink   // fillStyle or strokeStyle
  {
    std::string text = "#000000";
    SkColor color = SK_ColorBLACK;
    std::shared_ptr<gradient> grad;
  };
  struct state
  {
    ink fill, stroke;
    float alpha = 1, lineWidth = 1, miterLimit = 10, dashOffset = 0;
    std::string cap = "butt", join = "miter", align = "start", baseline = "alphabetic", font = "10px sans-serif";
    std::vector<float> dash;
    bool smooth = true;
  };

  state now;
  SkPath path;                         // in pixels: points are transformed as they are added
  std::function<void()> onChange;      // the first drawing call since image()

  int width() const { return mW; }
  int height() const { return mH; }
  void resize(int w, int h);           // clears it and resets the state, as setting canvas.width does
  sk_sp<SkImage> image();

  SkCanvas* canvas();                  // for changes to the matrix or clip
  void save();
  void restore();
  void clear(const SkRect& r);
  void rect(const SkRect& r, bool stroke);
  void draw(const SkPath* user, bool stroke, bool evenOdd);   // null: the current path
  void clip(const SkPath* user, bool evenOdd);
  void text(const std::string& s, float x, float y, bool stroke);
  float textWidth(const std::string& s) const;
  void drawImage(const sk_sp<SkImage>& img, const SkRect& src, const SkRect& dst);
  void putPixels(const void* rgba, int w, int h, int x, int y);
  void getPixels(void* rgba, int w, int h, int x, int y);

private:
  SkCanvas* drawing();                 // the same, and marks the bitmap changed
  SkPaint paint(bool stroke) const;
  SkFont font() const;

  int mW = 300, mH = 150;
  sk_sp<SkSurface> mSurface;
  std::vector<state> mSaved;
  bool mChanged = false;
};

/** The element. Its natural size is the bitmap's. */
class glint_canvas_element : public glint_element
{
public:
  std::shared_ptr<glint_canvas2d> bitmap = std::make_shared<glint_canvas2d>();

  glint_canvas_element();
  ~glint_canvas_element() override;
  const char* typeName() const override { return "canvas"; }
  const char* tagName() const override { return "canvas"; }
  float preferredW() const override { return static_cast<float>(bitmap->width()); }
  /** With a CSS width (availW is then its content width), the bitmap's aspect ratio gives the height. */
  float preferredH(float availW = 0.f) const override
  {
    const auto& w = computedStyle.width.raw;
    if (availW > 0.f && bitmap->width() > 0 && !w.empty() && w != "auto" && w != "fit-content")
      return availW * static_cast<float>(bitmap->height()) / static_cast<float>(bitmap->width());
    return static_cast<float>(bitmap->height());
  }

protected:
  void DrawContentToCanvas(SkCanvas* canvas) override;
};

struct JSContext;
/** Defines Path2D and the context class; adds the natives the DOM script uses to `natives`. */
void glint_js_add_canvas(JSContext* ctx, void* natives, glint_element* (*find)(JSContext*, int handle));

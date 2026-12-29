#pragma once
// Render methods for glint_element (drawContent, DrawBackground, Skia path).
// Included inside the class body of glint_element.hpp -- do not compile directly.

  /**
   * Override drawContent to paint on top of the panel background.
  * Delegates to _renderText() (Skia path) so the graphics and standalone-canvas
   * renderers produce identical output. Subclasses that override this without
   * calling the base suppress text rendering.
   */
  virtual void drawContent(glint_canvas& g)
  {
    if (auto* canvas = static_cast<SkCanvas*>(g.GetDrawContext()))
      _renderText(canvas);
  }

  /**
   * Draws the panel background using the given style.
   * Exposed as protected so subclasses with multi-state styles can call it
   * directly with a different glint_style (e.g. hover / pressed states).
   */
  void DrawBackground(glint_canvas& g, const glint_style& s) const
  {
    const float rW = mRect.W(), rH = mRect.H();
    const float gr = s.borderRadius.resolve(std::min(rW, rH));

    {
      SkCanvas* canvas = static_cast<SkCanvas*>(g.GetDrawContext());
      if (canvas)
      {
        _drawShadowSkia(canvas, s, mRect);
        _drawBackgroundSkia(canvas, s, mRect);
        _drawShadowSkia(canvas, s, mRect, true);
        return;
      }
    }

    if (s.shadowEnabled)
    {
      glint_rect sr(
        mRect.L + s.shadowOffsetX,
        mRect.T + s.shadowOffsetY,
        mRect.R + s.shadowOffsetX,
        mRect.B + s.shadowOffsetY
      );
      if (gr > 0.f)
        g.FillRoundRect(s.shadowColor, sr, gr);
      else
        g.FillRect(s.shadowColor, sr);
    }

    const glint_color bg     = ApplyOpacity(s.backgroundColor, s.opacity);
    const glint_color border = ApplyOpacity(s.borderColor,     s.opacity);

    if (gr > 0.f)
    {
      g.FillRoundRect(bg, mRect, gr);
      if (s.borderWidth > 0.f && s.borderStyle != "none")
      {
        if (s.borderStyle == "dashed" || s.borderStyle == "dotted")
          g.DrawDottedRect(border, mRect, nullptr, s.borderWidth, s.borderWidth * 3.f);
        else
          g.DrawRoundRect(border, mRect, gr, nullptr, s.borderWidth);
      }
    }
    else
    {
      g.FillRect(bg, mRect);
      if (s.borderWidth > 0.f && s.borderStyle != "none")
      {
        if (s.borderStyle == "dashed" || s.borderStyle == "dotted")
          g.DrawDottedRect(border, mRect, nullptr, s.borderWidth, s.borderWidth * 3.f);
        else
          g.DrawRect(border, mRect, nullptr, s.borderWidth);
      }
    }
  }

  // ── Helpers ─────────────────────────────────────────────────────────────────

  /** Multiplies the alpha channel of a colour by [0,1] opacity. */
  static glint_color ApplyOpacity(const glint_color& c, float opacity)
  {
    const float o = std::max(0.f, std::min(1.f, opacity));
    return glint_color(static_cast<int>(c.A * o), c.R, c.G, c.B);
  }

  static float _shadowSigma(float blur)
  {
    return blur > 0.f ? std::max(0.001f, blur * 0.5f) : 0.f;
  }

  /** The shadows after the first, which the style's own fields hold. */
  static const std::vector<glint_style>& _moreShadows(const glint_style& s)
  {
    static const std::vector<glint_style> none;
    if (!s.boxShadow.isSet) return none;
    thread_local std::unordered_map<std::string, std::vector<glint_style>> made;
    const std::string css = s.boxShadow.toString();
    if (css.find(',') == std::string::npos) return none;
    const auto it = made.find(css);
    if (it != made.end()) return it->second;
    if (made.size() >= 256) made.clear();
    std::vector<glint_style> out;
    const auto parts = glint_gradient::split(css, true);
    for (size_t i = 1; i < parts.size(); ++i) { out.emplace_back(); out.back().boxShadow = parts[i]; }
    return made.emplace(css, std::move(out)).first->second;
  }

  /** Outer shadows go under the background, inset ones on top of it. */
  void _drawShadowSkia(SkCanvas* canvas, const glint_style& s, const glint_rect& rect, bool inset = false) const
  {
    if (!canvas) return;
    const auto& more = _moreShadows(s);
    bool any = s.shadowEnabled && s.shadowInset == inset;
    for (const auto& m : more) any = any || (m.shadowEnabled && m.shadowInset == inset);
    if (!any) return;
    // Not visible through a translucent box.
    const bool cut = !inset && s.backgroundColor.value.A < 255;
    if (cut) { canvas->save(); canvas->clipRRect(_makeSkRRect(rect, s), SkClipOp::kDifference, true); }
    for (auto m = more.rbegin(); m != more.rend(); ++m)
      if (m->shadowEnabled && m->shadowInset == inset) _drawOneShadow(canvas, s, *m, rect);
    if (s.shadowEnabled && s.shadowInset == inset) _drawOneShadow(canvas, s, s, rect);
    if (cut) canvas->restore();
  }

  void _drawOneShadow(SkCanvas* canvas, const glint_style& box, const glint_style& s, const glint_rect& rect) const
  {
    if (s.shadowInset)
    {
      _drawInsetShadowSkia(canvas, box, s, rect);
      return;
    }

    const glint_rect shadowRect(rect.L + s.shadowOffsetX - s.shadowSpread,
                           rect.T + s.shadowOffsetY - s.shadowSpread,
                           rect.R + s.shadowOffsetX + s.shadowSpread,
                           rect.B + s.shadowOffsetY + s.shadowSpread);

    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(skColor(ApplyOpacity(s.shadowColor, box.opacity)));
    glint_shadow_cache::draw(canvas, _shadowShape(rect, box, shadowRect, s.shadowSpread), paint, _shadowSigma(s.shadowBlur));
  }

  /** The box grown by the spread (or shrunk), its rounded corners too. */
  SkRRect _shadowShape(const glint_rect& rect, const glint_style& box, const glint_rect& to, float grow) const
  {
    const auto radii = box.resolveCornerRadii(rect.W(), rect.H());
    SkVector c[4];
    for (int i = 0; i < 4; ++i) { const float r = radii[i] > 0.f ? std::max(0.f, radii[i] + grow) : 0.f; c[i] = { r, r }; }
    SkRRect rr;
    rr.setRectRadii(SkRect::MakeLTRB(to.L, to.T, to.R, to.B), c);
    return rr;
  }

  void _drawInsetShadowSkia(SkCanvas* canvas, const glint_style& box, const glint_style& s, const glint_rect& border) const
  {
    const float bT = box.resolvedBorderWidth(0), bR = box.resolvedBorderWidth(1);
    const float bB = box.resolvedBorderWidth(2), bL = box.resolvedBorderWidth(3);
    const glint_rect rect(border.L + bL, border.T + bT, border.R - bR, border.B - bB);
    const float in = s.shadowSpread, thin = -std::max(std::max(bT, bB), std::max(bL, bR));
    const glint_rect holeRect(rect.L + in + s.shadowOffsetX, rect.T + in + s.shadowOffsetY,
                              rect.R - in + s.shadowOffsetX, rect.B - in + s.shadowOffsetY);
    const SkRRect inner = _shadowShape(border, box, rect, thin);
    const bool open = holeRect.W() > 0.f && holeRect.H() > 0.f;
    const float reach = std::abs(s.shadowOffsetX) + std::abs(s.shadowOffsetY) + 3.f * s.shadowBlur + 1.f;

    SkPath shadowRing;
    shadowRing.setFillType(SkPathFillType::kEvenOdd);
    shadowRing.addRect(SkRect::MakeLTRB(rect.L - reach, rect.T - reach, rect.R + reach, rect.B + reach));
    if (open) shadowRing.addRRect(_shadowShape(border, box, holeRect, thin - in));

    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(skColor(ApplyOpacity(s.shadowColor, box.opacity)));
    if (const float sigma = _shadowSigma(s.shadowBlur); sigma > 0.f)
      paint.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, sigma));

    canvas->save();
    canvas->clipRRect(inner, SkClipOp::kIntersect, true);
    canvas->drawPath(shadowRing, paint);
    canvas->restore();
  }

public:
  static int fontWeightToInt(float weight)
  {
    if (weight <= 0.f) return 400;
    if (weight < 1.f) return 1;
    if (weight > 1000.f) return 1000;
    return static_cast<int>(weight + 0.5f);
  }

  /** The names to try for a CSS font-family value, in order: the list split
   *  on commas, quotes stripped, generic families (monospace, serif...) mapped
   *  to the platform fonts browsers use for them. */
  static std::vector<std::string> _cssFontFamilyCandidates(const char* family)
  {
    std::vector<std::string> out;
    const std::string v(family ? family : "");
    size_t start = 0;
    while (start <= v.size())
    {
      size_t comma = v.find(',', start);
      if (comma == std::string::npos) comma = v.size();
      std::string name = v.substr(start, comma - start);
      const size_t a = name.find_first_not_of(" \t\"'");
      const size_t b = name.find_last_not_of(" \t\"'");
      name = (a == std::string::npos) ? std::string() : name.substr(a, b - a + 1);
      if (!name.empty())
      {
        std::string low = name;
        for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
#if defined(_WIN32)
        if      (low == "monospace")  name = "Consolas";
        else if (low == "serif")      name = "Times New Roman";
        else if (low == "sans-serif") name = "Arial";
        else if (low == "cursive")    name = "Comic Sans MS";
        else if (low == "fantasy")    name = "Impact";
        else if (low == "system-ui" || low == "-apple-system") name = "Segoe UI";
#elif defined(__APPLE__)
        if      (low == "monospace")  name = "Menlo";
        else if (low == "serif")      name = "Times";
        else if (low == "sans-serif") name = "Helvetica";
        else if (low == "cursive")    name = "Apple Chancery";
        else if (low == "fantasy")    name = "Papyrus";
        else if (low == "system-ui" || low == "-apple-system") name = ".AppleSystemUIFont";
#else
        if      (low == "monospace")  name = "DejaVu Sans Mono";
        else if (low == "serif")      name = "DejaVu Serif";
        else if (low == "sans-serif" || low == "system-ui") name = "DejaVu Sans";
#endif
        out.push_back(std::move(name));
      }
      start = comma + 1;
    }
    return out;
  }

  /**
   * Create a platform-backed SkFont at the given size.
   * Resolves (family, weight, style) against the three-axis font registry,
    * implementing the CSS font-matching algorithm (§9 of CSS Fonts Level 4).
    * When the family is not registered via @font-face, falls back to the installed
    * system font with the same family name before using the default UI typeface.
   */
  static SkFont skFont(float size,
                        const char* family = nullptr,
                        int         weight = 400,
                        const char* style  = nullptr)
  {
    static const sk_sp<SkTypeface>* sFallback = []() -> const sk_sp<SkTypeface>* {
      auto* p = new sk_sp<SkTypeface>();
      auto mgr = glint_font_registry::systemFontMgr();
      if (mgr) *p = mgr->legacyMakeTypeface(nullptr, SkFontStyle::Normal());
      return p;
    }();

    // Per-(family,weight,style) typeface cache. The font-matching algorithm in
    // glint_font_registry::getTypefaceByAxes() walks every registered face and
    // sorts them; doing that for every text element every frame is the second
    // hottest item on text-heavy pages. Caching the resolved sk_sp<SkTypeface>
    // collapses it to a single hash lookup.
    struct _TfKey {
      std::string family;
      int         weight;
      std::string style;
      bool operator==(const _TfKey& o) const noexcept {
        return weight == o.weight && family == o.family && style == o.style;
      }
    };
    struct _TfKeyHash {
      std::size_t operator()(const _TfKey& k) const noexcept {
        return std::hash<std::string>{}(k.family)
             ^ (std::hash<int>{}(k.weight) << 1)
             ^ (std::hash<std::string>{}(k.style) << 2);
      }
    };
    static std::unordered_map<_TfKey, sk_sp<SkTypeface>, _TfKeyHash> sTfCache;

    sk_sp<SkTypeface> tf;
    const bool hasFamily = family && family[0];
    if (hasFamily)
    {
      // sTfCache is shared by every window thread; same lock as the font registry.
      std::lock_guard<std::recursive_mutex> lk(glint_font_registry::registryMutex());
      // A font registered since the last lookup may beat a cached match (e.g.
      // the exact weight of a family whose base face was used meanwhile).
      static uint64_t sTfCacheGeneration = 0;
      const uint64_t generation = glint_font_registry::generation().load();
      if (sTfCacheGeneration != generation)
      {
        sTfCache.clear();
        sTfCacheGeneration = generation;
      }
      _TfKey key{ std::string(family), weight, std::string(style ? style : "") };
      auto it = sTfCache.find(key);
      if (it != sTfCache.end()) {
        tf = it->second;
      } else {
        bool shouldCache = false;

        // A CSS font-family list ("Inter", Arial, sans-serif): the first entry
        // that resolves wins; generic families map to the platform's defaults.
        for (const std::string& name : _cssFontFamilyCandidates(family))
        {
          tf = glint_font_registry::getTypefaceByAxes(name.c_str(), weight, style);
          if (!tf) tf = glint_font_registry::getTypefaceWeighted(name.c_str(), weight);
          if (tf) { shouldCache = true; break; }

          tf = glint_font_registry::getSystemTypefaceByAxes(name.c_str(), weight, style);
          if (tf)
          {
            SkString matchedFamily;
            tf->getFamilyName(&matchedFamily);
            if (matchedFamily.equals(name.c_str())) { shouldCache = true; break; }
            // The system substituted another family: try the next candidate,
            // keeping this substitute (uncached) if none matches.
          }
        }

        if (shouldCache)
          sTfCache.emplace(std::move(key), tf);
      }
    }
    if (!tf) tf = *sFallback;

    SkFont f(tf, size);
    f.setSubpixel(true);
    f.setEdging(SkFont::Edging::kSubpixelAntiAlias);
    // A family without an italic is slanted, as in browsers.
    if (tf && style && (!std::strcmp(style, "italic") || !std::strcmp(style, "oblique")) && !tf->isItalic())
      f.setSkewX(-0.25f);
    return f;
  }

  static SkFont skFont(float size,
                        const char* family,
                        float       weight,
                        const char* style)
  {
    return skFont(size, family, fontWeightToInt(weight), style);
  }

  /** Pre-populate the shaders map from the registry for any shader(id,name)
   *  token in filterStr.  Called immediately when style.filter /
   *  style.backdropFilter is assigned (before any draw).  Only creates
   *  entries that are not already present — never overwrites user-set
   *  instances.  No compile() call here; that happens at draw time when
   *  pixel dimensions are available. */
  void _prePopulateShaders(const std::string& filterStr)
  {
    if (filterStr.empty() || filterStr == "none") return;
    size_t i = 0;
    const size_t n = filterStr.size();
    auto skipWS = [&]{ while (i < n && std::isspace((unsigned char)filterStr[i])) ++i; };
    while (i < n)
    {
      skipWS();
      if (i >= n) break;
      size_t nameStart = i;
      while (i < n && filterStr[i] != '(' && !std::isspace((unsigned char)filterStr[i])) ++i;
      std::string fname = filterStr.substr(nameStart, i - nameStart);
      skipWS();
      if (i >= n || filterStr[i] != '(') { if (i < n) ++i; continue; }
      size_t tokStart = nameStart;
      int depth = 0;
      while (i < n)
      {
        if      (filterStr[i] == '(') ++depth;
        else if (filterStr[i] == ')') { --depth; if (depth == 0) { ++i; break; } }
        ++i;
      }
      if (fname == "shader")
      {
        std::string fullToken = filterStr.substr(tokStart, i - tokStart);
        size_t pL = fullToken.find('(');
        std::string inner = (pL != std::string::npos)
          ? fullToken.substr(pL + 1, fullToken.size() - pL - 2) : "";
        auto trim_ = [](std::string s) {
          size_t a = s.find_first_not_of(" \t\r\n");
          size_t b = s.find_last_not_of(" \t\r\n");
          return (a == std::string::npos) ? std::string{} : s.substr(a, b - a + 1);
        };
        auto comma  = inner.find(',');
        std::string id   = (comma != std::string::npos) ? trim_(inner.substr(0, comma))    : trim_(inner);
        std::string type = (comma != std::string::npos) ? trim_(inner.substr(comma + 1)) : std::string{};
        if (shaders.find(id) == shaders.end() || !shaders[id])
        {
          auto ptr = glint_shader_registry::create(type);
          if (ptr) shaders[id] = std::move(ptr);
        }
      }
    }
  }

  /** Parse a CSS filter/backdropFilter string, splitting out shader(id,name)
   *  tokens from built-in CSS functions.  Auto-creates missing shader instances
   *  from the registry on first encounter and compiles their SkSL effect.
   *  Returns a struct with the remaining CSS string and an ordered list of
   *  shader IDs for draw-time dispatch. */
  struct _ShaderParseResult {
    std::string css;
    std::vector<std::string> shaderIds;
  };

  _ShaderParseResult _parseFilter(const std::string& filterStr)
  {
    _ShaderParseResult r;
    size_t i = 0;
    const size_t n = filterStr.size();
    auto skipWS = [&]{ while (i < n && std::isspace((unsigned char)filterStr[i])) ++i; };
    while (i < n) {
      skipWS();
      if (i >= n) break;
      size_t nameStart = i;
      while (i < n && filterStr[i] != '(' && !std::isspace((unsigned char)filterStr[i])) ++i;
      std::string fname = filterStr.substr(nameStart, i - nameStart);
      skipWS();
      if (i >= n || filterStr[i] != '(') { if (i < n) ++i; continue; }
      size_t tokStart = nameStart;
      int depth = 0;
      while (i < n) {
        if (filterStr[i] == '(') ++depth;
        else if (filterStr[i] == ')') { --depth; if (depth == 0) { ++i; break; } }
        ++i;
      }
      std::string fullToken = filterStr.substr(tokStart, i - tokStart);
      size_t pL = fullToken.find('(');
      std::string inner = (pL != std::string::npos)
        ? fullToken.substr(pL + 1, fullToken.size() - pL - 2) : "";
      auto trim_ = [](std::string s) {
        size_t a = s.find_first_not_of(" \t\r\n");
        size_t b = s.find_last_not_of(" \t\r\n");
        return (a == std::string::npos) ? std::string{} : s.substr(a, b - a + 1);
      };
      if (fname == "shader") {
        auto comma = inner.find(',');
        std::string id   = (comma != std::string::npos) ? trim_(inner.substr(0, comma))    : trim_(inner);
        std::string type = (comma != std::string::npos) ? trim_(inner.substr(comma + 1)) : std::string{};
        auto existing = shaders.find(id);
        if (existing == shaders.end() || !existing->second) {
          // A null entry appears when user code does shaders["id"] before the
          // type is registered (or with a typo); treat it like a missing one.
          auto ptr = glint_shader_registry::create(type);
          if (ptr) { ptr->compile(); shaders[id] = std::move(ptr); }
        } else {
          existing->second->compile();
        }
        r.shaderIds.push_back(id);
      } else {
        if (!r.css.empty()) r.css += ' ';
        r.css += fullToken;
      }
    }
    return r;
  }

  // ── Standalone SkCanvas draw path ────────────────────────────────────────────────
  // Used by the inspector window (no glint_canvas available).
  // DrawToCanvas / DrawBackgroundToCanvas / DrawContentToCanvas mirror the
  // glint_canvas-based Draw() / DrawBackground() / drawContent() path but call
  // raw Skia so the inspector can render into its own CPU SkSurface.

  /** Convert an glint_rect to a SkRect. */
  static SkRect skRect(const glint_rect& r)
  {
    return SkRect::MakeLTRB(r.L, r.T, r.R, r.B);
  }

  /** Convert an glint_color to a SkColor (0xAARRGGBB). */
  static SkColor skColor(const glint_color& c)
  {
    return SkColorSetARGB(c.A, c.R, c.G, c.B);
  }

  /** Build an SkRRect from an glint_rect honouring per-corner radii from a glint_style. */
  SkRRect _makeSkRRect(const glint_rect& r, const glint_style& s) const
  {
    auto radii = s.resolveCornerRadii(r.W(), r.H());
    SkVector corners[4] = {
      { radii[0], radii[0] },  // top-left
      { radii[1], radii[1] },  // top-right
      { radii[2], radii[2] },  // bottom-right
      { radii[3], radii[3] },  // bottom-left
    };
    SkRRect rr;
    rr.setRectRadii(SkRect::MakeLTRB(r.L, r.T, r.R, r.B), corners);
    return rr;
  }

  /** Resolve a CSS mask box keyword against this element. */
  glint_rect _maskBoxRect(const std::string& box) const
  {
    if (box == "padding-box") return GetPaddingBox();
    if (box == "content-box") return getContent();
    return GetPaintRECT();  // border-box / fallback
  }

  /** Build the rounded clip geometry for CSS mask boxes.
   *  For inner boxes, shrink the border-box radii by the inset on each axis,
   *  matching the same inner-curve construction browsers use for box clipping. */
  SkRRect _makeMaskBoxRRect(const glint_rect& r, const std::string& box) const
  {
    const auto outer = computedStyle.resolveCornerRadii(GetPaintRECT().W(), GetPaintRECT().H());

    float insetT = 0.f, insetR = 0.f, insetB = 0.f, insetL = 0.f;
    if (box == "padding-box" || box == "content-box")
    {
      insetT += computedStyle.resolvedBorderWidth(0);
      insetR += computedStyle.resolvedBorderWidth(1);
      insetB += computedStyle.resolvedBorderWidth(2);
      insetL += computedStyle.resolvedBorderWidth(3);
    }
    if (box == "content-box")
    {
      insetT += static_cast<float>(computedStyle.paddingTop);
      insetR += static_cast<float>(computedStyle.paddingRight);
      insetB += static_cast<float>(computedStyle.paddingBottom);
      insetL += static_cast<float>(computedStyle.paddingLeft);
    }

    SkVector corners[4] = {
      { std::max(0.f, outer[0] - insetL), std::max(0.f, outer[0] - insetT) },
      { std::max(0.f, outer[1] - insetR), std::max(0.f, outer[1] - insetT) },
      { std::max(0.f, outer[2] - insetR), std::max(0.f, outer[2] - insetB) },
      { std::max(0.f, outer[3] - insetL), std::max(0.f, outer[3] - insetB) },
    };

    SkRRect rr;
    rr.setRectRadii(skRect(r), corners);
    return rr;
  }

  /** Clip the current canvas to one CSS mask-clip box.
   *  Chrome parity here treats the mask geometry box as box-aligned; the
   *  element's border-radius has already shaped the source pixels before the
   *  filter stage and should not become an extra post-filter clip. */
  void _clipToMaskBox(SkCanvas* canvas, const std::string& box) const
  {
    if (!canvas || box == "no-clip") return;

    const glint_rect clipRect = _maskBoxRect(box);
    if (clipRect.W() <= 0.f || clipRect.H() <= 0.f)
    {
      canvas->clipRect(SkRect::MakeEmpty(), SkClipOp::kIntersect, false);
      return;
    }

    canvas->clipRect(skRect(clipRect), SkClipOp::kIntersect, false);
  }

  /**
   * Core Skia background renderer supporting per-corner radius and per-side border.
   * Shadow is NOT rendered here; callers handle shadow separately.
   */
  void _drawBackgroundSkia(SkCanvas* canvas, const glint_style& s, const glint_rect& rect) const
  {
    const float rW = rect.W(), rH = rect.H();
    const SkBlendMode _bgBlend = glint_css_blend_mode(s.backgroundBlendMode);

    // CSS Compositing §14.2: background layers must blend with each other within an
    // isolated compositing group — NOT with the canvas content behind the element.
    // Opening a saveLayer ensures the group result is composited normally (SrcOver)
    // onto the parent canvas after all background layers are drawn.
    const bool _bgNeedsIsolation = (_bgBlend != SkBlendMode::kSrcOver);
    if (_bgNeedsIsolation)
      canvas->saveLayer(skRect(rect), nullptr);

    // background-color — always the bottommost background layer (always SrcOver).
    // This must be drawn regardless of whether a gradient or img is also present,
    // so that transparent gradient/img stops correctly reveal the color.
    {
      const glint_color _bgColorLayer = ApplyOpacity(s.backgroundColor, s.opacity);
      if (_bgColorLayer.A > 0)
      {
        SkPaint _bcp; _bcp.setAntiAlias(true); _bcp.setColor(skColor(_bgColorLayer));
        canvas->drawRRect(_makeSkRRect(rect, s), _bcp);
      }
    }

    if (!s.backgroundGradient.empty() && s.backgroundGradient.size() >= 2)
    {
      // Build colour / position arrays.
      std::vector<sk_gradient_stop> sorted = s.backgroundGradient;
      std::stable_sort(sorted.begin(), sorted.end());

      std::vector<SkColor>  colors;
      std::vector<SkScalar> positions;
      colors.reserve(sorted.size()); positions.reserve(sorted.size());
      for (const auto& st : sorted)
      {
        glint_color c = ApplyOpacity(st.color, s.opacity);
        colors.push_back(SkColorSetARGB(c.A, c.R, c.G, c.B));
        positions.push_back(static_cast<SkScalar>(st.position));
      }

      sk_sp<SkShader> shader;
      const std::string& gtype = s.backgroundGradientType;

      if (gtype == "radial")
      {
        // Radial gradient: center + radius.
        const float cx = rect.L + rW * s.backgroundGradientCX;
        const float cy = rect.T + rH * s.backgroundGradientCY;
        const float r  = std::min(rW, rH) * 0.5f * s.backgroundGradientRadius;
        shader = SkGradientShader::MakeRadial(
            {cx, cy}, std::max(r, 1.f),
            colors.data(), positions.data(),
            static_cast<int>(colors.size()), SkTileMode::kClamp);
      }
      else if (gtype == "conic")
      {
        // Conic (sweep) gradient: center + start angle.
        const float cx   = rect.L + rW * s.backgroundGradientCX;
        const float cy   = rect.T + rH * s.backgroundGradientCY;
        const float startDeg = s.backgroundGradientAngle;
        SkMatrix localMatrix;
        localMatrix.setRotate(startDeg - 90.f, cx, cy);
        shader = SkGradientShader::MakeSweep(
            cx, cy,
            colors.data(), positions.data(),
            static_cast<int>(colors.size()),
            SkTileMode::kClamp,
            0.f, 360.f,
            0, &localMatrix);
      }
      else
      {
        // Linear gradient: derive start/end points from angle or direction keyword.
        // CSS angle convention: 0deg = to top, 90deg = to right, 180deg = to bottom.
        const float cx = rect.L + rW * 0.5f;
        const float cy = rect.T + rH * 0.5f;
        float dx, dy;

        // CSS spec for diagonal side-or-corner keywords (e.g. "to bottom right"):
        // The gradient direction is NOT simply atan2 of the corner — it is
        // perpendicular to the line connecting the two ADJACENT corners.
        //   "to bottom right": adjacent corners are top-right & bottom-left
        //     → their connecting line direction is (-W, H)
        //     → gradient direction (perpendicular, rotated 90° CW) = (H, W)
        // Endpoint distance from center: t = W*H / (H²+W²)
        // This differs from a fixed 135° angle whenever W ≠ H.
        const std::string& dir = s.backgroundGradientDirection;
        if (dir == "to bottom right" || dir == "to right bottom")
        {
          const float t = (rW * rH) / (rH * rH + rW * rW);
          dx =  rH * t;  dy =  rW * t;
        }
        else if (dir == "to bottom left" || dir == "to left bottom")
        {
          const float t = (rW * rH) / (rH * rH + rW * rW);
          dx = -rH * t;  dy =  rW * t;
        }
        else if (dir == "to top right" || dir == "to right top")
        {
          const float t = (rW * rH) / (rH * rH + rW * rW);
          dx =  rH * t;  dy = -rW * t;
        }
        else if (dir == "to top left" || dir == "to left top")
        {
          const float t = (rW * rH) / (rH * rH + rW * rW);
          dx = -rH * t;  dy = -rW * t;
        }
        else
        {
          // Numeric angle — CSS Images §3.1.3 spec-correct gradient line length:
          //   half = (|W·sin θ| + |H·cos θ|) / 2
          // The endpoint is offset from centre by this single scalar in direction (sin θ, −cos θ).
          // The previous elliptic formula (dx=sin·W/2, dy=−cos·H/2) was wrong for non-square
          // elements at non-axis-aligned angles, causing stop positions to diverge from Chrome.
          const float rad  = s.backgroundGradientAngle * 3.14159265358979323846f / 180.f;
          const float sinA = std::sin(rad);
          const float cosA = std::cos(rad);
          const float half = (std::abs(sinA) * rW + std::abs(cosA) * rH) * 0.5f;
          dx =  sinA * half;
          dy = -cosA * half;
        }

        SkPoint pts[2] = { {cx - dx, cy - dy}, {cx + dx, cy + dy} };
        shader = SkGradientShader::MakeLinear(
            pts, colors.data(), positions.data(),
            static_cast<int>(colors.size()), SkTileMode::kClamp);
      }

      // background-color is already drawn above as the base layer.
      // Composite the gradient on top with the blend mode (inside the isolation group when active).
      SkPaint fp; fp.setAntiAlias(true); fp.setShader(shader);
      fp.setBlendMode(_bgBlend);
      canvas->drawRRect(_makeSkRRect(rect, s), fp);
    }
    // A bitmap background (not SVG) of `size` at `position` in `box`, clipped to `shape`.
    const auto drawBitmap = [&](const std::string& src, const std::string& size, const std::string& position,
                                const std::string& repeat, const glint_rect& box, const SkRRect& shape) {
      // The img level for the size it is drawn at in device pixels (one tile
      // for repeated ones): a photo filling a small card decodes and uploads
      // at a fraction of its size. Sizing uses the intrinsic size.
      glint_mask_layer bgLayer;
      bgLayer.type     = glint_mask_layer::URL_IMAGE;
      bgLayer.size     = size;
      bgLayer.position = position;
      bgLayer.repeat   = repeat;
      // Not decoded yet: it decodes in the background and the element is
      // drawn without it (or with another level of it, e.g. while a window
      // grows) until then, instead of stalling this frame.
      const SkISize bgIntrinsic = glint_img_intrinsic_size(src, _getOnRequest(), this, _getNetworkLog());
      float scaleX = 1.f, scaleY = 1.f;
      glint_mask_image_scale(bgIntrinsic, box, bgLayer, scaleX, scaleY);
      const float ds = glint_device_scale(canvas);
      const sk_sp<SkImage> bgImg = glint_load_image_for_size(src, _getOnRequest(), this, _getNetworkLog(), bgIntrinsic,
                                                             bgIntrinsic.width() * scaleX * ds, bgIntrinsic.height() * scaleY * ds,
                                                             _repaintWhenImageReady());

      if (bgImg)
      {
        // Reuse the previously built SkShader when nothing relevant changed.
        // Stable shader instances let Skia's GPU program cache hit on
        // subsequent frames; this is the same fix that resolved the masks
        // page first-switch stall and is critical for img-heavy pages
        // (the demo's Images and BlendModes pages each have 16+ cards
        // sharing one source img).
        const bool _bgShCacheHit =
              mBgImgCacheValid
          && mBgImgCacheImg.get()  == bgImg.get()
          && mBgImgCachePath       == src
          && mBgImgCacheSize       == size
          && mBgImgCachePosition   == position
          && mBgImgCacheRepeat     == repeat
          && mBgImgCacheRectL      == box.L
          && mBgImgCacheRectT      == box.T
          && mBgImgCacheRectR      == box.R
          && mBgImgCacheRectB      == box.B;

        sk_sp<SkShader> shader;
        if (_bgShCacheHit)
        {
          shader = mBgImgCacheShader;
        }
        else
        {
          shader = glint_mask_image_shader(bgImg, box, bgLayer, bgIntrinsic);

          mBgImgCacheImg       = bgImg;
          mBgImgCacheShader    = shader;
          mBgImgCachePath      = src;
          mBgImgCacheSize      = size;
          mBgImgCachePosition  = position;
          mBgImgCacheRepeat    = repeat;
          mBgImgCacheRectL     = box.L;
          mBgImgCacheRectT     = box.T;
          mBgImgCacheRectR     = box.R;
          mBgImgCacheRectB     = box.B;
          mBgImgCacheValid     = true;
        }

        if (shader)
        {
          SkPaint imgPaint;
          imgPaint.setAntiAlias(true);
          imgPaint.setShader(shader);
          imgPaint.setAlphaf(s.opacity);
          imgPaint.setBlendMode(_bgBlend);  // background-blend-mode (CSS Compositing §14.2)
          // Clip to the element's rounded shape (border-radius).
          canvas->save();
          canvas->clipRRect(shape, SkClipOp::kIntersect, true);
          canvas->drawRect(shape.getBounds(), imgPaint);
          canvas->restore();
        }
      }
    };
    if (!s.backgroundLayers.empty() && s.backgroundLayers != "none")
    {
      const auto layers = glint_gradient::cached_layers(s.backgroundLayers, s.backgroundLayerSize, s.backgroundLayerPosition, s.backgroundLayerRepeat);
      for (auto l = layers->rbegin(); l != layers->rend(); ++l)
      {
        if (l->image.empty()) continue;
        if (l->picture())
        {
          const std::string path = l->picture_path();
          if (path.size() < 4 || glint_gradient::lower(path.substr(path.size() - 4)) != ".svg")
            drawBitmap(path, l->size.empty() ? "auto" : l->size, l->place, l->repeat, _maskBoxRect(l->origin),
                       l->clip == "border-box" ? _makeSkRRect(rect, s) : _makeMaskBoxRRect(_maskBoxRect(l->clip), l->clip));
          continue;
        }
        const SkRect box = skRect(_maskBoxRect(l->origin)), tile = l->sized ? l->tile(box) : box;
        auto shader = glint_gradient::cached(l->image, tile);
        if (!shader) continue;
        const SkRRect shape = l->clip == "border-box" ? _makeSkRRect(rect, s) : _makeMaskBoxRRect(_maskBoxRect(l->clip), l->clip);
        if (l->sized)
        {
          SkPaint tp; tp.setAntiAlias(true); tp.setShader(std::move(shader));
          tp.setAlphaf(s.opacity);
          tp.setBlendMode(_bgBlend);
          canvas->save();
          canvas->clipRRect(shape, true);
          const SkRect all = shape.getBounds();
          const auto first = [](bool repeat, float at, float size, float from) { return repeat ? at - std::ceil((at - from) / size) * size : at; };
          int left = 10000;   // tiles drawn at most
          for (float y = first(l->repeatY, tile.top(), tile.height(), all.top()); y < all.bottom() && left > 0; y += tile.height())
          {
            for (float x = first(l->repeatX, tile.left(), tile.width(), all.left()); x < all.right() && left-- > 0; x += tile.width())
            {
              canvas->save();
              canvas->translate(x - tile.left(), y - tile.top());
              canvas->drawRect(tile, tp);
              canvas->restore();
              if (!l->repeatX) break;
            }
            if (!l->repeatY) break;
          }
          canvas->restore();
          continue;
        }
        SkPaint fp; fp.setAntiAlias(true); fp.setShader(std::move(shader));
        fp.setAlphaf(s.opacity);
        fp.setBlendMode(_bgBlend);
        canvas->drawRRect(shape, fp);
      }
    }
    // (else: no gradient — background-color was already drawn above as the only layer.)

    // ── Background img (background-img: url("path") or `background` shorthand) ──────
    if (!s.backgroundImage.empty())
    {
      const std::string& bgSrc = s.backgroundImage;
      const bool isSVG = bgSrc.size() > 4 &&
                         (bgSrc.substr(bgSrc.size() - 4) == ".svg" ||
                          bgSrc.substr(bgSrc.size() - 4) == ".SVG");

      if (isSVG)
      {
        auto dom = glint_load_svg_dom(bgSrc, _getOnRequest(), this, _getNetworkLog());
        if (dom)
        {
          // Draw SVG directly onto the main canvas using the same destination-fit path.
          // This avoids the offscreen raster surface + SkImage + shader pipeline which
          // can silently produce blank output when a CPU-raster snapshot is used as a
          // shader on a GPU-backed canvas that doesn't support that code path.
          //
          // We replicate background-size / background-position / background-repeat
          // via canvas save/translate/scale before calling dom->render().
          const SkSize cs = dom->containerSize();
          const float svgW = cs.width()  > 0.f ? cs.width()  : rW;
          const float svgH = cs.height() > 0.f ? cs.height() : rH;

          // ── background-size → compute scaled SVG dimensions ────────────
          const std::string& bsz = s.backgroundSize;
          float tileW, tileH;
          if (bsz == "cover") {
            const float scl = std::max(rW / svgW, rH / svgH);
            tileW = svgW * scl;  tileH = svgH * scl;
          } else if (bsz == "contain") {
            const float scl = std::min(rW / svgW, rH / svgH);
            tileW = svgW * scl;  tileH = svgH * scl;
          } else if (bsz == "auto" || bsz.empty()) {
            tileW = svgW;  tileH = svgH;
          } else {
            // "W H" | "W%" | "100% 50%" etc.
            std::istringstream ss(bsz);
            std::string sw, sh;
            tileW = rW;  tileH = rH;
            if (ss >> sw) {
              try { tileW = sw.back()=='%' ? std::stof(sw)*rW/100.f : std::stof(sw); } catch(...) {}
              if (ss >> sh) {
                try { tileH = sh.back()=='%' ? std::stof(sh)*rH/100.f : std::stof(sh); } catch(...) {}
              }
            }
          }

          // ── background-position → offset within element ────────────────
          float fx = 0.5f, fy = 0.5f;
          glint_mask_resolve_position(s.backgroundPosition, fx, fy);
          const float offX = fx * (rW - tileW);
          const float offY = fy * (rH - tileH);

          // ── Draw (respects border-radius clip) ────────────────────────
          // Element top-left + position offset, SVG coords scaled to the
          // tile size; through the SVG draw cache (glint_svg_draw_cache.hpp).
          canvas->save();
          canvas->clipRRect(_makeSkRRect(rect, s), SkClipOp::kIntersect, true);
          SkMatrix _svgLocal = SkMatrix::Translate(rect.L + offX, rect.T + offY);
          _svgLocal.preScale(tileW / svgW, tileH / svgH);
          // background-blend-mode: drawn in a layer blended when non-normal.
          SkPaint _svgBP;
          _svgBP.setBlendMode(_bgBlend);
          glint_draw_svg(canvas, *dom, cs, SkRect::MakeWH(svgW, svgH), _svgLocal,
                         _bgBlend != SkBlendMode::kSrcOver ? &_svgBP : nullptr, mBgSvgDraw);
          canvas->restore();
        }
      }
      if (!isSVG) drawBitmap(s.backgroundImage, s.backgroundSize, s.backgroundPosition, s.backgroundRepeat, rect, _makeSkRRect(rect, s));
    }

    // Close the isolation group opened for background-blend-mode (if any).
    if (_bgNeedsIsolation)
      canvas->restore();
  }

  /** clip-path of the border box: inset(top right bottom left [round radius]),
   *  polygon([nonzero|evenodd,] x y, ...), circle(r [at x y]), ellipse(rx ry [at x y]),
   *  path([nonzero|evenodd,] "svg path"), in px from the box's top left corner. */
  bool _clipShape(SkPath& out) const
  {
    const std::string& css = computedStyle.clipPath;
    const size_t open = css.find('(');
    if (open == std::string::npos || css.back() != ')') return false;
    const std::string fn = css.substr(0, open), args = css.substr(open + 1, css.size() - open - 2);
    const glint_rect r = GetPaintRECT();
    using glint_gradient::amount;
    using glint_gradient::amount_reader;
    if (fn == "polygon")
    {
      auto pts = glint_gradient::split(args, true);
      SkPathFillType fill = SkPathFillType::kWinding;
      if (!pts.empty() && (pts[0] == "evenodd" || pts[0] == "nonzero"))
      {
        if (pts[0] == "evenodd") fill = SkPathFillType::kEvenOdd;
        pts.erase(pts.begin());
      }
      std::vector<SkPoint> v;
      for (const auto& pt : pts)
      {
        const auto xy = glint_gradient::split(pt, false);
        amount x, y;
        if (xy.size() != 2 || !amount_reader::read(xy[0], x) || !amount_reader::read(xy[1], y)) return false;
        v.push_back({ r.L + x.of(r.W()), r.T + y.of(r.H()) });
      }
      if (v.empty()) return false;
      out = SkPath::Polygon(v.data(), static_cast<int>(v.size()), true, fill);
      return true;
    }
    if (fn == "path")
    {
      std::string d = args;
      SkPathFillType fill = SkPathFillType::kWinding;
      if (const size_t comma = d.find(','); comma != std::string::npos && d.find_first_of("'\"") > comma)
      {
        std::string rule = d.substr(0, comma);
        rule.erase(0, rule.find_first_not_of(" \t"));
        rule.erase(rule.find_last_not_of(" \t") + 1);
        if (rule == "evenodd") fill = SkPathFillType::kEvenOdd;
        else if (rule != "nonzero") return false;
        d.erase(0, comma + 1);
      }
      const size_t q0 = d.find_first_of("'\""), q1 = d.find_last_of("'\"");
      if (q0 == std::string::npos || q1 <= q0) return false;
      if (!SkParsePath::FromSVGString(d.substr(q0 + 1, q1 - q0 - 1).c_str(), &out)) return false;
      out.setFillType(fill);
      out.offset(r.L, r.T);
      return true;
    }
    if (fn == "circle" || fn == "ellipse")
    {
      const auto t = glint_gradient::split(args, false);
      size_t n = 0;
      std::string radius[2];
      for (; n < t.size() && t[n] != "at"; ++n) if (n < 2) radius[n] = t[n];
      glint_gradient::gradient g;
      if (n < t.size()) glint_gradient::read_position(t, n + 1, g);
      const float cx = r.L + g.cx.of(r.W()), cy = r.T + g.cy.of(r.H());
      const float side[4] = { cx - r.L, r.R - cx, cy - r.T, r.B - cy };
      // A radius: a length, closest-side (the default) or farthest-side; of the width (x), the height (y)
      // or for a circle the box's diagonal over root 2.
      auto rad = [&](const std::string& s, int axis) {
        const float lo = axis == 0 ? std::min(side[0], side[1]) : axis == 1 ? std::min(side[2], side[3]) : std::min(std::min(side[0], side[1]), std::min(side[2], side[3]));
        const float hi = axis == 0 ? std::max(side[0], side[1]) : axis == 1 ? std::max(side[2], side[3]) : std::max(std::max(side[0], side[1]), std::max(side[2], side[3]));
        if (s.empty() || s == "closest-side") return lo;
        if (s == "farthest-side") return hi;
        amount a;
        if (!amount_reader::read(s, a)) return -1.f;
        return a.of(axis == 0 ? r.W() : axis == 1 ? r.H() : std::sqrt((r.W() * r.W() + r.H() * r.H()) / 2.f));
      };
      const bool circle = fn == "circle";
      const float rx = rad(radius[0], circle ? 2 : 0), ry = circle ? rx : rad(radius[1], 1);
      if (rx < 0.f || ry < 0.f) return false;
      out = SkPath::Oval(SkRect::MakeLTRB(cx - rx, cy - ry, cx + rx, cy + ry));
      return true;
    }
    if (fn != "inset") return false;
    const auto t = glint_gradient::split(args, false);
    amount a[4], radius;
    size_t n = 0;
    for (; n < t.size() && n < 4 && t[n] != "round"; ++n)
      if (!amount_reader::read(t[n], a[n])) return false;
    if (n == 0) return false;
    if (n < t.size() && t[n] == "round" && n + 1 < t.size()) amount_reader::read(t[n + 1], radius);
    if (n < 2) a[1] = a[0];
    if (n < 3) a[2] = a[0];
    if (n < 4) a[3] = a[1];
    const float l = r.L + a[3].of(r.W()), top = r.T + a[0].of(r.H());
    const float right = std::max(l, r.R - a[1].of(r.W())), b = std::max(top, r.B - a[2].of(r.H()));
    const float k = radius.of(std::min(r.W(), r.H()));
    out = SkPath::RRect(SkRRect::MakeRectXY(SkRect::MakeLTRB(l, top, right, b), k, k));
    return true;
  }

  struct _Outline { float width = 0.f, offset = 0.f; std::string line, color; };
  static _Outline _outlineOf(const glint_style& s)
  {
    _Outline o;
    if (s.outline.empty() || s.outline == "none" || s.outline == "0") return o;
    float w = 3.f;   // medium
    glint_gradient::amount a;
    for (const auto& t : glint_gradient::split(s.outline, false))
      if (glint_gradient::amount_reader::read(t, a)) w = a.abs;
      else if (t == "solid" || t == "dashed" || t == "dotted" || t == "double" || t == "auto" || t == "none") o.line = t;
      else o.color = t == "currentColor" ? "" : t;
    if (o.line.empty() || o.line == "none") return o;
    o.width = w;
    o.offset = s.outlineOffset.empty() ? 0.f : std::strtof(s.outlineOffset.c_str(), nullptr);
    return o;
  }
  void _drawOutline(SkCanvas* canvas, const glint_style& s, const glint_rect& r) const
  {
    if (s.outline.empty()) return;
    const _Outline o = _outlineOf(s);
    if (o.width <= 0.f) return;
    const float out = o.offset + o.width * 0.5f;
    SkPaint p;
    p.setAntiAlias(true);
    p.setStyle(SkPaint::kStroke_Style);
    p.setStrokeWidth(o.width);
    p.setColor(skColor(ApplyOpacity(o.color.empty() || o.color == "currentcolor" ? s.color.value : sk_color(o.color.c_str()).value, s.opacity)));
    if (o.line == "dashed" || o.line == "dotted")
    {
      const SkScalar on = o.line == "dotted" ? o.width : o.width * 3.f, dash[2] = { on, on };
      p.setPathEffect(SkDashPathEffect::Make(dash, 2, 0.f));
    }
    canvas->drawRRect(_shadowShape(r, s, glint_rect(r.L - out, r.T - out, r.R + out, r.B + out), out), p);
  }

  /** Solid borders of different widths or colors around rounded corners:
   *  the ring between the outer and inner edge, one side at a time. */
  void _drawRoundedSides(SkCanvas* canvas, const glint_style& s, const glint_rect& r) const
  {
    const float w[4] = { s.resolvedBorderWidth(0), s.resolvedBorderWidth(1), s.resolvedBorderWidth(2), s.resolvedBorderWidth(3) };
    const auto radii = s.resolveCornerRadii(r.W(), r.H());
    const glint_rect in(r.L + w[3], r.T + w[0], r.R - w[1], r.B - w[2]);
    if (in.W() <= 0.f || in.H() <= 0.f) return;
    auto cut = [](float a, float b) { return std::max(0.f, a - b); };
    const SkVector c[4] = { { cut(radii[0], w[3]), cut(radii[0], w[0]) }, { cut(radii[1], w[1]), cut(radii[1], w[0]) },
                            { cut(radii[2], w[1]), cut(radii[2], w[2]) }, { cut(radii[3], w[3]), cut(radii[3], w[2]) } };
    SkRRect inner;
    inner.setRectRadii(skRect(in), c);
    const SkRRect outer = _makeSkRRect(r, s);
    glint_color col[4];
    bool same = true;
    for (int i = 0; i < 4; ++i)
    {
      col[i] = ApplyOpacity(s.resolvedBorderColor(i), s.opacity);
      same = same && col[i].A == col[0].A && col[i].R == col[0].R && col[i].G == col[0].G && col[i].B == col[0].B;
    }
    SkPaint p;
    p.setAntiAlias(true);
    if (same) { p.setColor(skColor(col[0])); canvas->drawDRRect(outer, inner, p); return; }
    // Sides meet along the lines from the outer to the inner corners.
    const float k = std::min(r.H() / std::max(0.01f, w[0] + w[2]), r.W() / std::max(0.01f, w[1] + w[3]));
    const SkPoint out[4] = { { r.L, r.T }, { r.R, r.T }, { r.R, r.B }, { r.L, r.B } };
    const SkPoint mid[4] = { { r.L + k * w[3], r.T + k * w[0] }, { r.R - k * w[1], r.T + k * w[0] },
                             { r.R - k * w[1], r.B - k * w[2] }, { r.L + k * w[3], r.B - k * w[2] } };
    for (int i = 0; i < 4; ++i)
    {
      if (w[i] <= 0.f || col[i].A == 0) continue;
      const int j = (i + 1) % 4;
      const SkPoint side[4] = { out[i], out[j], mid[j], mid[i] };
      canvas->save();
      canvas->clipPath(SkPath::Polygon(side, 4, true), SkClipOp::kIntersect, true);
      p.setColor(skColor(col[i]));
      canvas->drawDRRect(outer, inner, p);
      canvas->restore();
    }
  }

  /**
   * Draw the border of an element on top of its content.
   * Extracted from _drawBackgroundSkia so it can be called AFTER children paint,
   * matching the CSS stacking model (border is above background and content).
   */
  void _drawBorderSkia(SkCanvas* canvas, const glint_style& s, const glint_rect& rect) const
  {
    if (!canvas) return;
    const float rW = rect.W(), rH = rect.H();
    auto radii = s.resolveCornerRadii(rW, rH);
    const bool anyRadius = radii[0]>0.f || radii[1]>0.f || radii[2]>0.f || radii[3]>0.f;

    // Helper: apply all SVG stroke properties to a prepared SkPaint (kStroke_Style must be set).
    // fallbackWidth/Color/Style are the resolved border-* values for that side / unified border.
    auto applyStrokeProps = [&](SkPaint& bp, float fallbackWidth,
                                const glint_color& fallbackColor, const std::string& fallbackStyle)
    {
      const float sw = s.strokeWidth > 0.f ? s.strokeWidth : fallbackWidth;
      bp.setStrokeWidth(sw);
      glint_color col = s.strokeColor.isSet ? ApplyOpacity(s.strokeColor.value, s.opacity) : fallbackColor;
      if (s.strokeOpacity < 1.f)
        col = glint_color(static_cast<int>(col.A * s.strokeOpacity), col.R, col.G, col.B);
      bp.setColor(skColor(col));
      // linecap
      if      (s.strokeLinecap == "round")  bp.setStrokeCap(SkPaint::kRound_Cap);
      else if (s.strokeLinecap == "square") bp.setStrokeCap(SkPaint::kSquare_Cap);
      else                                   bp.setStrokeCap(SkPaint::kButt_Cap);
      // linejoin
      if      (s.strokeLinejoin == "round") bp.setStrokeJoin(SkPaint::kRound_Join);
      else if (s.strokeLinejoin == "bevel") bp.setStrokeJoin(SkPaint::kBevel_Join);
      else                                   bp.setStrokeJoin(SkPaint::kMiter_Join);
      bp.setStrokeMiter(s.strokeMiterlimit);
      // dasharray / dashoffset
      if (!s.strokeDasharray.empty() && s.strokeDasharray != "none")
      {
        // Cache the SkPathEffect across frames keyed on (dasharray, offset).
        // SkDashPathEffect::Make is a non-trivial alloc and was a per-frame
        // cost on the Stroke demo (every dashed border rebuilt every paint).
        if (!mDashCacheValid
            || mDashCacheStr    != s.strokeDasharray
            || mDashCacheOffset != s.strokeDashoffset)
        {
          std::vector<SkScalar> ivs;
          std::istringstream iss(s.strokeDasharray);
          std::string tok;
          while (iss >> tok) { try { ivs.push_back(std::stof(tok)); } catch (...) {} }
          // SVG spec: odd count → duplicate list
          if (!ivs.empty() && ivs.size() % 2 != 0) { auto cp = ivs; ivs.insert(ivs.end(), cp.begin(), cp.end()); }
          mDashCacheEffect = ivs.empty() ? sk_sp<SkPathEffect>{}
                                         : SkDashPathEffect::Make(ivs.data(), static_cast<int>(ivs.size()), s.strokeDashoffset);
          mDashCacheStr    = s.strokeDasharray;
          mDashCacheOffset = s.strokeDashoffset;
          mDashCacheValid  = true;
        }
        if (mDashCacheEffect) bp.setPathEffect(mDashCacheEffect);
      }
      else if (fallbackStyle == "dashed" || fallbackStyle == "dotted")
      {
        // Build a synthetic dasharray key so the same cache slot can serve
        // border-style: dashed/dotted. Width-dependent: re-key on `sw`.
        const float unit = (fallbackStyle == "dotted") ? sw : sw * 3.f;
        char _buf[64];
        std::snprintf(_buf, sizeof(_buf), "__bs_%s_%g", fallbackStyle.c_str(), unit);
        if (!mDashCacheValid
            || mDashCacheStr    != _buf
            || mDashCacheOffset != s.strokeDashoffset)
        {
          const SkScalar ivs[] = { unit, unit };
          mDashCacheEffect = SkDashPathEffect::Make(ivs, 2, s.strokeDashoffset);
          mDashCacheStr    = _buf;
          mDashCacheOffset = s.strokeDashoffset;
          mDashCacheValid  = true;
        }
        if (mDashCacheEffect) bp.setPathEffect(mDashCacheEffect);
      }
    };

    if (s.hasSidedBorder())
    {
      if (anyRadius)
      {
        bool solid = true;
        for (int i = 0; i < 4; ++i) solid = solid && (s.resolvedBorderWidth(i) <= 0.f || s.resolvedBorderStyle(i) == "solid" || s.resolvedBorderStyle(i).empty());
        if (solid && s.strokeWidth <= 0.f && s.strokeDasharray.empty())
        {
          _drawRoundedSides(canvas, s, rect);
          return;
        }
        // Rounded + per-side: fall back to top-side stroke (CSS limitation).
        const float w         = s.resolvedBorderWidth(0);
        const glint_color c        = ApplyOpacity(s.resolvedBorderColor(0), s.opacity);
        const std::string& st = s.resolvedBorderStyle(0);
        if (w > 0.f && st != "none" && c.A > 0)
        {
          SkPaint bp; bp.setAntiAlias(true);
          bp.setStyle(SkPaint::kStroke_Style);
          applyStrokeProps(bp, w, c, st);
          const float eff_h = (s.strokeWidth > 0.f ? s.strokeWidth : w) / 2.f;
          const glint_rect _br(rect.L+eff_h, rect.T+eff_h, rect.R-eff_h, rect.B-eff_h);
          canvas->drawRRect(_makeSkRRect(_br, s), bp);
        }
      }
      else
      {
        // No radius: draw each solid side as the CSS border-region polygon so
        // adjacent side widths produce the expected slanted joins.
        const float L = rect.L, T = rect.T, R = rect.R, B = rect.B;
        const float wT = s.resolvedBorderWidth(0);
        const float wR = s.resolvedBorderWidth(1);
        const float wB = s.resolvedBorderWidth(2);
        const float wL = s.resolvedBorderWidth(3);
        auto drawSide = [&](int idx) {
          const float        w  = idx==0?wT : idx==1?wR : idx==2?wB : wL;
          const glint_color       c  = ApplyOpacity(s.resolvedBorderColor(idx), s.opacity);
          const std::string& st = s.resolvedBorderStyle(idx);
          if (w <= 0.f || st == "none" || c.A == 0) return;
          if (st == "dashed" || st == "dotted")
          {
            // Stroke the centreline of the border rect with a dash effect.
            float x1, y1, x2, y2;
            float lx1, ly1, lx2, ly2;
            switch (idx)
            {
              case 0: x1 = L;      y1 = T;      x2 = R;      y2 = T + wT; break;
              case 1: x1 = R - wR; y1 = T + wT; x2 = R;      y2 = B - wB; break;
              case 2: x1 = L;      y1 = B - wB; x2 = R;      y2 = B;      break;
              default:
              case 3: x1 = L;      y1 = T + wT; x2 = L + wL; y2 = B - wB; break;
            }
            const float cx = (x1 + x2) * 0.5f, cy = (y1 + y2) * 0.5f;
            const bool  horiz = (std::abs(x2 - x1) > std::abs(y2 - y1));
            if (horiz) { lx1 = x1; ly1 = cy; lx2 = x2; ly2 = cy; }
            else       { lx1 = cx; ly1 = y1; lx2 = cx; ly2 = y2; }
            SkPaint bp; bp.setAntiAlias(true);
            bp.setStyle(SkPaint::kStroke_Style);
            applyStrokeProps(bp, w, c, st);
            canvas->drawLine(lx1, ly1, lx2, ly2, bp);
          }
          else
          {
            float xs[4];
            float ys[4];
            switch (idx)
            {
              case 0:
                xs[0] = L;      ys[0] = T;
                xs[1] = R;      ys[1] = T;
                xs[2] = R - wR; ys[2] = T + wT;
                xs[3] = L + wL; ys[3] = T + wT;
                break;
              case 1:
                xs[0] = R;      ys[0] = T;
                xs[1] = R;      ys[1] = B;
                xs[2] = R - wR; ys[2] = B - wB;
                xs[3] = R - wR; ys[3] = T + wT;
                break;
              case 2:
                xs[0] = L + wL; ys[0] = B - wB;
                xs[1] = R - wR; ys[1] = B - wB;
                xs[2] = R;      ys[2] = B;
                xs[3] = L;      ys[3] = B;
                break;
              default:
                xs[0] = L;      ys[0] = T;
                xs[1] = L + wL; ys[1] = T + wT;
                xs[2] = L + wL; ys[2] = B - wB;
                xs[3] = L;      ys[3] = B;
                break;
            }
            SkPaint bp; bp.setAntiAlias(true);
            bp.setColor(skColor(c));
            SkPath sidePath;
            sidePath.moveTo(xs[0], ys[0]);
            sidePath.lineTo(xs[1], ys[1]);
            sidePath.lineTo(xs[2], ys[2]);
            sidePath.lineTo(xs[3], ys[3]);
            sidePath.close();
            canvas->drawPath(sidePath, bp);
          }
        };
        drawSide(0);
        drawSide(2);
        drawSide(3);
        drawSide(1);
      }
    }
    else
    {
      const glint_color brd = ApplyOpacity(s.borderColor, s.opacity);
      if (s.borderWidth > 0.f && s.borderStyle != "none" && brd.A > 0)
      {
        SkPaint bp; bp.setAntiAlias(true);
        bp.setStyle(SkPaint::kStroke_Style);
        applyStrokeProps(bp, s.borderWidth, brd, s.borderStyle);
        const float _bh = s.borderWidth / 2.f;
        const glint_rect _br(rect.L+_bh, rect.T+_bh, rect.R-_bh, rect.B-_bh);
        canvas->drawRRect(_makeSkRRect(_br, s), bp);
      }
    }
  }

  /**
   * Draw styled background fill using raw Skia (no border — see _drawBorderSkia).
   * Respects per-corner radius, gradients, opacity, and the active shadow path.
   */
  void DrawBackgroundToCanvas(SkCanvas* canvas) const
  {
    const glint_rect box = _decoratedBox();
    _drawShadowSkia(canvas, computedStyle, box);
    if (!mKeptBackground || !_drawKeptBackground(canvas, box))
      _drawBackgroundSkia(canvas, computedStyle, box);
    _drawShadowSkia(canvas, computedStyle, box, true);
  }

  /** The background as a picture of pixels, made again when it changes. A page's
   *  gradients lie under everything: on the CPU each repaint, however small,
   *  would work them out anew. False when it can't be kept as one. */
  bool _drawKeptBackground(SkCanvas* canvas, const glint_rect& box) const
  {
    const auto& s = computedStyle;
    if (s.backgroundLayers.find("gradient(") == std::string::npos || s.backgroundLayers.find("url(") != std::string::npos
        || s.backgroundBlendMode != glint_style{}.backgroundBlendMode)
      return false;
    const SkMatrix m = canvas->getTotalMatrix();
    const SkRect to = m.mapRect(skRect(box));
    const SkIRect pixels = to.round();
    if (!m.isScaleTranslate() || pixels.isEmpty() || !SkRect::Make(pixels).contains(to.makeInset(0.01f, 0.01f))
        || !to.makeOutset(0.01f, 0.01f).contains(SkRect::Make(pixels)) || pixels.width() > 8192 || pixels.height() > 8192)
      return false;
    const auto radii = s.resolveCornerRadii(box.W(), box.H());
    for (float r : radii) if (r > 0.f) return false;
    const glint_color c = ApplyOpacity(s.backgroundColor, s.opacity);
    auto& kept = *mKeptBackground;
    std::string key = s.backgroundLayers;
    for (const std::string* part : { &s.backgroundSize, &s.backgroundPosition, &s.backgroundRepeat }) key += '|' + *part;
    for (float v : { float(c.A), float(c.R), float(c.G), float(c.B), float(s.opacity), m.getScaleX(), m.getScaleY(), box.W(), box.H() })
      key += '|' + std::to_string(v);
    if (!kept.image || kept.key != key)
    {
      auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(pixels.width(), pixels.height()));
      if (!surface) return false;
      auto* k = surface->getCanvas();
      k->translate(float(-pixels.left()), float(-pixels.top()));
      k->concat(m);
      _drawBackgroundSkia(k, s, box);
      kept.image = surface->makeImageSnapshot();
      kept.key = key;
    }
    canvas->drawImageRect(kept.image, skRect(box), SkSamplingOptions());
    return true;
  }

  glint_rect _stackingVisualBounds()
  {
    glint_rect bounds = GetRECT();

    auto unionRect = [](const glint_rect& a, const glint_rect& b) {
      return glint_rect(std::min(a.L, b.L),
                   std::min(a.T, b.T),
                   std::max(a.R, b.R),
                   std::max(a.B, b.B));
    };

    auto visit = [&](auto&& self, glint_element* node) -> void {
      if (!node) return;

      node->EnsureFilterPad();
      bounds = unionRect(bounds, node->GetRECT());

      const bool clipsDescendants = (node->computedStyle.overflowX != "visible" ||
                                     node->computedStyle.overflowY != "visible");
      if (clipsDescendants) return;

      for (const auto& child : node->mChildren)
      {
        auto* c = child.get();
        if (!c || c == node->mScrollbarV || c == node->mScrollbarH || c == node->mScrollCorner)
          continue;
        self(self, c);
      }
    };

    visit(visit, this);
    return bounds;
  }

  /**
   * Canonical Skia text renderer. Called by both drawContent() and DrawContentToCanvas().
   * Handles font validation, selection highlights, nowrap, greedy word-wrap, and
   * correct baseline positioning via SkFontMetrics.
   */
  void _renderText(SkCanvas* canvas)
  {
    if (!canvas || innerText.empty()) return;

    const std::string& displayText = innerText;
    const sk_color     displayCol  = computedStyle.color;

    // Selection highlights rendered under text:
    if (mSelStart >= 0 && mSelStart != mSelEnd)
      _txtDrawSelectionHighlights(canvas);

    const float sz = computedStyle.fontSize.toFloat() > 0.f ? computedStyle.fontSize.toFloat() : 12.f;
    const glint_rect r  = getContent();
    SkFont  font = skFont(sz,
                          computedStyle.fontFamily.c_str(),
                          computedStyle.fontWeight,
                          computedStyle.fontStyle.c_str());
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(skColor(ApplyOpacity(displayCol.value, computedStyle.opacity)));

    // Ink-box metrics: measure the actual glyph bounds of the first (or only) line.
    // bounds.top() is the distance from the baseline to the topmost rendered pixel
    // (negative = above baseline). Using this eliminates the phantom gap that appears
    // between fAscent (typographic max) and the real glyph tops of capital letters.
    SkFontMetrics metrics;
    font.getMetrics(&metrics);
    const auto renderLines = _buildRenderLines(font);
    if (renderLines.empty()) return;

    SkRect _inkB;
    font.measureText(renderLines[0].text.c_str(), renderLines[0].text.size(), SkTextEncoding::kUTF8, &_inkB);

    // Generic block text in Chrome starts at the first line box near the top of
    // the content box. glint intentionally does not expose a nonstandard
    // block-text vertical-alignment property here.
    for (const auto& line : renderLines) {
      if (!line.text.empty()) {
        const float x = line.x;
        const float y = line.drawBaselineY;
        glint_text_style::draw(canvas, line.text, x, y, font, paint, computedStyle);
        {
          const std::string& td = computedStyle.textDecoration;
          const bool doStrike    = td == "line-through" || td == "underline line-through" || td == "line-through underline";
          const bool doUnderline = td == "underline"    || td == "underline line-through" || td == "line-through underline";
          if (doStrike || doUnderline)
          {
            const float lineAdv = line.width;
            SkPaint lp; lp.setAntiAlias(true); lp.setColor(paint.getColor()); lp.setStyle(SkPaint::kStroke_Style);
            if (doStrike) {
              lp.setStrokeWidth(std::max(0.5f, sz / 14.f));
              const float ly = y + (metrics.fStrikeoutPosition != 0.f ? metrics.fStrikeoutPosition : -metrics.fXHeight * 0.5f);
              canvas->drawLine(x, ly, x + lineAdv, ly, lp);
            }
            if (doUnderline) {
              const float thickness = std::max(1.f, std::round(metrics.fUnderlineThickness > 0.f ? metrics.fUnderlineThickness : std::max(1.f, sz / 14.f)));
              lp.setStrokeWidth(thickness);
              const float rawLy = y + (metrics.fUnderlinePosition != 0.f ? metrics.fUnderlinePosition : sz * 0.08f);
              const float ly = std::floor(rawLy) + 0.5f;
              canvas->drawLine(x, ly, x + lineAdv, ly, lp);
            }
          }
        }
      }
    }
  }

  /** Content drawing hook for the SkCanvas path. Override in subclasses.
   *  Base implementation delegates to _renderText(). */
  virtual void DrawContentToCanvas(SkCanvas* canvas)
  {
    _renderText(canvas);
  }

  /**
   * Full render traversal using raw Skia.
   * Draws background, then content, then recurses into children.
   * Override in subclasses that use non-standard draw order (e.g. glint_button).
   */
  void _drawToCanvasImpl(SkCanvas* canvas, bool tickSelf, bool _skipStacking = false,
                         bool _skipSelfFilter = false)
  {
    if (tickSelf)
    {
      tickTransitions();
      ++glint_perf().elementsDrawn;
    }

    if (computedStyle.display == "none") return;

    EnsureFilterPad();
    // The stacking bounds walk the whole subtree; only the transform /
    // opacity / blend / isolation layer paths below read them, so skip the
    // walk when none of those can apply (this check is a superset of theirs).
    const bool _mayNeedStackBounds = !_skipStacking
      && ((!computedStyle.transform.empty() && computedStyle.transform != "none")
          || static_cast<float>(computedStyle.opacity) < 0.9999f
          || (!computedStyle.mixBlendMode.empty() && computedStyle.mixBlendMode != "normal")
          || computedStyle.isolation == "isolate");
    const glint_rect _stackBounds = _mayNeedStackBounds ? _stackingVisualBounds() : mRect;
    const glint_rect _expandedRECT = mRect;
    if (mFilterPad > 0.f) mRect = mPaintRECT;

    const glint_rect _cpr = GetPaintRECT();
    const SkM44 _cmat = _skipStacking ? SkM44{} : computedStyle.ResolveTransformMatrix(_cpr.W(), _cpr.H(), _cpr.MW(), _cpr.MH());
    const bool hasTransform = !_skipStacking && !(_cmat == SkM44{});
    const float _selfOpacity = _skipStacking ? 1.0f : static_cast<float>(computedStyle.opacity);
    const bool _needsOpacityLayer = !_skipStacking && (_selfOpacity < 0.9999f);
    const SkBlendMode _selfBlendMode  = _skipStacking ? SkBlendMode::kSrcOver : glint_css_blend_mode(computedStyle.mixBlendMode);
    const bool _needsBlendLayer       = !_skipStacking && (_selfBlendMode != SkBlendMode::kSrcOver);
    const bool _needsIsolationLayer   = !_skipStacking && (computedStyle.isolation == "isolate");
    const bool _hasSelfFilterStyle = !computedStyle.filter.empty() && computedStyle.filter != "none";
    const bool _hasSelfBackdropFilterStyle = !computedStyle.backdropFilter.empty() && computedStyle.backdropFilter != "none";
    const bool _hasSelfMaskStyle = !computedStyle.mask.empty() && computedStyle.mask != "none";
    const bool _hasRenderableChildren = std::any_of(mChildren.begin(), mChildren.end(), [&](const auto& child) {
      const auto* c = child.get();
      return c && c != mScrollbarV && c != mScrollbarH && c != mScrollCorner;
    });
    _ShaderParseResult _bdParsedDTC, _fParsedDTC;
    if (_hasSelfBackdropFilterStyle)
      _bdParsedDTC = _parseFilter(computedStyle.backdropFilter);
    if (_hasSelfFilterStyle)
      _fParsedDTC  = _parseFilter(computedStyle.filter);

    const bool _hasBackdropShadersDTC = !_bdParsedDTC.shaderIds.empty();
    const bool _hasFilterShadersDTC = !_fParsedDTC.shaderIds.empty();
    const bool _hasBackdropFilterDTC = !_bdParsedDTC.css.empty();
    const bool _hasFilterDTC = !_skipSelfFilter && !_fParsedDTC.css.empty();
    const float _filterExpansionDTC = _hasFilterDTC
      ? glint_filter::ComputeExpansion(_fParsedDTC.css)
      : 0.f;

    // ── CSS transform + opacity stacking context ──────────────────────────────────
    // Chrome creates a compositing layer whenever transform != identity OR opacity < 1.
    // The entire subtree (element + all descendants) is drawn into an offscreen surface
    // at natural coordinates, then that surface is composited back with the transform
    // and/or opacity applied as a unit.
    //
    // Naive approach (concat CTM then draw children at absolute mRect coords) breaks
    // because absolute child coordinates do not scale relative to the parent's local
    // origin — they scale from the screen origin, so children appear to fly away.
    //
    // Correct approach:
    //   1. Open a saveLayer bounded by the element's UNTRANSFORMED paint rect.
    //   2. Inside the layer, reset the canvas translation so all drawing happens
    //      in the element's local space (origin = element's top-left corner).
    //   3. Draw self + children using local-space coords (mRect − local origin).
    //      → We re-use _drawToCanvasImpl with a translated canvas so the existing
    //        absolute-rect draw calls become local-space automatically.
    //   4. restore() composites the layer onto the parent with the transform matrix
    //      and opacity paint already recorded in the saveLayer.
    //
    // When NEITHER transform nor opacity nor blend mode nor isolation is active we fall through to the fast path.
    if (hasTransform || _needsOpacityLayer || _needsBlendLayer || _needsIsolationLayer)
    {
      if (!hasTransform
          && _needsOpacityLayer
          && !_needsBlendLayer
          && !_needsIsolationLayer
          && (_hasBackdropFilterDTC || _hasBackdropShadersDTC))
      {
        render_timing_scope _timingScope(render_timing_bucket::backdrop);
        SkPaint _compPaint;
        _compPaint.setAlphaf(_selfOpacity);
        // The layer starts as a copy of the backdrop so the element's
        // backdrop-filter has pixels to filter. An identity backdrop filter
        // does that like kInitWithPrevious would, but makes Skia copy just the
        // layer's area instead of the whole target surface. The layer then
        // spans the clip (Skia ignores the bounds hint once prior content is
        // filtered), so clip it to the element's stacking bounds plus the
        // distance the backdrop-filter samples beyond them (it reads this
        // layer). Backdrop shaders may sample anywhere: no clip for them.
        const SkRect _stackRect = skRect(_stackBounds);
        canvas->save();
        if (!_hasBackdropShadersDTC)
        {
          const float _reach = glint_filter::ComputeExpansion(_bdParsedDTC.css) + 1.f;
          canvas->clipRect(SkRect::Make(_stackRect.makeOutset(_reach, _reach).roundOut()));
        }
        static const sk_sp<SkImageFilter> sIdentityBackdrop = SkImageFilters::Offset(0.f, 0.f, nullptr);
        SkCanvas::SaveLayerRec _backdropOpacityRec(&_stackRect, &_compPaint, sIdentityBackdrop.get(), 0);
        canvas->saveLayer(_backdropOpacityRec);
        _drawToCanvasImpl(canvas, false, true, _skipSelfFilter);
        canvas->restore();
        canvas->restore();
        if (mFilterPad > 0.f) mRect = _expandedRECT;
        return;
      }

      if (hasTransform
          && !_hasRenderableChildren
          && !_hasSelfBackdropFilterStyle
          && !_hasSelfMaskStyle
          && !_hasBackdropShadersDTC
          && !_hasFilterShadersDTC
          && (!_hasFilterDTC || _filterExpansionDTC <= 0.001f))
      {
        render_timing_scope _timingScope(render_timing_bucket::transform_direct);
        auto _directFilter = _hasFilterDTC ? glint_filter::Build(_fParsedDTC.css) : nullptr;

        canvas->save();
        canvas->concat(_cmat);

        if (_needsBlendLayer && !_needsIsolationLayer)
        {
          // Same as the untransformed mix-blend-mode path below.
          canvas->clipRRect(_makeSkRRect(_cpr, computedStyle), SkClipOp::kIntersect, true);

          SkPaint _blendPaint;
          _blendPaint.setAlphaf(_selfOpacity);
          _blendPaint.setBlendMode(_selfBlendMode);
          if (_directFilter)
            _blendPaint.setImageFilter(std::move(_directFilter));
          canvas->saveLayer(nullptr, &_blendPaint);
          _drawToCanvasImpl(canvas, false, true, true);
          canvas->restore();
          canvas->restore();
          if (mFilterPad > 0.f) mRect = _expandedRECT;
          return;
        }

        SkPaint _compPaint;
        _compPaint.setAlphaf(_selfOpacity);
        _compPaint.setBlendMode(_selfBlendMode);
        if (_directFilter)
          _compPaint.setImageFilter(std::move(_directFilter));
        // Sized to what the element paints, in its untransformed coordinates
        // (unbounded, the layer spans the clip: a window-sized layer per
        // frame for a small rotating box).
        SkRect _localBounds;
        glint_rect _lb;
        const bool _bounded = sUsePaintBounds && _computePaintBounds(_lb, /*local=*/true);
        if (_bounded) _localBounds = SkRect::MakeLTRB(_lb.L - 2.f, _lb.T - 2.f, _lb.R + 2.f, _lb.B + 2.f);
        canvas->saveLayer(_bounded ? &_localBounds : nullptr, &_compPaint);
        _drawToCanvasImpl(canvas, false, true, true);
        canvas->restore();
        canvas->restore();
        if (mFilterPad > 0.f) mRect = _expandedRECT;
        return;
      }

      // ── Pure transform (no opacity layer needed) ────────────────────────────
      // Match Chrome's paint-then-composite model: rasterise the subtree into an
      // offscreen surface at natural (untransformed) coordinates, then drawImage
      // back with the transform and bilinear sampling.  drawImage through an
      // SkM44 perspective CTM performs perspective-correct texture coordinate
      // interpolation (W-div per pixel), giving smooth resampling in the interior.
      // The offscreen approach also isolates the subtree so individual draw-call
      // AA flags do not affect the composite boundary.
      if (hasTransform && !_needsOpacityLayer && !_needsBlendLayer && !_needsIsolationLayer)
      {
        if (!_hasSelfBackdropFilterStyle
            && !_hasSelfMaskStyle
            && !_hasBackdropShadersDTC
            && !_hasFilterShadersDTC
            && (!_hasFilterDTC || _filterExpansionDTC <= 0.001f))
        {
          render_timing_scope _timingScope(render_timing_bucket::transform_direct);
          canvas->save();
          canvas->concat(_cmat);
          if (_hasFilterDTC)
          {
            auto _filter = glint_filter::Build(_fParsedDTC.css);
            if (_filter)
            {
              SkPaint _directPaint;
              _directPaint.setAntiAlias(true);
              _directPaint.setImageFilter(std::move(_filter));
              canvas->saveLayer(nullptr, &_directPaint);
              _drawToCanvasImpl(canvas, false, true, true);
              canvas->restore();
            }
            else
            {
              _drawToCanvasImpl(canvas, false, true, _skipSelfFilter);
            }
          }
          else
          {
            _drawToCanvasImpl(canvas, false, true, _skipSelfFilter);
          }
          canvas->restore();
          if (mFilterPad > 0.f) mRect = _expandedRECT;
          return;
        }

        render_timing_scope _timingScope(render_timing_bucket::transform_offscreen);
        // At device pixels, or a transformed subtree is scaled up and soft on 2x screens.
        const float _ods = std::min(4.f, glint_device_scale(canvas));
        const int _ow = std::max(1, static_cast<int>(std::ceil(_stackBounds.W() * _ods)));
        const int _oh = std::max(1, static_cast<int>(std::ceil(_stackBounds.H() * _ods)));
        // Prefer a GPU-backed surface so the subtree (including any blur filters)
        // is rendered entirely on the GPU.  Falls back to CPU raster if the canvas
        // does not expose a recording context (e.g. CPU-only build).
        auto _offscreen = canvas->makeSurface(SkImageInfo::MakeN32Premul(_ow, _oh));
        if (!_offscreen)
          _offscreen = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(_ow, _oh));
        if (_offscreen)
        {
          SkCanvas* _oc = _offscreen->getCanvas();
          _oc->scale(_ods, _ods);
          _oc->translate(-_stackBounds.L, -_stackBounds.T);
          _drawToCanvasImpl(_oc, false, true, _skipSelfFilter);
          sk_sp<SkImage> _img = _offscreen->makeImageSnapshot();
          // Pass a paint with setAntiAlias(true) so Skia's CPU raster
          // scan-converter uses AntiFillPath for the projected quad boundary.
          SkPaint _imgPaint;
          _imgPaint.setAntiAlias(true);
          canvas->save();
          canvas->concat(_cmat);
            canvas->drawImageRect(_img, SkRect::MakeXYWH(_stackBounds.L, _stackBounds.T, _img->width() / _ods, _img->height() / _ods),
              SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kNone),
              &_imgPaint);
          canvas->restore();
        }
        else
        {
          // Fallback: direct draw
          canvas->save();
          canvas->concat(_cmat);
          _drawToCanvasImpl(canvas, false, true, _skipSelfFilter);
          canvas->restore();
        }
        return;
      }

      // ── Transform + opacity: same offscreen-raster path as pure transform ────
      // Chrome model: rasterise the subtree at its natural (pre-transform) bounds,
      // then composite the resulting texture with the transform matrix and opacity
      // as post-steps.  This means filter:blur and other effects see the correct
      // pre-transform pixels regardless of the current transform value (even
      // scale(0)), and saveLayer is never opened on a CTM with scale≈0 (which
      // produces a degenerate zero-area layer in the Skia CPU raster path).
      if (hasTransform)
      {
        if (!_needsBlendLayer
            && !_needsIsolationLayer
            && !_hasSelfBackdropFilterStyle
            && !_hasSelfMaskStyle
            && !_hasBackdropShadersDTC
            && !_hasFilterShadersDTC
            && (!_hasFilterDTC || _filterExpansionDTC <= 0.001f))
        {
          render_timing_scope _timingScope(render_timing_bucket::transform_direct);
          canvas->save();
          canvas->concat(_cmat);
          SkPaint _directPaint;
          _directPaint.setAntiAlias(true);
          _directPaint.setAlphaf(_selfOpacity);
          _directPaint.setBlendMode(_selfBlendMode);
          if (_hasFilterDTC)
          {
            auto _filter = glint_filter::Build(_fParsedDTC.css);
            if (_filter)
              _directPaint.setImageFilter(std::move(_filter));
          }
          canvas->saveLayer(nullptr, &_directPaint);
          _drawToCanvasImpl(canvas, false, true, true);
          canvas->restore();
          canvas->restore();
          if (mFilterPad > 0.f) mRect = _expandedRECT;
          return;
        }

        render_timing_scope _timingScope(render_timing_bucket::transform_offscreen);
        // At device pixels, or a transformed subtree is scaled up and soft on 2x screens.
        const float _ods2 = std::min(4.f, glint_device_scale(canvas));
        const int _ow2 = std::max(1, static_cast<int>(std::ceil(_stackBounds.W() * _ods2)));
        const int _oh2 = std::max(1, static_cast<int>(std::ceil(_stackBounds.H() * _ods2)));
        auto _offscreen2 = canvas->makeSurface(SkImageInfo::MakeN32Premul(_ow2, _oh2));
        if (!_offscreen2)
          _offscreen2 = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(_ow2, _oh2));
        if (_offscreen2)
        {
          SkCanvas* _oc2 = _offscreen2->getCanvas();
          _oc2->scale(_ods2, _ods2);
          _oc2->translate(-_stackBounds.L, -_stackBounds.T);
          _drawToCanvasImpl(_oc2, false, true, _skipSelfFilter);
          sk_sp<SkImage> _img2 = _offscreen2->makeImageSnapshot();
          SkPaint _imgPaint2;
          _imgPaint2.setAntiAlias(true);
          _imgPaint2.setAlphaf(_selfOpacity);
          _imgPaint2.setBlendMode(_selfBlendMode);
          canvas->save();
          canvas->concat(_cmat);
            canvas->drawImageRect(_img2, SkRect::MakeXYWH(_stackBounds.L, _stackBounds.T, _img2->width() / _ods2, _img2->height() / _ods2),
              SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kNone),
              &_imgPaint2);
          canvas->restore();
        }
        else
        {
          // Fallback: direct draw with saveLayer for opacity
          canvas->save();
          canvas->concat(_cmat);
          SkPaint _fbPaint;
          _fbPaint.setAlphaf(_selfOpacity);
          _fbPaint.setBlendMode(_selfBlendMode);
          canvas->saveLayer(nullptr, &_fbPaint);
          _drawToCanvasImpl(canvas, false, true, _skipSelfFilter);
          canvas->restore();
          canvas->restore();
        }
        return;
      }

      // ── Opacity / blend-mode / isolation only (no transform) ─────────────────
      // Pure mix-blend-mode: flatten the subtree into a layer clipped to the
      // element and blend it onto what is already drawn when it is restored;
      // Skia reads just the pixels under the element for that. (No layer
      // initialised from the backdrop: Skia snapshots the whole target surface
      // for one, a window-sized GPU copy per blended element per frame.)
      if (_needsBlendLayer && !_needsIsolationLayer)
      {
        canvas->save();
        canvas->clipRRect(_makeSkRRect(_cpr, computedStyle), SkClipOp::kIntersect, true);

        SkPaint _blendPaint;
        _blendPaint.setAlphaf(_selfOpacity);
        _blendPaint.setBlendMode(_selfBlendMode);
        if (_hasFilterDTC)
        {
          auto _filter = glint_filter::Build(_fParsedDTC.css);
          if (_filter)
            _blendPaint.setImageFilter(std::move(_filter));
        }
        canvas->saveLayer(nullptr, &_blendPaint);
        _drawToCanvasImpl(canvas, false, true, true);
        canvas->restore();
        canvas->restore();
        return;
      }

      SkPaint _compPaint;
      _compPaint.setAlphaf(_selfOpacity);
      _compPaint.setBlendMode(_selfBlendMode);
      // Size the group layer to what the subtree actually paints instead of
      // the whole clip (a full-window layer per fading element otherwise).
      // Every CSS blend mode leaves the backdrop unchanged where the layer is
      // transparent, so this holds for mix-blend-mode groups too. Unbounded
      // subtrees keep nullptr.
      SkRect _layerBounds;
      const SkRect* _layerBoundsPtr = nullptr;
      glint_rect _pb;
      if (sUsePaintBounds && _paintBounds(_pb))
      {
        _layerBounds = SkRect::MakeLTRB(_pb.L - 2.f, _pb.T - 2.f, _pb.R + 2.f, _pb.B + 2.f);
        _layerBoundsPtr = &_layerBounds;
      }
      canvas->saveLayer(_layerBoundsPtr, &_compPaint);
      _drawToCanvasImpl(canvas, false, true, _skipSelfFilter);
      canvas->restore();
      if (mFilterPad > 0.f) mRect = _expandedRECT;
      return;
    }

    // clip-path: in the element's own space, inside any transform and opacity.
    const SkAutoCanvasRestore _clipRestore(canvas, !computedStyle.clipPath.empty());
    if (SkPath _clip; _clipShape(_clip)) canvas->clipPath(_clip, true);

    const bool _hasMask = !computedStyle.mask.empty() && computedStyle.mask != "none";

    // ── CSS mask: open an offscreen layer for the entire element paint ───────────
    // The mask is applied after the element content is drawn. This preserves the
    // previously stable standalone composition order while the mask+filter
    // semantics are investigated further.
    // The layer is sized to what the element paints: unbounded, it spans the
    // whole clip (the window), and the mask's layer below with it. When that
    // isn't known, the border box: mask-clip (border-box unless no-clip)
    // clears everything outside it anyway.
    if (_hasMask)
    {
      SkRect _maskLayerBounds;
      glint_rect _pb;
      bool _bounded = sUsePaintBounds && _paintBounds(_pb);
      if (!_bounded && computedStyle.maskClip.find("no-clip") == std::string::npos)
      {
        _pb = GetRECT();
        _bounded = true;
      }
      if (_bounded) _maskLayerBounds = SkRect::MakeLTRB(_pb.L - 2.f, _pb.T - 2.f, _pb.R + 2.f, _pb.B + 2.f);
      canvas->saveLayer(_bounded ? &_maskLayerBounds : nullptr, nullptr);
    }

    float _simpleBlurSigma = 0.f;
    const bool _isSimpleBlurOnly = _hasFilterDTC && glint_filter::ParseSingleBlur(_fParsedDTC.css, &_simpleBlurSigma);
    const bool _canDrawDirectBlurredBackground = _isSimpleBlurOnly
      && !_hasBackdropFilterDTC
      && !_hasMask
      && !_hasBackdropShadersDTC
      && !_hasFilterShadersDTC
      && !_hasRenderableChildren
      && innerText.empty()
      && computedStyle.backgroundGradient.empty()
      && (computedStyle.backgroundLayers.empty() || computedStyle.backgroundLayers == "none")
      && computedStyle.backgroundImage.empty();

    if (_canDrawDirectBlurredBackground)
    {
      const glint_color _bgColor = ApplyOpacity(computedStyle.backgroundColor, computedStyle.opacity);
      if (_bgColor.A > 0)
      {
        SkPaint _blurPaint;
        _blurPaint.setAntiAlias(true);
        _blurPaint.setColor(skColor(_bgColor));
        if (_simpleBlurSigma > 0.f)
          _blurPaint.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle,
                                                          std::max(0.001f, _simpleBlurSigma)));
        canvas->drawRRect(_makeSkRRect(_cpr, computedStyle), _blurPaint);
      }

      if (mFilterPad > 0.f) mRect = _expandedRECT;
      return;
    }

    const bool _canCompositeFilterInPlace = !_skipSelfFilter
      && _hasFilterDTC
      && !_hasBackdropFilterDTC
      && !_hasMask
      && !_hasBackdropShadersDTC
      && !_hasFilterShadersDTC
      && _filterExpansionDTC <= 0.001f;

    if (_canCompositeFilterInPlace)
    {
      render_timing_scope _timingScope(render_timing_bucket::filter_in_place);
      auto _filter = glint_filter::Build(_fParsedDTC.css);
      if (_filter)
      {
        SkPaint _filterPaint;
        _filterPaint.setImageFilter(std::move(_filter));
        _filterPaint.setAntiAlias(true);
        const SkRect _filterRect = skRect(_cpr);
        canvas->saveLayer(&_filterRect, &_filterPaint);
        _drawToCanvasImpl(canvas, false, _skipStacking, true);
        canvas->restore();

        if (mFilterPad > 0.f) mRect = _expandedRECT;
        return;
      }
    }

    const bool _canCompositeFilterOffscreen = !_skipSelfFilter
      && _hasFilterDTC
      && !_hasBackdropFilterDTC
      && !_hasMask
      && !_hasBackdropShadersDTC
      && !_hasFilterShadersDTC
      && _filterExpansionDTC > 0.001f;

    if (_canCompositeFilterOffscreen)
    {
      render_timing_scope _timingScope(render_timing_bucket::filter_offscreen);
      auto _filter = glint_filter::Build(_fParsedDTC.css);
      const float _fp = _filterExpansionDTC;
      const int _ow = std::max(1, static_cast<int>(std::ceil(_cpr.W() + 2.f * _fp)));
      const int _oh = std::max(1, static_cast<int>(std::ceil(_cpr.H() + 2.f * _fp)));
      auto _offscreen = canvas->makeSurface(SkImageInfo::MakeN32Premul(_ow, _oh));
      if (!_offscreen)
        _offscreen = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(_ow, _oh));
      if (_offscreen && _filter)
      {
        SkCanvas* _oc = _offscreen->getCanvas();
        _oc->clear(SK_ColorTRANSPARENT);
        _oc->translate(-_cpr.L + _fp, -_cpr.T + _fp);
        _drawToCanvasImpl(_oc, false, _skipStacking, true);

        sk_sp<SkImage> _img = _offscreen->makeImageSnapshot();
        SkPaint _filterPaint;
        _filterPaint.setImageFilter(std::move(_filter));
        _filterPaint.setAntiAlias(true);
        canvas->drawImage(_img.get(), _cpr.L - _fp, _cpr.T - _fp,
                          SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kNone),
                          &_filterPaint);

        if (mFilterPad > 0.f) mRect = _expandedRECT;
        return;
      }
    }

    std::unique_ptr<render_timing_scope> _backdropTimingScope;

    // CSS paint model: backdrop-filter samples the canvas pixels BEHIND this element,
    // so its layer must be opened first (outermost), before the self-filter layer.
    // Opening the self-filter saveLayer first would give backdrop-filter an empty
    // layer to sample from, producing no visible effect.
    for (auto& _shId : _bdParsedDTC.shaderIds) {
      auto _shIt = shaders.find(_shId);
      if (_shIt != shaders.end() && _shIt->second && _shIt->second->isBackdrop) {
        _shIt->second->mDpr = _getRootDpr();
        _shIt->second->beginBackdropLayer(canvas, mPaintRECT, computedStyle);
      }
    }
    if (_hasBackdropFilterDTC)
    {
      _backdropTimingScope = std::make_unique<render_timing_scope>(render_timing_bucket::backdrop);
      // Closed again at once: the clip to the box is for what lies behind it,
      // not for the element's own shadow, outline and overflowing children.
      const int _saves = canvas->getSaveCount();
      glint_filter::BeginBackdropLayer(canvas, mPaintRECT, computedStyle, _bdParsedDTC.css);
      if (canvas->getSaveCount() > _saves)
      {
        // Changes nothing, but a recording leaves out a layer without a draw.
        SkPaint keep;
        keep.setBlendMode(SkBlendMode::kDstIn);
        canvas->drawPaint(keep);
      }
      canvas->restoreToCount(_saves);
    }

    // Self-filter layer opens INSIDE the backdrop layer (correct LIFO nesting).
    if (_hasFilterDTC) glint_filter::BeginLayer(canvas, mPaintRECT, _fParsedDTC.css);

    // Draw non-backdrop (bg) shaders as the background layer, before content.
    for (auto& _shId : _fParsedDTC.shaderIds) {
      auto _shIt = shaders.find(_shId);
      if (_shIt != shaders.end() && _shIt->second && !_shIt->second->isBackdrop)
        _shIt->second->drawDirect(canvas, mPaintRECT);
    }

    {
      render_timing_scope _timingScope(render_timing_bucket::self_paint);
      DrawBackgroundToCanvas(canvas);

      // Border draws after background, before content/children (CSS paint order).
      // Children that overflow via transform may paint on top — this is correct per spec.
    {
      const glint_element* legend = _borderLegend(*this);
      if (legend) { canvas->save(); canvas->clipRect(skRect(legend->GetPaintRECT()), SkClipOp::kDifference, false); }
      _drawBorderSkia(canvas, computedStyle, _decoratedBox());
      if (legend) canvas->restore();
      _drawOutline(canvas, computedStyle, _decoratedBox());
    }
    }

    // overflow clip + scroll translation (mirrors Draw() / Skia path).
    const bool _clipContent   = (computedStyle.overflowX != "visible" || computedStyle.overflowY != "visible");
    const bool _hasScrollBars = (mScrollbarV || mScrollbarH || mScrollCorner);

    if (_clipContent)
    {
      canvas->save();
      const glint_rect clip = _hasScrollBars ? _getContentClipRect() : GetPaintRECT();
      {
        auto _cr = computedStyle.resolveCornerRadii(clip.W(), clip.H());
        if (_cr[0]>0.f || _cr[1]>0.f || _cr[2]>0.f || _cr[3]>0.f)
        {
          SkVector _ck[4] = {{_cr[0],_cr[0]},{_cr[1],_cr[1]},{_cr[2],_cr[2]},{_cr[3],_cr[3]}};
          SkRRect rr; rr.setRectRadii(SkRect::MakeLTRB(clip.L, clip.T, clip.R, clip.B), _ck);
          canvas->clipRRect(rr, true);
        }
        else
        {
          canvas->clipRect(SkRect::MakeLTRB(clip.L, clip.T, clip.R, clip.B));
        }
      }

      if (mScrollLeft != 0.f || mScrollTop != 0.f)
        canvas->translate(-mScrollLeft, -mScrollTop);
    }

    // Fast path: most parents have all children at zIndex 0 (e.g. labels in
    // text content). Skip the sort vector entirely and walk mChildren directly.
    // computedStyle.zIndex is kept fresh by tickTransitionsAll() which runs
    // before draw.
    if (!_hasSpecialDirectChildPaintOrder())
    {
      {
        render_timing_scope _timingScope(render_timing_bucket::content);
        DrawContentToCanvas(canvas);
      }

      {
        render_timing_scope _timingScope(render_timing_bucket::children);
        for (auto& child : mChildren)
        {
          auto* c = child.get();
          if (c == mScrollbarV || c == mScrollbarH || c == mScrollCorner) continue;
          _drawChildTimed(c, canvas);
        }
      }
    }
    else
    {
      std::vector<glint_element*> _negativeChildren;
      std::vector<glint_element*> _normalChildren;
      std::vector<glint_element*> _zeroChildren;
      std::vector<glint_element*> _positiveChildren;
      std::vector<glint_element*> _overlayChildren;
      _collectDirectChildPaintOrder(
        _negativeChildren, _normalChildren, _zeroChildren, _positiveChildren, _overlayChildren);

      {
        render_timing_scope _timingScope(render_timing_bucket::children);
        for (auto* child : _negativeChildren)
        {
          _drawChildTimed(child, canvas);
        }
      }

      {
        render_timing_scope _timingScope(render_timing_bucket::content);
        DrawContentToCanvas(canvas);
      }

      {
        render_timing_scope _timingScope(render_timing_bucket::children);
        for (auto* child : _normalChildren)
        {
          _drawChildTimed(child, canvas);
        }

        for (auto* child : _zeroChildren)
        {
          _drawChildTimed(child, canvas);
        }

        for (auto* child : _positiveChildren)
        {
          _drawChildTimed(child, canvas);
        }

        for (auto* child : _overlayChildren)
        {
          _drawChildTimed(child, canvas);
        }
      }
    }

    if (_clipContent) canvas->restore();

    // Close in LIFO order: self-filter (innermost) before backdrop (outermost).
    if (_hasFilterDTC) glint_filter::EndLayer(canvas);

    _backdropTimingScope.reset();
    // Close backdrop shader layers in REVERSE order.
    for (auto _shIt2 = _bdParsedDTC.shaderIds.rbegin(); _shIt2 != _bdParsedDTC.shaderIds.rend(); ++_shIt2) {
      auto _shSit = shaders.find(*_shIt2);
      if (_shSit != shaders.end() && _shSit->second && _shSit->second->isBackdrop)
        _shSit->second->endBackdropLayer(canvas);
    }

    // CSS parity: border-radius shapes the source paint, filter composites that
    // rounded source, and mask applies afterward to the filtered result.
    if (_hasMask)
    {
      render_timing_scope _timingScope(render_timing_bucket::mask);

      // Resolve the canonical origin box once (used for both shader bounds and
      // cache keying). For multi-layer masks, layers can override `origin` per
      // layer — those layers are not common in the demo and still benefit from
      // the parsed-layer cache; only the gradient shader cache is keyed on
      // this box. Layers that override origin will fall through to a per-frame
      // shader rebuild via the box compare in the loop below.
      glint_rect _maskCacheBox;
      {
        const glint_mask_layer _probe;  // default origin = "border-box"
        _maskCacheBox = _maskBoxRect(_probe.origin);
      }

      // Reuse parsed layers + gradient shaders when none of the mask-* style
      // strings nor the origin box have changed since the last paint.
      const bool _maskCacheHit =
            mMaskCacheValid
        && mMaskCacheMask      == computedStyle.mask
        && mMaskCacheMode      == computedStyle.maskMode
        && mMaskCachePosition  == computedStyle.maskPosition
        && mMaskCacheSize      == computedStyle.maskSize
        && mMaskCacheRepeat    == computedStyle.maskRepeat
        && mMaskCacheOrigin    == computedStyle.maskOrigin
        && mMaskCacheClip      == computedStyle.maskClip
        && mMaskCacheComposite == computedStyle.maskComposite
        && mMaskCacheBoxL      == _maskCacheBox.L
        && mMaskCacheBoxT      == _maskCacheBox.T
        && mMaskCacheBoxR      == _maskCacheBox.R
        && mMaskCacheBoxB      == _maskCacheBox.B;

      if (!_maskCacheHit)
      {
        mMaskCacheLayers   = glint_parse_mask_layers(computedStyle);
        mMaskCacheShaders.assign(mMaskCacheLayers.size(), sk_sp<SkShader>{});
        for (size_t _i = 0; _i < mMaskCacheLayers.size(); ++_i)
        {
          const auto& _ml = mMaskCacheLayers[_i];
          if (_ml.type == glint_mask_layer::GRADIENT)
          {
            const glint_rect _ob = _maskBoxRect(_ml.origin);
            mMaskCacheShaders[_i] = glint_mask_gradient_shader(_ml, _ob);
          }
        }
        mMaskCacheMask      = computedStyle.mask;
        mMaskCacheMode      = computedStyle.maskMode;
        mMaskCachePosition  = computedStyle.maskPosition;
        mMaskCacheSize      = computedStyle.maskSize;
        mMaskCacheRepeat    = computedStyle.maskRepeat;
        mMaskCacheOrigin    = computedStyle.maskOrigin;
        mMaskCacheClip      = computedStyle.maskClip;
        mMaskCacheComposite = computedStyle.maskComposite;
        mMaskCacheBoxL      = _maskCacheBox.L;
        mMaskCacheBoxT      = _maskCacheBox.T;
        mMaskCacheBoxR      = _maskCacheBox.R;
        mMaskCacheBoxB      = _maskCacheBox.B;
        mMaskCacheValid     = true;
      }

      const auto& _maskLayers = mMaskCacheLayers;

      SkPaint _dstInPaint;
      _dstInPaint.setBlendMode(SkBlendMode::kDstIn);
      canvas->saveLayer(nullptr, &_dstInPaint);

      bool _firstMaskLayer = true;
      for (size_t _li = 0; _li < _maskLayers.size(); ++_li)
      {
        const auto& _ml = _maskLayers[_li];
        const glint_rect _maskOriginBox = _maskBoxRect(_ml.origin);
        sk_sp<SkShader> _mShader;
        sk_sp<SkImage>  _mImg;
        SkISize         _mIntrinsic = SkISize::MakeEmpty();   // URL_IMAGE: the img's own size

        if (_ml.type == glint_mask_layer::GRADIENT)
        {
          _mShader = mMaskCacheShaders[_li];
          // Origin box mismatch (rare — happens when a layer overrides `origin`
          // and the cache was keyed on default). Rebuild the shader for this
          // layer only without invalidating the parsed layer vector.
          if (!_mShader)
            _mShader = glint_mask_gradient_shader(_ml, _maskOriginBox);
        }
        else if (_ml.type == glint_mask_layer::URL_ELEMENT_ID)
        {
          glint_element* _mSrc = findMaskSourceElement(_ml.urlTarget);
          if (_mSrc && _mSrc != this)
          {
            const int _mW = std::max(1, static_cast<int>(std::ceil(_maskOriginBox.W())));
            const int _mH = std::max(1, static_cast<int>(std::ceil(_maskOriginBox.H())));
            auto _mSurf = canvas->makeSurface(SkImageInfo::MakeN32Premul(_mW, _mH));
            if (!_mSurf)
              _mSurf = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(_mW, _mH));
            if (_mSurf)
            {
              SkCanvas* _mc = _mSurf->getCanvas();
              _mc->clear(SK_ColorTRANSPARENT);
              _mc->translate(-_maskOriginBox.L, -_maskOriginBox.T);
              _mSrc->DrawToCanvas(_mc);
              _mImg = _mSurf->makeImageSnapshot();
            }
          }
        }
        else if (_ml.type == glint_mask_layer::URL_SVG_FILE ||
                 _ml.type == glint_mask_layer::URL_SVG_FILE_ID)
        {
          auto _dom = glint_load_svg_dom(_ml.urlTarget, _getOnRequest(), this, _getNetworkLog());
          if (_dom)
          {
            // Rasterized at device pixels and placed at the box's CSS size, or
            // it is scaled up and soft on a 2x screen.
            const int _mW = std::max(1, static_cast<int>(std::ceil(_maskOriginBox.W())));
            const int _mH = std::max(1, static_cast<int>(std::ceil(_maskOriginBox.H())));
            const float _ds = glint_device_scale(canvas);
            const char* _fId = (_ml.type == glint_mask_layer::URL_SVG_FILE_ID)
                                ? _ml.urlFragId.c_str() : nullptr;
            _mImg = glint_rasterize_svg(_dom, std::max(1, static_cast<int>(std::ceil(_mW * _ds))),
                                        std::max(1, static_cast<int>(std::ceil(_mH * _ds))), _fId);
            _mIntrinsic = SkISize::Make(_mW, _mH);
          }
        }
        else if (_ml.type == glint_mask_layer::URL_IMAGE)
        {
          // Decoded at the size it is drawn at, in the background (the
          // element is masked out until then), like background images.
          _mIntrinsic = glint_img_intrinsic_size(_ml.urlTarget, _getOnRequest(), this, _getNetworkLog());
          const SkRect _need = glint_mask_image_dst_rect(_mIntrinsic, _maskOriginBox, _ml);
          const float _ds = glint_device_scale(canvas);
          _mImg = glint_load_image_for_size(_ml.urlTarget, _getOnRequest(), this, _getNetworkLog(), _mIntrinsic,
                                            _need.width() * _ds, _need.height() * _ds, _repaintWhenImageReady());
          mMaskImgRef = _mImg;   // shown: keeps it out of glint_trim_image_cache()
        }

        SkPaint _mp;
        _mp.setBlendMode(glint_mask_accum_blend_mode(_ml.composite, _firstMaskLayer));
        if (_ml.mode == "luminance")
          _mp.setColorFilter(glint_mask_luma_color_filter());

        canvas->save();
        _clipToMaskBox(canvas, _ml.clip);

        if (_mImg)
        {
          const SkRect _srcR = SkRect::MakeWH(static_cast<float>(_mImg->width()),
                                              static_cast<float>(_mImg->height()));
          const SkRect _dstR = glint_mask_image_dst_rect(_mIntrinsic.isEmpty() ? _mImg->dimensions() : _mIntrinsic,
                                                         _maskOriginBox, _ml);
          canvas->drawImageRect(_mImg, _srcR, _dstR,
                                SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear),
                                &_mp,
                                SkCanvas::kStrict_SrcRectConstraint);
        }
        else if (_mShader)
        {
          _mp.setShader(_mShader);
          canvas->drawPaint(_mp);
        }

        canvas->restore();
        _firstMaskLayer = false;
      }
      canvas->restore();
      canvas->restore();
    }

    if (mFilterPad > 0.f) mRect = _expandedRECT;
    // Keep redraws going while any shader is animated.
    for (auto& [_sid, _s] : shaders)
      if (_s && _s->animated) { setDirty(false); break; }

    // Draw scrollbar children in screen space.
    if (mScrollbarV) mScrollbarV->DrawToCanvas(canvas);
    if (mScrollbarH) mScrollbarH->DrawToCanvas(canvas);
    if (mScrollCorner) mScrollCorner->DrawToCanvas(canvas);

    // Focus ring, unless the page has its own outline — drawn inline at this element's z-order position (mirrors _drawImpl).
    if (mIsFocused && mAcceptsFocus && mTabStop && computedStyle.outline.empty() && _isFocusViaKeyboard())
    {
      const glint_rect _fr = GetPaintRECT();
      SkPaint _fp;
      _fp.setStyle(SkPaint::kStroke_Style);
      _fp.setColor(SkColorSetARGB(210, 74, 158, 255));
      _fp.setStrokeWidth(2.f);
      _fp.setAntiAlias(true);
      canvas->drawRect(SkRect::MakeLTRB(_fr.L, _fr.T, _fr.R, _fr.B), _fp);
    }

    if (_debugColorizeBorders())
    {
      glint_color bc = glint_debug::borderColorFor(this);
      SkPaint _dbgP;
      _dbgP.setStyle(SkPaint::kStroke_Style);
      _dbgP.setColor(skColor(bc));
      _dbgP.setStrokeWidth(1.0f);
      _dbgP.setAntiAlias(true);
      const glint_rect& _dbgR = mFilterPad > 0.f ? mPaintRECT : mRect;
      canvas->drawRect(SkRect::MakeLTRB(_dbgR.L, _dbgR.T, _dbgR.R, _dbgR.B), _dbgP);
    }

    // transform + opacity: handled at top of _drawToCanvasImpl via early-return layer path
  }

  virtual void DrawToCanvas(SkCanvas* canvas)
  {
    _drawToCanvasImpl(canvas, true);
  }

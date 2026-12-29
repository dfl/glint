#pragma once

/**
 * glint_css_apply.hpp
 * Declaration→glint_style property mapper.
 *
 * GlintCssApply::apply(decls, style) writes each parsed CSS declaration into
 * the corresponding glint_style field, following the same assignment API that
 * application code uses (so every shorthand proxy and unit-conversion path
 * in glint_style is exercised exactly as it is in hand-written code).
 *
 * Supported properties (CSS name ↔ glint_style field):
 *
 *   COLOR / BACKGROUND
 *     color                       ↔ color
 *     background-color            ↔ backgroundColor
 *     opacity                     ↔ opacity
 *     background                  ↔ background  (shorthand proxy)
 *     background-image          ↔ backgroundImageProp  (background-img: legacy alias)
 *     background-size             ↔ backgroundSize
 *     background-position         ↔ backgroundPosition
 *     background-repeat           ↔ backgroundRepeat
 *
 *   BORDER
 *     border                      ↔ border  (shorthand proxy)
 *     border-top / -right / …     ↔ borderTop / borderRight / …
 *     border-radius               ↔ borderRadius
 *     border-top-left-radius …    ↔ borderTopLeftRadius …
 *     border-style                ↔ borderStyle
 *     border-width                ↔ borderWidth  (shorthand proxy)
 *     border-top-width / …        ↔ borderTopWidth / …
 *     border-color                ↔ borderColor  (shorthand proxy)
 *     border-top-color / …        ↔ borderTopColor / …
 *     border-top-style / …        ↔ borderTopStyle / …
 *
 *   SVG STROKE
 *     stroke                      ↔ strokeColor
 *     stroke-dasharray            ↔ strokeDasharray
 *     stroke-dashoffset           ↔ strokeDashoffset
 *     stroke-linecap              ↔ strokeLinecap
 *     stroke-linejoin             ↔ strokeLinejoin
 *     stroke-miterlimit           ↔ strokeMiterlimit
 *     stroke-opacity              ↔ strokeOpacity
 *     stroke-width                ↔ strokeWidth
 *
 *   SHADOW (box-shadow)
 *     box-shadow                  ↔ shadowEnabled/Color/OffsetX/Y/Blur
 *
 *   TYPOGRAPHY
 *     font-size                   ↔ fontSize
 *     line-height                 ↔ lineHeight
 *     font-family                 ↔ fontFace
 *     font-weight                 ↔ fontWeight
 *     text-align                  ↔ textAlign
 *     vertical-align              ↔ verticalAlign
 *
 *   SPACING
 *     padding / padding-*         ↔ padding / paddingTop / …
 *     margin  / margin-*          ↔ margin  / marginTop  / …
 *
 *   SIZING & POSITIONING
 *     position                    ↔ position
 *     left / top / right / bottom ↔ left / top / right / bottom
 *     width / height              ↔ width / height
 *     min-width / max-width       ↔ minWidth / maxWidth
 *     min-height / max-height     ↔ minHeight / maxHeight
 *     z-index                     ↔ zIndex
 *
 *   LAYOUT
 *     display                     ↔ display
 *     flex-direction              ↔ flexDirection
 *     justify-content             ↔ justifyContent
 *     align-items                 ↔ alignItems
 *     gap                         ↔ gap
 *     flex-grow                   ↔ flexGrow
 *     pointer-events              ↔ pointerEvents
 *     cursor                      ↔ cursor
 *     user-select                 ↔ userSelect
 *     white-space                 ↔ whiteSpace
 *     overflow                    ↔ overflow  (shorthand proxy)
 *     overflow-x / overflow-y     ↔ overflowX / overflowY
 *
 *   SCROLL
 *     scrollbar-width             ↔ scrollbarWidth
 *
 *   OBJECT
 *     object-fit                  ↔ objectFit
 *     object-position             ↔ objectPosition
 *
 *   TRANSFORM / FILTER / MASK
 *     transform                   ↔ transform
 *     filter                      ↔ filter
 *     backdrop-filter             ↔ backdropFilter
 *     mask                        ↔ mask
 *     mask-mode …                 ↔ maskMode …
 *
 *   ANIMATION
 *     transition                  ↔ transition
 *
 * Usage:
 *   // Inline style
 *   auto decls = GlintCssParser::parseInlineStyle("color: red; font-size: 14px");
 *   GlintCssApply::apply(decls, el.style);
 *
 *   // Stylesheet cascade
 *   auto sheet = GlintCssParser::parseStylesheet(cssSource);
 *   auto decls = GlintCssCascade::resolve(domEl, {&sheet}, {});
 *   GlintCssApply::apply(decls, el.style);
 */

#include "glint_css_rule.hpp"
#include "../glint_style.hpp"
#include "../render/glint_gradient.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// ── GlintCssApply ──────────────────────────────────────────────────────────────
class GlintCssApply
{
public:
  // Apply a list of declarations to a glint_style.
  // Declarations are applied in order (last writer wins for duplicates).
  static void apply(const std::vector<GlintCssDeclaration>& decls, glint_style& style)
  {
    for (const auto& decl : decls)
      applyOne(decl.property, decl.value, style);
  }

  // Apply a single property/value pair.
  static void applyOne(const std::string& prop, const std::string& val, glint_style& style)
  {
    if (val.empty()) return;

    // ── COLOR / BACKGROUND ───────────────────────────────────────────────────
    if (prop == "color")               { style.color = val.c_str(); return; }
    if (prop == "background-color" || prop == "background")
    {
      // currentColor is the element's color, known once the styles merge.
      std::string low = val;
      for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      style.backgroundCurrentColor = low == "currentcolor";
      if (style.backgroundCurrentColor) { if (prop == "background") style.background = "none"; return; }
    }
    if (prop == "background-color")    { style.backgroundColor = val.c_str(); return; }
    if (prop == "opacity")             { style.opacity = toFloat(val); return; }
    if (prop == "background")
    {
      const bool layered = glint_gradient::is_gradient_list(val) || glint_gradient::is_picture_list(val);
      if (!layered && glint_gradient::lower(val).find("url(") != std::string::npos)
      {
        // One picture: the shorthand sets the longhands, unset ones to their initial values.
        const auto l = glint_gradient::layers(val).front();
        style.background          = "none";
        style.backgroundLayers    = "none";
        style.backgroundImageProp = l.image.c_str();
        style.backgroundPosition  = l.place.empty() ? "0% 0%" : l.place;
        style.backgroundSize      = l.size.empty() ? "auto" : l.size;
        style.backgroundRepeat    = l.repeat;
        if (!l.color.empty()) style.backgroundColor = l.color.c_str();
        return;
      }
      style.background = layered ? "none" : val.c_str();
      style.backgroundLayers = layered ? val : "none";
      style.backgroundLayerSize.clear(); style.backgroundLayerPosition.clear(); style.backgroundLayerRepeat.clear();
      if (layered)
      {
        const auto layers = glint_gradient::layers(val);
        if (!layers.back().color.empty()) style.backgroundColor = layers.back().color.c_str();
      }
      return;
    }
    if (prop == "background-image" && (val == "none" || glint_gradient::is_gradient_list(val)))
    {
      style.backgroundImageProp = "none";
      style.backgroundGradient.clear();
      style.backgroundLayers = val;
      return;
    }
    if (prop == "background-image" ||
        prop == "background-img")    { style.backgroundImageProp = val.c_str(); return; }   // -img: legacy alias
    if (prop == "background-size")     { style.backgroundSize     = style.backgroundLayerSize     = val; return; }
    if (prop == "background-position") { style.backgroundPosition = style.backgroundLayerPosition = val; return; }
    if (prop == "background-repeat")   { style.backgroundRepeat   = style.backgroundLayerRepeat   = val; return; }

    // ── BORDER shorthands ────────────────────────────────────────────────────
    if (prop == "border")        { style.border        = val.c_str(); return; }
    if (prop == "border-top")    { style.borderTop     = val.c_str(); return; }
    if (prop == "border-right")  { style.borderRight   = val.c_str(); return; }
    if (prop == "border-bottom") { style.borderBottom  = val.c_str(); return; }
    if (prop == "border-left")   { style.borderLeft    = val.c_str(); return; }

    // ── BORDER individual ────────────────────────────────────────────────────
    if (prop == "border-radius")
    {
      const auto t = splitCssTokens(val.substr(0, val.find('/')));   // one radius per corner
      const auto corner = [&](size_t i) { return (t.size() > i ? t[i] : t[i % 2 && t.size() > 1 ? 1 : 0]).c_str(); };
      style.borderTopLeftRadius = style.borderTopRightRadius = style.borderBottomRightRadius = style.borderBottomLeftRadius = "";
      if (t.size() < 2) { style.borderRadius = val.c_str(); return; }
      style.borderRadius            = 0.f;
      style.borderTopLeftRadius     = corner(0);
      style.borderTopRightRadius    = corner(1);
      style.borderBottomRightRadius = corner(2);
      style.borderBottomLeftRadius  = corner(3);
      return;
    }
    if (prop == "border-top-left-radius")     { style.borderTopLeftRadius     = val.c_str(); return; }
    if (prop == "border-top-right-radius")    { style.borderTopRightRadius    = val.c_str(); return; }
    if (prop == "border-bottom-right-radius") { style.borderBottomRightRadius = val.c_str(); return; }
    if (prop == "border-bottom-left-radius")  { style.borderBottomLeftRadius  = val.c_str(); return; }

    if (prop == "border-style")        { style.borderStyle = val; return; }
    if (prop == "border-top-style")    { style.borderTopStyle    = val; return; }
    if (prop == "border-right-style")  { style.borderRightStyle  = val; return; }
    if (prop == "border-bottom-style") { style.borderBottomStyle = val; return; }
    if (prop == "border-left-style")   { style.borderLeftStyle   = val; return; }

    if (prop == "border-width")        { style.borderWidth = val.c_str(); return; }
    if (prop == "border-top-width")    { style.borderTopWidth    = val.c_str(); return; }
    if (prop == "border-right-width")  { style.borderRightWidth  = val.c_str(); return; }
    if (prop == "border-bottom-width") { style.borderBottomWidth = val.c_str(); return; }
    if (prop == "border-left-width")   { style.borderLeftWidth   = val.c_str(); return; }

    if (prop == "border-color")        { style.borderColor = val.c_str(); return; }
    if (prop == "border-top-color")    { style.borderTopColor    = val.c_str(); return; }
    if (prop == "border-right-color")  { style.borderRightColor  = val.c_str(); return; }
    if (prop == "border-bottom-color") { style.borderBottomColor = val.c_str(); return; }
    if (prop == "border-left-color")   { style.borderLeftColor   = val.c_str(); return; }

    // ── SVG STROKE ───────────────────────────────────────────────────────────
    // An <svg> writes these into its drawing; boxes keep glint's own meaning below.
    if (prop == "fill" || prop.compare(0, 6, "stroke") == 0)
    {
      std::string rest;
      for (size_t i = 0; i < style.svgPaint.size();)
      {
        const size_t end = style.svgPaint.find(';', i) + 1;
        if (style.svgPaint.compare(i, prop.size() + 1, prop + ":") != 0) rest += style.svgPaint.substr(i, end - i);
        i = end;
      }
      style.svgPaint = rest + prop + ":" + val + ";";
    }
    if (prop == "stroke")             { style.strokeColor    = val.c_str(); return; }
    if (prop == "stroke-dasharray")   { style.strokeDasharray   = val; return; }
    if (prop == "stroke-dashoffset")  { style.strokeDashoffset  = toFloat(val); return; }
    if (prop == "stroke-linecap")     { style.strokeLinecap     = val; return; }
    if (prop == "stroke-linejoin")    { style.strokeLinejoin    = val; return; }
    if (prop == "stroke-miterlimit")  { style.strokeMiterlimit  = toFloat(val); return; }
    if (prop == "stroke-opacity")     { style.strokeOpacity     = toFloat(val); return; }
    if (prop == "stroke-width")       { style.strokeWidth       = toFloat(val); return; }

    // ── BOX SHADOW ───────────────────────────────────────────────────────────
    if (prop == "box-shadow")         { applyBoxShadow(val, style); return; }

    // ── TYPOGRAPHY ───────────────────────────────────────────────────────────
    if (prop == "font")
    {
      // [style || weight || variant || stretch] size[/line-height] family
      if (toLower(val) == "inherit") { style.fontInherit = ~0u & ~unsigned(glint_style::kLetterSpacing); return; }
      const auto parts = splitCssTokens(val);
      std::string weight = "normal", slant = "normal";
      for (size_t i = 0; i < parts.size(); ++i)
      {
        const std::string w = toLower(parts[i]);
        const bool number = std::isdigit(static_cast<unsigned char>(w[0])) || w[0] == '.';
        if (w == "italic" || w == "oblique") slant = w;
        else if (w == "bold" || w == "bolder" || w == "lighter" || (number && w.find_first_not_of("0123456789") == std::string::npos)) weight = w;
        else if (number && i + 1 < parts.size())
        {
          size_t family = i + 1;
          std::string size = w, line = "normal";
          if (const size_t slash = w.find('/'); slash != std::string::npos) { size = w.substr(0, slash); line = w.substr(slash + 1); }
          std::string names;
          for (; family < parts.size(); ++family) names += (names.empty() ? "" : " ") + parts[family];
          applyOne("font-style", slant, style);
          applyOne("font-weight", weight, style);
          applyOne("font-size", size, style);
          applyOne("line-height", line, style);
          applyOne("font-family", names, style);
          return;
        }
      }
      return;
    }
    if (const unsigned bit = prop == "font-size" ? glint_style::kFontSize : prop == "font-weight" ? glint_style::kFontWeight
                           : prop == "font-family" ? glint_style::kFontFamily : prop == "font-style" ? glint_style::kFontStyle
                           : prop == "line-height" ? glint_style::kLineHeight : prop == "letter-spacing" ? glint_style::kLetterSpacing : 0u)
    {
      if (val == "inherit") { style.fontInherit |= bit; return; }
      style.fontInherit &= ~bit;
    }
    if (prop == "letter-spacing") { style.letterSpacing = val == "normal" ? "0px" : val; return; }
    if (prop == "text-transform") { style.textTransform = toLower(val); return; }
    if (prop == "text-shadow")    { style.textShadow    = val; return; }
    if (prop == "text-overflow")  { style.textOverflow  = toLower(val); return; }
    if (prop == "font-size")    { style.fontSize = val.c_str(); return; }
    if (prop == "line-height")
    {
      // Number / % / em → multiplier, px / pt → absolute (was: "20px" read
      // as a 20x multiplier).
      style.setLineHeightCss(val);
      return;
    }
    if (prop == "font-family")
    {
      // A list stays whole: skFont() takes the first family there is.
      std::string fam = val;
      // Remove surrounding whitespace
      const size_t fs = fam.find_first_not_of(" \t");
      const size_t fe = fam.find_last_not_of(" \t");
      if (fs == std::string::npos) { style.fontFamily = ""; return; }
      fam = fam.substr(fs, fe - fs + 1);
      if (fam.find(',') == std::string::npos && fam.size() >= 2
          && ((fam.front() == '"' && fam.back() == '"') || (fam.front() == '\'' && fam.back() == '\'')))
        fam = fam.substr(1, fam.size() - 2);
      style.fontFamily = fam;
      return;
    }
    if (prop == "font-style")
    {
      // Accepts: normal | italic | oblique
      const std::string low = toLower(val);
      if (low == "italic" || low == "oblique") style.fontStyle = low;
      else                                      style.fontStyle = "normal";
      return;
    }
    if (prop == "font-weight")
    {
      // Accepts integer or keyword: normal=400, bold=700
      const std::string low = toLower(val);
      if      (low == "normal")    style.fontWeight = 400.f;
      else if (low == "bold")      style.fontWeight = 700.f;
      else if (low == "lighter")   style.fontWeight = 300.f;
      else if (low == "bolder")    style.fontWeight = 900.f;
      else                         style.fontWeight = toFloat(val);
      return;
    }
    if (prop == "text-align")
    {
      const std::string low = toLower(val);
      if      (low == "left"   || low == "start") style.textAlign = EAlign::Near;
      else if (low == "center"               )    style.textAlign = EAlign::Center;
      else if (low == "right"  || low == "end")   style.textAlign = EAlign::Far;
      return;
    }
    if (prop == "vertical-align") { style.verticalAlign = toLower(val); return; }
    if (prop == "text-decoration") { style.textDecoration = toLower(val); return; }

    // ── SPACING ───────────────────────────────────────────────────────────────
    if (prop == "padding")        { style.padding = val.c_str(); return; }
    if (prop == "padding-top")    { style.paddingTop    = val.c_str(); return; }
    if (prop == "padding-right")  { style.paddingRight  = val.c_str(); return; }
    if (prop == "padding-bottom") { style.paddingBottom = val.c_str(); return; }
    if (prop == "padding-left")   { style.paddingLeft   = val.c_str(); return; }

    if (prop == "margin")         { style.margin = val.c_str(); return; }
    if (prop == "margin-top")     { style.marginTop    = val.c_str(); return; }
    if (prop == "margin-right")   { style.marginRight  = val.c_str(); return; }
    if (prop == "margin-bottom")  { style.marginBottom = val.c_str(); return; }
    if (prop == "margin-left")    { style.marginLeft   = val.c_str(); return; }

    // ── SIZING & POSITIONING ─────────────────────────────────────────────────
    if (prop == "position")   { style.position = val; return; }
    if (prop == "left")       { style.left     = val.c_str(); return; }
    if (prop == "top")        { style.top      = val.c_str(); return; }
    if (prop == "right")      { style.right    = val.c_str(); return; }
    if (prop == "bottom")     { style.bottom   = val.c_str(); return; }
    if (prop == "width")      { style.width    = val.c_str(); return; }
    if (prop == "height")     { style.height   = val.c_str(); return; }
    if (prop == "min-width")  { style.minWidth  = val.c_str(); return; }
    if (prop == "max-width")  { style.maxWidth  = val.c_str(); return; }
    if (prop == "min-height") { style.minHeight = val.c_str(); return; }
    if (prop == "max-height") { style.maxHeight = val.c_str(); return; }
    if (prop == "z-index")    { style.zIndex = static_cast<int>(toFloat(val)); return; }

    // ── LAYOUT ───────────────────────────────────────────────────────────────
    if (prop == "display")          { style.display        = val; return; }
    if (prop == "flex-direction")   { style.flexDirection  = val; return; }
    if (prop == "outline")          { style.outline        = val; return; }
    if (prop == "outline-offset")   { style.outlineOffset  = val; return; }
    if (prop == "float")            { style.cssFloat       = toLower(val); return; }
    if (prop == "accent-color")     { style.accentColor    = val; return; }
    if (prop == "flex-wrap")        { style.flexWrap       = val; return; }
    if (prop == "flex-flow")
    {
      for (const auto& w : splitCssTokens(val)) (w.find("wrap") != std::string::npos ? style.flexWrap : style.flexDirection) = w;
      return;
    }
    if (prop == "justify-content")  { style.justifyContent = val; return; }
    if (prop == "align-items")      { style.alignItems = glint_style::sCssFlexDefaults && val == "flex-start" ? "start" : val; return; }
    if (prop == "gap")
    {
      const auto two = splitCssTokens(val);   // row, then column
      style.gap       = two.empty() ? val : two[0];
      style.columnGap = two.size() > 1 ? two[1] : std::string();
      return;
    }
    if (prop == "row-gap")          { style.gap            = val.c_str(); return; }
    if (prop == "column-gap")       { style.columnGap      = val.c_str(); return; }
    if (prop == "align-self")       { style.alignSelf      = val; return; }
    if (prop == "align-content")    { style.alignContent   = val; return; }
    if (prop == "justify-items")    { style.justifyItems   = val; return; }
    if (prop == "place-items")
    {
      const auto two = splitCssTokens(val);
      if (two.empty()) return;
      style.alignItems   = two[0];
      style.justifyItems = two.back();
      return;
    }
    if (prop == "justify-self")     { style.justifySelf    = val; return; }
    if (prop == "place-self")
    {
      const auto two = splitCssTokens(val);
      if (two.empty()) return;
      style.alignSelf   = two[0];
      style.justifySelf = two.back();
      return;
    }
    if (prop == "grid-template" && val.find_first_of("\"'") == std::string::npos)   // without named areas
    {
      const auto slash = val.find('/');
      style.gridTemplateRows    = glint_gradient::trim(val.substr(0, slash));
      style.gridTemplateColumns = slash == std::string::npos ? "none" : glint_gradient::trim(val.substr(slash + 1));
      return;
    }
    if (prop == "grid-area")   // row / column / row end / column end
    {
      const auto t = glint_gradient::split_at(val, '/');
      // One name: the area of that name, in rows and columns.
      const bool named = t.size() == 1 && std::isalpha(static_cast<unsigned char>(t[0].empty() ? '0' : t[0][0])) != 0
                      && t[0] != "auto" && t[0].find(' ') == std::string::npos;
      style.gridRow    = t[0] + (t.size() > 2 ? " / " + t[2] : "");
      style.gridColumn = t.size() > 1 ? t[1] + (t.size() > 3 ? " / " + t[3] : "") : named ? t[0] : "auto";
      return;
    }
    if (prop == "grid-template-areas")   { style.gridTemplateAreas = val == "none" ? "" : val; return; }
    if (prop == "grid-template-columns") { style.gridTemplateColumns = val; return; }
    if (prop == "grid-template-rows")    { style.gridTemplateRows    = val; return; }
    if (prop == "grid-auto-rows")        { style.gridAutoRows        = val; return; }
    if (prop == "grid-column")           { style.gridColumn          = val; return; }
    if (prop == "grid-row")              { style.gridRow             = val; return; }
    if (prop == "inset")
    {
      const auto t = splitCssTokens(val);
      if (t.empty()) return;
      style.top    = t[0];
      style.right  = t.size() > 1 ? t[1] : t[0];
      style.bottom = t.size() > 2 ? t[2] : t[0];
      style.left   = t.size() > 3 ? t[3] : style.right.raw;
      return;
    }
    if (prop == "content") return;   // read when ::before and ::after are made
    if (prop == "border-spacing")   { style.borderSpacing  = val.c_str(); return; }
    if (prop == "flex-grow")        { style.flexGrow       = std::max(0.f, toFloat(val)); return; }
    if (prop == "flex-shrink")      { style.flexShrink     = std::max(0.f, toFloat(val)); return; }
    if (prop == "flex-basis")       { style.flexBasis      = val; return; }
    if (prop == "pointer-events")   { style.pointerEvents  = val; return; }
    if (prop == "cursor")           { style.cursor         = val; return; }
    if (prop == "user-select")      { style.userSelect     = val; return; }
    if (prop == "white-space")      { style.whiteSpace     = val; return; }

    // flex shorthand: none | auto | initial | <grow> [<shrink>] [<basis>].
    // A unitless first value is the grow factor and makes the basis 0
    // (flex: 1 → 1 1 0%), so siblings share the space equally.
    if (prop == "flex")
    {
      std::istringstream ss(val);
      std::vector<std::string> parts;
      for (std::string t; ss >> t;) parts.push_back(t);
      if (parts.empty()) return;
      if (parts.size() == 1 && parts[0] == "none")    { style.flexGrow = 0.f; style.flexShrink = 0.f; style.flexBasis = "auto"; return; }
      if (parts.size() == 1 && parts[0] == "auto")    { style.flexGrow = 1.f; style.flexShrink = 1.f; style.flexBasis = "auto"; return; }
      if (parts.size() == 1 && parts[0] == "initial") { style.flexGrow = 0.f; style.flexShrink = 1.f; style.flexBasis = "auto"; return; }
      auto isNumber = [](const std::string& t) {
        char* end = nullptr;
        std::strtof(t.c_str(), &end);
        return end != t.c_str() && *end == 0;
      };
      float grow = 1.f, shrink = 1.f;
      std::string basis;
      size_t i = 0;
      if (i < parts.size() && isNumber(parts[i])) { grow = std::max(0.f, toFloat(parts[i++])); basis = "0"; }
      if (i < parts.size() && isNumber(parts[i])) shrink = std::max(0.f, toFloat(parts[i++]));
      if (i < parts.size()) basis = parts[i];
      style.flexGrow   = grow;
      style.flexShrink = shrink;
      style.flexBasis  = basis.empty() ? std::string("auto") : basis;
      return;
    }

    // ── OVERFLOW ─────────────────────────────────────────────────────────────
    if (prop == "overflow")   { style.overflow  = val.c_str(); return; }
    if (prop == "overflow-x") { style.overflowX = val; return; }
    if (prop == "overflow-y") { style.overflowY = val; return; }

    // ── SCROLLBAR ─────────────────────────────────────────────────────────────
    if (prop == "scrollbar-width")
    {
      // CSS scrollbar-width: auto | thin | none | <length>  (glint stores as float px)
      const std::string low = toLower(val);
      if      (low == "thin") style.scrollbarWidth = 6.f;
      else if (low == "none") style.scrollbarWidth = 0.f;
      else if (low == "auto") style.scrollbarWidth = 12.f; // platform default
      else                    style.scrollbarWidth = toFloat(val);
      return;
    }
    if (prop == "scrollbar-color")
    {
      // CSS scrollbar-color: <thumb-color> <track-color>
      std::istringstream ss(val);
      std::string thumbTok, trackTok;
      if (ss >> thumbTok) style.scrollbarThumbColor = sk_color(thumbTok.c_str());
      if (ss >> trackTok) style.scrollbarTrackColor = sk_color(trackTok.c_str());
      return;
    }
    if (prop == "scrollbar-thumb-border-radius") { style.scrollbarThumbBorderRadius = toFloat(val); return; }
    if (prop == "scrollbar-thumb-width")         { style.scrollbarThumbWidth         = toFloat(val); return; }
    if (prop == "scrollbar-thumb-height")        { style.scrollbarThumbHeight        = toFloat(val); return; }

    // ── OBJECT ────────────────────────────────────────────────────────────────
    if (prop == "object-fit")      { style.objectFit      = val; return; }
    if (prop == "object-position") { style.objectPosition = val; return; }

    // ── TRANSFORM / FILTER ────────────────────────────────────────────────────
    if (prop == "transform")        { style.transform       = val; return; }
    if (prop == "transform-origin") { style.transformOrigin = val; return; }
    if (prop == "clip-path" || prop == "-webkit-clip-path")   { style.clipPath   = val; return; }
    if (prop == "container-type" || prop == "container")
    {
      // container: [name /] type
      const size_t slash = val.find('/');
      style.containerType = prop == "container" ? (slash == std::string::npos ? std::string("normal") : glint_gradient::trim(val.substr(slash + 1))) : val;
      if (style.containerType == "inline-size" || style.containerType == "size") glint_style::sContainerQueries = true;
      return;
    }
    if (prop == "appearance" || prop == "-webkit-appearance" || prop == "-moz-appearance") { style.appearance = val; return; }
    if (prop == "filter")           { style.filter          = val; return; }
    if (prop == "backdrop-filter")  { style.backdropFilter  = val; return; }
    // ── BLEND MODES / ISOLATION ──────────────────────────────────────────
    if (prop == "mix-blend-mode")        { style.mixBlendMode        = val; return; }
    if (prop == "background-blend-mode") { style.backgroundBlendMode = val; return; }
    if (prop == "isolation")             { style.isolation           = val; return; }
    // ── MASK ──────────────────────────────────────────────────────────────────
    if (prop == "mask")             { style.mask = val; return; }
    if (prop == "-webkit-mask")     { style.mask = val; return; }
    if (prop == "-webkit-mask-composite")
    {
      const std::string low = toLower(val);
      style.maskComposite = low == "xor" ? "exclude" : low == "source-in" ? "intersect" : low == "source-out" ? "subtract" : low == "source-over" ? "add" : low;
      return;
    }
    if (prop == "mask-mode")        { style.maskMode       = val; return; }
    if (prop == "mask-position")    { style.maskPosition   = val; return; }
    if (prop == "mask-size")        { style.maskSize       = val; return; }
    if (prop == "mask-repeat")      { style.maskRepeat     = val; return; }
    if (prop == "mask-origin")      { style.maskOrigin     = val; return; }
    if (prop == "mask-clip")        { style.maskClip       = val; return; }
    if (prop == "mask-composite")   { style.maskComposite  = val; return; }

    // ── TRANSITION / ANIMATION ────────────────────────────────────────────────
    if (prop == "transition")       { style.transition = val; return; }
    if (prop == "animation")        { style.animation  = val; return; }

    // Not a property glint knows: dropped, as a browser drops it. Debug builds
    // say so once per name (a typo or an unsupported property otherwise
    // fails silently); custom properties (--x) are expected and not reported.
#ifndef NDEBUG
    if (prop.rfind("--", 0) != 0) _reportUnknownProperty(prop);
#endif

    // ── CSS CUSTOM PROPERTIES (variables) — ignored silently ─────────────────
    // (--foo: bar)  Cascade users can handle these before calling apply().
  }

private:
  static void _reportUnknownProperty(const std::string& prop)
  {
    static std::mutex                      sMutex;   // one style pass per window thread
    static std::unordered_set<std::string> sReported;
    std::lock_guard<std::mutex> lk(sMutex);
    if (sReported.insert(prop).second)
      std::fprintf(stderr, "glint css: unknown property \"%s\" ignored%c", prop.c_str(), '\n');
  }

  // ── box-shadow parser ────────────────────────────────────────────────────
  // CSS: "none" | <length> <length> [<length>] [<color>]
  // We map the first shadow only (multiple shadows not supported by glint_style).
  static void applyBoxShadow(const std::string& val, glint_style& style)
  {
    style.boxShadow = val;
  }

  // ── Helpers ──────────────────────────────────────────────────────────────

  static float toFloat(const std::string& s)
  {
    if (s.empty()) return 0.f;
    try { return std::stof(s); } catch (...) { return 0.f; }
  }

  static std::string firstTopLevelCommaSegment(const std::string& s)
  {
    int depth = 0;
    std::string out;
    out.reserve(s.size());
    for (char c : s)
    {
      if (c == '(') ++depth;
      else if (c == ')' && depth > 0) --depth;
      else if (c == ',' && depth == 0) break;
      out.push_back(c);
    }
    return out;
  }

  static std::vector<std::string> splitCssTokens(const std::string& s)
  {
    std::vector<std::string> tokens;
    std::string current;
    int depth = 0;
    for (char c : s)
    {
      if (std::isspace(static_cast<unsigned char>(c)) && depth == 0)
      {
        if (!current.empty())
        {
          tokens.push_back(current);
          current.clear();
        }
        continue;
      }
      if (c == '(') ++depth;
      else if (c == ')' && depth > 0) --depth;
      current.push_back(c);
    }
    if (!current.empty()) tokens.push_back(current);
    return tokens;
  }

  static std::string toLower(const std::string& s)
  {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
  }

};

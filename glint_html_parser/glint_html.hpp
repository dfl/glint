#pragma once

/**
 * glint_html.hpp — HTML → glint_element trees (link glint::html).
 *
 * lexbor (third_party/lexbor) parses the markup exactly as a browser would
 * (WHATWG tree construction: implied tags, misnesting repair, entities, raw
 * text); glint_html.cpp then translates that DOM into glint_elements:
 *
 *   - Tags with a registered component become it (img, button, input, select,
 *     form, textarea, progress, meter, any registerElement() custom tag); every
 *     other tag is a plain glint_element named after the tag.
 *   - id / class / style go to their glint members; all other attributes are
 *     kept (getAttribute / [attr] selectors). Component attributes (src, type,
 *     value, placeholder, checked, ...) also set the typed fields.
 *   - Text that is an element's only content becomes its innerText. Mixed
 *     content becomes anonymous inline "#text" children; <br> is a forced break.
 *   - <style>, <link rel=stylesheet>, <title> and <base> are applied to the
 *     document; <template> and comments are dropped. <script>s are listed in
 *     the result, for glint_js_runtime::runScripts().
 *   - On first use, an HTML user-agent sheet (headings, paragraphs, lists,
 *     inline formatting, tables...) is appended to the document's UA sheet.
 *
 * Known gaps: inline elements that contain elements (e.g. <a>x <b>y</b></a>)
 * lay out as one unbreakable box; inline <math> is skipped; table row
 * groups (thead/tbody/tfoot) are flattened into the table; <img> has no
 * intrinsic size yet, so give it width and height (attributes or CSS).
 * See README.md (next to this file) for the full guide.
 *
 * Usage:
 *   glint_html_set_inner_html(card, "<h2>Title</h2><p>Hello <b>world</b></p>");
 *   glint_html_load(*doc, "html/page.html", contentRoot);   // via doc.onRequest
 */

#include <string>
#include <string_view>
#include <vector>

class glint_element;
class glint_document;

struct glint_html_options
{
  /** Append the HTML element defaults to the document's UA sheet (once). */
  bool applyHtmlUaSheet = true;
  /** Give each <li> of a <ul>/<ol> an outside marker: a drawn disc / circle /
   *  square by nesting depth, or its number (no CSS list-style yet). */
  bool listMarkers = true;
};

struct glint_html_script
{
  std::string src;    // resolved against the page's URL, "" for an inline script
  std::string text;
};

struct glint_html_result
{
  bool        ok = false;
  std::string error;   // set when !ok
  std::string title;   // <title> text (documents)
  std::vector<glint_html_script> scripts;   // in the order they run (documents)
};

/** Replace parent's children with the parsed fragment (innerHTML setter).
 *  Parsed in the context of parent's tag, like the DOM does. */
glint_html_result glint_html_set_inner_html(glint_element* parent, std::string_view html,
                                            const glint_html_options& opts = {});

/** Append the parsed fragment after parent's existing children. */
glint_html_result glint_html_append(glint_element* parent, std::string_view html,
                                    const glint_html_options& opts = {});

/**
 * Make `doc` behave as a browser's window. Call it before loading a web page:
 * CSS flex defaults, a <body> that is a block (glint's windows start as a flex
 * column, which would squeeze the page into the window) and that scrolls.
 * Styles are then written as in a page (glint_document::mStyleWritesTracked).
 */
void glint_html_use_as_page(glint_document& doc);

/** Parse a whole document. Head stylesheets go to `doc`; <body> attributes and
 *  children go to `target` (doc.mCanvas when null), appended after its
 *  existing children. Relative URLs resolve against `baseUrl`. */
glint_html_result glint_html_load_string(glint_document& doc, std::string_view html,
                                         glint_element* target = nullptr,
                                         const std::string& baseUrl = {},
                                         const glint_html_options& opts = {});

/** Fetch `url` through doc.onRequest (disk fallback, like loadStylesheet)
 *  and load it with glint_html_load_string, using `url` as the base URL. */
glint_html_result glint_html_load(glint_document& doc, const std::string& url,
                                  glint_element* target = nullptr,
                                  const glint_html_options& opts = {});

#include "glint_js.hpp"
#include "glint_js_canvas.hpp"

#include "../glint_standalone.hpp"
#include "../components/glint_inline_svg.hpp"
#include "../components/glint_select.hpp"
#include "../glint_html_parser/glint_html.hpp"

#include "quickjs.h"

#include "include/core/SkData.h"
#include "include/core/SkFontMgr.h"

#include <memory>
#include <utility>
#include <set>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <unordered_map>
#include <vector>

#include "glint_js_dom.inc"   // kGlintJsDom, generated from glint_js_dom.js

struct glint_js_runtime::impl
{
  struct node
  {
    glint_element* el = nullptr;
    std::weak_ptr<void> life;
    std::unique_ptr<glint_element> owned;   // set while outside the tree
    std::vector<std::pair<std::string, std::string>> css;   // inline declarations, once a script writes one
    bool cssRead = false;
  };

  glint_js_runtime& api;
  glint_document& doc;
  std::weak_ptr<void> docLife;
  std::shared_ptr<char> life = std::make_shared<char>(0);   // for listeners left on elements
  JSRuntime* rt = nullptr;
  JSContext* ctx = nullptr;
  bool waitingForLayout = false;
  JSValue onNative = JS_UNDEFINED, pumpFn = JS_UNDEFINED, delayFn = JS_UNDEFINED, dropFn = JS_UNDEFINED, mediaFn = JS_UNDEFINED;
  JSValue host = JS_UNDEFINED;
  std::unordered_map<int, node> nodes;
  std::unordered_map<const glint_element*, int> handles;
  std::vector<std::function<std::string(const std::string&)>> hostFns;
  struct shared
  {
    std::function<value()> get;
    std::function<void(const value&)> set;
    int slot = -1;                  // variables: index in slots
    JSValue buffer = JS_UNDEFINED;  // buffers: the ArrayBuffer to detach
  };
  std::unordered_map<std::string, shared> shares;
  std::vector<std::string> slots;   // names, so a getter that a script kept can't reach a dead variable
  std::unordered_map<std::string, JSValue> getters, setters;   // compiled paths for get() and set()
  std::unordered_map<std::string, GlintSelectorList> selectors;   // parsed for matches()
  int nextHandle = 1;
  int body = 0;
  std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
  std::vector<std::pair<JSValue, JSValue>> rejected;   // promise, reason: not handled yet
  int depth = 0;                                         // entries into JS under way
  std::chrono::steady_clock::time_point deadline;
  bool tooLong = false;

  impl(glint_js_runtime& a, glint_document& d) : api(a), doc(d), docLife(d.documentLifeToken()) {}

  static impl* of(JSContext* c) { return static_cast<impl*>(JS_GetContextOpaque(c)); }

  double now() const
  {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  }

  int handle(glint_element* el)
  {
    if (el && el->mPseudo) el = el->mParent;   // events on ::before belong to its element
    if (!el) return 0;
    auto it = handles.find(el);
    // An address can be reused after the old element was destroyed.
    if (it != handles.end() && !nodes[it->second].life.expired()) return it->second;
    const int h = nextHandle++;
    nodes[h] = node{ el, el->lifeToken(), nullptr, {}, false };
    handles[el] = h;
    return h;
  }

  node* find(JSContext* c, JSValueConst v)
  {
    int32_t h = 0;
    JS_ToInt32(c, &h, v);
    auto it = nodes.find(h);
    return it == nodes.end() || it->second.life.expired() ? nullptr : &it->second;
  }

  void sweep()
  {
    JSValue dead = JS_NewArray(ctx);
    uint32_t n = 0;
    for (auto it = nodes.begin(); it != nodes.end();)
    {
      if (!it->second.life.expired()) { ++it; continue; }
      JS_SetPropertyUint32(ctx, dead, n++, JS_NewInt32(ctx, it->first));
      auto h = handles.find(it->second.el);
      if (h != handles.end() && h->second == it->first) handles.erase(h);
      it = nodes.erase(it);
    }
    if (n) finish(JS_Call(ctx, dropFn, JS_UNDEFINED, 1, &dead));
    JS_FreeValue(ctx, dead);
  }

  void log(const std::string& level, const std::string& text)
  {
    if (api.onLog) api.onLog(level, text);
    else std::fprintf(stderr, "[js %s] %s\n", level.c_str(), text.c_str());
  }

  bool finish(JSValue v)
  {
    const bool ok = !JS_IsException(v);
    if (!ok) logException();
    JS_FreeValue(ctx, v);
    return ok;
  }

  void logException()
  {
    JSValue e = JS_GetException(ctx);
    std::string text = str(ctx, e);
    if (std::exchange(tooLong, false) && JS_IsUncatchableError(e))
      text = "script ran too long (" + std::to_string(static_cast<int>(api.scriptBudgetMs)) + " ms), stopped";
    JSValue stack = JS_GetPropertyStr(ctx, e, "stack");
    if (JS_IsString(stack)) text += "\n" + str(ctx, stack);
    JS_FreeValue(ctx, stack);
    JS_FreeValue(ctx, e);
    log("error", text);
  }

  // The promise jobs share the budget of the entry that queued them, so that
  // an endless chain of them is stopped too.
  void jobs()
  {
    JSContext* c = nullptr;
    int r;
    while ((r = JS_ExecutePendingJob(rt, &c)) != 0)
      if (r < 0) logException();
    reportRejections();
  }

  // QuickJS says a rejection is handled when a handler comes later; what is
  // left once the jobs have run is reported, as an uncaught error.
  static void tracker(JSContext* c, JSValueConst promise, JSValueConst reason, bool handled, void*)
  {
    auto& m = *of(c);
    if (!handled)
    {
      m.rejected.emplace_back(JS_DupValue(c, promise), JS_DupValue(c, reason));
      return;
    }
    for (auto it = m.rejected.begin(); it != m.rejected.end(); ++it)
      if (JS_VALUE_GET_PTR(it->first) == JS_VALUE_GET_PTR(promise))
      {
        JS_FreeValue(c, it->first);
        JS_FreeValue(c, it->second);
        m.rejected.erase(it);
        return;
      }
  }
  void reportRejections()
  {
    for (auto& [promise, reason] : std::exchange(rejected, {}))
    {
      std::string text = "Uncaught (in promise) " + str(ctx, reason);
      JSValue stack = JS_IsObject(reason) ? JS_GetPropertyStr(ctx, reason, "stack") : JS_UNDEFINED;
      if (JS_IsString(stack)) text += "\n" + str(ctx, stack);
      JS_FreeValue(ctx, stack);
      JS_FreeValue(ctx, promise);
      JS_FreeValue(ctx, reason);
      log("error", text);
    }
  }

  // One entry into the page's code; the outermost one sets the deadline.
  struct entry
  {
    impl& m;
    explicit entry(impl& i) : m(i) { if (m.depth++ == 0) m.restart(); }
    ~entry() { --m.depth; }
  };
  void restart()
  {
    deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(static_cast<int64_t>(api.scriptBudgetMs * 1000.0));
  }
  static int interrupt(JSContext*, void* opaque)
  {
    auto& m = *static_cast<impl*>(opaque);
    if (m.depth == 0 || m.api.scriptBudgetMs <= 0 || std::chrono::steady_clock::now() < m.deadline) return 0;
    m.tooLong = true;
    return 1;
  }

  static std::string str(JSContext* c, JSValueConst v)
  {
    size_t n = 0;
    const char* s = JS_ToCStringLen(c, &n, v);
    if (!s) { JS_FreeValue(c, JS_GetException(c)); return {}; }
    std::string out(s, n);
    JS_FreeCString(c, s);
    return out;
  }
  static JSValue jstr(JSContext* c, const std::string& s) { return JS_NewStringLen(c, s.data(), s.size()); }

  JSValue list(const std::vector<glint_element*>& els)
  {
    JSValue a = JS_NewArray(ctx);
    uint32_t n = 0;
    for (auto* e : els) JS_SetPropertyUint32(ctx, a, n++, JS_NewInt32(ctx, handle(e)));
    return a;
  }

  // Scrollbars and component internals are not part of the page.
  static bool isInternal(const glint_element* p, const glint_element* c)
  {
    return c->mPseudo || c == p->mScrollbarV || c == p->mScrollbarH || c == p->mScrollCorner;
  }

  static std::string text(const glint_element* e)
  {
    std::string s = e->innerText;
    for (const auto& c : e->mChildren)
      if (!isInternal(e, c.get())) s += text(c.get());
    return s;
  }

  void dispatch(int h, const std::string& type, glint_event& e)
  {
    if (auto* k = dynamic_cast<glint_keyboard_event*>(&e); k && k->key.textOnly) return;   // its key came before
    entry in(*this);
    JSValue f = JS_NewObject(ctx);
    auto num = [&](const char* k, double v) { JS_SetPropertyStr(ctx, f, k, JS_NewFloat64(ctx, v)); };
    auto flag = [&](const char* k, bool v) { JS_SetPropertyStr(ctx, f, k, JS_NewBool(ctx, v)); };
    flag("bubbles", e.bubbles);
    flag("cancelable", e.cancelable);
    num("timeStamp", now());
    if (auto* m = dynamic_cast<glint_mouse_event*>(&e))
    {
      // glint gives positions in the target's scrolled space.
      float sx = 0.f, sy = 0.f;
      for (const auto* p = e.target ? e.target->mParent : nullptr; p; p = p->mParent) { sx += p->mScrollLeft; sy += p->mScrollTop; }
      num("clientX", m->clientX - sx); num("clientY", m->clientY - sy);
      // From the padding box of the element the page sees as the target.
      auto* t = visible(e.target);
      if (t && t->mPseudo) t = t->mParent;
      if (t)
      {
        float tx = 0.f, ty = 0.f;
        for (const auto* p = t->mParent; p; p = p->mParent) { tx += p->mScrollLeft; ty += p->mScrollTop; }
        const auto box = t->GetPaddingBox();
        num("offsetX", m->clientX - sx - (box.L - tx)); num("offsetY", m->clientY - sy - (box.T - ty));
      }
      num("movementX", m->movementX); num("movementY", m->movementY);
      num("button", m->button); num("buttons", m->buttons); num("detail", m->detail);
      flag("shiftKey", m->shiftKey); flag("ctrlKey", m->ctrlKey);
      flag("altKey", m->altKey); flag("metaKey", m->metaKey);
      if (auto* w = dynamic_cast<glint_wheel_event*>(&e))
      {
        num("deltaX", w->deltaX); num("deltaY", w->deltaY); num("deltaMode", w->deltaMode);
      }
    }
    else if (auto* k = dynamic_cast<glint_keyboard_event*>(&e))
    {
      num("vk", k->key.vk);
      JS_SetPropertyStr(ctx, f, "text", JS_NewString(ctx, k->key.utf8[0] ? k->key.utf8 : k->key.key));
      if (*k->key.code) JS_SetPropertyStr(ctx, f, "code", JS_NewString(ctx, k->key.code));
      flag("shiftKey", k->key.shift); flag("altKey", k->key.alt);
      flag("ctrlKey", k->key.ctrl && !k->key.meta); flag("metaKey", k->key.meta);
      flag("repeat", k->repeat);
    }
    JSValue args[4] = { JS_NewInt32(ctx, h), JS_NewInt32(ctx, handle(visible(e.target))), jstr(ctx, type), f };
    JSValue r = JS_Call(ctx, onNative, JS_UNDEFINED, 4, args);
    int32_t bits = 0;
    if (JS_IsException(r)) logException(); else JS_ToInt32(ctx, &bits, r);
    JS_FreeValue(ctx, r);
    for (auto& a : args) JS_FreeValue(ctx, a);
    if (bits & 1) e.preventDefault();
    if (bits & 2) e.stopPropagation();
    jobs();
  }

  // Form controls report changes through a callback, not DOM events.
  void hookChange(glint_element* el)
  {
    auto say = [el, prev = std::weak_ptr<void>(el->lifeToken())](const char* type) {
      if (prev.expired()) return false;
      glint_event e;
      e.type = type;
      e.bubbles = true;
      el->dispatchDOMEvent(e);
      return !prev.expired();
    };
    auto fire = [say] { if (say("input")) say("change"); };
    if (auto* i = dynamic_cast<glint_input*>(el))
    {
      // Typing says input; change waits for Enter, an arrow key or leaving the field.
      auto typed = std::make_shared<bool>(false);
      auto commit = [say, typed] { if (std::exchange(*typed, false)) say("change"); };
      i->onChange = [i, say, fire, typed, old = i->onChange](const std::string& v) {
        if (old) old(v);
        static const std::set<std::string> kTyped{ "", "text", "number", "search", "password", "email", "url", "tel" };
        if (!kTyped.count(i->type)) return fire();
        *typed = true;
        say("input");
      };
      i->onBlur = [commit, old = i->onBlur] { if (old) old(); commit(); };
      i->onStep = commit;
    }
    else if (auto* s = dynamic_cast<glint_select*>(el))
      s->onChange = [fire, old = s->onChange](int n, const std::string& v) { if (old) old(n, v); fire(); };
  }

  void adopt(glint_element* el)
  {
    if (dynamic_cast<glint_input*>(el) || dynamic_cast<glint_select*>(el)) hookChange(el);
    if (auto* canvas = dynamic_cast<glint_canvas_element*>(el))
    {
      const auto size = [&](const char* k, int otherwise) {
        bool found = false;
        const auto t = canvas->getAttribute(k, found);
        return found && !t.empty() ? std::atoi(t.c_str()) : otherwise;
      };
      canvas->bitmap->resize(size("width", 300), size("height", 150));
    }
  }
  void adoptTree(glint_element* el)
  {
    adopt(el);
    for (auto& c : el->mChildren) adoptTree(c.get());
  }

  // ── Native functions ──────────────────────────────────────────────────────
#define GLINT_JS_FN(name) static JSValue name(JSContext* c, JSValueConst, int, JSValueConst* a)
#define GLINT_JS_NODE(var, arg) auto* var = of(c)->find(c, arg); if (!var) return JS_NULL

  GLINT_JS_FN(tag) { GLINT_JS_NODE(n, a[0]); return JS_NewString(c, n->el->tagName()); }

  GLINT_JS_FN(getAttr)
  {
    GLINT_JS_NODE(n, a[0]);
    const auto k = str(c, a[1]);
    if (k == "id")    return n->el->id.empty() ? JS_NULL : jstr(c, n->el->id);
    if (k == "class") return n->el->className.empty() ? JS_NULL : jstr(c, n->el->className);
    bool found = false;
    const auto v = n->el->getAttribute(k, found);
    return found ? jstr(c, v) : JS_NULL;
  }
  GLINT_JS_FN(setAttr)
  {
    GLINT_JS_NODE(n, a[0]);
    const auto k = str(c, a[1]);
    const auto v = str(c, a[2]);
    if (k == "id")         { n->el->id = v; n->el->className = std::string(n->el->className); }
    else if (k == "class") of(c)->doc.setClass(*n->el, v);
    else if (k == "style") { n->css.clear(); n->cssRead = true; readCss(*n, v); rebuildStyle(*n); }
    else                   { n->el->setAttribute(k, v); typed(n->el, k, &v); }
    return JS_UNDEFINED;
  }
  // Controls keep some attributes in fields of their own. Null: removed.
  static void typed(glint_element* el, const std::string& k, const std::string* v)
  {
    const auto num = [&](float otherwise) {
      char* end = nullptr;
      const float f = v ? std::strtof(v->c_str(), &end) : 0.f;
      return v && end != v->c_str() ? f : otherwise;
    };
    const std::string text = v ? *v : std::string();
    if (auto* i = dynamic_cast<glint_input*>(el))
    {
      using lim = std::numeric_limits<float>;
      if (k == "type")             { i->type = text; if (text == "range" && i->step == 0.f) i->step = 1.f; if (text == "checkbox" || text == "radio") i->checkSize = 13.f; }
      else if (k == "min")         i->min = num(lim::lowest());
      else if (k == "max")         i->max = num(lim::max());
      else if (k == "step")        i->step = num(i->type == "range" ? 1.f : 0.f);
      else if (k == "maxlength")   i->maxlength = static_cast<int>(num(-1.f));
      else if (k == "name")        i->name = text;
      else if (k == "accept")      i->accept = text;
      else if (k == "placeholder") i->placeholder = text;
      else if (k == "disabled")    i->disabled = v != nullptr;
      else if (k == "readonly")    i->readonly = v != nullptr;
      else if (k == "multiple")    i->multiple = v != nullptr;
      else if (k == "checked")     i->checked = v != nullptr;
      else return;
    }
    else if (auto* s = dynamic_cast<glint_select*>(el))
    {
      if (k == "disabled") s->disabled = v != nullptr;
      else if (k == "name") s->name = text;
      else return;
    }
    else return;
    el->setDirty(false);
  }
  GLINT_JS_FN(removeAttr)
  {
    GLINT_JS_NODE(n, a[0]);
    const auto k = str(c, a[1]);
    if (k == "id") n->el->id.clear();
    else if (k == "style") { n->css.clear(); n->cssRead = true; rebuildStyle(*n); }
    else if (k == "class") of(c)->doc.setClass(*n->el, "");
    else { n->el->removeAttribute(k); typed(n->el, k, nullptr); }
    return JS_UNDEFINED;
  }

  static void readCss(node& n, const std::string& text)
  {
    for (const auto& d : GlintCssParser::parseInlineStyle(text)) n.css.emplace_back(d.property, d.value);
  }
  static void inlineCss(node& n)
  {
    if (n.cssRead) return;
    n.cssRead = true;
    bool found = false;
    readCss(n, n.el->getAttribute("style", found));
  }
  // glint_style can't unset one property, so start over from the declarations.
  static void rebuildStyle(node& n)
  {
    glint_document::clearInlineStyle(n.el);
    for (const auto& d : n.css) glint_document::setInlineStyle(n.el, d.first, d.second);
    if (n.el->mRoot) n.el->mRoot->refreshInlineStyle(n.el);
    n.el->notifyStyleChanged();
    n.el->setDirty(false);
  }

  // A shader the element has by its filter: shader(id, name). False when it has none by that id.
  static glint_shader_base* shaderOf(node& n, const std::string& id)
  {
    auto it = n.el->shaders.find(id);
    return it == n.el->shaders.end() ? nullptr : it->second.get();
  }
  // A number, a pair [x, y] or a CSS colour, as the shader's uniform float, float2 or half4
  GLINT_JS_FN(shaderParam)
  {
    GLINT_JS_NODE(n, a[0]);
    auto* s = shaderOf(*n, str(c, a[1]));
    if (!s) return JS_FALSE;
    sk_shader_param v;
    double x = 0, y = 0;
    if (JS_IsNumber(a[3])) { JS_ToFloat64(c, &x, a[3]); v = float(x); }
    else if (JS_IsArray(a[3]))
    {
      JSValue l = JS_GetPropertyStr(c, a[3], "length");
      int32_t len = 0;
      JS_ToInt32(c, &len, l);
      JS_FreeValue(c, l);
      JSValue px = JS_GetPropertyUint32(c, a[3], 0), py = JS_GetPropertyUint32(c, a[3], 1);
      const bool ok = len == 2 && JS_IsNumber(px) && JS_IsNumber(py);
      if (ok) { JS_ToFloat64(c, &x, px); JS_ToFloat64(c, &y, py); }
      JS_FreeValue(c, px);
      JS_FreeValue(c, py);
      if (!ok) return JS_ThrowTypeError(c, "setShaderParam: a pair is [x, y]");
      v = SkV2{ float(x), float(y) };
    }
    else if (JS_IsString(a[3]))
    {
      const auto t = str(c, a[3]);
      if (t.empty() || !GlintCssValues::looksLikeColor(t)) return JS_ThrowTypeError(c, "setShaderParam: not a colour: %s", t.c_str());
      v = sk_color(t.c_str()).value;
    }
    else return JS_ThrowTypeError(c, "setShaderParam: a number, [x, y] or a colour");
    s->params[str(c, a[2])] = v;
    n->el->setPaintOnlyDirty();   // a uniform moves pixels, not boxes
    return JS_TRUE;
  }
  // Animated, the element draws a frame after each one; still, only when something changes
  GLINT_JS_FN(shaderAnimated)
  {
    GLINT_JS_NODE(n, a[0]);
    auto* s = shaderOf(*n, str(c, a[1]));
    if (!s) return JS_FALSE;
    s->animated = JS_ToBool(c, a[2]);
    n->el->setPaintOnlyDirty();
    return JS_TRUE;
  }

  GLINT_JS_FN(setStyle)
  {
    GLINT_JS_NODE(n, a[0]);
    const auto k = str(c, a[1]);
    const auto v = str(c, a[2]);
    inlineCss(*n);
    auto it = std::find_if(n->css.begin(), n->css.end(), [&](const auto& d) { return d.first == k; });
    if (v.empty())
    {
      if (it == n->css.end()) return JS_UNDEFINED;
      n->css.erase(it);
      rebuildStyle(*n);
      return JS_UNDEFINED;
    }
    const bool added = it == n->css.end();
    if (added) n->css.emplace_back(k, v); else if (it->second == v) return JS_UNDEFINED; else it->second = v;
    glint_document::setInlineStyle(n->el, k, v);
    if (GlintCssValues::isCustom(k) || GlintCssValues::isDynamic(v))
    {
      // [style*="--x"] can tell that it is there now.
      if (added)
      {
        std::string all;
        for (const auto& d : n->css) all += d.first + ": " + d.second + "; ";
        n->el->setAttribute("style", all);
      }
      if (n->el->mRoot) n->el->mRoot->refreshInlineStyle(n->el);
      return JS_UNDEFINED;
    }
    if (dynamic_cast<glint_svg_shape*>(n->el))   // drawn from its attributes
    {
      std::string all;
      for (const auto& d : n->css) all += d.first + ": " + d.second + "; ";
      n->el->setAttribute("style", all);
    }
    n->el->notifyStyleChanged();
    n->el->setDirty(false);
    return JS_UNDEFINED;
  }
  GLINT_JS_FN(computed)
  {
    GLINT_JS_NODE(n, a[0]);
    const auto k = str(c, a[1]);
    if (GlintCssValues::isCustom(k))
      return jstr(c, n->el->cssVariable(k));
    if (n->el->mRoot) of(c)->doc.layoutIfNeeded();
    if (k == "display") return jstr(c, n->el->computedStyle.display.empty() ? "block" : n->el->computedStyle.display);
    std::string camel;
    for (size_t i = 0; i < k.size(); ++i)
      if (k[i] == '-' && i + 1 < k.size()) camel += static_cast<char>(std::toupper(static_cast<unsigned char>(k[++i]))); else camel += k[i];
    return jstr(c, glint_style_get_by_name(n->el->computedStyle, camel));
  }
  GLINT_JS_FN(getStyle)
  {
    GLINT_JS_NODE(n, a[0]);
    const auto k = str(c, a[1]);
    inlineCss(*n);
    for (const auto& d : n->css) if (d.first == k) return jstr(c, d.second);
    return jstr(c, "");
  }

  GLINT_JS_FN(getText) { GLINT_JS_NODE(n, a[0]); return jstr(c, text(n->el)); }
  GLINT_JS_FN(setText)
  {
    GLINT_JS_NODE(n, a[0]);
    const auto v = str(c, a[1]);
    const bool real = std::any_of(n->el->mChildren.begin(), n->el->mChildren.end(),
                                  [&](const auto& ch) { return !isInternal(n->el, ch.get()); });
    if (real) of(c)->clear(n->el);
    else if (n->el->innerText == v) return JS_UNDEFINED;
    n->el->innerText = v;
    n->el->setDirty(false);
    return JS_UNDEFINED;
  }
  GLINT_JS_FN(setHtml)
  {
    GLINT_JS_NODE(n, a[0]);
    of(c)->clear(n->el);
    return of(c)->addHtml(n->el, str(c, a[1]), nullptr);
  }
  // At the start (true) or end of the element.
  GLINT_JS_FN(insertHtml)
  {
    GLINT_JS_NODE(n, a[0]);
    of(c)->splitText(n->el);
    const auto& kids = n->el->mChildren;
    return of(c)->addHtml(n->el, str(c, a[1]), JS_ToBool(c, a[2]) && !kids.empty() ? kids.front().get() : nullptr);
  }
  JSValue addHtml(glint_element* el, const std::string& html, glint_element* before)
  {
    JSContext* c = ctx;
    const size_t old = el->mChildren.size();
    const auto r = glint_html_append(el, html);
    if (!r.ok) return JS_ThrowSyntaxError(c, "HTML: %s", r.error.c_str());
    std::vector<glint_element*> added;
    for (size_t i = old; i < el->mChildren.size(); ++i) added.push_back(el->mChildren[i].get());
    for (auto* e : added) { adoptTree(e); if (before) el->insertBefore(e, before); }
    el->setDirty(false);
    return JS_UNDEFINED;
  }
  // An element's own text becomes a child once it gets others.
  void splitText(glint_element* el)
  {
    if (el->innerText.empty() || dynamic_cast<glint_svg_shape*>(el)) return;
    auto* run = new glint_element();
    run->typeNameOverride = "#text";
    run->style.display = "inline";
    run->innerText = el->innerText;
    el->innerText.clear();
    el->insertBefore(run, el->mChildren.empty() ? nullptr : el->mChildren.front().get());
  }

  // Children JS has seen stay alive outside the tree, as in the DOM.
  void clear(glint_element* el)
  {
    std::vector<glint_element*> keep;
    for (auto& ch : el->mChildren)
      if (handles.count(ch.get())) keep.push_back(ch.get());
    for (auto* k : keep) detachNode(k);
    el->clearChildren();
    el->innerText.clear();
  }
  void detachNode(glint_element* el)
  {
    if (!el->mParent) return;
    auto& n = nodes[handle(el)];
    n.owned = el->mParent->detachChild(el);
  }

  GLINT_JS_FN(getValue)
  {
    GLINT_JS_NODE(n, a[0]);
    if (auto* i = dynamic_cast<glint_input*>(n->el)) return jstr(c, i->getValue());
    if (auto* s = dynamic_cast<glint_select*>(n->el))
      return jstr(c, s->selectedValue());
    bool found = false;
    return jstr(c, n->el->getAttribute("value", found));
  }
  GLINT_JS_FN(setValue)
  {
    GLINT_JS_NODE(n, a[0]);
    const auto v = str(c, a[1]);
    // Setting a value from script fires no event, as in the DOM.
    if (auto* i = dynamic_cast<glint_input*>(n->el))
    {
      auto cb = std::move(i->onChange);
      i->onChange = nullptr;
      i->setValue(v);
      i->onChange = std::move(cb);
    }
    else if (auto* s = dynamic_cast<glint_select*>(n->el))
    {
      const auto& values = s->optionValues.empty() ? s->options : s->optionValues;
      const auto it = std::find(values.begin(), values.end(), v);
      s->selectedIndex = it == values.end() ? -1 : static_cast<int>(it - values.begin());
    }
    else n->el->setAttribute("value", v);
    n->el->setDirty(false);
    return JS_UNDEFINED;
  }
  GLINT_JS_FN(getChecked)
  {
    GLINT_JS_NODE(n, a[0]);
    auto* i = dynamic_cast<glint_input*>(n->el);
    return JS_NewBool(c, i && i->checked);
  }
  GLINT_JS_FN(setChecked)
  {
    GLINT_JS_NODE(n, a[0]);
    auto* i = dynamic_cast<glint_input*>(n->el);
    const bool on = JS_ToBool(c, a[1]);
    if (i) i->setChecked(on);
    return JS_UNDEFINED;
  }

  // Options of a <select>: labels, values and group labels.
  static std::vector<std::string> strings(JSContext* c, JSValueConst v)
  {
    std::vector<std::string> out;
    JSValue len = JS_GetPropertyStr(c, v, "length");
    uint32_t n = 0;
    JS_ToUint32(c, &n, len);
    JS_FreeValue(c, len);
    for (uint32_t i = 0; i < n; ++i)
    {
      JSValue e = JS_GetPropertyUint32(c, v, i);
      out.push_back(str(c, e));
      JS_FreeValue(c, e);
    }
    return out;
  }
  static std::vector<bool> flags(JSContext* c, JSValueConst v)
  {
    std::vector<bool> out;
    for (const auto& s : strings(c, v)) out.push_back(s == "true");
    return out;
  }
  GLINT_JS_FN(setOptions)
  {
    GLINT_JS_NODE(n, a[0]);
    auto* s = dynamic_cast<glint_select*>(n->el);
    if (!s) return JS_UNDEFINED;
    const std::string was = s->selectedValue();
    s->options = strings(c, a[1]);
    s->optionValues = strings(c, a[2]);
    s->optionGroups = strings(c, a[3]);
    s->optionHidden = flags(c, a[4]);
    s->optionDisabled = flags(c, a[5]);
    const auto it = std::find(s->optionValues.begin(), s->optionValues.end(), was);
    s->selectedIndex = it != s->optionValues.end() ? static_cast<int>(it - s->optionValues.begin()) : s->options.empty() ? -1 : 0;
    s->setDirty(false);
    return JS_UNDEFINED;
  }
  GLINT_JS_FN(getOptions)   // [labels, values, groups]
  {
    GLINT_JS_NODE(n, a[0]);
    auto* s = dynamic_cast<glint_select*>(n->el);
    JSValue out = JS_NewArray(c);
    if (!s) return out;
    const std::vector<std::string>* lists[] = { &s->options, s->optionValues.empty() ? &s->options : &s->optionValues, &s->optionGroups };
    for (uint32_t l = 0; l < 3; ++l)
    {
      JSValue list = JS_NewArray(c);
      for (uint32_t i = 0; i < lists[l]->size(); ++i) JS_SetPropertyUint32(c, list, i, jstr(c, (*lists[l])[i]));
      JS_SetPropertyUint32(c, out, l, list);
    }
    return out;
  }
  GLINT_JS_FN(getSelected)
  {
    GLINT_JS_NODE(n, a[0]);
    auto* s = dynamic_cast<glint_select*>(n->el);
    return JS_NewInt32(c, s ? s->selectedIndex : -1);
  }
  GLINT_JS_FN(setSelected)
  {
    GLINT_JS_NODE(n, a[0]);
    int32_t i = -1;
    JS_ToInt32(c, &i, a[1]);
    if (auto* s = dynamic_cast<glint_select*>(n->el))
    {
      s->selectedIndex = i >= 0 && i < static_cast<int>(s->options.size()) ? i : -1;
      s->setDirty(false);
    }
    return JS_UNDEFINED;
  }

  GLINT_JS_FN(focused)
  {
    return JS_NewInt32(c, of(c)->handle(of(c)->visible(of(c)->doc.activeNode())));
  }
  GLINT_JS_FN(hit)
  {
    double x = 0, y = 0;
    JS_ToFloat64(c, &x, a[0]);
    JS_ToFloat64(c, &y, a[1]);
    of(c)->doc.layoutIfNeeded();
    return JS_NewInt32(c, of(c)->handle(of(c)->visible(of(c)->doc.elementFromPoint(static_cast<float>(x), static_cast<float>(y)))));
  }
  // The page's element for a text run or a part of a control.
  static glint_element* visible(glint_element* el)
  {
    glint_element* out = el;
    for (; el; el = el->mParent)
      if (!std::strcmp(el->tagName(), "#text")) out = el->mParent;
      else if (dynamic_cast<glint_input*>(el) || dynamic_cast<glint_select*>(el)) out = el;
    return out;
  }

  // Registers a font file for the page and its canvases. False: not a font.
  GLINT_JS_FN(addFont)
  {
    const auto family = str(c, a[0]);
    size_t n = 0;
    const uint8_t* bytes = JS_GetUint8Array(c, &n, a[1]);
    if (!bytes) return JS_EXCEPTION;
    auto mgr = glint_font_registry::systemFontMgr();
    auto face = mgr ? mgr->makeFromData(SkData::MakeWithCopy(bytes, n)) : nullptr;
    if (!face) return JS_FALSE;
    for (const auto& key : { family, family + "@400" })
    {
      glint_font_registry::registerTypeface(key, face);
      glint_font_registry::markLoaded(key);
    }
    glint_font_registry::registerTypefaceAxes(family, 400, "normal", face, family);
    of(c)->doc.setDirty(false);
    return JS_TRUE;
  }

  GLINT_JS_FN(children)
  {
    GLINT_JS_NODE(n, a[0]);
    std::vector<glint_element*> els;
    for (auto& ch : n->el->mChildren)
      if (!isInternal(n->el, ch.get()) && std::strcmp(ch->tagName(), "#text") != 0) els.push_back(ch.get());
    return of(c)->list(els);
  }
  GLINT_JS_FN(parent) { GLINT_JS_NODE(n, a[0]); return JS_NewInt32(c, of(c)->handle(n->el->mParent)); }
  GLINT_JS_FN(connected) { GLINT_JS_NODE(n, a[0]); return JS_NewBool(c, n->el->mRoot != nullptr); }

  GLINT_JS_FN(create)
  {
    static const char* components[] = { "input", "img", "button", "select", "form", "textarea", "canvas" };
    const auto t = str(c, a[0]);
    glint_element* el = nullptr;
    for (const char* k : components) if (t == k) el = glint_element::createElement(t);
    if (JS_ToBool(c, a[1])) el = t == "svg" ? static_cast<glint_element*>(new glint_inline_svg()) : new glint_svg_shape(t);
    if (!el) { el = new glint_element(); el->typeNameOverride = t; }
    if (auto* s = dynamic_cast<glint_select*>(el)) s->placeholder.clear();
    if (t == "form") el->style.width = glint_style{}.width;
    el->setAttribute("data-glint-html", "");   // scope of the HTML default styles
    const int h = of(c)->handle(el);
    of(c)->nodes[h].owned.reset(el);
    of(c)->adopt(el);
    return JS_NewInt32(c, h);
  }

  GLINT_JS_FN(insert)
  {
    GLINT_JS_NODE(p, a[0]);
    GLINT_JS_NODE(n, a[1]);
    auto* ref = of(c)->find(c, a[2]);
    for (auto* e = p->el; e; e = e->mParent)
      if (e == n->el) return JS_ThrowTypeError(c, "cannot insert an element into itself");
    if (n->el->mParent && n->el->mParent != p->el) of(c)->detachNode(n->el);
    of(c)->splitText(p->el);
    n->owned.release();   // the parent owns it from here
    int32_t at = 0;
    JS_ToInt32(c, &at, a[2]);
    glint_element* before = ref ? ref->el : nullptr;
    if (at < 0 && !p->el->mChildren.empty()) before = p->el->mChildren.front().get();   // first of all, text included
    if (before != n->el) p->el->insertBefore(n->el, before);
    return JS_UNDEFINED;
  }
  GLINT_JS_FN(detach) { GLINT_JS_NODE(n, a[0]); of(c)->detachNode(n->el); return JS_UNDEFINED; }

  GLINT_JS_FN(query)
  {
    GLINT_JS_NODE(n, a[0]);
    const auto s = str(c, a[1]);
    if (JS_ToBool(c, a[2])) return of(c)->list(n->el->querySelectorAll(s));
    auto* r = n->el->querySelector(s);
    return of(c)->list(r ? std::vector<glint_element*>{ r } : std::vector<glint_element*>{});
  }
  GLINT_JS_FN(matches)
  {
    GLINT_JS_NODE(n, a[0]);
    const auto s = str(c, a[1]);
    auto& cache = of(c)->selectors;
    auto it = cache.find(s);
    if (it == cache.end()) it = cache.emplace(s, GlintCssParser::parseSelector(s)).first;
    return JS_NewBool(c, it->second.matches(GlintCssDomAdapter(n->el)));
  }

  GLINT_JS_FN(rect)
  {
    GLINT_JS_NODE(n, a[0]);
    if (n->el->mRoot) of(c)->doc.layoutIfNeeded();
    auto r = n->el->GetPaintRECT();
    for (const auto* p = n->el->mParent; p; p = p->mParent)
    {
      r.L -= p->mScrollLeft; r.R -= p->mScrollLeft;
      r.T -= p->mScrollTop;  r.B -= p->mScrollTop;
    }
    JSValue v = JS_NewArray(c);
    const float f[4] = { r.L, r.T, r.R, r.B };
    for (uint32_t i = 0; i < 4; ++i) JS_SetPropertyUint32(c, v, i, JS_NewFloat64(c, f[i]));
    return v;
  }

  GLINT_JS_FN(scroll)   // [left, top, width, height]; with arguments, scrolls there first
  {
    GLINT_JS_NODE(n, a[0]);
    if (n->el->mRoot) of(c)->doc.layoutIfNeeded();
    if (JS_IsNumber(a[1]))
    {
      double x = 0, y = 0;
      JS_ToFloat64(c, &x, a[1]);
      JS_ToFloat64(c, &y, a[2]);
      n->el->scrollTo(static_cast<float>(x), static_cast<float>(y));
      n->el->setDirty(false);
    }
    JSValue v = JS_NewArray(c);
    const auto r = n->el->GetPaintRECT();
    const float f[4] = { n->el->mScrollLeft, n->el->mScrollTop, std::max(r.W(), n->el->mScrollWidth), std::max(r.H(), n->el->mScrollHeight) };
    for (uint32_t i = 0; i < 4; ++i) JS_SetPropertyUint32(c, v, i, JS_NewFloat64(c, f[i]));
    return v;
  }

  GLINT_JS_FN(focus)
  {
    GLINT_JS_NODE(n, a[0]);
    if (JS_ToBool(c, a[1])) of(c)->doc.focusFromScript(n->el); else n->el->Blur();
    return JS_UNDEFINED;
  }

  GLINT_JS_FN(selectText)
  {
    GLINT_JS_NODE(n, a[0]);
    if (auto* i = dynamic_cast<glint_input*>(n->el)) i->selectText();
    return JS_UNDEFINED;
  }
  GLINT_JS_FN(activate) { GLINT_JS_NODE(n, a[0]); of(c)->doc.activate(n->el); return JS_UNDEFINED; }
  GLINT_JS_FN(hasFocus) { return JS_NewBool(c, of(c)->doc.hasWindowFocus()); }
  GLINT_JS_FN(media) { return JS_NewBool(c, of(c)->doc.matchesMedia(str(c, a[0]))); }

  GLINT_JS_FN(stored)   // (key): its value or null; without one, all keys
  {
    const auto& s = of(c)->api.storage;
    if (JS_IsString(a[0]))
    {
      const auto it = s.find(str(c, a[0]));
      return it == s.end() ? JS_NULL : jstr(c, it->second);
    }
    JSValue keys = JS_NewArray(c);
    uint32_t n = 0;
    for (const auto& e : s) JS_SetPropertyUint32(c, keys, n++, jstr(c, e.first));
    return keys;
  }
  GLINT_JS_FN(store)   // (key, value or null)
  {
    auto& s = of(c)->api.storage;
    const auto k = str(c, a[0]);
    const auto it = s.find(k);
    if (JS_IsNull(a[1])) { if (it == s.end()) return JS_UNDEFINED; s.erase(it); }
    else
    {
      const auto v = str(c, a[1]);
      if (it != s.end() && it->second == v) return JS_UNDEFINED;
      s[k] = v;
    }
    if (of(c)->api.onStorage) of(c)->api.onStorage();
    return JS_UNDEFINED;
  }

  GLINT_JS_FN(utf8)
  {
    const auto s = str(c, a[0]);
    return JS_NewUint8ArrayCopy(c, reinterpret_cast<const uint8_t*>(s.data()), s.size());
  }
  GLINT_JS_FN(fromUtf8)
  {
    size_t n = 0;
    const uint8_t* bytes = JS_GetUint8Array(c, &n, a[0]);
    if (JS_HasException(c)) return JS_EXCEPTION;
    return n ? JS_NewStringLen(c, reinterpret_cast<const char*>(bytes), n) : JS_NewString(c, "");
  }

  GLINT_JS_FN(listen)
  {
    GLINT_JS_NODE(n, a[0]);
    int32_t h = 0;
    JS_ToInt32(c, &h, a[0]);
    impl* self = of(c);
    n->el->addEventListener(str(c, a[1]),
      [self, alive = std::weak_ptr<char>(self->life), h, type = str(c, a[2])](glint_event& e) {
        if (!alive.expired()) self->dispatch(h, type, e);
      });
    return JS_UNDEFINED;
  }

  GLINT_JS_FN(log_) { of(c)->log(str(c, a[0]), str(c, a[1])); return JS_UNDEFINED; }
  GLINT_JS_FN(now_) { return JS_NewFloat64(c, of(c)->now()); }
  GLINT_JS_FN(pixelRatio) { return JS_NewFloat64(c, of(c)->doc.devicePixelRatio); }
  // A layout is due: the page is told when it ran (onLaidOut).
  GLINT_JS_FN(layoutPending)
  {
    const bool due = of(c)->doc.layoutPending();
    if (due) of(c)->waitingForLayout = true;
    return JS_NewBool(c, due);
  }
  GLINT_JS_FN(viewport) { const auto& r = of(c)->doc.mCanvas.mRect; return jstr(c, std::to_string(r.W()) + "x" + std::to_string(r.H())); }
  GLINT_JS_FN(schedule) { if (of(c)->api.onSchedule) of(c)->api.onSchedule(); return JS_UNDEFINED; }
  // Each timer and animation frame has a budget of its own.
  GLINT_JS_FN(restart_) { if (of(c)->depth == 1) of(c)->restart(); return JS_UNDEFINED; }

  static JSValue callHost(JSContext* c, JSValueConst, int argc, JSValueConst* a, int magic)
  {
    return jstr(c, of(c)->hostFns[magic](argc ? str(c, a[0]) : std::string()));
  }

  // ── Shared variables and buffers ──────────────────────────────────────────
  static JSValue toJs(JSContext* c, const value& v)
  {
    if (auto* b = std::get_if<bool>(&v)) return JS_NewBool(c, *b);
    if (auto* d = std::get_if<double>(&v)) return JS_NewNumber(c, *d);
    return jstr(c, std::get<std::string>(v));
  }
  static std::optional<value> fromJs(JSContext* c, JSValueConst v)
  {
    if (JS_IsBool(v)) return value(JS_ToBool(c, v) != 0);
    if (JS_IsNumber(v)) { double d = 0; JS_ToFloat64(c, &d, v); return value(d); }
    if (JS_IsString(v)) return value(str(c, v));
    return std::nullopt;
  }

  static shared* sharedAt(JSContext* c, int slot)
  {
    auto& m = *of(c);
    auto it = m.shares.find(m.slots[slot]);
    if (it != m.shares.end() && it->second.slot == slot) return &it->second;
    JS_ThrowReferenceError(c, "host.%s is no longer shared", m.slots[slot].c_str());
    return nullptr;
  }
  static JSValue getShared(JSContext* c, JSValueConst, int, JSValueConst*, int slot)
  {
    auto* s = sharedAt(c, slot);
    return s ? toJs(c, s->get()) : JS_EXCEPTION;
  }
  static JSValue setShared(JSContext* c, JSValueConst, int, JSValueConst* a, int slot)
  {
    static const char* types[] = { "boolean", "number", "string" };
    auto* s = sharedAt(c, slot);
    if (!s) return JS_EXCEPTION;
    const char* name = of(c)->slots[slot].c_str();
    if (!s->set) return JS_ThrowTypeError(c, "host.%s is read-only", name);
    const auto v = fromJs(c, a[0]);
    const auto want = s->get().index();
    if (!v || v->index() != want) return JS_ThrowTypeError(c, "host.%s must be a %s", name, types[want]);
    s->set(*v);
    return JS_UNDEFINED;
  }

  void unshare(const std::string& name)
  {
    auto it = shares.find(name);
    if (it == shares.end()) return;
    JS_DetachArrayBuffer(ctx, it->second.buffer);
    JS_FreeValue(ctx, it->second.buffer);
    shares.erase(it);
    JSAtom key = JS_NewAtomLen(ctx, name.data(), name.size());
    JS_DeleteProperty(ctx, host, key, 0);
    JS_FreeAtom(ctx, key);
  }

  // The function for a path, compiled on first use. Undefined when it doesn't parse.
  JSValueConst access(std::unordered_map<std::string, JSValue>& cache, const std::string& path,
                      const char* before, const char* after)
  {
    auto it = cache.find(path);
    if (it != cache.end()) return it->second;
    const std::string src = before + path + after;
    JSValue f = JS_Eval(ctx, src.c_str(), src.size(), "path", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(f)) { JS_FreeValue(ctx, JS_GetException(ctx)); f = JS_UNDEFINED; }
    return cache[path] = f;
  }
};

glint_js_runtime::glint_js_runtime(glint_document& doc, glint_element* body)
  : mImpl(std::make_unique<impl>(*this, doc))
{
  auto& m = *mImpl;
  doc.onMediaChange = [this] { mediaChanged(); };
  doc.onLaidOut = [this] {
    if (!mImpl->waitingForLayout) return;
    mImpl->waitingForLayout = false;
    if (onSchedule) onSchedule();
  };
  m.rt = JS_NewRuntime();
  m.ctx = JS_NewContext(m.rt);
  JS_SetContextOpaque(m.ctx, &m);
  JS_SetHostPromiseRejectionTracker(m.rt, impl::tracker, nullptr);
  JS_SetInterruptHandler(m.rt, impl::interrupt, &m);
  m.body = m.handle(body ? body : &doc.mCanvas);

  JSValue n = JS_NewObject(m.ctx);
  const struct { const char* name; JSCFunction* fn; int args; } fns[] = {
    { "tag", impl::tag, 1 }, { "getAttr", impl::getAttr, 2 }, { "setAttr", impl::setAttr, 3 },
    { "removeAttr", impl::removeAttr, 2 }, { "setStyle", impl::setStyle, 3 }, { "getStyle", impl::getStyle, 2 },
    { "getText", impl::getText, 1 }, { "setText", impl::setText, 2 }, { "setHtml", impl::setHtml, 2 },
    { "getValue", impl::getValue, 1 }, { "setValue", impl::setValue, 2 }, { "getChecked", impl::getChecked, 1 },
    { "children", impl::children, 1 }, { "parent", impl::parent, 1 }, { "connected", impl::connected, 1 },
    { "create", impl::create, 2 }, { "insertHtml", impl::insertHtml, 3 }, { "computed", impl::computed, 2 },
    { "setChecked", impl::setChecked, 2 }, { "setOptions", impl::setOptions, 6 }, { "getOptions", impl::getOptions, 1 },
    { "getSelected", impl::getSelected, 1 }, { "setSelected", impl::setSelected, 2 }, { "focused", impl::focused, 0 },
    { "scroll", impl::scroll, 3 }, { "hit", impl::hit, 2 }, { "addFont", impl::addFont, 2 }, { "insert", impl::insert, 3 }, { "detach", impl::detach, 1 },
    { "query", impl::query, 3 }, { "matches", impl::matches, 2 }, { "rect", impl::rect, 1 },
    { "focus", impl::focus, 2 }, { "listen", impl::listen, 3 }, { "log", impl::log_, 2 },
    { "now", impl::now_, 0 }, { "schedule", impl::schedule, 0 }, { "restart", impl::restart_, 0 },
    { "pixelRatio", impl::pixelRatio, 0 }, { "layoutPending", impl::layoutPending, 0 }, { "viewport", impl::viewport, 0 }, { "selectText", impl::selectText, 1 }, { "activate", impl::activate, 1 },
    { "hasFocus", impl::hasFocus, 0 }, { "media", impl::media, 1 }, { "stored", impl::stored, 1 }, { "store", impl::store, 2 },
    { "utf8", impl::utf8, 1 }, { "fromUtf8", impl::fromUtf8, 1 },
    { "shaderParam", impl::shaderParam, 4 }, { "shaderAnimated", impl::shaderAnimated, 3 },
  };
  for (const auto& f : fns) JS_SetPropertyStr(m.ctx, n, f.name, JS_NewCFunction(m.ctx, f.fn, f.name, f.args));
  JS_SetPropertyStr(m.ctx, n, "body", JS_NewInt32(m.ctx, m.body));
  glint_js_add_canvas(m.ctx, &n, [](JSContext* c, int h) -> glint_element* {
    auto* f = impl::of(c)->find(c, JS_NewInt32(c, h));
    return f ? f->el : nullptr;
  });
  m.host = JS_NewObject(m.ctx);

  JSValue setup = JS_Eval(m.ctx, kGlintJsDom, std::strlen(kGlintJsDom), "glint_js_dom.js", JS_EVAL_TYPE_GLOBAL);
  JSValue args[2] = { n, m.host };
  JSValue dom = JS_Call(m.ctx, setup, JS_UNDEFINED, 2, args);
  if (JS_IsException(dom)) m.logException();
  else
  {
    m.onNative = JS_GetPropertyStr(m.ctx, dom, "onNative");
    m.pumpFn   = JS_GetPropertyStr(m.ctx, dom, "pump");
    m.delayFn  = JS_GetPropertyStr(m.ctx, dom, "nextDelay");
    m.dropFn   = JS_GetPropertyStr(m.ctx, dom, "drop");
    m.mediaFn  = JS_GetPropertyStr(m.ctx, dom, "mediaChanged");
  }
  JS_FreeValue(m.ctx, dom);
  JS_FreeValue(m.ctx, setup);
  JS_FreeValue(m.ctx, n);
  m.adoptTree(m.nodes[m.body].el);
}

glint_js_runtime::~glint_js_runtime()
{
  auto& m = *mImpl;
  m.life.reset();
  m.doc.onMediaChange = nullptr;
  m.doc.onLaidOut = nullptr;
  for (JSValue v : { m.onNative, m.pumpFn, m.delayFn, m.dropFn, m.mediaFn, m.host }) JS_FreeValue(m.ctx, v);
  for (auto& r : m.rejected) { JS_FreeValue(m.ctx, r.first); JS_FreeValue(m.ctx, r.second); }
  for (auto& s : m.shares) JS_FreeValue(m.ctx, s.second.buffer);
  for (auto* cache : { &m.getters, &m.setters })
    for (auto& f : *cache) JS_FreeValue(m.ctx, f.second);
  JS_FreeContext(m.ctx);
  JS_FreeRuntime(m.rt);
}

bool glint_js_runtime::eval(std::string_view source, const std::string& name)
{
  const std::string s(source);   // QuickJS wants a terminating NUL
  impl::entry in(*mImpl);
  const bool ok = mImpl->finish(JS_Eval(mImpl->ctx, s.c_str(), s.size(), name.c_str(), JS_EVAL_TYPE_GLOBAL));
  mImpl->jobs();
  return ok;
}

bool glint_js_runtime::runScripts(const glint_html_result& page)
{
  bool ok = true;
  for (const auto& s : page.scripts)
  {
    if (s.src.empty()) { ok = eval(s.text, "page") && ok; continue; }
    std::ifstream in(s.src, std::ios::binary);
    if (!in) { mImpl->log("error", "can't read " + s.src); ok = false; continue; }
    ok = eval(std::string(std::istreambuf_iterator<char>(in), {}), s.src) && ok;
  }
  return ok;
}

void glint_js_runtime::mediaChanged()
{
  impl::entry in(*mImpl);
  mImpl->finish(JS_Call(mImpl->ctx, mImpl->mediaFn, JS_UNDEFINED, 0, nullptr));
  mImpl->jobs();
}

std::string glint_js_runtime::evalToString(std::string_view source)
{
  const std::string s(source);
  impl::entry in(*mImpl);
  JSValue v = JS_Eval(mImpl->ctx, s.c_str(), s.size(), "eval", JS_EVAL_TYPE_GLOBAL);
  if (JS_IsException(v)) { mImpl->logException(); return {}; }
  std::string out = impl::str(mImpl->ctx, v);
  JS_FreeValue(mImpl->ctx, v);
  mImpl->jobs();
  return out;
}

void glint_js_runtime::pump()
{
  impl::entry in(*mImpl);
  mImpl->finish(JS_Call(mImpl->ctx, mImpl->pumpFn, JS_UNDEFINED, 0, nullptr));
  mImpl->jobs();
  mImpl->sweep();
}

double glint_js_runtime::nextDelayMs() const
{
  double d = -1;
  JSValue v = JS_Call(mImpl->ctx, mImpl->delayFn, JS_UNDEFINED, 0, nullptr);
  JS_ToFloat64(mImpl->ctx, &d, v);
  JS_FreeValue(mImpl->ctx, v);
  return d;
}

size_t glint_js_runtime::memoryUsed() const
{
  JSMemoryUsage u;
  JS_ComputeMemoryUsage(mImpl->rt, &u);
  return static_cast<size_t>(u.memory_used_size);
}

void glint_js_runtime::expose(const std::string& name, std::function<std::string(const std::string&)> fn)
{
  mImpl->hostFns.push_back(std::move(fn));
  JS_SetPropertyStr(mImpl->ctx, mImpl->host, name.c_str(),
    JS_NewCFunctionMagic(mImpl->ctx, impl::callHost, name.c_str(), 1, JS_CFUNC_generic_magic,
                         static_cast<int>(mImpl->hostFns.size()) - 1));
}

void glint_js_runtime::shareVar(const std::string& name, std::function<value()> get, std::function<void(const value&)> set)
{
  auto& m = *mImpl;
  m.unshare(name);
  const int slot = static_cast<int>(m.slots.size());
  m.slots.push_back(name);
  auto& s = m.shares[name];
  s.get = std::move(get);
  s.set = std::move(set);
  s.slot = slot;
  JSAtom key = JS_NewAtomLen(m.ctx, name.data(), name.size());
  JS_DefinePropertyGetSet(m.ctx, m.host, key,
    JS_NewCFunctionMagic(m.ctx, impl::getShared, name.c_str(), 0, JS_CFUNC_generic_magic, slot),
    JS_NewCFunctionMagic(m.ctx, impl::setShared, name.c_str(), 1, JS_CFUNC_generic_magic, slot),
    JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
  JS_FreeAtom(m.ctx, key);
}

void glint_js_runtime::shareBytes(const std::string& name, void* data, size_t count, size_t size,
                                  bool isFloat, bool isSigned, bool readOnly)
{
  auto& m = *mImpl;
  m.unshare(name);
  const JSTypedArrayEnum type =
      isFloat   ? (size == 4 ? JS_TYPED_ARRAY_FLOAT32 : JS_TYPED_ARRAY_FLOAT64)
    : size == 1 ? (isSigned ? JS_TYPED_ARRAY_INT8 : JS_TYPED_ARRAY_UINT8)
    : size == 2 ? (isSigned ? JS_TYPED_ARRAY_INT16 : JS_TYPED_ARRAY_UINT16)
    : size == 4 ? (isSigned ? JS_TYPED_ARRAY_INT32 : JS_TYPED_ARRAY_UINT32)
                : (isSigned ? JS_TYPED_ARRAY_BIG_INT64 : JS_TYPED_ARRAY_BIG_UINT64);
  // No realloc function: QuickJS neither frees nor resizes the memory.
  JSValue buffer = JS_NewArrayBuffer(m.ctx, static_cast<uint8_t*>(data), count * size, 0, nullptr, nullptr, false);
  if (JS_IsException(buffer)) { m.logException(); return; }
  JSValueConst args[1] = { buffer };
  JSValue array = JS_NewTypedArray(m.ctx, 1, args, type);
  if (JS_IsException(array)) { m.logException(); JS_FreeValue(m.ctx, buffer); return; }
  // transfer() would move the memory to a buffer that unshare() can't detach.
  for (const char* k : { "transfer", "transferToFixedLength", "transferToImmutable" })
    JS_DefinePropertyValueStr(m.ctx, buffer, k, JS_UNDEFINED, 0);
  if (readOnly) JS_SetImmutableArrayBuffer(buffer, true);
  m.shares[name].buffer = buffer;
  JS_DefinePropertyValueStr(m.ctx, m.host, name.c_str(), array, JS_PROP_CONFIGURABLE | JS_PROP_ENUMERABLE);
}

void glint_js_runtime::unshare(const std::string& name) { mImpl->unshare(name); }

std::optional<glint_js_runtime::value> glint_js_runtime::getValue(const std::string& path)
{
  auto& m = *mImpl;
  JSValueConst f = m.access(m.getters, path, "(() => (", "))");
  if (JS_IsUndefined(f)) return std::nullopt;
  impl::entry in(m);
  JSValue r = JS_Call(m.ctx, f, JS_UNDEFINED, 0, nullptr);
  if (JS_IsException(r)) { JS_FreeValue(m.ctx, JS_GetException(m.ctx)); return std::nullopt; }
  auto v = impl::fromJs(m.ctx, r);
  JS_FreeValue(m.ctx, r);
  return v;
}

bool glint_js_runtime::setValue(const std::string& path, const value& v)
{
  auto& m = *mImpl;
  JSValueConst f = m.access(m.setters, path, "($value => { ", " = $value; })");
  if (JS_IsUndefined(f)) { m.log("error", "cannot assign to " + path); return false; }
  JSValue arg = impl::toJs(m.ctx, v);
  JSValueConst args[1] = { arg };
  impl::entry in(m);
  const bool ok = m.finish(JS_Call(m.ctx, f, JS_UNDEFINED, 1, args));
  JS_FreeValue(m.ctx, arg);
  m.jobs();
  return ok;
}

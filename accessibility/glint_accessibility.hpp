#pragma once

/**
 * glint_accessibility.hpp - a document as a screen reader sees it: controls and
 * text with a role, a name and a value, read from the elements and their role,
 * aria-* and label. The platform's side of it is glint_accessibility_mac.mm and
 * glint_accessibility_win32.hpp.
 *
 * A snapshot: build it again to see changes. UI thread only.
 */

#include "../glint_document.hpp"
#include "../components/glint_button.hpp"
#include "../components/glint_image.hpp"
#include "../components/glint_select.hpp"
#include "../components/glint_textarea.hpp"
#include "../components/input/glint_input.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

enum class glint_ax_role
{
  none, group, text, heading, button, checkbox, toggle, radio, radiogroup, slider, spinbutton, progress,
  textbox, combobox, link, image, list, listitem, tablist, tab, tabpanel, toolbar, dialog, menu, menuitem
};

inline const char* glint_ax_role_name(glint_ax_role role)
{
  static const char* const names[] = { "none", "group", "text", "heading", "button", "checkbox", "toggle", "radio",
    "radiogroup", "slider", "spinbutton", "progress", "textbox", "combobox", "link", "image", "list", "listitem",
    "tablist", "tab", "tabpanel", "toolbar", "dialog", "menu", "menuitem" };
  return names[static_cast<int>(role)];
}

struct glint_ax_node
{
  uint64_t            id = 0;            // the element's mId: the same in the next snapshot
  glint_element*      el = nullptr;      // valid while `life` is
  std::weak_ptr<void> life;
  int                 parent = -1;       // in glint_ax_tree::nodes; -1: the document
  std::vector<int>    children;
  glint_ax_role       role = glint_ax_role::none;
  std::string         name, value, description;
  bool                hasRange = false;  // slider, spinbutton, progress
  double              now = 0, min = 0, max = 0;
  int                 checked = -1;      // 0, 1, 2 mixed; -1: can't be (also selected tabs)
  int                 expanded = -1;     // 0, 1; -1: can't be
  int                 level = 0;         // of a heading
  bool                disabled = false, focusable = false, focused = false, readonly = false, multiline = false;
  glint_rect          rect;              // in the view, logical pixels
};

struct glint_ax_live { uint64_t id = 0; std::string text; bool assertive = false; };

struct glint_ax_tree
{
  std::vector<glint_ax_node> nodes;      // in document order
  std::vector<int>           roots;
  std::vector<glint_ax_live> live;       // regions whose changes are spoken
  std::unordered_map<uint64_t, int> byId;

  const glint_ax_node* find(uint64_t id) const
  {
    const auto it = byId.find(id);
    return it == byId.end() ? nullptr : &nodes[static_cast<size_t>(it->second)];
  }
  const glint_ax_node* focused() const
  {
    for (const auto& n : nodes) if (n.focused) return &n;
    return nullptr;
  }
  /** The innermost node at a point of the view. */
  const glint_ax_node* at(float x, float y) const
  {
    const glint_ax_node* hit = nullptr;
    const std::vector<int>* in = &roots;
    while (in)
    {
      const auto* level = in;
      in = nullptr;
      for (auto i = level->rbegin(); i != level->rend() && !in; ++i)
        if (const auto& n = nodes[static_cast<size_t>(*i)]; n.rect.Contains(x, y)) { hit = &n; in = &n.children; }
    }
    return hit;
  }
};

namespace glint_ax_detail
{
  using role = glint_ax_role;

  inline std::string attr(const glint_element& el, const char* name, bool* has = nullptr)
  {
    bool found = false;
    auto v = el.getAttribute(name, found);
    if (has) *has = found;
    return found ? v : std::string();
  }

  inline std::string collapsed(const std::string& s)
  {
    std::string out;
    for (const char c : s)
    {
      if (c != ' ' && c != '\n' && c != '\t' && c != '\r') out += c;
      else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
  }

  inline std::string number(double v)
  {
    char s[32];
    std::snprintf(s, sizeof s, "%g", v);
    return s;
  }

  inline bool hidden(const glint_element& el)
  {
    return el.isInspectorRemoved() || el.computedStyle.display == "none" || el.style.display == "none"
        || attr(el, "aria-hidden") == "true" || std::string_view(el.typeName()) == "::marker";
  }

  // The parts of a control and scrollbars are not content.
  inline bool part(const glint_element& parent, const glint_element* child)
  {
    return child == parent.mScrollbarV || child == parent.mScrollbarH || child == parent.mScrollCorner
        || dynamic_cast<const glint_input*>(&parent) || dynamic_cast<const glint_select*>(&parent)
        || dynamic_cast<const glint_textarea*>(&parent);
  }

  inline bool isInline(const glint_element& el) { return el.computedStyle.display.rfind("inline", 0) == 0; }

  inline void content(const glint_element& el, std::string& out, const glint_element* except = nullptr)
  {
    if (&el == except || hidden(el)) return;
    const bool block = !isInline(el);
    if (block) out += ' ';
    out += el.innerText;
    for (const auto& c : el.mChildren)
      if (!part(el, c.get())) content(*c, out, except);
    if (block) out += ' ';
  }

  inline role explicitRole(const std::string& r)
  {
    static const std::unordered_map<std::string_view, role> roles{
      { "button", role::button }, { "checkbox", role::checkbox }, { "switch", role::toggle }, { "radio", role::radio },
      { "radiogroup", role::radiogroup }, { "slider", role::slider }, { "scrollbar", role::none }, { "spinbutton", role::spinbutton },
      { "progressbar", role::progress }, { "meter", role::progress }, { "textbox", role::textbox }, { "searchbox", role::textbox },
      { "combobox", role::combobox }, { "link", role::link }, { "img", role::image }, { "image", role::image },
      { "heading", role::heading }, { "list", role::list }, { "listbox", role::list }, { "listitem", role::listitem },
      { "option", role::listitem }, { "tablist", role::tablist }, { "tab", role::tab }, { "tabpanel", role::tabpanel },
      { "toolbar", role::toolbar }, { "dialog", role::dialog }, { "alertdialog", role::dialog }, { "menu", role::menu },
      { "menubar", role::menu }, { "menuitem", role::menuitem }, { "group", role::group }, { "region", role::group },
      { "form", role::group }, { "application", role::group } };
    const auto it = roles.find(std::string_view(r).substr(0, r.find(' ')));
    return it == roles.end() ? role::none : it->second;
  }

  inline role roleOf(const glint_element& el)
  {
    const auto r = attr(el, "role");
    if (r == "none" || r == "presentation") return role::none;
    if (const auto e = explicitRole(r); e != role::none) return e;
    if (auto* i = dynamic_cast<const glint_input*>(&el))
    {
      const auto& t = i->type;
      if (t == "hidden") return role::none;
      if (t == "range") return role::slider;
      if (t == "checkbox") return role::checkbox;
      if (t == "radio") return role::radio;
      if (t == "button" || t == "submit" || t == "reset" || t == "image" || t == "file" || t == "color") return role::button;
      return role::textbox;
    }
    if (dynamic_cast<const glint_select*>(&el)) return role::combobox;
    if (dynamic_cast<const glint_textarea*>(&el)) return role::textbox;
    if (dynamic_cast<const glint_button*>(&el)) return role::button;
    const std::string_view tag = el.tagName();
    if (tag == "a") return el.hasAttribute("href") ? role::link : role::none;
    if (tag.size() == 2 && tag[0] == 'h' && tag[1] >= '1' && tag[1] <= '6') return role::heading;
    if (tag == "progress" || tag == "meter") return role::progress;
    if (tag == "img") return attr(el, "alt").empty() && attr(el, "aria-label").empty() ? role::none : role::image;
    if ((tag == "canvas" || tag == "svg") && el.hasAttribute("aria-label")) return role::image;
    if (tag == "ul" || tag == "ol") return role::list;
    if (tag == "li") return role::listitem;
    if (tag == "fieldset" || tag == "dialog") return role::group;
    if (el.mHasTabIndex || el.hasAttribute("aria-label") || el.hasAttribute("aria-labelledby")) return role::group;
    return role::none;
  }

  // What is inside belongs to the control, not beside it.
  inline bool leaf(role r)
  {
    switch (r)
    {
      case role::button: case role::checkbox: case role::toggle: case role::radio: case role::slider: case role::spinbutton:
      case role::progress: case role::textbox: case role::combobox: case role::image: case role::tab: case role::menuitem:
      case role::text: case role::heading: case role::link: return true;
      default: return false;
    }
  }
  inline bool namedByContent(role r)
  {
    return leaf(r) && r != role::slider && r != role::spinbutton && r != role::progress && r != role::textbox
        && r != role::combobox && r != role::image;
  }

  struct builder
  {
    glint_ax_tree tree;
    std::unordered_map<std::string, const glint_element*> ids, labels;   // by id; a <label> by its for

    void collect(const glint_element& el)
    {
      if (!el.id.empty()) ids.emplace(el.id, &el);
      if (std::string_view(el.tagName()) == "label")
        if (const auto f = attr(el, "for"); !f.empty()) labels.emplace(f, &el);
      for (const auto& c : el.mChildren) if (!part(el, c.get())) collect(*c);
    }

    std::string textOfIds(const std::string& list) const
    {
      std::string out;
      for (size_t i = 0; i < list.size();)
      {
        const size_t end = std::min(list.find(' ', i), list.size());
        if (const auto it = ids.find(list.substr(i, end - i)); it != ids.end())
        {
          const auto label = attr(*it->second, "aria-label");
          out += ' ';
          if (!label.empty()) out += label; else content(*it->second, out);
        }
        i = end + 1;
      }
      return collapsed(out);
    }

    std::string nameOf(const glint_element& el, role r) const
    {
      if (auto s = textOfIds(attr(el, "aria-labelledby")); !s.empty()) return s;
      if (auto s = collapsed(attr(el, "aria-label")); !s.empty()) return s;
      const auto* input = dynamic_cast<const glint_input*>(&el);
      const bool control = input || dynamic_cast<const glint_select*>(&el) || dynamic_cast<const glint_textarea*>(&el);
      if (control)
      {
        const glint_element* label = nullptr;
        if (const auto it = labels.find(el.id); !el.id.empty() && it != labels.end()) label = it->second;
        for (auto* p = el.mParent; p && !label; p = p->mParent) if (std::string_view(p->tagName()) == "label") label = p;
        std::string s;
        if (label) content(*label, s, &el);
        if (s = collapsed(s); !s.empty()) return s;
        if (input && !input->text.empty()) return collapsed(input->text);
      }
      if (input && r == role::button)
        if (auto s = input->type == "image" ? input->alt : input->getValue(); !s.empty()) return s;
      if (r == role::image) if (auto s = attr(el, "alt"); !s.empty()) return s;
      if (std::string_view(el.tagName()) == "fieldset")
        for (const auto& c : el.mChildren)
          if (std::string_view(c->tagName()) == "legend") { std::string s; content(*c, s); return collapsed(s); }
      if (namedByContent(r))
      {
        std::string s;
        content(el, s);
        if (s = collapsed(s); !s.empty()) return s;
      }
      if (auto s = attr(el, "title"); !s.empty()) return s;
      if (input) return input->placeholder;
      return attr(el, "placeholder");
    }

    static int tristate(const std::string& s) { return s == "true" ? 1 : s == "mixed" ? 2 : 0; }

    void state(glint_ax_node& n) const
    {
      const auto& el = *n.el;
      const auto* input = dynamic_cast<const glint_input*>(&el);
      const auto num = [&](const char* k, double& to) {
        bool has = false;
        const auto s = attr(el, k, &has);
        char* end = nullptr;
        const double v = std::strtod(s.c_str(), &end);
        if (has && end != s.c_str() && std::isfinite(v)) { to = v; return true; }
        return false;
      };
      bool has = false;
      n.disabled = el.isFormControlDisabled() || attr(el, "aria-disabled") == "true" || (input && input->disabled)
        || (dynamic_cast<const glint_button*>(&el) && el.hasAttribute("disabled"));
      n.readonly = attr(el, "aria-readonly") == "true" || (input && input->readonly);
      n.focusable = !n.disabled && (el.mHasTabIndex || (n.role != role::text && input) || (el.mAcceptsFocus && el.mTabStop));
      n.description = textOfIds(attr(el, "aria-describedby"));
      if (n.description.empty()) if (auto t = collapsed(attr(el, "title")); t != n.name) n.description = t;
      if (const auto s = attr(el, "aria-expanded", &has); has) n.expanded = s == "true";

      if (n.role == role::slider || n.role == role::spinbutton || n.role == role::progress)
      {
        n.min = 0; n.max = 100;
        if (input && input->type == "range") { n.hasRange = true; n.min = input->min; n.max = input->max; n.now = input->getFloatValue(); }
        else if (input) { n.hasRange = true; n.min = input->min; n.max = input->max; n.now = std::strtod(input->getValue().c_str(), nullptr); }
        else if (const std::string_view tag = el.tagName(); tag == "progress" || tag == "meter")
        {
          n.max = 1;
          num("min", n.min); num("max", n.max);
          n.hasRange = num("value", n.now);
        }
        num("aria-valuemin", n.min); num("aria-valuemax", n.max);
        if (num("aria-valuenow", n.now)) n.hasRange = true;
        n.value = attr(el, "aria-valuetext");
        if (n.value.empty() && n.hasRange) n.value = number(n.now);
      }
      else if (n.role == role::textbox || n.role == role::combobox)
      {
        if (input) n.value = input->getValue();
        else if (auto* s = dynamic_cast<const glint_select*>(&el)) n.value = s->value();
        else if (auto* t = dynamic_cast<const glint_textarea*>(&el)) { n.value = t->getValue(); n.multiline = true; }
        else { std::string s; content(el, s); n.value = collapsed(s); }
        if (input && input->type == "password") n.value = std::string(n.value.size(), '*');
      }
      else if (n.role == role::checkbox || n.role == role::radio || n.role == role::toggle)
        n.checked = input ? input->checked : tristate(attr(el, "aria-checked"));
      else if (n.role == role::button)
      {
        if (const auto s = attr(el, "aria-pressed", &has); has) { n.role = role::toggle; n.checked = tristate(s); }
      }
      else if (n.role == role::tab || n.role == role::listitem)
      {
        if (const auto s = attr(el, "aria-selected", &has); has) n.checked = tristate(s);
      }
      else if (n.role == role::heading)
      {
        const std::string_view tag = el.tagName();
        n.level = tag.size() == 2 && tag[0] == 'h' ? tag[1] - '0' : 2;
        double level = 0;
        if (num("aria-level", level)) n.level = static_cast<int>(level);
      }
    }

    int add(glint_element& el, role r, int parent)
    {
      const int index = static_cast<int>(tree.nodes.size());
      auto& n = tree.nodes.emplace_back();
      n.id = el.mId; n.el = &el; n.life = el.lifeToken(); n.parent = parent; n.role = r;
      n.rect = glint_document::rectInView(el);
      tree.byId.emplace(n.id, index);
      (parent < 0 ? tree.roots : tree.nodes[static_cast<size_t>(parent)].children).push_back(index);
      return index;
    }

    // Text with <b>, <span>... in it is one piece.
    static bool plainText(const glint_element& el)
    {
      for (const auto& c : el.mChildren)
        if (!part(el, c.get()) && !hidden(*c) && (!isInline(*c) || roleOf(*c) != role::none || !plainText(*c))) return false;
      return true;
    }

    void visit(glint_element& el, int parent)
    {
      if (hidden(el)) return;
      if (const auto live = attr(el, "aria-live"), r = attr(el, "role");
          (live.empty() && (r == "status" || r == "alert" || r == "log")) || live == "polite" || live == "assertive")
      {
        std::string s;
        content(el, s);
        tree.live.push_back({ el.mId, collapsed(s), live == "assertive" || (live.empty() && r == "alert") });
      }
      const auto r = roleOf(el);
      if (r != role::none)
      {
        const int index = add(el, r, parent);
        auto name = nameOf(el, r);
        auto& n = tree.nodes[static_cast<size_t>(index)];
        n.name = std::move(name);
        state(n);
        if (leaf(r)) return;
        parent = index;
      }
      else if (plainText(el))
      {
        std::string s;
        content(el, s);
        if (s = collapsed(s); !s.empty()) tree.nodes[static_cast<size_t>(add(el, role::text, parent))].name = s;
        return;
      }
      if (!el.innerText.empty() && !collapsed(el.innerText).empty() && r == role::none)
        tree.nodes[static_cast<size_t>(add(el, role::text, parent))].name = collapsed(el.innerText);
      // By index: a list item's text is one node, as is each run between controls.
      if (r != role::none && plainText(el))
      {
        std::string s;
        content(el, s);
        if (s = collapsed(s); !s.empty() && tree.nodes[static_cast<size_t>(parent)].name.empty())
          tree.nodes[static_cast<size_t>(parent)].name = s;
        return;
      }
      for (const auto& c : el.mChildren)
        if (!part(el, c.get())) visit(*c, parent);
    }
  };

  // The node the user is on: the focused element, or the control it is a part of.
  inline void markFocus(glint_ax_tree& tree, const glint_document& doc)
  {
    for (const glint_element* el = doc.getFocusedNode(); el; el = el->mParent)
      if (const auto it = tree.byId.find(el->mId); it != tree.byId.end())
      {
        auto& n = tree.nodes[static_cast<size_t>(it->second)];
        if (n.role != role::text) { n.focused = true; return; }
      }
  }
}

inline glint_ax_tree glint_ax_build(glint_document& doc)
{
  doc.layoutIfNeeded();
  glint_ax_detail::builder b;
  b.collect(doc.mCanvas);
  for (const auto& c : doc.mCanvas.mChildren)
    if (!glint_ax_detail::part(doc.mCanvas, c.get())) b.visit(*c, -1);
  glint_ax_detail::markFocus(b.tree, doc);
  return std::move(b.tree);
}

// ── What a screen reader can do ─────────────────────────────────────────────
// Each answers whether there was something to do. A page's listeners run in
// them, and may remove the element.

inline bool glint_ax_focus(glint_document& doc, const glint_ax_node& n)
{
  if (n.life.expired() || !n.focusable) return false;
  // The text field is a part of its <input>
  glint_element* to = n.el;
  if (!to->mAcceptsFocus)
    for (const auto& c : n.el->mChildren) if (c->mAcceptsFocus) { to = c.get(); break; }
  if (!to->mAcceptsFocus) return false;
  doc.setFocusFromKeyboard(to);
  return true;
}

inline bool glint_ax_can_press(const glint_ax_node& n)
{
  switch (n.role)
  {
    case glint_ax_role::button: case glint_ax_role::toggle: case glint_ax_role::checkbox: case glint_ax_role::radio:
    case glint_ax_role::link: case glint_ax_role::tab: case glint_ax_role::menuitem: case glint_ax_role::combobox:
      return !n.disabled;
    default: return false;
  }
}

/** A click in the middle of it, or a click event where something covers it. */
inline bool glint_ax_press(glint_document& doc, const glint_ax_node& n)
{
  if (n.life.expired() || !glint_ax_can_press(n)) return false;
  n.el->scrollIntoView();
  doc.layoutIfNeeded();
  const auto r = glint_document::rectInView(*n.el);
  const float x = (r.L + r.R) * 0.5f, y = (r.T + r.B) * 0.5f;
  const glint_element* hit = doc.elementFromPoint(x, y);
  while (hit && hit != n.el) hit = hit->mParent;
  if (hit)
  {
    glint_mouse_mod mod{};
    mod.L = true;
    doc.OnMouseDown(x, y, mod);
    doc.OnMouseUp(x, y, glint_mouse_mod{});
    doc.OnMouseOut();
    return true;
  }
  glint_mouse_event e;
  e.type = "click";
  e.bubbles = e.cancelable = true;
  n.el->dispatchDOMEvent(e);
  if (auto* b = n.life.expired() || e.defaultPrevented ? nullptr : dynamic_cast<glint_button*>(n.el); b && b->onClick) b->onClick();
  doc.setDirty(false);
  return true;
}

inline bool glint_ax_can_step(const glint_ax_node& n)
{
  return !n.disabled && !n.readonly && (n.role == glint_ax_role::slider || n.role == glint_ax_role::spinbutton
      || (n.role == glint_ax_role::combobox && dynamic_cast<const glint_select*>(n.el)));
}

/** One step up (1) or down (-1). A slider of the page's own gets an arrow key, as in browsers. */
inline bool glint_ax_step(glint_document& doc, const glint_ax_node& n, int by)
{
  if (n.life.expired() || !glint_ax_can_step(n)) return false;
  if (auto* s = dynamic_cast<glint_select*>(n.el))
  {
    const int to = s->selectedIndex + by;
    if (to < 0 || to >= static_cast<int>(s->options.size())) return false;
    s->setValue(to);
    return true;
  }
  if (auto* i = dynamic_cast<glint_input*>(n.el); i && i->type == "range")
  {
    const float before = i->getFloatValue();
    i->setFloatValue(before + static_cast<float>(by) * std::max(i->step, (i->max - i->min) / 20.f));
    if (i->getFloatValue() != before && i->onChange) i->onChange(i->getValue());
    return true;
  }
  if (!glint_ax_focus(doc, n)) return false;
  glint_key_press k;
  k.vk = by > 0 ? 0x26 : 0x28;   // up, down
  doc.OnKeyDown(k);
  doc.OnKeyUp(k);
  return true;
}

inline bool glint_ax_can_set(const glint_ax_node& n)
{
  if (n.disabled || n.readonly) return false;
  auto* i = dynamic_cast<const glint_input*>(n.el);
  return (n.role == glint_ax_role::textbox && (i || dynamic_cast<const glint_textarea*>(n.el))) || (i && i->type == "range");
}

/** Text of a field, or the value of an <input type=range>. */
inline bool glint_ax_set(glint_document& doc, const glint_ax_node& n, const std::string& value)
{
  if (n.life.expired() || !glint_ax_can_set(n)) return false;
  if (auto* i = dynamic_cast<glint_input*>(n.el))
  {
    const auto before = i->getValue();
    i->setValue(value);
    if (i->getValue() != before && i->onChange) i->onChange(i->getValue());
  }
  else if (auto* t = dynamic_cast<glint_textarea*>(n.el))
  {
    t->setValue(value);
    glint_event e;
    e.type = "input";
    e.bubbles = true;
    t->dispatchDOMEvent(e);
  }
  doc.setDirty(false);
  return true;
}

// ── For a view ──────────────────────────────────────────────────────────────

/** The snapshot a view answers from, and what changed since the last one. */
class glint_ax_state
{
public:
  struct changes
  {
    bool layout = false, focus = false;
    std::vector<uint64_t> values;            // nodes with another value or state
    std::vector<glint_ax_live> spoken;
  };

  /** Nothing is built or compared until a screen reader has asked. */
  bool active() const { return mActive; }

  /** Null once it is gone. */
  const glint_ax_node* find(glint_document& doc, uint64_t id) { return tree(doc).find(id); }

  /** A value of a slider: at once, or by steps for one of the page's own. */
  bool setNumber(glint_document& doc, uint64_t id, double to)
  {
    const auto* n = find(doc, id);
    if (!n || !n->hasRange) return false;
    if (glint_ax_can_set(*n))
    {
      const auto node = *n;
      expire();
      return glint_ax_set(doc, node, glint_ax_detail::number(to));
    }
    for (int i = 0; i < 200 && n && n->now != to; ++i)
    {
      const auto node = *n;
      const int by = to > node.now ? 1 : -1;
      if (!glint_ax_step(doc, node, by)) return i > 0;
      expire();
      n = find(doc, id);
      if (!n || n->now == node.now || (to - n->now) * by < 0) break;   // at the end, or there
    }
    return true;
  }

  const glint_ax_tree& tree(glint_document& doc)
  {
    const auto now = std::chrono::steady_clock::now();
    if (!mActive || now - mBuilt > std::chrono::milliseconds(20)) { mTree = glint_ax_build(doc); mBuilt = std::chrono::steady_clock::now(); }
    if (!mActive) { mActive = true; mTold = mTree; mCompared = now; }
    return mTree;
  }
  void expire() { mBuilt = {}; }   // after an action

  /** To call on each frame: compares ten times a second. */
  changes poll(glint_document& doc)
  {
    changes c;
    const auto now = std::chrono::steady_clock::now();
    if (!mActive || now - mCompared < std::chrono::milliseconds(100)) return c;
    const auto& t = tree(doc);
    mCompared = std::chrono::steady_clock::now();
    const auto *was = mTold.focused(), *is = t.focused();
    c.focus = is && (!was || was->id != is->id);
    c.layout = t.nodes.size() != mTold.nodes.size();
    for (const auto& n : t.nodes)
    {
      const auto* old = mTold.find(n.id);
      if (!old) { c.layout = true; continue; }
      if (old->value != n.value || old->now != n.now || old->checked != n.checked || old->expanded != n.expanded) c.values.push_back(n.id);
    }
    for (const auto& l : t.live)
    {
      const auto old = std::find_if(mTold.live.begin(), mTold.live.end(), [&](const auto& o) { return o.id == l.id; });
      if (!l.text.empty() && (old == mTold.live.end() ? l.assertive : old->text != l.text)) c.spoken.push_back(l);
    }
    mTold = t;
    return c;
  }

private:
  glint_ax_tree mTree, mTold;
  std::chrono::steady_clock::time_point mBuilt{}, mCompared{};
  bool mActive = false;
};

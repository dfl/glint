// glint_ax_test - what a screen reader gets of a page. Exits 1 on any failure.
#include "glint/glint_standalone.hpp"
#include "glint/accessibility/glint_accessibility.hpp"
#include "glint/glint_html_parser/glint_html.hpp"

#include <cstdio>
#include <string>
#include <thread>

namespace {

int gFailures = 0, gChecks = 0;

struct Page
{
  glint_document doc{ glint_rect(0, 0, 400.f, 300.f), nullptr, [] {} };
  explicit Page(const std::string& html) { glint_html_load_string(doc, html); doc.updateStyleAndLayout(); }
  glint_element* el(const std::string& id) { return doc.querySelectorAll(("#" + id).c_str()).at(0); }
  glint_ax_node node(const std::string& id)
  {
    const auto t = glint_ax_build(doc);
    const auto* n = t.find(el(id)->mId);
    return n ? *n : glint_ax_node{};
  }
};

// role "name" =value [states] (children)
std::string dump(const glint_ax_tree& t, const std::vector<int>& level)
{
  std::string s;
  for (const int i : level)
  {
    const auto& n = t.nodes[static_cast<size_t>(i)];
    s += (s.empty() ? "" : ", ") + std::string(glint_ax_role_name(n.role));
    if (n.level) s += std::to_string(n.level);
    s += " '" + n.name + "'";
    if (!n.value.empty()) s += " =" + n.value;
    if (n.checked >= 0) s += n.checked == 1 ? " on" : n.checked == 2 ? " mixed" : " off";
    if (n.expanded >= 0) s += n.expanded ? " open" : " closed";
    if (n.disabled) s += " disabled";
    if (n.focused) s += " focused";
    if (!n.description.empty()) s += " (" + n.description + ")";
    if (!n.children.empty()) s += " [" + dump(t, n.children) + "]";
  }
  return s;
}

void equal(const char* what, const std::string& got, const std::string& want)
{
  ++gChecks;
  if (got == want) return;
  ++gFailures;
  std::printf("FAIL  %s\n  want: %s\n  got:  %s\n", what, want.c_str(), got.c_str());
}
void check(const char* what, bool ok) { equal(what, ok ? "yes" : "no", "yes"); }
void page(const char* what, const std::string& html, const std::string& want)
{
  Page p(html);
  const auto t = glint_ax_build(p.doc);
  equal(what, dump(t, t.roots), want);
}

} // namespace

int main()
{
  page("text", "<h2>Title</h2><p>Some <b>bold</b> text</p><div>  </div>", "heading2 'Title', text 'Some bold text'");
  page("hidden", "<p aria-hidden=true>a</p><p style='display:none'>b</p><p>c</p><img src=x.png alt=''>", "text 'c'");
  page("a knob", "<div role=slider tabindex=0 aria-label=Drive aria-valuemin=0 aria-valuemax=36 aria-valuenow=12 aria-valuetext='12.0 dB'>"
                 "<span>Drive</span><canvas></canvas><span>12.0 dB</span></div>", "slider 'Drive' =12.0 dB");
  page("a value without text", "<div role=slider aria-label=Mix aria-valuenow=0.5></div>", "slider 'Mix' =0.5");
  page("buttons", "<button>Go</button><button aria-label=Close>x</button><button disabled>No</button><div role=button title=Tip>Div</div>",
       "button 'Go', button 'Close', button 'No' disabled, button 'Div' (Tip)");
  page("toggles", "<button aria-pressed=true>Tone</button><div role=switch aria-checked=false>Sync</div><div role=checkbox aria-checked=mixed>All</div>",
       "toggle 'Tone' on, toggle 'Sync' off, checkbox 'All' mixed");
  page("a group", "<div role=radiogroup aria-label=Mode><button role=radio aria-checked=true>Soft</button><button role=radio aria-checked=false>Clip</button></div>",
       "radiogroup 'Mode' [radio 'Soft' on, radio 'Clip' off]");
  page("labels", "<label for=a>Name</label><input id=a value=Bo><label>Size <input type=number value=3></label><input placeholder=Find>"
                 "<p id=l>Long</p><input aria-labelledby=l type=password value=abc>",
       "text 'Name', textbox 'Name' =Bo, text 'Size', textbox 'Size' =3, textbox 'Find', text 'Long', textbox 'Long' =***");
  page("native controls", "<input type=checkbox checked aria-label=On><input type=radio aria-label=One><input type=range min=0 max=10 value=4 aria-label=Gain>"
                          "<select aria-label=Shape><option>Sine<option selected>Saw</select><progress value=0.25 aria-label=Load></progress>",
       "checkbox 'On' on, radio 'One' off, slider 'Gain' =4, combobox 'Shape' =Saw, progress 'Load' =0.25");
  page("lists and links", "<ul><li>One<li><a href='#x'>Two</a></ul><a>no link</a>",
       "list '' [listitem 'One', listitem '' [link 'Two']], text 'no link'");
  page("tabs", "<div role=tablist><div role=tab aria-selected=true>A</div><div role=tab aria-selected=false>B</div></div><button aria-expanded=false>More</button>",
       "tablist '' [tab 'A' on, tab 'B' off], button 'More' closed");
  page("containers don't show", "<main><section><div><button>In</button></div></section></main>", "button 'In'");
  page("pictures", "<img src=x.png alt=Logo><canvas role=img aria-label=Scope></canvas><canvas></canvas>", "image 'Logo', image 'Scope'");

  {
    Page p("<style>div{position:absolute;width:50px;height:20px}#b{left:100px;top:40px}</style>"
           "<div id=a role=button>A</div><div id=b role=slider tabindex=0 aria-label=B aria-valuenow=1></div>");
    int clicks = 0, up = 0, down = 0;
    p.el("a")->addEventListener("click", [&](glint_event&) { ++clicks; });
    p.el("b")->addEventListener("keydown", [&](glint_event& e) {
      if (auto* k = dynamic_cast<glint_keyboard_event*>(&e)) { up += k->key.vk == 0x26; down += k->key.vk == 0x28; }
    });
    const auto t = glint_ax_build(p.doc);
    const auto a = p.node("a"), b = p.node("b");
    check("a place", b.rect.L == 100.f && b.rect.T == 40.f && b.rect.W() == 50.f && b.rect.H() == 20.f);
    check("what is at a point", t.at(110, 50) && t.at(110, 50)->id == b.id && !t.at(300, 200));
    check("press", glint_ax_press(p.doc, a) && clicks == 1);
    check("a slider isn't pressed", !glint_ax_press(p.doc, b));
    check("step", glint_ax_step(p.doc, b, 1) && glint_ax_step(p.doc, b, -1) && up == 1 && down == 1);
    check("which focuses it", p.node("b").focused);
  }
  {
    Page p("<div id=box style='height:50px;overflow:auto'><div style='height:200px'></div><button id=go>Go</button></div>");
    int clicks = 0;
    p.el("go")->addEventListener("click", [&](glint_event&) { ++clicks; });
    check("press what is scrolled away", glint_ax_press(p.doc, p.node("go")) && clicks == 1);
    check("the place follows the scrolling", p.node("go").rect.T < 50.f);
  }
  {
    Page p("<input id=c type=checkbox><input id=r type=range min=0 max=100 value=50><input id=t value=a><select id=s><option>1<option>2</select>"
           "<input id=d type=checkbox disabled>");
    std::string typed;
    static_cast<glint_input*>(p.el("t"))->onChange = [&](const std::string& v) { typed = v; };
    check("press a checkbox", glint_ax_press(p.doc, p.node("c")) && p.node("c").checked == 1);
    check("not a disabled one", !glint_ax_press(p.doc, p.node("d")) && p.node("d").checked == 0);
    check("step a range", glint_ax_step(p.doc, p.node("r"), 1) && p.node("r").now == 55);
    check("set a range", glint_ax_set(p.doc, p.node("r"), "20") && p.node("r").now == 20);
    check("set a text", glint_ax_set(p.doc, p.node("t"), "bc") && p.node("t").value == "bc" && typed == "bc");
    check("focus a text field", glint_ax_focus(p.doc, p.node("t")) && p.node("t").focused);
    check("step a select", glint_ax_step(p.doc, p.node("s"), 1) && p.node("s").value == "2" && !glint_ax_step(p.doc, p.node("s"), 1));
    const auto gone = p.node("c");
    p.el("c")->mParent->removeChild(p.el("c"));
    check("a removed element does nothing", !glint_ax_press(p.doc, gone) && !glint_ax_focus(p.doc, gone));
  }
  {
    Page p("<div id=k role=slider tabindex=0 aria-label=K aria-valuenow=1></div><p id=s role=status>Ready</p>");
    glint_ax_state s;
    const auto poll = [&] { std::this_thread::sleep_for(std::chrono::milliseconds(110)); return s.poll(p.doc); };
    p.el("k")->setAttribute("aria-valuenow", "2");
    check("quiet until asked", !s.active() && poll().values.empty());
    s.tree(p.doc);
    auto c = poll();
    check("no change", c.values.empty() && c.spoken.empty() && !c.layout && !c.focus);
    p.el("k")->setAttribute("aria-valuenow", "3");
    p.doc.SetFocus(p.el("k"));
    c = poll();
    check("value and focus", c.values.size() == 1 && c.values[0] == p.el("k")->mId && c.focus && !c.layout);
    p.el("s")->innerText = "Saved";
    c = poll();
    check("a status is spoken", c.spoken.size() == 1 && c.spoken[0].text == "Saved" && !c.spoken[0].assertive);
    p.el("k")->setAttribute("aria-hidden", "true");
    check("layout", poll().layout);
  }
  {
    Page p("<div id=k role=slider tabindex=0 aria-label=K aria-valuenow=10></div>");
    double v = 10;
    p.el("k")->addEventListener("keydown", [&](glint_event& e) {
      if (auto* k = dynamic_cast<glint_keyboard_event*>(&e)) v = std::min(50., v + (k->key.vk == 0x26 ? 2 : -2));
      p.el("k")->setAttribute("aria-valuenow", std::to_string(v));
    });
    glint_ax_state s;
    check("a number by steps", s.setNumber(p.doc, p.el("k")->mId, 21) && v == 22 && s.setNumber(p.doc, p.el("k")->mId, 4) && v == 4);
    check("as far as it goes", s.setNumber(p.doc, p.el("k")->mId, 99) && v == 50);
  }
  std::printf("%d/%d checks passed\n", gChecks - gFailures, gChecks);
  return gFailures ? 1 : 0;
}

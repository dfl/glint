#include "../../glint_standalone.hpp"
#include "../../accessibility/glint_accessibility.hpp"
#include "glint_accessibility_win32.hpp"

#include <objbase.h>
#include <oleauto.h>
#include <uiautomation.h>

#include <atomic>
#include <string>

using role = glint_ax_role;

struct glint_accessibility_win32::impl
{
  HWND                   hwnd = nullptr;
  glint_document*        doc = nullptr;     // null once closed: a client can hold on to a provider
  std::function<float()> dpr;
  glint_ax_state         state;
  DWORD                  thread = ::GetCurrentThreadId();
};

namespace {

using host = glint_accessibility_win32::impl;

std::wstring wide(const std::string& s)
{
  const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<size_t>(n), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
  return w;
}

std::string utf8(const wchar_t* w)
{
  const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
  std::string s(static_cast<size_t>(n > 0 ? n : 1), '\0');
  if (n > 0) ::WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
  s.pop_back();
  return s;
}

BSTR bstr(const std::string& s) { return ::SysAllocString(wide(s).c_str()); }

long controlType(const glint_ax_node& n)
{
  switch (n.role)
  {
    case role::text: case role::heading:    return UIA_TextControlTypeId;
    case role::button: case role::toggle:   return UIA_ButtonControlTypeId;
    case role::checkbox:                    return UIA_CheckBoxControlTypeId;
    case role::radio:                       return UIA_RadioButtonControlTypeId;
    case role::slider:                      return UIA_SliderControlTypeId;
    case role::spinbutton:                  return UIA_SpinnerControlTypeId;
    case role::progress:                    return UIA_ProgressBarControlTypeId;
    case role::textbox:                     return UIA_EditControlTypeId;
    case role::combobox:                    return UIA_ComboBoxControlTypeId;
    case role::link:                        return UIA_HyperlinkControlTypeId;
    case role::image:                       return UIA_ImageControlTypeId;
    case role::list:                        return UIA_ListControlTypeId;
    case role::listitem:                    return UIA_ListItemControlTypeId;
    case role::tablist:                     return UIA_TabControlTypeId;
    case role::tab:                         return UIA_TabItemControlTypeId;
    case role::toolbar:                     return UIA_ToolBarControlTypeId;
    case role::menu:                        return UIA_MenuControlTypeId;
    case role::menuitem:                    return UIA_MenuItemControlTypeId;
    default:                                return UIA_GroupControlTypeId;
  }
}

bool toggles(const glint_ax_node& n) { return n.role == role::toggle || n.role == role::checkbox; }
bool selects(const glint_ax_node& n) { return n.role == role::radio || n.role == role::tab; }
bool hasText(const glint_ax_node& n)
{
  return n.role == role::textbox || n.role == role::combobox || (n.hasRange && !n.value.empty());
}

/** A node of the page, or with id 0 the window. */
class provider final : public IRawElementProviderSimple, public IRawElementProviderFragment, public IRawElementProviderFragmentRoot,
                       public IInvokeProvider, public IToggleProvider, public IRangeValueProvider, public IValueProvider,
                       public ISelectionItemProvider
{
public:
  provider(std::weak_ptr<host> h, uint64_t id) : mHost(std::move(h)), mId(id) {}

  // ── IUnknown ──────────────────────────────────────────────────────────────
  ULONG STDMETHODCALLTYPE AddRef() override { return ++mRefs; }
  ULONG STDMETHODCALLTYPE Release() override
  {
    const ULONG left = --mRefs;
    if (!left) delete this;
    return left;
  }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override
  {
    if (!out) return E_POINTER;
    if (iid == __uuidof(IUnknown) || iid == __uuidof(IRawElementProviderSimple)) *out = static_cast<IRawElementProviderSimple*>(this);
    else if (iid == __uuidof(IRawElementProviderFragment)) *out = static_cast<IRawElementProviderFragment*>(this);
    else if (iid == __uuidof(IRawElementProviderFragmentRoot) && !mId) *out = static_cast<IRawElementProviderFragmentRoot*>(this);
    else if (iid == __uuidof(IInvokeProvider)) *out = static_cast<IInvokeProvider*>(this);
    else if (iid == __uuidof(IToggleProvider)) *out = static_cast<IToggleProvider*>(this);
    else if (iid == __uuidof(IRangeValueProvider)) *out = static_cast<IRangeValueProvider*>(this);
    else if (iid == __uuidof(IValueProvider)) *out = static_cast<IValueProvider*>(this);
    else if (iid == __uuidof(ISelectionItemProvider)) *out = static_cast<ISelectionItemProvider*>(this);
    else { *out = nullptr; return E_NOINTERFACE; }
    AddRef();
    return S_OK;
  }

  // ── IRawElementProviderSimple ─────────────────────────────────────────────
  HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* out) override
  {
    // Calls arrive on the window's thread
    *out = static_cast<ProviderOptions>(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID pattern, IUnknown** out) override
  {
    *out = nullptr;
    if (!mId) return S_OK;
    return with([&](host&, const glint_ax_node& n) {
      if (pattern == UIA_InvokePatternId && glint_ax_can_press(n) && !toggles(n) && !selects(n)) *out = static_cast<IInvokeProvider*>(this);
      else if (pattern == UIA_TogglePatternId && toggles(n)) *out = static_cast<IToggleProvider*>(this);
      else if (pattern == UIA_SelectionItemPatternId && selects(n)) *out = static_cast<ISelectionItemProvider*>(this);
      else if (pattern == UIA_RangeValuePatternId && n.hasRange) *out = static_cast<IRangeValueProvider*>(this);
      else if (pattern == UIA_ValuePatternId && hasText(n)) *out = static_cast<IValueProvider*>(this);
      if (*out) AddRef();
      return S_OK;
    });
  }
  HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID property, VARIANT* out) override
  {
    ::VariantInit(out);
    const auto str = [&](const std::string& s) { if (!s.empty()) { out->vt = VT_BSTR; out->bstrVal = bstr(s); } return S_OK; };
    const auto num = [&](long v) { out->vt = VT_I4; out->lVal = v; return S_OK; };
    const auto yes = [&](bool v) { out->vt = VT_BOOL; out->boolVal = v ? VARIANT_TRUE : VARIANT_FALSE; return S_OK; };
    if (property == UIA_FrameworkIdPropertyId) return str("glint");
    if (!mId) return property == UIA_ControlTypePropertyId ? num(UIA_PaneControlTypeId) : S_OK;
    return with([&](host& h, const glint_ax_node& n) {
      switch (property)
      {
        case UIA_NamePropertyId:                return str(n.name);
        case UIA_ControlTypePropertyId:         return num(controlType(n));
        case UIA_AutomationIdPropertyId:        return str(n.el->id);
        case UIA_HelpTextPropertyId:            return str(n.description);
        case UIA_IsControlElementPropertyId:
        case UIA_IsContentElementPropertyId:    return yes(true);
        case UIA_IsEnabledPropertyId:           return yes(!n.disabled);
        case UIA_IsKeyboardFocusablePropertyId: return yes(n.focusable);
        case UIA_HasKeyboardFocusPropertyId:    return yes(n.focused && ::GetFocus() == h.hwnd);
        case UIA_IsPasswordPropertyId:
        {
          const auto* i = dynamic_cast<const glint_input*>(n.el);
          return yes(i && i->type == "password");
        }
        case UIA_HeadingLevelPropertyId:
          return n.level ? num(HeadingLevel_None + std::clamp(n.level, 1, 9)) : S_OK;
        default: return S_OK;
      }
    });
  }
  HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** out) override
  {
    *out = nullptr;
    const auto h = mHost.lock();
    if (!h || !h->doc) return UIA_E_ELEMENTNOTAVAILABLE;
    return mId ? S_OK : ::UiaHostProviderFromHwnd(h->hwnd, out);
  }

  // ── IRawElementProviderFragment ───────────────────────────────────────────
  HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection to, IRawElementProviderFragment** out) override
  {
    *out = nullptr;
    const auto h = open();
    if (!h) return UIA_E_ELEMENTNOTAVAILABLE;
    const auto& t = h->state.tree(*h->doc);
    const auto* n = mId ? t.find(mId) : nullptr;
    if (mId && !n) return UIA_E_ELEMENTNOTAVAILABLE;
    const auto give = [&](int index) { *out = new provider(mHost, index < 0 ? 0 : t.nodes[static_cast<size_t>(index)].id); return S_OK; };
    const auto& children = n ? n->children : t.roots;
    if (to == NavigateDirection_FirstChild) return children.empty() ? S_OK : give(children.front());
    if (to == NavigateDirection_LastChild) return children.empty() ? S_OK : give(children.back());
    if (!n) return S_OK;   // the window's own neighbors: from its HWND
    if (to == NavigateDirection_Parent) return give(n->parent);
    const auto& level = n->parent < 0 ? t.roots : t.nodes[static_cast<size_t>(n->parent)].children;
    const auto me = std::find_if(level.begin(), level.end(), [&](int i) { return &t.nodes[static_cast<size_t>(i)] == n; });
    if (to == NavigateDirection_NextSibling) return me == level.end() || me + 1 == level.end() ? S_OK : give(*(me + 1));
    return me == level.begin() ? S_OK : give(*(me - 1));
  }
  HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** out) override
  {
    *out = nullptr;
    if (!mId) return S_OK;
    int id[] = { UiaAppendRuntimeId, static_cast<int>(mId & 0xffffffff), static_cast<int>(mId >> 32) };
    *out = ::SafeArrayCreateVector(VT_I4, 0, 3);
    if (!*out) return E_OUTOFMEMORY;
    for (LONG i = 0; i < 3; ++i) ::SafeArrayPutElement(*out, &i, &id[i]);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* out) override
  {
    *out = {};
    if (!mId) return S_OK;
    return with([&](host& h, const glint_ax_node& n) {
      POINT at{};
      ::ClientToScreen(h.hwnd, &at);
      const double s = h.dpr();
      *out = { at.x + n.rect.L * s, at.y + n.rect.T * s, n.rect.W() * s, n.rect.H() * s };
      return S_OK;
    });
  }
  HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** out) override { *out = nullptr; return S_OK; }
  HRESULT STDMETHODCALLTYPE SetFocus() override
  {
    if (!mId) return S_OK;
    return with([&](host& h, const glint_ax_node& n) {
      const auto node = n;
      ::SetFocus(h.hwnd);
      if (h.doc) glint_ax_focus(*h.doc, node);
      h.state.expire();
      return S_OK;
    });
  }
  HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** out) override
  {
    *out = nullptr;
    if (!open()) return UIA_E_ELEMENTNOTAVAILABLE;
    *out = new provider(mHost, 0);
    return S_OK;
  }

  // ── IRawElementProviderFragmentRoot ───────────────────────────────────────
  HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** out) override
  {
    *out = nullptr;
    const auto h = open();
    if (!h) return UIA_E_ELEMENTNOTAVAILABLE;
    POINT at{};
    ::ClientToScreen(h->hwnd, &at);
    const double s = h->dpr();
    if (const auto* n = h->state.tree(*h->doc).at(static_cast<float>((x - at.x) / s), static_cast<float>((y - at.y) / s)))
      *out = new provider(mHost, n->id);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** out) override
  {
    *out = nullptr;
    const auto h = open();
    if (!h) return UIA_E_ELEMENTNOTAVAILABLE;
    if (const auto* n = h->state.tree(*h->doc).focused()) *out = new provider(mHost, n->id);
    return S_OK;
  }

  // ── Patterns ──────────────────────────────────────────────────────────────
  HRESULT STDMETHODCALLTYPE Invoke() override { return press(); }
  HRESULT STDMETHODCALLTYPE Toggle() override { return press(); }
  HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* out) override
  {
    return with([&](host&, const glint_ax_node& n) {
      *out = n.checked == 1 ? ToggleState_On : n.checked == 2 ? ToggleState_Indeterminate : ToggleState_Off;
      return S_OK;
    });
  }
  HRESULT STDMETHODCALLTYPE Select() override { return press(); }
  HRESULT STDMETHODCALLTYPE AddToSelection() override { return press(); }
  HRESULT STDMETHODCALLTYPE RemoveFromSelection() override { return UIA_E_INVALIDOPERATION; }
  HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* out) override
  {
    return with([&](host&, const glint_ax_node& n) { *out = n.checked == 1; return S_OK; });
  }
  HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple** out) override
  {
    *out = nullptr;
    return with([&](host& h, const glint_ax_node& n) {
      if (n.parent >= 0) *out = new provider(mHost, h.state.tree(*h.doc).nodes[static_cast<size_t>(n.parent)].id);
      return S_OK;
    });
  }

  HRESULT STDMETHODCALLTYPE SetValue(double v) override
  {
    return with([&](host& h, const glint_ax_node& n) {
      if (n.disabled) return static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED);
      if (v < n.min || v > n.max) return E_INVALIDARG;
      return h.state.setNumber(*h.doc, mId, v) ? S_OK : static_cast<HRESULT>(UIA_E_INVALIDOPERATION);
    });
  }
  HRESULT STDMETHODCALLTYPE get_Value(double* out) override { return range(out, [](const glint_ax_node& n) { return n.now; }); }
  HRESULT STDMETHODCALLTYPE get_Maximum(double* out) override { return range(out, [](const glint_ax_node& n) { return n.max; }); }
  HRESULT STDMETHODCALLTYPE get_Minimum(double* out) override { return range(out, [](const glint_ax_node& n) { return n.min; }); }
  HRESULT STDMETHODCALLTYPE get_LargeChange(double* out) override { return range(out, [](const glint_ax_node& n) { return (n.max - n.min) / 10; }); }
  HRESULT STDMETHODCALLTYPE get_SmallChange(double* out) override { return range(out, [](const glint_ax_node& n) { return (n.max - n.min) / 100; }); }

  HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR v) override
  {
    const std::string s = utf8(v ? v : L"");
    return with([&](host& h, const glint_ax_node& n) {
      const auto node = n;
      const bool done = glint_ax_set(*h.doc, node, s);
      h.state.expire();
      return done ? S_OK : static_cast<HRESULT>(UIA_E_INVALIDOPERATION);
    });
  }
  HRESULT STDMETHODCALLTYPE get_Value(BSTR* out) override
  {
    *out = nullptr;
    return with([&](host&, const glint_ax_node& n) { *out = bstr(n.value); return S_OK; });
  }
  HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* out) override   // of both kinds of value
  {
    return with([&](host&, const glint_ax_node& n) {
      *out = !(glint_ax_can_set(n) || (n.hasRange && glint_ax_can_step(n)));
      return S_OK;
    });
  }

private:
  ~provider() = default;

  std::shared_ptr<host> open() const
  {
    auto h = mHost.lock();
    return h && h->doc && h->thread == ::GetCurrentThreadId() ? h : nullptr;
  }
  template <class Fn> HRESULT with(Fn fn)
  {
    const auto h = open();
    const auto* n = h ? h->state.find(*h->doc, mId) : nullptr;
    return n ? fn(*h, *n) : static_cast<HRESULT>(UIA_E_ELEMENTNOTAVAILABLE);
  }
  template <class Fn> HRESULT range(double* out, Fn fn)
  {
    return with([&](host&, const glint_ax_node& n) { *out = fn(n); return S_OK; });
  }
  HRESULT press()
  {
    return with([&](host& h, const glint_ax_node& n) {
      if (n.disabled) return static_cast<HRESULT>(UIA_E_ELEMENTNOTENABLED);
      const auto node = n;
      glint_ax_press(*h.doc, node);   // its listeners may close the window
      h.state.expire();
      return S_OK;
    });
  }

  std::atomic<ULONG> mRefs{ 1 };
  std::weak_ptr<host> mHost;
  const uint64_t mId;
};

struct releaser { void operator()(provider* p) const { p->Release(); } };
using provider_ptr = std::unique_ptr<provider, releaser>;

void speak(IRawElementProviderSimple* from, const glint_ax_live& l)
{
  // Windows 10 1709
  using raise_fn = HRESULT(WINAPI*)(IRawElementProviderSimple*, NotificationKind, NotificationProcessing, BSTR, BSTR);
  static const auto raise = reinterpret_cast<raise_fn>(
    reinterpret_cast<void*>(::GetProcAddress(::GetModuleHandleW(L"uiautomationcore.dll"), "UiaRaiseNotificationEvent")));
  if (!raise) return;
  BSTR say = bstr(l.text), id = bstr("glint-live");
  raise(from, NotificationKind_Other,
        l.assertive ? NotificationProcessing_ImportantMostRecent : NotificationProcessing_MostRecent, say, id);
  ::SysFreeString(say);
  ::SysFreeString(id);
}

} // namespace

glint_accessibility_win32::glint_accessibility_win32(HWND hwnd, glint_document& doc, std::function<float()> dpr)
  : mImpl(std::make_shared<impl>())
{
  mImpl->hwnd = hwnd;
  mImpl->doc  = &doc;
  mImpl->dpr  = std::move(dpr);
}

glint_accessibility_win32::~glint_accessibility_win32()
{
  mImpl->doc = nullptr;
  if (mImpl->state.active()) ::UiaReturnRawElementProvider(mImpl->hwnd, 0, 0, nullptr);   // the window's providers go
}

bool glint_accessibility_win32::getObject(WPARAM wp, LPARAM lp, LRESULT& result)
{
  if (static_cast<long>(lp) != static_cast<long>(UiaRootObjectId)) return false;
  mImpl->state.tree(*mImpl->doc);   // from now on, poll() compares
  const provider_ptr root(new provider(mImpl, 0));
  result = ::UiaReturnRawElementProvider(mImpl->hwnd, wp, lp, root.get());
  return true;
}

void glint_accessibility_win32::poll()
{
  const auto h = mImpl;   // a client's answer to an event may close the window
  if (!h->state.active() || !h->doc) return;
  const auto c = h->state.poll(*h->doc);
  if (!::UiaClientsAreListening()) return;
  if (c.layout)
  {
    const provider_ptr root(new provider(h, 0));
    ::UiaRaiseStructureChangedEvent(root.get(), StructureChangeType_ChildrenInvalidated, nullptr, 0);
  }
  for (const auto id : c.values)
  {
    const auto* n = h->doc ? h->state.find(*h->doc, id) : nullptr;
    if (!n) continue;
    const auto node = *n;
    const provider_ptr p(new provider(h, id));
    const auto changed = [&](PROPERTYID property) {
      VARIANT before, now;
      ::VariantInit(&before);
      ::VariantInit(&now);
      if (property == UIA_ToggleToggleStatePropertyId) { now.vt = VT_I4; now.lVal = node.checked; }
      else if (property == UIA_SelectionItemIsSelectedPropertyId) { now.vt = VT_BOOL; now.boolVal = node.checked == 1 ? VARIANT_TRUE : VARIANT_FALSE; }
      else if (property == UIA_RangeValueValuePropertyId) { now.vt = VT_R8; now.dblVal = node.now; }
      else { now.vt = VT_BSTR; now.bstrVal = bstr(node.value); }
      ::UiaRaiseAutomationPropertyChangedEvent(p.get(), property, before, now);
      ::VariantClear(&now);
    };
    if (toggles(node)) changed(UIA_ToggleToggleStatePropertyId);
    if (selects(node)) changed(UIA_SelectionItemIsSelectedPropertyId);
    if (node.hasRange) changed(UIA_RangeValueValuePropertyId);
    if (hasText(node)) changed(UIA_ValueValuePropertyId);
  }
  if (c.focus && h->doc && ::GetFocus() == h->hwnd)
    if (const auto* n = h->state.tree(*h->doc).focused())
    {
      const provider_ptr p(new provider(h, n->id));
      ::UiaRaiseAutomationEvent(p.get(), UIA_AutomationFocusChangedEventId);
    }
  for (const auto& l : c.spoken)
  {
    const provider_ptr p(new provider(h, 0));
    speak(p.get(), l);
  }
}

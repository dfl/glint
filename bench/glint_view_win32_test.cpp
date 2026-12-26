// The embedded Win32 view in a parent window of its own, driven with window
// messages. Exits 1 on failure.
#define NOMINMAX
#include "glint/glint_view.hpp"
#include "glint/glint_standalone.hpp"
#include "glint/glint_html_parser/glint_html.hpp"
#include "glint/glint_js/glint_js.hpp"

#include <cstdio>
#include <cstring>
#include <shlobj.h>

static int gChecks = 0, gFailed = 0;
static void check(bool ok, const char* what)
{
  ++gChecks;
  if (!ok) { ++gFailed; std::printf("FAIL  %s\n", what); }
}

static std::vector<UINT> gParentKeys;
static LRESULT CALLBACK parentProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
  if (msg == WM_KEYDOWN) gParentKeys.push_back(static_cast<UINT>(wp));
  return ::DefWindowProcW(h, msg, wp, lp);
}

static void settle(DWORD ms = 60)
{
  const DWORD end = ::GetTickCount() + ms;
  MSG m;
  while (::GetTickCount() < end)
  {
    while (::PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { ::TranslateMessage(&m); ::DispatchMessageW(&m); }
    ::Sleep(2);
  }
}

// One HDROP of one path
class dropped_file final : public IDataObject
{
public:
  explicit dropped_file(std::wstring path) : mPath(std::move(path)) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** out) override { *out = this; return S_OK; }
  ULONG STDMETHODCALLTYPE AddRef() override { return 2; }
  ULONG STDMETHODCALLTYPE Release() override { return 1; }
  HRESULT STDMETHODCALLTYPE GetData(FORMATETC* f, STGMEDIUM* m) override
  {
    if (f->cfFormat != CF_HDROP) return DV_E_FORMATETC;
    const std::size_t bytes = sizeof(DROPFILES) + (mPath.size() + 2) * sizeof(wchar_t);
    HGLOBAL memory = ::GlobalAlloc(GHND, bytes);
    auto* files = static_cast<DROPFILES*>(::GlobalLock(memory));
    files->pFiles = sizeof(DROPFILES);
    files->fWide = TRUE;
    std::memcpy(files + 1, mPath.c_str(), mPath.size() * sizeof(wchar_t));
    ::GlobalUnlock(memory);
    *m = {};
    m->tymed = TYMED_HGLOBAL;
    m->hGlobal = memory;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* f) override { return f->cfFormat == CF_HDROP ? S_OK : S_FALSE; }
  HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD, IEnumFORMATETC**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return E_NOTIMPL; }
private:
  std::wstring mPath;
};

int main()
{
  WNDCLASSW c = {};
  c.lpfnWndProc = parentProc;
  c.hInstance = ::GetModuleHandleW(nullptr);
  c.lpszClassName = L"glint_view_test_parent";
  ::RegisterClassW(&c);
  HWND parent = ::CreateWindowW(c.lpszClassName, L"", WS_OVERLAPPEDWINDOW | WS_VISIBLE, 50, 50, 600, 500, nullptr, nullptr, c.hInstance, nullptr);

  glint_file_drag last = glint_file_drag::leave;
  std::vector<std::string> files;
  glint_view_options o;
  o.parent = parent;
  o.width = 300;
  o.height = 200;
  o.gpu = glint_backend::CPU;
  o.onFiles = [&](glint_file_drag what, float, float, const std::vector<std::string>& f) { last = what; files = f; return true; };
  auto view = createView(o);
  check(view != nullptr, "opens in a parent");
  if (!view) return 1;
  glint_html_use_as_page(view->document());
  const auto loaded = glint_html_load_string(view->document(), R"(<style>body { margin: 0; background: #ff0000; }
    #a { position: absolute; left: 0; top: 0; width: 50px; height: 50px; background: #0000ff; }
    input { position: absolute; left: 100px; top: 100px; width: 80px; height: 20px; }</style>
    <div id=a title="A tip"></div><input id=t>
    <script>var log = []; const a = document.getElementById('a');
      window.addEventListener('keydown', e => { log.push(e.code + (e.repeat ? '+' : '') + ':' + e.key); if (e.code === 'KeyZ') e.preventDefault(); });
      window.addEventListener('keyup', e => log.push('-' + e.code));
      window.addEventListener('blur', () => log.push('blur'));</script>)");
  auto js = std::make_unique<glint_js_runtime>(view->document());
  js->runScripts(loaded);
  HWND w = static_cast<HWND>(view->nativeHandle());
  settle();

  const float scale = view->document().devicePixelRatio;
  const auto pixel = [&](int x, int y) {
    settle();
    HDC dc = ::GetDC(w);
    const COLORREF p = ::GetPixel(dc, static_cast<int>(static_cast<float>(x) * scale), static_cast<int>(static_cast<float>(y) * scale));
    ::ReleaseDC(w, dc);
    return p;
  };
  check(pixel(200, 150) == RGB(255, 0, 0), "draws the page");
  check(pixel(25, 25) == RGB(0, 0, 255), "draws its parts");
  js->eval("a.style.background = '#00ff00'");
  check(pixel(25, 25) == RGB(0, 255, 0) && pixel(200, 150) == RGB(255, 0, 0), "draws a change");
  // Something covered it: Windows asks for a part
  HDC dc = ::GetDC(w);
  const RECT all = { 0, 0, 400, 300 };
  ::FillRect(dc, &all, static_cast<HBRUSH>(::GetStockObject(WHITE_BRUSH)));
  ::ReleaseDC(w, dc);
  ::InvalidateRect(w, nullptr, FALSE);
  check(pixel(200, 150) == RGB(255, 0, 0), "shows what Windows lost");

  const auto key = [&](bool press, UINT vk, bool again = false) {
    const UINT scan = ::MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    LPARAM lp = 1 | static_cast<LPARAM>(scan) << 16;
    if (again || !press) lp |= 1 << 30;
    if (!press) lp |= static_cast<LPARAM>(1u << 31);
    ::PostMessageW(w, press ? WM_KEYDOWN : WM_KEYUP, vk, lp);
    settle(30);
  };
  key(true, 'Z');
  key(true, 'Z', true);
  key(false, 'Z');
  const auto keys = js->evalToString("log.join(' ')");
  check(keys == "KeyZ:z KeyZ+:z -KeyZ", ("a key: place, text, repeat, release: " + keys).c_str());
  gParentKeys.clear();
  key(true, VK_SPACE);
  check(gParentKeys == std::vector<UINT>{ VK_SPACE }, "a key the page doesn't use goes to the host");

  const LPARAM field = MAKELPARAM(static_cast<int>(140 * scale), static_cast<int>(110 * scale));
  ::SendMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, field);
  ::SendMessageW(w, WM_LBUTTONUP, 0, field);
  gParentKeys.clear();
  key(true, 'A');
  key(true, VK_OEM_PERIOD);
  const auto typed = js->evalToString("document.getElementById('t').value");
  check(typed == "a.", ("typing in a field: " + typed).c_str());
  check(gParentKeys.empty(), "typed text stays here");

  js->eval("log.length = 0");
  ::SendMessageW(w, WM_KILLFOCUS, 0, 0);
  check(js->evalToString("log.join(' ')") == "blur", "the window's blur");

  // A drop, through what the view registered
  auto* target = static_cast<IDropTarget*>(::GetPropW(w, L"OleDropTargetInterface"));
  check(target != nullptr, "takes drops");
  if (target)
  {
    dropped_file file(L"C:\\a loop \x00e9.wav");
    POINT p = { 60, 60 };
    ::ClientToScreen(w, &p);
    DWORD effect = DROPEFFECT_COPY;
    target->DragEnter(&file, 0, { p.x, p.y }, &effect);
    check(effect == DROPEFFECT_COPY && last == glint_file_drag::over, "a file over it");
    target->Drop(&file, 0, { p.x, p.y }, &effect);
    check(last == glint_file_drag::drop && files == std::vector<std::string>{ "C:\\a loop \xc3\xa9.wav" }, "a dropped file, by its path");
  }

  // The tip's control knows the text
  ::SendMessageW(w, WM_MOUSEMOVE, 0, MAKELPARAM(20, 20));
  HWND tip = nullptr;
  ::EnumThreadWindows(::GetCurrentThreadId(), [](HWND h, LPARAM out) -> BOOL {
    wchar_t name[64] = {};
    ::GetClassNameW(h, name, 63);
    if (!std::wcscmp(name, TOOLTIPS_CLASSW)) *reinterpret_cast<HWND*>(out) = h;
    return TRUE;
  }, reinterpret_cast<LPARAM>(&tip));
  wchar_t text[64] = {};
  if (tip)
  {
    TTTOOLINFOW info = {};
    info.cbSize = TTTOOLINFOW_V2_SIZE;
    info.hwnd = w;
    info.uId = 1;
    info.lpszText = text;
    ::SendMessageW(tip, TTM_GETTEXTW, 64, reinterpret_cast<LPARAM>(&info));
  }
  check(!std::wcscmp(text, L"A tip"), "a tip for title");

  view->resize(400, 300);
  check(pixel(390, 290) == RGB(255, 0, 0), "resized, it fills the new size");

  js.reset();
  view.reset();
  settle();
  check(!::IsWindow(w), "closes");
  std::printf("%d/%d checks passed\n", gChecks - gFailed, gChecks);
  return gFailed ? 1 : 0;
}

// iPlug2's IWebView on glint. Included by glint_iwebview_mac.mm and
// glint_iwebview_win32.cpp, which take the place of IPlugWebView_mac.mm and
// IPlugWebView_win.cpp: the plugin's class and its page stay as they are.

#include "IPlugWebView.h"
#include "IPlugPaths.h"

#include "glint_page.hpp"

#include <cmath>
#include <filesystem>
#include <memory>

namespace glint_iwebview {
/** What a platform and plugin format add around the page. */
struct frame
{
  virtual ~frame() = default;
  virtual void pageLoading() {}
};
std::unique_ptr<frame> makeFrame(void* parent, iplug::IWebView* owner, std::function<glint_page*()> page);
bool findPage(const char* fileName, const char* bundleID, WDL_String& path);
constexpr bool kReadyFromHere =
#ifdef __APPLE__
  false;   // iPlug2's OpenWindow() loads the page itself on macOS
#else
  true;
#endif
}  // namespace glint_iwebview

namespace iplug {

class IWebViewImpl
{
public:
  explicit IWebViewImpl(IWebView* owner) : mOwner(owner) {}
  ~IWebViewImpl() { CloseWebView(); }

  void* OpenWebView(void* parent, float, float, float w, float h, float)
  {
    mPage = glint_page::open(parent, static_cast<int>(std::lround(w)), static_cast<int>(std::lround(h)),
                             [this](const std::string& json) { mOwner->OnMessageFromWebView(json.c_str()); });
    if (!mPage) return nullptr;
    mFrame = glint_iwebview::makeFrame(parent, mOwner, [this] { return mPage.get(); });
    void* view = mPage->nativeView();
    if (glint_iwebview::kReadyFromHere) mOwner->OnWebViewReady();
    return view;
  }
  void CloseWebView()
  {
    mFrame.reset();
    mPage.reset();
  }
  void HideWebView(bool hide) { if (mPage) mPage->hide(hide); }

  void LoadFile(const char* fileName, const char* bundleID)
  {
    WDL_String path(fileName);
    // iPlug2 has bundle IDs on macOS only
    if (std::filesystem::path(fileName).is_relative()) glint_iwebview::findPage(fileName, bundleID ? bundleID : "", path);
    mWebRoot.Set(path.Get());
    mWebRoot.remove_filepart();
    if (mFrame) mFrame->pageLoading();
    std::string storage;
#ifdef GLINT_PAGE_DATA   // the plugin's name, from glint_iplug2_finish()
    // The page's localStorage, in the user's folder for programs' data
    WDL_String support;
    AppSupportPath(support, false);
    if (support.GetLength()) storage = std::string(support.Get()) + "/" GLINT_PAGE_DATA "/localStorage.json";
#endif
    if (mPage && mPage->load(path.Get(), storage)) mOwner->OnWebContentLoaded();
  }

  void EvaluateJavaScript(const char* script, IWebView::completionHandlerFunc func)
  {
    if (!mPage) return;
    const auto result = mPage->eval(script);
    if (func) func(result.c_str());
  }

  void SetWebViewBounds(float, float, float w, float h, float)
  {
    if (mPage) mPage->resize(static_cast<int>(std::lround(w)), static_cast<int>(std::lround(h)));
  }
  void GetWebRoot(WDL_String& path) const { path.Set(mWebRoot.Get()); }

  // Not supported: a page is a file.
  void LoadHTML(const char*) {}
  void LoadURL(const char*) {}
  void ReloadPageContent() {}
  void EnableScroll(bool) {}
  void EnableInteraction(bool) {}
  void GetLocalDownloadPathForFile(const char*, WDL_String& path) { path.Set(""); }

private:
  IWebView* mOwner;
  WDL_String mWebRoot;
  std::unique_ptr<glint_page> mPage;
  std::unique_ptr<glint_iwebview::frame> mFrame;
};

}  // namespace iplug

#include "IPlugWebView.cpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "glint_iwebview.hpp"

namespace glint_iwebview {

std::unique_ptr<frame> makeFrame(void*, iplug::IWebView*, std::function<glint_page*()>) { return nullptr; }

// Beside the binary: "Name.clap.resources/web", or in a VST3's bundle
// "Contents/Resources/web" (glint_iplug2_add_page() copies the page there).
bool findPage(const char* fileName, const char*, WDL_String& path)
{
  HMODULE module = nullptr;
  ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&findPage), &module);
  std::wstring binary(32768, L'\0');
  binary.resize(::GetModuleFileNameW(module, binary.data(), static_cast<DWORD>(binary.size())));
  WDL_String self;
  iplug::UTF16ToUTF8(self, binary.c_str());

  path.Set(self.Get());
  path.Append(".resources\\web\\");
  path.Append(fileName);
  const auto exists = [&] {
    std::wstring wide(32768, L'\0');
    iplug::UTF8ToUTF16(wide.data(), path.Get(), static_cast<int>(wide.size()));
    return ::GetFileAttributesW(wide.c_str()) != INVALID_FILE_ATTRIBUTES;
  };
  if (exists()) return true;
  path.Set(self.Get());
  path.remove_filepart();
  path.Append("\\..\\Resources\\web\\");
  path.Append(fileName);
  return exists();
}

}  // namespace glint_iwebview

#pragma once

// A typeface from a font file's bytes: TrueType, OpenType, WOFF or WOFF2.
// CoreText and FreeType read web fonts themselves; DirectWrite only once they
// are unpacked (Windows 10 1607 and later).

#include "include/core/SkData.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkTypeface.h"

#ifdef _WIN32
#include <windows.h>
#include <dwrite_3.h>
#include <wrl/client.h>

inline sk_sp<SkData> glint_unpack_web_font(const sk_sp<SkData>& data)
{
  using Microsoft::WRL::ComPtr;
  ComPtr<IDWriteFactory5> factory;
  if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5),
                                 reinterpret_cast<IUnknown**>(factory.GetAddressOf()))))
    return nullptr;
  const auto size = static_cast<UINT32>(data->size());
  const auto type = factory->AnalyzeContainerType(data->data(), size);
  if (type != DWRITE_CONTAINER_TYPE_WOFF && type != DWRITE_CONTAINER_TYPE_WOFF2) return nullptr;
  ComPtr<IDWriteFontFileStream> stream;
  UINT64 length = 0;
  const void* bytes = nullptr;
  void* context = nullptr;
  if (FAILED(factory->UnpackFontFile(type, data->data(), size, stream.GetAddressOf())) ||
      FAILED(stream->GetFileSize(&length)) || !length ||
      FAILED(stream->ReadFileFragment(&bytes, 0, length, &context)))
    return nullptr;
  auto font = SkData::MakeWithCopy(bytes, static_cast<size_t>(length));
  stream->ReleaseFileFragment(context);
  return font;
}
#endif

inline sk_sp<SkTypeface> glint_typeface_from_data(const sk_sp<SkFontMgr>& mgr, sk_sp<SkData> data)
{
  if (!mgr || !data) return nullptr;
#ifdef _WIN32
  if (auto font = glint_unpack_web_font(data)) data = std::move(font);
#endif
  return mgr->makeFromData(std::move(data));
}

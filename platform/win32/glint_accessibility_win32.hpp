#pragma once

/**
 * glint_accessibility_win32.hpp - a window's document for Narrator, NVDA and
 * other users of UI Automation. Its headers stay in the .cpp: they define
 * macros such as `small`.
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <functional>
#include <memory>

class glint_document;

class glint_accessibility_win32
{
public:
  /** The document lives as long as this does. */
  glint_accessibility_win32(HWND hwnd, glint_document& doc, std::function<float()> dpr);
  ~glint_accessibility_win32();   // before the window is gone

  /** Answer to WM_GETOBJECT; false: not for UI Automation. */
  bool getObject(WPARAM wp, LPARAM lp, LRESULT& result);

  /** On each frame: tells what changed. */
  void poll();

  struct impl;

private:
  std::shared_ptr<impl> mImpl;
};

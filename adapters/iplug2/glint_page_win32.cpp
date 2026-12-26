#include "glint_page_platform.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <map>
#include <utility>

namespace {

struct running_timer { std::function<void()> fn; void** owner; };
// UI thread only. A plugin's windows can be on several threads, one at a time each.
thread_local std::map<UINT_PTR, running_timer> gTimers;

void CALLBACK fire(HWND, UINT, UINT_PTR id, DWORD)
{
  ::KillTimer(nullptr, id);
  const auto it = gTimers.find(id);
  if (it == gTimers.end()) return;
  const auto timer = std::move(it->second);
  gTimers.erase(it);
  *timer.owner = nullptr;
  timer.fn();   // it may delete the owner
}

}  // namespace

void glint_page_timer::start(double ms, std::function<void()> fn)
{
  cancel();
  const UINT_PTR id = ::SetTimer(nullptr, 0, static_cast<UINT>(std::max(ms, 1.0)), fire);
  if (!id) return;
  mTimer = reinterpret_cast<void*>(id);
  gTimers[id] = { std::move(fn), &mTimer };
}

void glint_page_timer::cancel()
{
  if (!mTimer) return;
  const auto id = reinterpret_cast<UINT_PTR>(mTimer);
  mTimer = nullptr;
  ::KillTimer(nullptr, id);
  gTimers.erase(id);
}

void glint_page_show(void* view, bool shown) { ::ShowWindow(static_cast<HWND>(view), shown ? SW_SHOWNA : SW_HIDE); }
void glint_page_print(const std::string& text) { ::OutputDebugStringA((text + "\n").c_str()); }

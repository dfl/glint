#pragma once

// What glint_page.cpp needs of the platform: glint_page_mac.mm, glint_page_win32.cpp,
// glint_page_linux.cpp.

#include <functional>
#include <string>

/** A one-shot timer on the UI thread's run loop. It also fires while a menu or
 *  a modal dialog is open. */
class glint_page_timer
{
public:
  glint_page_timer() = default;
  ~glint_page_timer() { cancel(); }
  glint_page_timer(const glint_page_timer&) = delete;
  glint_page_timer& operator=(const glint_page_timer&) = delete;

  void start(double ms, std::function<void()> fn);
  void cancel();
  bool pending() const { return mTimer != nullptr; }

private:
  void* mTimer = nullptr;
};

void glint_page_show(void* nativeView, bool shown);   // not on Linux
void glint_page_run_timers();                        // Linux: those that are due
void glint_page_print(const std::string& text);   // the system's debug log

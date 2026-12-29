#include "glint_page_platform.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <utility>
#include <vector>

namespace {

using clock_type = std::chrono::steady_clock;
struct running_timer { void** owner; clock_type::time_point at; std::function<void()> fn; };
std::vector<running_timer> gTimers;   // UI thread only

}  // namespace

void glint_page_timer::start(double ms, std::function<void()> fn)
{
  cancel();
  mTimer = this;
  gTimers.push_back({ &mTimer, clock_type::now() + std::chrono::microseconds(static_cast<long long>(ms * 1000.0)), std::move(fn) });
}

void glint_page_timer::cancel()
{
  if (!mTimer) return;
  mTimer = nullptr;
  gTimers.erase(std::remove_if(gTimers.begin(), gTimers.end(), [this](const auto& t) { return t.owner == &mTimer; }), gTimers.end());
}

void glint_page_run_timers()
{
  const auto now = clock_type::now();   // those started meanwhile wait for the next time
  for (;;)
  {
    const auto it = std::find_if(gTimers.begin(), gTimers.end(), [&](const auto& t) { return t.at <= now; });
    if (it == gTimers.end()) return;
    const auto fn = std::move(it->fn);
    *it->owner = nullptr;
    gTimers.erase(it);
    fn();   // it may delete the owner
  }
}

void glint_page_print(const std::string& text) { std::fprintf(stderr, "%s\n", text.c_str()); }

#pragma once

/**
 * glint_js.hpp - JavaScript for glint documents (link glint::js).
 *
 * Runs scripts in QuickJS with a DOM-like API over the glint tree: document,
 * elements, events, timers, requestAnimationFrame, console. The DOM classes
 * live in glint_js_dom.js on top of a few native functions.
 *
 * Everything runs on the thread that owns the document. The host calls pump()
 * when nextDelayMs() has passed; onSchedule tells it that the delay changed.
 * Destroy the runtime before the document.
 */

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>

class glint_document;
class glint_element;
struct glint_html_result;

class glint_js_runtime
{
public:
  /** `body` is what document.body refers to (doc.mCanvas when null). */
  explicit glint_js_runtime(glint_document& doc, glint_element* body = nullptr);
  ~glint_js_runtime();
  glint_js_runtime(const glint_js_runtime&) = delete;
  glint_js_runtime& operator=(const glint_js_runtime&) = delete;

  /** Run a script. False when it throws; the error goes to onLog. */
  bool eval(std::string_view source, const std::string& name = "script");

  /** Run the scripts of a loaded page, in its order: inline ones and files from
   *  disk. False when one is missing or throws; the others still run. */
  bool runScripts(const glint_html_result& page);

  /** Run a script and return its result as a string ("" when it throws). */
  std::string evalToString(std::string_view source);

  /** Run due timers, animation frames and pending promise jobs. */
  void pump();

  /** Milliseconds until pump() has work; negative when nothing is scheduled. */
  double nextDelayMs() const;

  /** Heap used by the JS engine, in bytes. */
  size_t memoryUsed() const;

  /** native(name, handler): JS calls it as `host.name(string) -> string`. */
  void expose(const std::string& name, std::function<std::string(const std::string&)> fn);

  /**
   * Share a C++ variable: JS reads and writes it as `host.name`, with no copy
   * kept on either side. T is bool, a number type, or std::string.
   * Pointer to const: read-only in JS.
   *
   * JS runs on the document's thread. A variable that another thread (audio)
   * also uses must be a std::atomic. Numbers are JS doubles: 64-bit integers
   * are exact up to 2^53; integers written from JS clamp to the range of T.
   *
   * The variable must stay alive until unshare() or the end of the runtime.
   */
  template <class T> void share(const std::string& name, T* var)
  {
    using V = std::remove_const_t<T>;
    shareVar(name, [var] { return toValue(*var); }, setterFor<V>(var));
  }
  template <class T> void share(const std::string& name, std::atomic<T>* var)
  {
    shareVar(name, [var] { return toValue(var->load(std::memory_order_relaxed)); },
             [var](const value& v) { var->store(fromValue<T>(v), std::memory_order_relaxed); });
  }
  template <class T> void share(const std::string& name, const std::atomic<T>* var)
  {
    shareVar(name, [var] { return toValue(var->load(std::memory_order_relaxed)); }, nullptr);
  }

  /**
   * Share an array of numbers: `host.name` is a typed array (Float32Array for
   * float, ...) directly on `data`, with no copy. Pointer to const: read-only.
   *
   * There is no locking. When another thread produces the data, hand it over
   * to the document's thread first and share the buffer that thread owns.
   *
   * `data` must stay alive until unshare() or the end of the runtime. After
   * unshare(), arrays that scripts kept have length 0.
   */
  template <class T> void shareBuffer(const std::string& name, T* data, size_t count)
  {
    using V = std::remove_const_t<T>;
    static_assert(std::is_arithmetic_v<V> && !std::is_same_v<V, bool> && sizeof(V) <= 8, "no typed array for this type");
    shareBytes(name, const_cast<V*>(data), count, sizeof(V), std::is_floating_point_v<V>, std::is_signed_v<V>,
               std::is_const_v<T>);
  }

  /** Remove a shared variable or buffer from `host`. */
  void unshare(const std::string& name);

  /**
   * Read a JS variable: get<double>("synth.osc[0].mix"). Works for let and
   * const too. Empty when it doesn't exist or has another type.
   * Only on the document's thread. `path` is run as JS: never pass user input.
   */
  template <class T> std::optional<T> get(const std::string& path)
  {
    const auto v = getValue(path);
    if (!v || v->index() != toValue(T{}).index()) return std::nullopt;
    return fromValue<T>(*v);
  }

  /** Assign a JS variable. False when that throws; the error goes to onLog. */
  template <class T> bool set(const std::string& path, const T& v) { return setValue(path, toValue(v)); }

  /** Tell the page that what matchMedia() answers may have changed (the
   *  document's size or prefersDarkColorScheme). */
  void mediaChanged();

  /** localStorage. The host fills it before the page's scripts run and saves
   *  it when onStorage says that a script changed it. */
  std::map<std::string, std::string> storage;
  std::function<void()> onStorage;

  /** level: "log", "warn" or "error". Default: stderr. */
  std::function<void(const std::string& level, const std::string& text)> onLog;
  std::function<void()> onSchedule;

  /** How long one entry into the page's code may run (a script, an event's
   *  listeners, a timer, an animation frame, with the promise jobs after it)
   *  before it is stopped as "script ran too long". 0: no limit. */
  double scriptBudgetMs = 5000;

  struct impl;

private:
  using value = std::variant<bool, double, std::string>;

  template <class T> static value toValue(const T& v)
  {
    if constexpr (std::is_same_v<T, bool>) return value(v);
    else if constexpr (std::is_arithmetic_v<T>) return value(static_cast<double>(v));
    else return value(std::string(v));
  }
  template <class T> static T fromValue(const value& v)
  {
    if constexpr (std::is_same_v<T, bool>) return std::get<bool>(v);
    else if constexpr (std::is_integral_v<T>)
    {
      using lim = std::numeric_limits<T>;
      const double d = std::get<double>(v);
      if (d != d) return 0;
      if (d <= static_cast<double>(lim::min())) return lim::min();
      if (d >= static_cast<double>(lim::max())) return lim::max();
      return static_cast<T>(d);
    }
    else if constexpr (std::is_arithmetic_v<T>) return static_cast<T>(std::get<double>(v));
    else return std::get<std::string>(v);
  }
  template <class V> static std::function<void(const value&)> setterFor(V* var)
  {
    return [var](const value& v) { *var = fromValue<V>(v); };
  }
  template <class V> static std::function<void(const value&)> setterFor(const V*) { return nullptr; }

  void shareVar(const std::string& name, std::function<value()> get, std::function<void(const value&)> set);
  void shareBytes(const std::string& name, void* data, size_t count, size_t size, bool isFloat, bool isSigned, bool readOnly);
  std::optional<value> getValue(const std::string& path);
  bool setValue(const std::string& path, const value& v);

  std::unique_ptr<impl> mImpl;
};

#include "glint_page.hpp"
#include "glint_page_platform.hpp"

#include "glint/glint_view.hpp"
#include "glint/glint_standalone.hpp"
#include "glint/glint_html_parser/glint_html.hpp"
#include "glint/glint_js/glint_js.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <utility>
#include <vector>

namespace {

// Runs before the page's script
constexpr const char* kBridge = R"js(
window.IPlugSendMsg = (m) => { host.send(JSON.stringify(m)); };
{
  let over = null;
  // True if a listener took it (preventDefault), as in a browser
  window.__glintDrag = (type, x, y, files) => {
    const fire = (el, type) => {
      const e = new Event(type, { bubbles: true, cancelable: true });
      Object.assign(e, { clientX: x, clientY: y, dataTransfer: { files, types: ['Files'] } });
      el.dispatchEvent(e);
      return e.defaultPrevented;
    };
    const el = type === 'dragleave' ? null : document.elementFromPoint(x, y);
    // As in browsers: dragenter on the new element, then dragleave on the old
    if (el && el !== over && type === 'dragover') fire(el, 'dragenter');
    if (over && over !== el) fire(over, 'dragleave');
    over = type === 'dragover' ? el : null;
    return el ? fire(el, type) : false;
  };
}
)js";

std::filesystem::path fromUtf8(const std::string& path)
{
  return std::filesystem::path(std::u8string(path.begin(), path.end()));
}

bool readFile(const std::filesystem::path& path, std::string& out)
{
  std::ifstream in(path, std::ios::binary);
  if (!in) return false;
  out.assign(std::istreambuf_iterator<char>(in), {});
  return true;
}

std::string quoted(const std::string& text)
{
  std::string out = "\"";
  for (const char c : text)
  {
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if (static_cast<unsigned char>(c) < 0x20)
    {
      char code[8];
      std::snprintf(code, sizeof code, "\\u%04x", c);
      out += code;
    }
    else out += c;
  }
  return out + '"';
}

// localStorage as a file: one JSON object of strings.

using storage = std::map<std::string, std::string>;

struct json_reader
{
  const std::string& s;
  std::size_t at = 0;

  bool is(char c)
  {
    while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\n' || s[at] == '\r')) ++at;
    if (at >= s.size() || s[at] != c) return false;
    ++at;
    return true;
  }
  unsigned hex()
  {
    unsigned v = 0;
    for (int i = 0; i < 4 && at < s.size(); ++i, ++at)
    {
      const char c = s[at];
      v = v * 16 + static_cast<unsigned>(c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : 0);
    }
    return v;
  }
  bool string(std::string& out)
  {
    out.clear();
    if (!is('"')) return false;
    while (at < s.size())
    {
      const char c = s[at++];
      if (c == '"') return true;
      if (c != '\\') { out += c; continue; }
      if (at >= s.size()) return false;
      const char e = s[at++];
      if (e != 'u') { out += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == 'b' ? '\b' : e == 'f' ? '\f' : e; continue; }
      unsigned code = hex();
      if (code >= 0xD800 && code < 0xDC00 && s.compare(at, 2, "\\u") == 0)
      {
        at += 2;
        code = 0x10000 + ((code - 0xD800) << 10) + (hex() - 0xDC00);
      }
      if (code < 0x80) out += static_cast<char>(code);
      else if (code < 0x800) { out += static_cast<char>(0xC0 | code >> 6); out += static_cast<char>(0x80 | (code & 63)); }
      else if (code < 0x10000)
      {
        out += static_cast<char>(0xE0 | code >> 12);
        out += static_cast<char>(0x80 | (code >> 6 & 63));
        out += static_cast<char>(0x80 | (code & 63));
      }
      else
      {
        out += static_cast<char>(0xF0 | (code >> 18 & 7));
        out += static_cast<char>(0x80 | (code >> 12 & 63));
        out += static_cast<char>(0x80 | (code >> 6 & 63));
        out += static_cast<char>(0x80 | (code & 63));
      }
    }
    return false;
  }
  bool skip()   // a value that is no string
  {
    int depth = 0;
    std::string text;
    while (at < s.size())
    {
      const char c = s[at];
      if (c == '"') { if (!string(text)) return false; continue; }
      if (depth == 0 && (c == ',' || c == '}')) return true;
      if (c == '{' || c == '[') ++depth;
      if (c == '}' || c == ']') --depth;
      ++at;
    }
    return false;
  }
};

storage readStorage(const std::filesystem::path& path)
{
  std::string text;
  if (path.empty() || !readFile(path, text)) return {};
  json_reader in{ text };
  storage out;
  if (!in.is('{')) return {};
  if (in.is('}')) return out;
  do
  {
    std::string key, value;
    if (!in.string(key) || !in.is(':')) return {};
    if (in.is('"')) { --in.at; if (!in.string(value)) return {}; out[key] = value; }
    else if (!in.skip()) return {};
  } while (in.is(','));
  return in.is('}') ? out : storage{};
}

// Beside it first: a crash while writing leaves the old one.
bool writeStorage(const std::filesystem::path& path, const storage& values)
{
  std::string text = "{";
  for (const auto& [key, value] : values) text += (text.size() > 1 ? ",\n " : "\n ") + quoted(key) + ": " + quoted(value);
  text += "\n}\n";
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  auto part = path;
  part += ".part";
  {
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    out << text;
    if (!out.flush()) return false;
  }
  std::filesystem::rename(part, path, ec);
  return !ec;
}

}  // namespace

struct glint_page::impl : std::enable_shared_from_this<impl>
{
  std::unique_ptr<glint_view> view;
  std::unique_ptr<glint_js_runtime> js;
  message_fn onMessage;
  log_fn onLog;
  std::deque<std::string> messages;   // from the page, not delivered yet
  glint_page_timer pumpTimer, messageTimer;
  std::chrono::steady_clock::time_point pumpAt;   // when pumpTimer fires
  bool running = false;               // a script is on the stack
  std::filesystem::path storagePath;
  storage stored;                     // as this page last read or wrote it

  void log(const std::string& level, const std::string& text)
  {
    if (onLog) onLog(level, text);
    else glint_page_print("glint_page " + level + ": " + text);
  }

  // The page's timers and frames: a wake-up when the first is due, none while idle.
  void schedulePump()
  {
    if (running || !js) return;
    running = true;
    const double ms = js->nextDelayMs();
    running = false;
    if (ms < 0) return;
    const auto wait = std::chrono::duration<double, std::milli>(std::max(ms, 1.0));
    const auto at = std::chrono::steady_clock::now() + std::chrono::duration_cast<std::chrono::steady_clock::duration>(wait);
    if (pumpTimer.pending() && pumpAt <= at) return;
    pumpAt = at;
    pumpTimer.start(wait.count(), [weak = weak_from_this()] {
      if (const auto self = weak.lock()) self->run([&] { self->js->pump(); });
    });
  }

  template <class Fn> void run(Fn fn)
  {
    if (!js) return;
    const bool outer = !running;
    running = true;
    fn();
    if (outer) { running = false; schedulePump(); }
  }

  // Files over the page or dropped on it, as drag events on the element there.
  // A dropped file has a name and a path; the page asks the plugin to read it.
  bool files(glint_file_drag what, float x, float y, const std::vector<std::string>& paths)
  {
    if (!js) return false;
    std::string list;
    for (const auto& path : paths)
    {
      const auto name = path.substr(path.find_last_of("/\\") + 1);
      list += (list.empty() ? "{name:" : ",{name:") + quoted(name) + ",path:" + quoted(path) + "}";
    }
    const char* type = what == glint_file_drag::over ? "dragover" : what == glint_file_drag::drop ? "drop" : "dragleave";
    std::string taken;
    run([&] {
      taken = js->evalToString(std::string("__glintDrag('") + type + "'," + std::to_string(x) + "," +
                               std::to_string(y) + ",[" + list + "])");
    });
    return taken == "true";
  }

  // Only what this page changed: another window may have saved since.
  void saveStorage()
  {
    auto file = readStorage(storagePath);
    for (const auto& [key, value] : stored)
      if (!js->storage.count(key)) file.erase(key);
    for (const auto& [key, value] : js->storage)
    {
      const auto old = stored.find(key);
      if (old == stored.end() || old->second != value) file[key] = value;
    }
    if (!writeStorage(storagePath, file)) log("warn", "localStorage was not saved");
    stored = js->storage;
  }

  void scheduleMessages()
  {
    if (messageTimer.pending() || messages.empty()) return;
    messageTimer.start(0, [weak = weak_from_this()] {
      const auto self = weak.lock();
      // A handler can close the window, or run a dialog in which more arrive.
      while (self && self->js && !self->messages.empty())
      {
        const auto message = std::move(self->messages.front());
        self->messages.pop_front();
        self->scheduleMessages();
        const auto handler = self->onMessage;
        handler(message);
      }
    });
  }

  void close()
  {
    pumpTimer.cancel();
    messageTimer.cancel();
    messages.clear();
    js.reset();   // before the document
    view.reset();
  }
};

glint_page::glint_page(std::shared_ptr<impl> i) : mImpl(std::move(i)) {}
glint_page::~glint_page() { mImpl->close(); }

std::unique_ptr<glint_page> glint_page::open(void* parent, int w, int h, message_fn onMessage, log_fn onLog)
{
  auto i = std::make_shared<impl>();
  i->onMessage = std::move(onMessage);
  i->onLog     = std::move(onLog);
  glint_view_options options;
  options.parent  = parent;
  options.width   = w;
  options.height  = h;
  options.gpu     = glint_backend::CPU;   // see AGENTS.md
  options.onFiles = [p = i.get()](glint_file_drag what, float x, float y, const std::vector<std::string>& paths) {
    return p->files(what, x, y, paths);
  };
  i->view = glint::createView(options);
  if (!i->view) return nullptr;
  return std::unique_ptr<glint_page>(new glint_page(std::move(i)));
}

bool glint_page::load(const std::string& htmlPath, const std::string& storagePath)
{
  const auto path = fromUtf8(htmlPath);
  std::string html, script;
  const bool found  = readFile(path, html);
  const bool beside = readFile(std::filesystem::path(path).replace_extension(".js"), script);
  auto& doc = mImpl->view->document();
  glint_html_use_as_page(doc);
  const auto page = glint_html_load_string(doc, html, nullptr, htmlPath);
  if (!found || !page.ok || (!beside && page.scripts.empty()))
  {
    mImpl->log("error", "cannot read " + htmlPath + " or its script");
    return false;
  }

  mImpl->js = std::make_unique<glint_js_runtime>(doc);
  auto& js = *mImpl->js;
  js.onSchedule = [p = mImpl.get()] { p->schedulePump(); };
  js.onLog      = [p = mImpl.get()](const std::string& level, const std::string& text) { p->log(level, text); };
  js.expose("send", [p = mImpl.get()](const std::string& message) {
    p->messages.push_back(message);
    p->scheduleMessages();
    return std::string();
  });
  mImpl->storagePath = fromUtf8(storagePath);
  if (!storagePath.empty())
  {
    mImpl->stored = js.storage = readStorage(mImpl->storagePath);
    js.onStorage = [p = mImpl.get()] { p->saveStorage(); };
  }
  bool ok = false;
  mImpl->run([&] { ok = js.eval(kBridge, "bridge") && (beside ? js.eval(script, "index.js") : js.runScripts(page)); });
  return ok;
}

std::string glint_page::eval(const std::string& script)
{
  std::string result;
  mImpl->run([&] { result = mImpl->js->evalToString(script); });
  return result;
}

void glint_page::resize(int w, int h)
{
  if (w == mImpl->view->width() && h == mImpl->view->height()) return;
  mImpl->view->resize(w, h);
  eval("window.dispatchEvent(new Event('resize'))");
}

#ifdef __linux__
void glint_page::hide(bool hidden) { mImpl->view->show(!hidden); }
void glint_page::place(int x, int y, float scale) { mImpl->view->place(x, y, scale); }
void glint_page::pump()
{
  glint_view::pump();
  glint_page_run_timers();
}
#else
void  glint_page::hide(bool hidden) { glint_page_show(nativeView(), !hidden); }
#endif
void* glint_page::nativeView() const { return mImpl->view->nativeHandle(); }

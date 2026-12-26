#pragma once

/**
 * glint_page.hpp - a web page in a native view, drawn by glint: what a plugin
 * needs of a WebView, without its processes. glint's headers stay out of this
 * one, so that a plugin's own files don't see them.
 *
 * UI thread only. As with a WebView, the page and the plugin never call into
 * each other directly: messages from the page are delivered from the run loop,
 * so a handler may open a modal dialog, close the window or run scripts.
 */

#include <functional>
#include <memory>
#include <string>

class glint_page
{
public:
  using message_fn = std::function<void(const std::string& json)>;
  using log_fn     = std::function<void(const std::string& level, const std::string& text)>;

  /** A page of w x h points in `parent` (NSView*, HWND, XID); null when it can't open.
   *  Scripts send to onMessage with IPlugSendMsg(object). */
  static std::unique_ptr<glint_page> open(void* parent, int w, int h, message_fn onMessage, log_fn onLog = {});
  ~glint_page();

  /** Show an HTML file (UTF-8 path), then run the script of the same name beside
   *  it (index.html, index.js), or without one the page's own <script>s. False if
   *  there is no page or script, or one throws. localStorage is kept in the file
   *  storagePath; "" forgets it with the page. */
  bool load(const std::string& htmlPath, const std::string& storagePath = "");

  /** Run a script; its result as a string ("" if it throws). */
  std::string eval(const std::string& script);

  void  resize(int w, int h);
  void  hide(bool hidden);
  void* nativeView() const;   // NSView*, HWND, XID

#ifdef __linux__
  /** The place in the parent and the pixels per point; a new page is at 0, 0 with one. */
  void place(int x, int y, float scale);
  /** To be called from a timer on the UI thread, about 50 times a second:
   *  input, drawing and the timers of all pages. */
  static void pump();
#endif

private:
  struct impl;
  explicit glint_page(std::shared_ptr<impl> i);
  std::shared_ptr<impl> mImpl;
};

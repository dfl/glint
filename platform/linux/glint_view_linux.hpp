#pragma once

/**
 * glint_view_linux.hpp
 * Linux embedded view host for glint_document: an X11 child window in the
 * parent (options.parent is its XID), drawn on the CPU.
 *
 * It has a connection of its own to the X server and no thread: the host calls
 * pump() from a timer on its UI thread, about 50 times a second. That handles
 * the input and draws, for all views of this module.
 */

#include "../glint_view_base.hpp"

class glint_view_linux final : public glint_view_base
{
public:
  static std::unique_ptr<glint_view_linux> create(const glint_view_options& options = {});
  ~glint_view_linux() override;

  /** Input, timers and drawing of every open view. */
  static void pump();

  void* nativeHandle() const override;   // the XID
  void  resize(int width, int height) override;
  void  requestRedraw() override { mRedrawRequested = true; }

  /** Where the view is in its parent, in pixels, and how many of them a CSS pixel has. */
  void place(int x, int y, float scale);
  void show(bool shown);

private:
  struct impl;
  explicit glint_view_linux(const glint_view_options& options);
  bool open();

  std::unique_ptr<impl> mImpl;
  bool mRedrawRequested = true;
};

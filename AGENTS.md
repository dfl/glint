# Building fast UIs in glint

A first draft: it holds only what we measured, on macOS, in plugin windows of
1100 x 720 at 2x. CPU is in % of one core. Add a rule when you have a number
for it.

## Pick the backend

- In a plugin window on macOS, use `options.gpu = glint_backend::CPU`. A process
  that draws with Metal gets a driver pool of over 200 MB. The same page took
  321 MB with Metal and 55 MB without.
- The CPU backend repaints only what changed. It compares each frame's draw calls
  with the last frame's, so you don't mark areas yourself, and a frame that looks
  the same paints nothing.

## Keep the changed area small

- Cost follows the area that changes, not the size of the page.
- These are repainted whole when any part of them changes: a CSS filter or
  backdrop-filter, rotated or skewed elements, SVG paths, circles, and anything
  inside a rotated or irregular clip.
- An image is compared in columns 32 pixels wide, and only the changed ones are
  painted.
- Toggle a class on the elements that change. Don't rebuild a list on each step.

## Shadows

- An outer `box-shadow` is blurred once per size, radius and blur, then reused.
  Give repeated buttons the same size, on whole pixels.
- An animated blur, spread or size makes a new blur in every frame. Animate the
  color or the opacity instead.
- Inset shadows and `filter: blur()` are not cached.

## Measure

- `bench/glint_partial_test`: partial repaints against full ones. Run it after any
  change to painting.
- Compare with a WebView by counting its WebKit processes too.
- CPU % depends on the core. macOS runs a DAW in the background on its slow cores,
  and the same page read 20% on fast cores and over 40% on slow ones. Compare
  instructions per second (`proc_pid_rusage`) instead.
- In REAPER, total memory swings by hundreds of MB on its own, as REAPER uses
  Metal. Compare readings without the driver's pool, with windows open and closed.

- `glint_shot page.html out.png` draws a page to a file, to put beside a browser's
  screenshot.

## Styles

- `var()`, `color-mix(in srgb, ...)`, `::before`, `::after` and `display: grid`
  work. Limits: no `var()` in `@keyframes`, no named grid lines or areas, no
  `grid-auto-flow: column`, only `srgb` in `color-mix()`.
- `glint_document::setInlineStyle(el, "--x", v)`, then `doc.refreshInlineStyle(el)`,
  restyles only the elements that read variables. Set it on the smallest element
  that needs it, not on the body.
- Without `sCssFlexDefaults` (see Porting a web page), `align-items: flex-start`
  stretches in a grid, as glint can't tell it from an unset value. Write `start`.
- With `doc.setClass(el, "...")`, a class whose rules only repaint (colours, shadows,
  outlines, transforms) costs no layout, and one that sets a size lays out the page.
  Assigning `el.className` always lays out.
- The body's gradients are kept as pixels on the CPU backend (one window of memory).
  Gradients on other large boxes are worked out again in every repaint above them.
- `backdrop-filter: blur()` with a radius of 6px or more is worked out at a smaller
  size. It is still the dearest thing to have under something that changes.

## Resizing a plugin's window

- VST3 and CLAP hosts tell the plugin its new size: call `view->resize(w, h)`.
- An AU (v2) host tells it nothing. Make the view you return width and height
  sizable, and call `resize` from its `NSViewFrameDidChangeNotification`.
- That isn't enough in REAPER (7.86): it turns off autoresizing around an AU's view
  and only follows the size the view gives itself. Put a handle in the corner that
  sets the view's frame, in the AU only.
- An AU host doesn't ask for limits either. Clamp the handle, and let the page look
  right in a window wider than it.
- Test with a host view that never resizes yours, besides one that does.

## Porting a web page

- Set `glint_style::sCssFlexDefaults = true` before loading the page. Flex items
  then stretch and shrink by default, as in CSS.
- Compare with a browser: `bench/glint_shot PAGE.html OUT.png [W H SCALE]`.
- `display: contents` works inside flex and grid containers. In a block it is a
  plain box.
- `flex-wrap` works for rows, not for columns.
- A fieldset's `<legend>` sits on its top border, as in browsers. Give the legend
  `float: left` to keep it inside the frame. Browsers can still draw that one on
  the border when the fieldset is a flex container.
- `accent-color` colors checkboxes, radios and the filled part of sliders. The
  boxes themselves keep Glint's look.
- `float` does nothing else.
- Call `glint_html_use_as_page(doc)` before loading a page. Without it the body is
  the flex column that glint's windows start with, and sections shrink into the
  window and overlap instead of scrolling.
- `:focus-visible` matches after Tab or the arrow, Home, End and Page keys, not
  after a click.
- A body with a width in px keeps it: wider than the window it scrolls sideways,
  narrower it stays left, or in the middle with `margin: 0 auto`.
- Not there yet: the arrows of number fields,
  selects as wide as their options, `:focus-visible` on a text field after a
  click, Tab stopping at plain buttons.

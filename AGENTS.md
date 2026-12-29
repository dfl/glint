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
- A `<canvas>` or image is compared in columns 32 pixels wide, and only the changed
  ones are painted. Redrawing a wide waveform to move a playhead is fine.
- Toggle a class on the elements that change. Don't rebuild a list on each step.
- In a page, a frame draws only the elements that changed (and their ancestors);
  the rest replays its last recording, also after a scroll by whole device pixels.
  Sliders, inputs, checkboxes, selects and buttons replay too (a focused text
  field doesn't); animations, background images and `backdrop-filter` are drawn
  each frame, so keep them out of large static areas. A component that draws
  from its own state says so with setDirty(), and its parts' styles are only
  checked after it was flagged or laid out (`_paintCacheable()`).
  `glint_element::sPaintCache = false` turns this off.
- A scroll by whole device pixels moves the pixels already painted and paints only
  what came into view. A large blur (`box-shadow`, `filter`) or a non-rectangular
  shape that the window or a still clip cuts through is painted whole instead: on a
  page that scrolls, keep big blurred shadows and curved outlines off the
  scrolling part, or inside the window.

## Canvas

- Draw complicated shapes once, into a canvas made with
  `document.createElement('canvas')`, and copy it with `drawImage` in each frame.
  A 2000-point waveform outline that was clipped and filled in each frame took
  2.6 billion instructions a second; drawn once and copied, 0.7.
- `clip()` to a path costs as much as filling that path.
- Size the bitmap to `clientWidth * devicePixelRatio`, so it is copied, not scaled.

## Shadows

- An outer `box-shadow` is blurred once per size, radius and blur, then reused.
  Give repeated buttons the same size, on whole pixels.
- An animated blur, spread or size makes a new blur in every frame. Animate the
  color or the opacity instead.
- Inset shadows and `filter: blur()` are not cached.

## Measure

- CI has no macOS job. Before pushing, run `tools/mac/run.sh SKIA_DIR`: it builds
  and runs the tests (about 75 s after a header edit).
- `bench/glint_partial_test`: partial repaints against full ones. Run it after any
  change to painting.
- `glint_shot PAGE.html OUT.png W H SCALE scripts... @frames=120 [@click=X,Y]` times a
  page's frames idle, scrolling and clicking, in ms and instructions, with its
  layouts. Instructions are the number to compare.
- A layout forced from a script (`getBoundingClientRect`, `offsetWidth`) after each
  change runs once per read: read first, then write.
- `uitest_host` opens the demo pages outside a DAW. Profile it with
  `/usr/bin/sample <pid> 5`.
- Compare with a WebView by counting its WebKit processes too.
- CPU % depends on the core. macOS runs a DAW in the background on its slow cores,
  and the same page read 20% on fast cores and over 40% on slow ones. Compare
  instructions per second (`proc_pid_rusage`) instead.
- In REAPER, total memory swings by hundreds of MB on its own, as REAPER uses
  Metal. Compare readings without the driver's pool, with windows open and closed.

- `glint_shot page.html out.png` draws a page to a file, to put beside a browser's
  screenshot.
- Test Linux and Windows from a Mac: `tools/linux/run.sh SKIA_SRC` builds Skia and
  the tests in a podman container and runs them under Xvfb;
  `tools/win-cross/setup.sh` then `tools/win-cross/build.sh SKIA_SRC` cross-compile
  them with clang-cl and run them under Wine. `glint_js_test`'s emoji line check
  fails in the container, with or without ICU.

## Styles

- `var()`, `color-mix(in srgb, ...)`, `calc()`, `min()`, `max()`, `clamp()` (also over
  `%` and `vh` together with `px`), `::before`, `::after` and `display: grid`
  work, also `grid-template-areas` with `grid-area: name`. Limits: no named grid
  lines, no `grid-auto-flow: column`, only `srgb` in `color-mix()`.
- `var()` in `@keyframes` takes the animated element's variables, also after they
  change (a theme). A rule without a `0%` or `100%` stop runs from or to the
  element's own value; shorthands such as `background` animate their longhands.
- `::before` and `::after` are inline unless their rules say otherwise, and flow on
  a line with the element's own text. `background: currentColor` is the element's
  color. A button's lines sit in the middle of its height.
- `background-size`, `-position` and `-repeat` lists apply to gradient layers one
  by one; the `background` shorthand resets them.
- `background: url(a.png) -20px 0 / 80px auto`, also as a layer under gradients,
  draws the picture: a PNG, a JPEG, or an SVG whose `<svg>` has `width` and
  `height` (with only a `viewBox` it draws nothing). One `url()` per background:
  with two, none draws. A root-relative `url(/a.png)` in a page loaded from disk
  is `a.png` in the page's folder; give `glint_shot` the page's path with its folder
  (`dir/page.html`), as with a bare `page.html` the folder is unknown. `clip-path` takes `inset()`, `polygon()` (with
  `evenodd`), `circle()`, `ellipse()` and `path()` (SVG path data in px from the box's
  corner) of the border box; it clips painting only, not hit testing.
- `env(name, fallback)` is the fallback, else `0px` (the safe-area insets of a
  desktop window).
- `position: fixed` is out of the flow and placed against the window; it stays put
  when the page scrolls (a scroll lays out again while one shows; hidden ones cost nothing). Transforms take `calc()`, `min()`,
  `max()` and `clamp()`, as in `translateY(calc(100% - 64px))`.
- `container-type: inline-size` or `size` and the units `cqi`, `cqw`, `cqb`, `cqh`,
  `cqmin`, `cqmax` work, also inside `min()`, `calc()`... Without a container they
  are the viewport's. No `@container` rules yet.
- A character the font has no glyph for (emoji, arrows, symbols) is drawn with
  a system font that has one. With `line-height: normal` the line is as tall as that font
  makes it, as in browsers.
- With `glint_html_use_as_page`, the root's font-size is 16px (the base of `rem`),
  unless the page sets it.
- In a page (`glint_html_use_as_page`), a frame looks only at styles that may have
  changed. C++ that writes an element's `style` or `innerText` directly must call
  `setDirty()` or `setPaintOnlyDirty()` on it or an ancestor; script DOM calls do.
- `style.setProperty('--x', v)` restyles only the elements that read variables.
  Set it on the smallest element that needs it, not on `:root`.
- Without `sCssFlexDefaults` (see Porting a web page), `align-items: flex-start`
  stretches in a grid, as glint can't tell it from an unset value. Write `start`.
- From a script, a class whose rules only repaint (colours, shadows, outlines,
  transforms) costs no layout. A class that sets a size lays out the page. In C++,
  `doc.setClass(el, "...")` does the same; assigning `el.className` always lays out.
- The body's gradients are kept as pixels on the CPU backend (one window of memory).
  Gradients on other large boxes are worked out again in every repaint above them.
- `backdrop-filter: blur()` with a radius of 6px or more is worked out at a smaller
  size. It is still the dearest thing to have under something that changes.

## Shaders

- Set a shader's params from JS with `el.setShaderParam(id, name, value)`. On the CPU
  backend a new value repaints only the shader's box (1% of the frame in
  `glint_partial_test`), the same value nothing.
- Keep a shader still (`setShaderAnimated(id, false)`) unless it moves by itself: animated,
  it draws every frame. Turn it on for a movement and off when it ends.

## Not supported yet

- Canvas: composite operations, shadows, patterns, filters.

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
- A range input with `appearance: none` takes `::-webkit-slider-thumb` and
  `::-webkit-slider-runnable-track` (size, background, border, radius, shadow); its
  own box is the track. Without it, the slider keeps Glint's look. `-moz-` rules are
  ignored, as in Chrome.
- `accent-color` colors checkboxes, radios and the filled part of sliders. The
  boxes themselves keep Glint's look.
- `float` does nothing else.
- Call `glint_html_use_as_page(doc)` before loading a page. Without it the body is
  the flex column that glint's windows start with, and sections shrink into the
  window and overlap instead of scrolling.
- Give `glint_shot` scripts after SCALE to run a page's own code:
  `glint_shot PAGE.html OUT.png 1100 720 2 mock.js index.js`. It prints errors, the JS
  heap and the number of layouts. A script can click with
  `host.mouse("down X Y")`, `"move X Y"`, `"up X Y"` and `"wheel 0 DY"`.
- `devicePixelRatio` can be fractional (125% or 150% scaling on Windows, zoom), as in
  browsers. Size a canvas with `Math.round(el.clientWidth * devicePixelRatio)`, and the
  height alike: otherwise `ImageData` indexes `(y * w + x) * 4` are fractional, write
  nothing, and a picture built from pixels comes out transparent.
- Fill or clip long paths (a waveform's outline) once, into a canvas of their own,
  and copy that each frame. Clipping to one per frame took a quarter of the CPU in a
  real page.
- `:focus-visible` matches after Tab or the arrow, Home, End and Page keys, not
  after a click.
- A body with a width in px keeps it: wider than the window it scrolls sideways,
  narrower it stays left, or in the middle with `margin: 0 auto`.
- Uncaught errors and promise rejections nobody handles (an `async init()` that
  throws) go to `onLog` as errors, with their stack. Code that runs longer than
  `scriptBudgetMs` (5 s) in one go (a script, an event, a timer, a frame) is stopped
  as "script ran too long"; the page goes on.
- Events as in browsers: `contextmenu` on a right-click (ctrl-click on macOS),
  instead of `click`; cancelled, no menu of glint's own. `keypress` after a keydown
  that types or is Enter. `pointercancel` when the OS takes the mouse away mid-press,
  window `resize` when the view's size changes. Mouse events have `offsetX/Y` (from
  the padding box); `detail` of a click is 1 or 2, 0 from the keyboard or `.click()`.
- `glint_js_runtime::runScripts(result)` runs the `<script>`s of a loaded page. The
  host keeps `localStorage`: fill `storage` before, save in `onStorage`. `@page` after
  SCALE does so in `glint_shot`; `@dark` draws by night, `js:CODE` prints a result.
- The macOS view tells the page about focus (first responder of the key window),
  dark mode and `title` tooltips, and passes keys the page did not use to the host's
  view. `glint_view_test` checks this in an unseen window.
- Boxes sit on whole pixels, so a column of fractional heights can end a few pixels
  higher or lower than in a browser.
- Scripts get `ResizeObserver` (border box, checked after each pump, event and
  resize once laid out: never forces a layout, waits for the frame's), `MutationObserver` (attributes set through the DOM only; no `childList`),
  `<dialog>` (`show`, `showModal`, `close`, `method="dialog"` forms, Escape; no top
  layer or `::backdrop`) and a `navigator` without device features. A script runs
  after the document is built (`document.readyState` is `'complete'`) and
  `DOMContentLoaded` never fires: start at once unless `readyState` is `'loading'`.
- There are no text nodes: `nextSibling` and `previousSibling` are the elements
  beside it, so `insertBefore(el, saved.nextSibling)` puts an element back.
- Not there yet: `unicodeRange` of a FontFace, selects as wide as their options,
  `getBoundingClientRect` of most svg shapes.
- A number field has up and down arrows at its end; they step by `step` within
  `min` and `max` and say `input` and `change`. `appearance: textfield` hides them.
- Tab stops at elements with `tabindex="0"`, in the order of the tree. Plain buttons
  need it too; then Enter and Space click them.
- Screen readers get the page's controls in an embedded view, on macOS and Windows: role,
  name (`aria-label`, a label, the text) and value (`aria-valuenow`, `aria-valuetext`).
  A slider of your own is stepped with arrow keys, so listen for them. Text in a
  text field is read whole, without the caret; standalone windows and popups have nothing.
  `bench/glint_ax_test.cpp` shows what comes out of which markup.
- `examples/iplug2-typescript` is a whole plugin with a page, and
  `adapters/iplug2` the part to reuse; its `AGENTS.md` covers building an iPlug2
  plugin on glint (CMake, the page, Windows, CI).

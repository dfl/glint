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

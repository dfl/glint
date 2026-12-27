# iPlug2 plugins with a page drawn by glint

This folder puts glint where iPlug2's WebView would be: the plugin keeps
`UI WEBVIEW`, `IWebView` and its messages, and the page is drawn by glint, with
no browser engine in the host. `examples/iplug2-typescript` is a whole plugin
built this way; start from it. Glint's own rules (speed, styles, porting a page)
are in the top `AGENTS.md`.

## Files

- `glint_iplug2.cmake`: `glint_iplug2_use()` and `glint_iplug2_finish()`.
- `glint_iwebview*.{hpp,mm,cpp}`: iPlug2's `IWebViewImpl` on glint, per platform.
- `glint_page*.{hpp,cpp,mm}`: a page in a native view, without iPlug2. Its header
  keeps glint's headers away from the plugin's files.
- `glint_page_test.cpp`: the page in a hidden window: messages, storage, drops.

## CMake

- After `find_package(iPlug2)` and glint's `add_subdirectory()`:
  `glint_iplug2_use()`, then `iplug_add_plugin(Name ... UI WEBVIEW)`, then
  `glint_iplug2_finish(Name WEB_DIR)`. `WEB_DIR` holds `index.html`; iPlug2 looks
  for it as `resources/web`.
- Set before glint's `add_subdirectory()`: `GLINT_WITH_JS ON`,
  `GLINT_ENABLE_INSPECTOR OFF` and `GLINT_OBJC_PREFIX`. The prefix must differ per
  plugin and per version (`Name_1_2_0_`): Objective-C classes are global to the
  host's process, and two plugins, or two versions of one, may be loaded together.
- glint's folder must be called `glint`: its headers are included as `glint/...`.
- `CMAKE_POSITION_INDEPENDENT_CODE ON`; on Linux build with clang, as Skia is.
- The plugin may stay on C++17; the adapter builds itself at C++20.
- `glint_iplug2_finish` exports only the entry points on macOS and Linux. Keep it
  that way: another plugin in the same host may carry another Skia.
- iPlug2's own `IPlugWebView_{mac,win,linux}` are never built, so patches to them
  do nothing. Pin iPlug2 and glint by commit in a setup script.

## The page

- One page for the browser and the plugin. In the browser a mock stands in for
  the plugin (`ui/src/mock.ts`), so `npm run dev` needs no build of the plugin.
- iPlug2's calls: the page sends with `IPlugSendMsg({msg: 'SPVFUI' | 'BPCFUI' |
  'EPCFUI', ...})`; the plugin calls `SPVFD`, `SAMFD`, `SCVFD`, `SCMFD`, `SMMFD`.
  Define all five, even unused ones. `ui/src/host.ts` types them.
- A script runs after the document is built and `DOMContentLoaded` never fires:
  start at once unless `document.readyState === 'loading'`.
- Not there: WebAssembly, Web Audio (`AudioContext`, `decodeAudioData`,
  `OfflineAudioContext`), `fetch` and `XMLHttpRequest`, workers, `getUserMedia`,
  Web MIDI. Do that work in C++ and ask for it with a message.
- For more than parameters, keep one C++ table of named queries (JSON array of
  arguments in, JSON out, `null` for bad arguments) and answer it from the plugin.
  The browser build can answer from the same table compiled to WebAssembly, so the
  page has one typed, async interface for both.
- Fetch what does not change (lists, names) once at startup and keep it; send
  large or per-frame data as `SendArbitraryMsgFromDelegate` bytes, not JSON.
- `localStorage` is kept in the user's folder for programs' data, as
  `<Name>/localStorage.json` (`Name` from `glint_iplug2_finish`).
- A dropped file comes as `dataTransfer.files` with `name` and `path`, no bytes:
  send the path to the plugin and read it there. `dragover` needs
  `preventDefault()`, as in a browser.
- Characters the font has no glyph for (emoji, arrows) come from a system font in
  page text. Text drawn on a canvas with `fillText` uses one font only.
- Web fonts as WOFF2 work when Skia is built with Brotli (`init_skia.mjs --source`
  on Linux; the prebuilt package for Linux has no WOFF2).
- A canvas sized from its box with a `ResizeObserver` should be
  `position: absolute` over a `position: relative` box. In a stretched flex item
  its percentage height is not definite yet, and it grows each time it is resized.
- Script errors and `console` go to `NSLog` on macOS, `OutputDebugString` on
  Windows and stderr on Linux, unless `glint_page::open` is given a log function.
  An empty window is almost always a script that stopped early: read that log.

## Windows

- The page draws at the display's scale, so the editor's window must be that much
  larger, in the app, VST3 and CLAP. iPlug2 does not do this by itself: patch it,
  as `IPlugAPP_dialog.cpp`, `IPlugVST3_View.h`, `IPlugCLAP.cpp` and the editor
  delegates need it.
- Call `OleInitialize(nullptr)` first in the app's `WinMain`, before audio starts
  COM: dropping files needs OLE in a single-threaded apartment on that thread.

## macOS

- An AU host does not tell the view its new size; see "Resizing a plugin's
  window" in the top `AGENTS.md`.

## CI

- Cancel older runs: `concurrency: { group: <workflow>-<ref>, cancel-in-progress:
  true }`. A release workflow that builds one of several plugins by input needs
  the input in the group too.
- Skia is most of a run on Linux. Cache it, keyed on `scripts/init_skia.mjs`,
  and cache `glint_render_backend.h` with it: `init_skia.mjs` writes that header
  into glint's folder, and without it Windows does not build (Linux quietly falls
  back to drawing on the CPU).
- Linux needs X11, GL, FreeType, Fontconfig and GTK 3 (file dialogs) headers,
  clang, and `xvfb-run` for anything that opens a window.
- `examples/iplug2-typescript` and `.github/workflows/example.yml` show a build of
  all three platforms with the tests.
- Ship `THIRD-PARTY` notices for glint and Skia (and FreeType, HarfBuzz and
  Brotli in the Linux build) with every package.

# An audio plugin with a TypeScript UI

A distortion with a filter, as VST3, CLAP, AU and app. [iPlug2](https://iplug2.github.io)
is the plugin; the window is a web page in TypeScript, HTML and CSS that glint draws, so
no browser engine runs in the host.

<img src="screenshot.png" width="640" alt="The plugin's window: a scope, three modes and five knobs">

| | Window drawn by | Formats |
|---|---|---|
| macOS | glint | VST3, CLAP, AU, app |
| Windows | glint | VST3, CLAP, app |
| Linux | glint (X11) | VST3, CLAP, app |

The page is the same everywhere. `-DEXAMPLE_UI=WEBVIEW` shows it in iPlug2's WebView
on macOS and Linux, to compare.

## Build

You need CMake 3.24, Node 20 or later and a C++20 compiler (on Linux clang, as Skia is). glint's folder must be called
`glint`.

1. Get Skia (once): `node scripts/init_skia.mjs --prebuilt` in glint's folder. It goes to
   `../../third_party/skia` from there.
2. Get iPlug2 (once): `./setup.sh` here (on Windows from Git Bash).
3. Build:

   ```
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DGLINT_DEPS_DIR=/path/to/third_party/skia
   cmake --build build
   ```

   On Windows leave out `-G Ninja -DCMAKE_BUILD_TYPE=Release` and build with
   `--config Release`.

The plugins are in `build/out`. Nothing is installed; `-DIPLUG_DEPLOY_PLUGINS=ON` does.
`ctest --test-dir build` drives the page in a hidden window with real mouse and key events
(on Linux it needs a display: `xvfb-run ctest --test-dir build`).

## Work on the page

```
cd ui
npm install
npm run dev
```

opens it in a browser with a mock of the plugin, and reloads when a script or the
stylesheet changes. `npm run build` checks the types and bundles the page into `ui/dist`.

## The files

- `GlintExample.cpp`: parameters and audio. It sends the scope's data to the page.
- `ui/src/host.ts`: the plugin as the page sees it, typed. Start here.
- `ui/src/index.ts`, `knob.ts`, `scope.ts`: the page.
- `ui/src/mock.ts`: the plugin's part in `npm run dev`; not in the plugin's build.
- `patches/`, applied by `setup.sh`: on Windows the editor's window at the display's scale
  in the app, VST3 and CLAP, and OLE started before audio (for dropped files); a fix for
  iPlug2's Linux WebView, which could crash the host when its window closes (only
  `EXAMPLE_UI=WEBVIEW` needs that one).
- `../../adapters/iplug2`: iPlug2's `IWebView` on glint, for any iPlug2 plugin with a web UI.
  Its `AGENTS.md` has the rules for such a plugin: CMake, the page, Windows, CI.

## For a plugin of your own

- Change the name and the IDs in `config.h`, `CMakeLists.txt` and `resources/`. Give
  `GLINT_OBJC_PREFIX` your plugin's name and version.
- Keep the enums in `GlintExample.h` and `host.ts` in the same order.
- `AGENTS.md` in glint's folder says what makes a page fast, and what glint can't do yet.

## Accessibility

Every control works with the keyboard and has a role, a name and a readable value, which
glint passes to VoiceOver on macOS and to Narrator, NVDA and JAWS on Windows (not on Linux yet). The window
test checks it with the system's own accessibility interface.

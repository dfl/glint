// Silent CLAP instruments that show the same page, with glint::js (Metal or CPU)
// and with WKWebView: compares what a plugin window costs inside a DAW.
#import <Cocoa/Cocoa.h>
#import <WebKit/WebKit.h>

#include "glint/glint_view.hpp"
#include "glint/glint_standalone.hpp"
#include "glint/glint_html_parser/glint_html.hpp"
#include "glint/glint_js/glint_js.hpp"

#include <clap/clap.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>

@interface GlintUITestAnchor : NSObject
@end
@implementation GlintUITestAnchor
@end

static constexpr int kWidth = 1100, kHeight = 720;

// Plays from the start and shows the frame rate, so both can be seen to draw.
static const char* kStart = R"(
  toggle();
  let shown = 0, since = performance.now();
  const count = (now) => {
    shown++;
    if (now - since >= 1000) {
      document.getElementById('status').textContent = 'playing, ' + Math.round(shown * 1000 / (now - since)) + ' frames/s';
      shown = 0; since = now;
    }
    requestAnimationFrame(count);
  };
  requestAnimationFrame(count);
)";

static NSString* pageDir()
{
  return [[[NSBundle bundleForClass:[GlintUITestAnchor class]] resourcePath] stringByAppendingPathComponent:@"page"];
}
// A whole app's page: index.html, with data.js and mock.js to stand in for its
// plugin, then index.js. $UITEST_PAGE, or page/app in the bundle.
static NSString* appDir()
{
  if (const char* dir = std::getenv("UITEST_PAGE")) return @(dir);
  return [pageDir() stringByAppendingPathComponent:@"app"];
}
static std::string readFile(NSString* name)
{
  std::ifstream f([pageDir() stringByAppendingPathComponent:name].fileSystemRepresentation, std::ios::binary);
  return { std::istreambuf_iterator<char>(f), {} };
}

static std::string appFile(NSString* name)
{
  std::ifstream f([appDir() stringByAppendingPathComponent:name].fileSystemRepresentation, std::ios::binary);
  return { std::istreambuf_iterator<char>(f), {} };
}

struct ui
{
  virtual ~ui() = default;
};

struct glint_ui final : ui
{
  std::unique_ptr<glint::glint_view> view;
  std::unique_ptr<glint_js_runtime> js;
  NSTimer* timer = nil;
  bool busy = false;

  glint_ui(NSView* parent, bool cpu, NSString* page)
  {
    glint::glint_view_options o;
    o.parent = (__bridge void*) parent;
    o.width = kWidth;
    o.height = kHeight;
    if (cpu) o.gpu = glint_backend::CPU;
    view = glint::createView(o);
    if (!view) return;
    glint_style::sCssFlexDefaults = true;
    const bool app = [page isEqual:@"app"];
    auto& doc = view->document();
    if (app)
    {
      glint_html_use_as_page(doc);
      glint_html_load_string(doc, appFile(@"index.html"), nullptr, [appDir() stringByAppendingPathComponent:@"index.html"].UTF8String);
    }
    else glint_html_load_string(doc, readFile([page stringByAppendingString:@".html"]));
    js = std::make_unique<glint_js_runtime>(view->document());
    js->onSchedule = [this] { arm(); };
    if (app)
    {
      for (NSString* name in @[ @"data.js", @"mock.js", @"index.js" ]) js->eval(appFile(name), name.UTF8String);
      return;
    }
    if (std::getenv("WAVE_EVERY")) js->eval("globalThis.WAVE_ONCE = false", "env");
    js->eval(readFile([page isEqual:@"index"] ? @"page.js" : [page stringByAppendingString:@".js"]), "page");
    js->eval(kStart, "start");
  }
  ~glint_ui() override
  {
    [timer invalidate];
    js.reset();   // before the document
    view.reset();
  }
  // One-shot wake-ups only: an idle page costs no timer.
  void arm()
  {
    if (timer || busy || !js) return;
    busy = true;
    const double ms = js->nextDelayMs();
    busy = false;
    if (ms < 0) return;
    timer = [NSTimer timerWithTimeInterval:std::max(ms, 1.0) / 1000.0 repeats:NO block:^(NSTimer*) {
      timer = nil;
      js->pump();
      arm();
    }];
    [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
  }
};

struct web_ui final : ui
{
  WKWebView* view;

  web_ui(NSView* parent, NSString* page)
  {
    WKWebViewConfiguration* cfg = [WKWebViewConfiguration new];
    const bool app = [page isEqual:@"app"];
    if (app)
    {
      [cfg.preferences setValue:@YES forKey:@"allowFileAccessFromFileURLs"];
      [cfg.userContentController addUserScript:[[WKUserScript alloc] initWithSource:@((appFile(@"data.js") + "\n" + appFile(@"mock.js")).c_str())
        injectionTime:WKUserScriptInjectionTimeAtDocumentStart forMainFrameOnly:YES]];
    }
    else [cfg.userContentController addUserScript:[[WKUserScript alloc] initWithSource:@(kStart)
      injectionTime:WKUserScriptInjectionTimeAtDocumentEnd forMainFrameOnly:YES]];
    if (std::getenv("WAVE_EVERY"))
      [cfg.userContentController addUserScript:[[WKUserScript alloc] initWithSource:@"globalThis.WAVE_ONCE = false"
        injectionTime:WKUserScriptInjectionTimeAtDocumentStart forMainFrameOnly:YES]];
    view = [[WKWebView alloc] initWithFrame:NSMakeRect(0, 0, kWidth, kHeight) configuration:cfg];
    NSURL* dir = [NSURL fileURLWithPath:app ? appDir() : pageDir() isDirectory:YES];
    if (app) page = @"index";
    [view loadFileURL:[dir URLByAppendingPathComponent:[page stringByAppendingString:@".html"]] allowingReadAccessToURL:dir];
    [parent addSubview:view];
  }
  ~web_ui() override { [view removeFromSuperview]; }
};

struct plugin
{
  clap_plugin_t clap{};
  int kind = 0;   // index in kDesc
  std::unique_ptr<ui> window;
};
static plugin* self(const clap_plugin_t* p) { return static_cast<plugin*>(p->plugin_data); }

static const char* kFeatures[] = { CLAP_PLUGIN_FEATURE_INSTRUMENT, nullptr };
static const clap_plugin_descriptor_t kDesc[7] = {
  { CLAP_VERSION, "org.glint.uitest.glint", "UI Test Glint", "glint", "", "", "", "0.1", "Silent; measures a glint window", kFeatures },
  { CLAP_VERSION, "org.glint.uitest.webview", "UI Test WebView", "glint", "", "", "", "0.1", "Silent; measures a WKWebView window", kFeatures },
  { CLAP_VERSION, "org.glint.uitest.glintcpu", "UI Test Glint CPU", "glint", "", "", "", "0.1", "Silent; measures a glint window drawn without Metal", kFeatures },
  { CLAP_VERSION, "org.glint.uitest.wavewebview", "UI Test Wave WebView", "glint", "", "", "", "0.1", "Silent; a waveform redrawn every frame, in a WKWebView", kFeatures },
  { CLAP_VERSION, "org.glint.uitest.waveglint", "UI Test Wave Glint CPU", "glint", "", "", "", "0.1", "Silent; a waveform redrawn every frame, in glint without Metal", kFeatures },
  { CLAP_VERSION, "org.glint.uitest.appwebview", "UI Test App WebView", "glint", "", "", "", "0.1", "Silent; an app's page in a WKWebView", kFeatures },
  { CLAP_VERSION, "org.glint.uitest.appglint", "UI Test App Glint CPU", "glint", "", "", "", "0.1", "Silent; an app's page in glint without Metal", kFeatures },
};

static const clap_plugin_gui_t kGui = {
  .is_api_supported = [](const clap_plugin_t*, const char* api, bool floating) { return !floating && !std::strcmp(api, CLAP_WINDOW_API_COCOA); },
  .get_preferred_api = [](const clap_plugin_t*, const char** api, bool* floating) { *api = CLAP_WINDOW_API_COCOA; *floating = false; return true; },
  .create = [](const clap_plugin_t*, const char* api, bool floating) { return !floating && !std::strcmp(api, CLAP_WINDOW_API_COCOA); },
  .destroy = [](const clap_plugin_t* p) { self(p)->window.reset(); },
  .set_scale = [](const clap_plugin_t*, double) { return false; },
  .get_size = [](const clap_plugin_t*, uint32_t* w, uint32_t* h) { *w = kWidth; *h = kHeight; return true; },
  .can_resize = [](const clap_plugin_t*) { return false; },
  .get_resize_hints = [](const clap_plugin_t*, clap_gui_resize_hints_t*) { return false; },
  .adjust_size = [](const clap_plugin_t*, uint32_t* w, uint32_t* h) { *w = kWidth; *h = kHeight; return true; },
  .set_size = [](const clap_plugin_t*, uint32_t w, uint32_t h) { return w == kWidth && h == kHeight; },
  .set_parent = [](const clap_plugin_t* p, const clap_window_t* w) {
    NSView* parent = (__bridge NSView*) w->cocoa;
    const int kind = self(p)->kind;
    NSString* page = kind > 4 ? @"app" : kind > 2 ? @"wave" : @"index";
    if (kind == 1 || kind == 3 || kind == 5) self(p)->window = std::make_unique<web_ui>(parent, page);
    else self(p)->window = std::make_unique<glint_ui>(parent, kind != 0, page);
    return true;
  },
  .set_transient = [](const clap_plugin_t*, const clap_window_t*) { return false; },
  .suggest_title = [](const clap_plugin_t*, const char*) {},
  .show = [](const clap_plugin_t*) { return true; },
  .hide = [](const clap_plugin_t*) { return true; },
};

static const clap_plugin_audio_ports_t kAudio = {
  .count = [](const clap_plugin_t*, bool input) -> uint32_t { return input ? 0 : 1; },
  .get = [](const clap_plugin_t*, uint32_t i, bool input, clap_audio_port_info_t* info) {
    if (input || i) return false;
    *info = {};
    std::snprintf(info->name, sizeof info->name, "Out");
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    info->channel_count = 2;
    info->port_type = CLAP_PORT_STEREO;
    info->in_place_pair = CLAP_INVALID_ID;
    return true;
  },
};
static const clap_plugin_note_ports_t kNotes = {
  .count = [](const clap_plugin_t*, bool input) -> uint32_t { return input ? 1 : 0; },
  .get = [](const clap_plugin_t*, uint32_t i, bool input, clap_note_port_info_t* info) {
    if (!input || i) return false;
    *info = {};
    info->supported_dialects = info->preferred_dialect = CLAP_NOTE_DIALECT_MIDI;
    std::snprintf(info->name, sizeof info->name, "In");
    return true;
  },
};

static const clap_plugin_t* createPlugin(const clap_plugin_factory_t*, const clap_host_t*, const char* id)
{
  for (const auto& d : kDesc)
  {
    if (std::strcmp(id, d.id)) continue;
    auto* p = new plugin;
    p->kind = static_cast<int>(&d - kDesc);
    p->clap = {
      .desc = &d,
      .plugin_data = p,
      .init = [](const clap_plugin_t*) { return true; },
      .destroy = [](const clap_plugin_t* c) { delete self(c); },
      .activate = [](const clap_plugin_t*, double, uint32_t, uint32_t) { return true; },
      .deactivate = [](const clap_plugin_t*) {},
      .start_processing = [](const clap_plugin_t*) { return true; },
      .stop_processing = [](const clap_plugin_t*) {},
      .reset = [](const clap_plugin_t*) {},
      .process = [](const clap_plugin_t*, const clap_process_t* pr) -> clap_process_status {
        for (uint32_t o = 0; o < pr->audio_outputs_count; ++o)
          for (uint32_t ch = 0; ch < pr->audio_outputs[o].channel_count; ++ch)
            if (pr->audio_outputs[o].data32) std::fill_n(pr->audio_outputs[o].data32[ch], pr->frames_count, 0.f);
        return CLAP_PROCESS_CONTINUE;
      },
      .get_extension = [](const clap_plugin_t*, const char* ext) -> const void* {
        if (!std::strcmp(ext, CLAP_EXT_GUI)) return &kGui;
        if (!std::strcmp(ext, CLAP_EXT_AUDIO_PORTS)) return &kAudio;
        if (!std::strcmp(ext, CLAP_EXT_NOTE_PORTS)) return &kNotes;
        return nullptr;
      },
      .on_main_thread = [](const clap_plugin_t*) {},
    };
    return &p->clap;
  }
  return nullptr;
}

static const clap_plugin_factory_t kFactory = {
  .get_plugin_count = [](const clap_plugin_factory_t*) -> uint32_t { return 7; },
  .get_plugin_descriptor = [](const clap_plugin_factory_t*, uint32_t i) { return i < 7 ? &kDesc[i] : nullptr; },
  .create_plugin = createPlugin,
};

extern "C" CLAP_EXPORT const clap_plugin_entry_t clap_entry = {
  .clap_version = CLAP_VERSION,
  .init = [](const char*) { return true; },
  .deinit = [] {},
  .get_factory = [](const char* id) -> const void* { return std::strcmp(id, CLAP_PLUGIN_FACTORY_ID) ? nullptr : &kFactory; },
};

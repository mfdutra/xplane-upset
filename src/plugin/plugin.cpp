// X-Plane entry points: menu, commands, window and the per-frame loop.
#include <XPLMDisplay.h>
#include <XPLMMenus.h>
#include <XPLMPlugin.h>
#include <XPLMProcessing.h>
#include <XPLMUtilities.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <memory>
#include <random>
#include <string>

#include "core/engine.h"
#include "core/web_server.h"
#include "plugin/g_meter.h"
#include "plugin/sim.h"

#if IBM
#include <windows.h>
BOOL APIENTRY DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
#endif

namespace {

using namespace upset;
namespace fs = std::filesystem;

constexpr int kLocalPort = 8686;
constexpr int kLanPort = 8687;
constexpr float kPublishSec = 0.1f;

void log(const std::string& s) { XPLMDebugString(("[Upset Trainer] " + s + "\n").c_str()); }

// X-Plane's paths are UTF-8, which fs::path does not assume on Windows.
fs::path fromUtf8(const char* s) {
  return fs::path(std::u8string(reinterpret_cast<const char8_t*>(s)));
}

std::string fontFile() {
  char root[512] = "";
  XPLMGetSystemPath(root);  // ends with a separator
  return std::string(root) + "Resources/fonts/Roboto-Bold.ttf";
}

struct Plugin {
  Sim sim;
  Engine engine{std::random_device{}()};
  WebServer server;
  GMeter gMeter{fontFile()};
  fs::path configFile;
  int localPort = 0;
  int configRevision = 0;
  std::string networkError;
  std::string address;
  float sincePublish = kPublishSec;
  XPLMWindowID window = nullptr;
  XPLMFlightLoopID loop = nullptr;

  Plugin(const fs::path& root, fs::path config) : server(root / "web"), configFile(std::move(config)) {
    engine.setConfig(loadConfig(configFile));
    localPort = server.startLocal(kLocalPort);
    log(localPort ? "Control page at http://127.0.0.1:" + std::to_string(localPort)
                  : "Could not start the control page");
    XPLMCreateFlightLoop_t p{sizeof(p), xplm_FlightLoop_Phase_BeforeFlightModel, onFrame, this};
    loop = XPLMCreateFlightLoop(&p);
    XPLMScheduleFlightLoop(loop, -1, 1);
  }

  ~Plugin() {
    sim.apply({});  // withdraw any moments
    XPLMDestroyFlightLoop(loop);
    if (window) XPLMDestroyWindow(window);
  }

  static float onFrame(float sinceLast, float, int, void* self) {
    try {
      static_cast<Plugin*>(self)->frame(sinceLast);
    } catch (const std::exception& e) {
      log(std::string("Error: ") + e.what());
    }
    return -1;
  }

  void frame(float dt) {
    const auto commands = server.takeCommands();
    std::for_each(commands.begin(), commands.end(), [this](const Command& c) {
      std::visit([this](const auto& v) { handle(v); }, c);
    });

    const AircraftState s = sim.read();
    // A long frame is a loading pause, not flight time.
    if (sim.flying() && dt > 0) sim.apply(engine.step(s, std::min(dt, 0.1f)));

    const Config& c = engine.config();
    gMeter.update(c.gMeter && engine.phase() == Phase::Recovering, s.g, {c.gMeterMin, c.gMeterMax}, dt);

    sincePublish += dt;
    if (sincePublish >= kPublishSec || !commands.empty()) {
      sincePublish = 0;
      publish(s);
    }
  }

  void handle(const Config& c) {
    engine.setConfig(c);
    ++configRevision;
    if (!saveConfig(configFile, engine.config())) log("Could not save the settings");
  }
  void handle(Action a) {
    switch (a) {
      case Action::Arm: return engine.arm(true);
      case Action::Disarm: return engine.arm(false);
      case Action::Trigger: return engine.triggerNow();
      case Action::Stop: return engine.stop("Stopped");
    }
  }
  void handle(SetNetwork n) {
    networkError.clear();
    if (!n.enabled) {
      server.stopLan();
    } else if (!server.startLan(kLanPort)) {
      networkError = "Port " + std::to_string(kLanPort) + " is in use by another program";
    }
    address = server.lanEnabled() ? lanAddress() : "";
    log(server.lanEnabled() ? "Network access on" : "Network access off");
  }

  void publish(const AircraftState& s) {
    const Euler e = toEuler(s.attitude);
    server.publish({
        {"config", engine.config()},
        {"configRevision", configRevision},
        {"armed", engine.armed()},
        {"phase", engine.phase()},
        {"message", engine.message()},
        {"history", engine.history()},
        {"flight",
         {{"altitudeFt", s.altitudeFt},
          {"aglFt", s.aglFt},
          {"iasKt", s.iasKt},
          {"pitchDeg", e.pitch / kDeg},
          {"bankDeg", e.bank / kDeg},
          {"g", s.g}}},
        {"network",
         {{"enabled", server.lanEnabled()},
          {"url", address.empty() ? "" : "http://" + address + ":" + std::to_string(kLanPort)},
          {"pin", server.lanEnabled() ? server.pin() : ""},
          {"error", networkError}}},
    });
  }

  void toggleWindow() {
    if (window) {
      XPLMSetWindowIsVisible(window, !XPLMGetWindowIsVisible(window));
      return;
    }
    if (!localPort) return;
    int left, top, right, bottom;
    XPLMGetScreenBoundsGlobal(&left, &top, &right, &bottom);
    XPLMCreateWindow_t p{};
    p.structSize = sizeof(p);
    p.left = left + 60;
    p.top = top - 80;
    p.right = p.left + 460;
    p.bottom = std::max(bottom + 60, p.top - 760);
    p.visible = 1;
    p.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
    p.layer = xplm_WindowLayerFloatingWindows;
    p.contentType = xplm_WindowContentTypeBrowser;
    p.browserLoadErrorFunc = [](XPLMWindowID, const char*, const char* error, void*) {
      log(std::string("The window could not load its page: ") + (error ? error : "unknown"));
    };
    window = XPLMCreateWindowEx(&p);
    if (!window) return log("Could not create the window");
    XPLMSetWindowTitle(window, "Upset Trainer");
    XPLMSetWindowResizingLimits(window, 340, 300, 1200, 2000);
    XPLMWindowSetURL(window, ("http://127.0.0.1:" + std::to_string(localPort) + "/").c_str());
  }
};

std::unique_ptr<Plugin> plugin;

// Commands, so that everything can be bound to a key or joystick button.
struct Bound {
  const char* name;
  const char* description;
  void (*run)();
  XPLMCommandRef ref = nullptr;
};
Bound commands[] = {
    {"xplane_upset/toggle_window", "Upset Trainer: show or hide the window",
     [] { plugin->toggleWindow(); }},
    {"xplane_upset/toggle_armed", "Upset Trainer: arm or disarm the triggers",
     [] { plugin->engine.arm(!plugin->engine.armed()); }},
    {"xplane_upset/trigger", "Upset Trainer: upset the aircraft now",
     [] { plugin->engine.triggerNow(); }},
    {"xplane_upset/stop", "Upset Trainer: stop and disarm",
     [] { plugin->engine.stop("Stopped"); }},
};

int onCommand(XPLMCommandRef, XPLMCommandPhase phase, void* bound) {
  if (phase == xplm_CommandBegin && plugin) static_cast<Bound*>(bound)->run();
  return 0;
}

}  // namespace

PLUGIN_API int XPluginStart(char* name, char* signature, char* description) {
  std::strcpy(name, "Upset Trainer");
  std::strcpy(signature, "xplane-upset.trainer");
  std::strcpy(description, "Upset recovery training aid, version " UPSET_VERSION);
  XPLMEnableFeature("XPLM_USE_NATIVE_PATHS", 1);

  std::for_each(std::begin(commands), std::end(commands), [](Bound& b) {
    b.ref = XPLMCreateCommand(b.name, b.description);
    XPLMRegisterCommandHandler(b.ref, onCommand, 1, &b);
  });
  const int item = XPLMAppendMenuItem(XPLMFindPluginsMenu(), "Upset Trainer", nullptr, 0);
  const XPLMMenuID menu =
      XPLMCreateMenu("Upset Trainer", XPLMFindPluginsMenu(), item, nullptr, nullptr);
  XPLMAppendMenuItemWithCommand(menu, "Show/Hide Window", commands[0].ref);
  XPLMAppendMenuItemWithCommand(menu, "Arm/Disarm", commands[1].ref);
  XPLMAppendMenuItemWithCommand(menu, "Upset Now", commands[2].ref);
  XPLMAppendMenuItemWithCommand(menu, "Stop", commands[3].ref);
  return 1;
}

PLUGIN_API void XPluginStop() {
  std::for_each(std::begin(commands), std::end(commands),
                [](Bound& b) { XPLMUnregisterCommandHandler(b.ref, onCommand, 1, &b); });
}

PLUGIN_API int XPluginEnable() try {
  char self[512] = "", prefs[512] = "";
  XPLMGetPluginInfo(XPLMGetMyID(), nullptr, self, nullptr, nullptr);
  XPLMGetPrefsPath(prefs);
  // self is <plugin>/<platform>/xplane-upset.xpl
  plugin = std::make_unique<Plugin>(fromUtf8(self).parent_path().parent_path(),
                                    fromUtf8(prefs).parent_path() / "xplane-upset.json");
  if (!plugin->sim.missing().empty()) {
    log("Not starting. Missing datarefs: " + plugin->sim.missing());
    plugin.reset();
    return 0;
  }
  return 1;
} catch (const std::exception& e) {
  log(std::string("Not starting: ") + e.what());
  return 0;
}

PLUGIN_API void XPluginDisable() { plugin.reset(); }

PLUGIN_API void XPluginReceiveMessage(XPLMPluginID, int message, void* param) {
  if (!plugin) return;
  const bool userPlane = param == nullptr;  // aircraft index 0
  if (message == XPLM_MSG_PLANE_CRASHED || message == XPLM_MSG_AIRPORT_LOADED ||
      (message == XPLM_MSG_PLANE_LOADED && userPlane))
    plugin->engine.reset();
}

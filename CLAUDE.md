# xplane-upset

X-Plane 12.4.4+ plugin (C++20, XPLM 4.4.0) for upset recovery training. See README.md for features and build commands.

## Layout

- `src/core/`: no X-Plane dependency, unit-tested.
  - `engine`: triggers, safety limits, the push controller, recovery tracking. Called once per frame with an `AircraftState`, returns an `Output`.
  - `config`: all instructor settings. A new setting goes in the struct, the JSON macro, `sanitized()` and `web/index.html`.
  - `g_gauge`: zones and scale of the recovery g meter.
  - `web_server`: the local (trusted) and LAN (PIN) listeners.
- `src/plugin/`: `sim` maps datarefs to and from the core types; `plugin` has the entry points, menu, commands and window; `g_meter` draws the recovery g meter with XPLMPanelGraphics.
- `web/index.html`: the only settings UI. The in-sim window is an X-Plane browser window showing the same page as the instructor's device.

## Rules

- XPLM calls only on the main thread. Web handlers run on server threads: they queue a `Command` and read the published state.
- Never block the frame loop, for example by joining a server thread.
- Core axes: NED world, forward-right-down body, radians. `sim.cpp` converts from X-Plane's axes.
- `*_plug_acf` moment datarefs are shared with other plugins: add to them, never overwrite.
- The controller works in angular acceleration, scaled by the aircraft's inertia, so do not tune it for one aircraft.
- Dependencies are pinned in `CMakeLists.txt`.
- The plugin must stay portable to macOS, Windows and Linux.
- A new dependency also needs its license in `THIRD_PARTY_NOTICES.md`.

## Releases

Set the version in `CMakeLists.txt` (`project(VERSION)` and `UPSET_VERSION_SUFFIX`), push, and wait for GitHub Actions. Publish the `xplane-upset` artifact of that exact commit as a zip, tagged `v<version>`.

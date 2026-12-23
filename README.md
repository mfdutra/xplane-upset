# Upset Trainer for X-Plane 12

An upset recovery training aid. It puts the aircraft into an unusual attitude, within limits the pilot or instructor sets, when a trigger fires. It then measures the recovery.

For simulator use only. It is not a qualified training device.

Requires X-Plane 12.4.4 or newer on macOS, Windows or Linux.

![Upset Trainer during a recovery: the control window on the left and the g meter in the center, at +1.6 g](snapshots/screenshot1.jpg)

## Use

Open **Plugins > Upset Trainer > Show/Hide Window**.

- **Push over time** adds roll, pitch and yaw moments until the target attitude is reached, then lets go.
- **Jump instantly** sets the target attitude in one frame. Airspeed and angle of attack stay the same.
- **Triggers** are a timer (random between two limits) and crossing an altitude. They work only while armed. *Upset now* works at any time.
- **Recovery g meter:** a large meter in the center of the screen while recovering. It turns red, with a warning, outside a set band (-0.5 to +2.5 g by default).
- **Safety:** nothing starts on the ground or below the minimum height, and a push is released if it goes past the g limits. *Stop* releases the aircraft and disarms.

Show/hide, arm, upset now and stop are also X-Plane commands (`xplane_upset/...`), so they can be bound to keys or joystick buttons.

### Recovery g meter

| Within the band | Pulling too much | Pushing too much |
|---|---|---|
| ![Meter at +2.2 g, needle in the green arc](snapshots/screenshot4.jpg) | ![Red meter at +3.4 g with the warning TOO MUCH PULL](snapshots/screenshot2.jpg) | ![Red meter at -1.0 g with the warning TOO MUCH PUSH](snapshots/screenshot3.jpg) |

### Instructor tablet

Turn on **Allow access from the network** in the window, then open the address shown and enter the PIN. The PIN changes every time access is turned on. The connection is plain HTTP, so use it on a network you trust.

## Build

Needs CMake 3.24+ and a C++20 compiler. CMake downloads the X-Plane SDK and libraries.

```bash
cmake -B build -DXPLANE_ROOT=/path/to/X-Plane12
```

```bash
cmake --build build --parallel
```

```bash
ctest --test-dir build --output-on-failure
```

```bash
cmake --build build --target install-plugin
```

Quit X-Plane before installing. GitHub Actions builds all three platforms and combines them in the `xplane-upset` artifact.

## License

Licensed under the GNU General Public License, version 3. See [LICENSE](LICENSE).

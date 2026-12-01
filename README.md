# JKPS
JKPS is a program that shows keystates, keys per second, total keys and current beats per minute. The program is intended to be used in rhythm games such as osu!, Etterna, Stepmania etc.

## Native OBS source: JKPS Overlay

A separate, optional libobs plugin inspired by the original JKPS, with no
SFML window, browser source, capture or chroma key. It supports transparent,
resizable layouts, per-key labels and counts, current/peak/average KPS, total
presses, configurable colors, roundness and keypress trails. The original
standalone program remains available and is built by default.

### Linux/X11 installation

The first native implementation requires **OBS Studio 32 / Linux X11**
and XInput 2.1 or newer. Native Wayland, Windows and macOS input backends
are not implemented. XWayland is not a substitute for capturing native
Wayland applications.

Build against the libobs SDK for the installed OBS version. On Debian/Ubuntu
based systems the other dependencies include CMake, a C++20 compiler,
pkg-config, libx11-dev, libxi-dev, libcairo2-dev and libpango1.0-dev.
For the isolated integration tests also install libxtst-dev, xvfb and xauth.

```sh
cmake -S . -B build/obs -DJKPS_BUILD_STANDALONE=OFF -DJKPS_BUILD_OBS=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build/obs
ctest --test-dir build/obs --output-on-failure
cmake --install build/obs --prefix "$HOME/.config/obs-studio/plugins"
```

Restart OBS and add **JKPS Overlay** from Sources → +. No dock or separate
application is required. A source-specific **Reset JKPS statistics** hotkey
and a reset button in Properties clear counts and history.

Use **Load key layout** to populate osu! standard, mania 4K/7K,
StepMania/DDR, or WASD+mouse presets. Edit the comma-separated list to
customize the keys, using an optional colon for a display label:

```
z:K1,x:K2,Mouse1:M1,Mouse2:M2
d:D,f:F,j:J,k:K
Left:←,Down:↓,Up:↑,Right:→
```

The source supports up to 32 configured inputs. Use X11 keysym names, or
common aliases such as Space, Enter, Esc, Ctrl, Shift and Alt (modifier
aliases resolve to the left key; use Shift_R etc. for the right key).
Mouse1/2/3 represent left/right/middle, Mouse4/5 represent back/forward,
WheelUp/Down/Left/Right represent scrolling, and XButtonN is an explicit
X11 button number. Invalid or duplicate physical bindings do not count.

Only configured keyboard and mouse buttons are retained as short-lived
input state, timestamps, and numeric statistics. No text is reconstructed,
saved, transmitted, or logged. XInput2 events are consumed while the source
is showing (including preview); it disconnects when not showing. Auto-repeat
is ignored. Keys already held on connection are seeded without a phantom
press. KPS counts rising edges in the preceding second; average is measured
from the first press after reset, including elapsed idle time. Trails are
bounded per input. Colors include alpha; use zero trail height for a compact
key display.

The native plugin uses Cairo/Pango for its overlay raster and uploads a
texture to OBS only when the overlay changes. This avoids desktop capture
and requires no changes to the game. Event capture and rendering are
validated on an isolated X11 server; actual gameplay latency and CPU/GPU
cost have not yet been benchmarked.

### Native tests

The model test checks repeat suppression, rolling KPS, sub-frame edges,
held durations, reset and parsing. When XTest/Xvfb are available the
integration tests exercise actual XInput2 keyboard/mouse events and load
the native module into an isolated libobs OpenGL runtime, checking alpha,
pressed/released colors and trail pixels. The tests do not modify your
live OBS configuration or inject keys into your real desktop.

# Preview
The program when active looks like that:

![](Wiki/Previews/white-orange-2-preview.gif)

# Usage
To add a keyboard key press **Ctrl** + **+**, to add mouse button press **Ctrl** + **>**, and to remove press **Ctrl** + **-**.

To rebind a key click with right mouse button on the button and then click the desired key on the keyboard. If you want to change key label, then write it in the second text box.

These actions look like:

![](Wiki/Previews/modifications-preview.gif)

To change how the program looks press **Ctrl** + **A** to open menu. If you want to change texture or font, then you have to provide it in the same directory where the program is located and then write the **whole asset name (extension included)** in corresponding text box and then press Enter or Refresh button.

# Hotkeys

Click with **right mouse button** on the button to edit it

**Ctrl** + **+/-** - Add/remove keyboard keys

**Ctrl** + **<** - Add mouse buttons

**Ctrl** + **W** - Close the program

**Ctrl** + **X** - Reset all the statistics

**Ctrl** + **A** - Open menu

**Ctrl** + **K** - Open an extra window with KPS

**Alt** (hold) - Show opposite button values

## Menu hotkeys

**Up arrow** (while a value is selected) - Increment a numeric value by 1

**Down arrow** (while a value is selected) - Decrement a numeric value by 1

**Tab** - Change cursor on next value (if there is any)

**Shift + Tab** - Change cursor on previous value (if there is any)

**Ctrl + Tab** - Forward tabulation

**Ctrl + Shift + Tab** - Backward tabulation

# Key press visualization

![](Wiki/Previews/key-press-visualization-preview.gif)

# Notes
- Capture the program as a game in OBS, not as a window.
- To make the program work with greenscreen write **"GreenscreenBG.png"** in **"Main window" -> "Background texture filepath"** and press Enter or Refresh button.
- If the program lags only in OBS then close its menu.
- For Linux users: [**SFML 2.5.1**](https://www.sfml-dev.org/) must be installed.

# [Themes](Wiki/Themes.md)

![](Wiki/Previews/7k-4k-mania-white-orange-2-preview.gif)

![](Wiki/Previews/adofai-white-orange-2-preview.gif)

![](Wiki/Previews/red-violet-preview.gif)

![](Wiki/Previews/dark-minimalistic-2-nano-preview.gif)

![](Wiki/Previews/dark-minimalistic-1-nano-preview.gif)

![](Wiki/Previews/modern-purple-preview.gif)

![](Wiki/Previews/dark-violet-preview.gif)

![](Wiki/Previews/dark-classic-preview.gif)

# Links

[Download](https://github.com/Tonetfal/JKPS/releases/)

[Themes](Wiki/Themes.md)

# License
Licensed under the [MIT License](LICENSE).

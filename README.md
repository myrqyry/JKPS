# JKPS
JKPS is a program that shows keystates, keys per second, total keys and current beats per minute. The program is intended to be used in rhythm games such as osu!, Etterna, Stepmania etc.

## Native OBS source: JKPS Overlay

A separate, optional libobs plugin inspired by the original JKPS, with no
SFML window, browser source, capture or chroma key. It supports transparent,
resizable layouts, per-key labels, colors and counts, current/peak/average KPS,
total presses, a live KPS graph, appearance presets, and animated keypress trails. The original
standalone program remains available and is built by default.

### Linux/X11 installation

The first native implementation requires **OBS Studio 32 / Linux X11**
and XInput 2.1 or newer. Native Wayland, Windows and macOS input backends
are not implemented. XWayland is not a substitute for capturing native
Wayland applications.

Build against the libobs and obs-frontend-api SDKs for the installed OBS version. On Debian/Ubuntu
based systems the other dependencies include CMake, a C++20 compiler,
pkg-config, libx11-dev, libxi-dev, libcairo2-dev, libpango1.0-dev, librsvg2-dev (2.46+), libcurl4-openssl-dev, libevdev-dev, libboost-dev (1.70+) and qt6-base-dev (matching OBS Qt major version).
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

Use **Load key layout** to populate osu! standard, mania 4K/6K/7K/9K,
StepMania/DDR, numpad, a spatial WASD+mouse preset, or controller presets. Edit the comma-separated list to
customize the keys, using an optional colon for a display label:

```
z:K1,x:K2,Mouse1:M1,Mouse2:M2
d:D,f:F,j:J,k:K
Left:←,Down:↓,Up:↑,Right:→
```

### Rhythm Scene Director

Open **Tools → Rhythm Scene Director** in OBS to configure optional
global scene automation, independent of whether any JKPS source exists
or is visible. It is disabled by default, with no preconfigured actions.
Choose tosu (localhost port 24050) or StreamCompanion (20727), set a
stable-state delay (0–5000 ms), and add rules using the scene picker.

| State | tosu | StreamCompanion |
| --- | --- | --- |
| Menu | Yes | Listening |
| Song selection | Yes | Combined with Listening |
| Gameplay | Yes | Yes |
| Results | Yes | Yes |
| Watching / spectating | Not separately exposed by the supported state enum | Watching |
| Editor | Yes | Editing |
| Multiplayer lobby | Yes | Not separately exposed |

The four rulesets (Standard, Taiko, Catch, Mania) may have individual
rules. An exact state/mode match takes priority over Any mode. Missing
mode information uses only Any mode. Unknown states, stopped games and
disconnections never trigger scene changes. The default manual override
protection respects manual scene changes until the next known state/mode.
Reconnecting to the same state does not reapply a consumed rule.

Each rule can switch the program scene, use the normal OBS transition
or choose an explicit transition and duration, and show/hide multiple
top-level scene items (including groups). Visibility-only rules act
only if their target is already on program. Scene UUIDs, scene-item
IDs and source UUIDs prevent accidental name-based retargeting. All
targets are checked before applying actions; missing targets skip the
rule. Transitions are identified by type and name because OBS recreates
built-in transition UUIDs at startup. Re-select a renamed transition.
A temporary scene transition override leaves the previous global and
scene-specific transition settings intact.

Rules persist with their OBS scene collection. Automation pauses in
Studio Mode and while editing rules, and stops on collection changes
or shutdown. No game modification, status text file, or Python runtime
is needed. The director uses a separate lightweight local telemetry
worker and does not retrieve artwork or map graphs.

To drive other plugins without scene switching, enable **Monitor
game-state events for other plugins (without scene switching)**.
Monitoring and scene automation are independently opt-in. The same
stable-state delay debounces the observation stream; lost telemetry
publishes an unavailable event immediately.

For other native plugins, the global libobs signal
`jkps_game_state_changed(int state, int mode, bool connected)` reports
observed state/mode changes and disconnections while automation or monitoring is
active. State values are 0 unknown, 1 menu, 2 selection, 3 gameplay,
4 results, 5 watching, 6 editor, 7 multiplayer. Modes are -1 unknown,
0 Standard, 1 Taiko, 2 Catch, 3 Mania. This is an observation signal,
not a notification that a scene action succeeded. The optional consumers are available in
[Aftermarket](https://github.com/myrqyry/aftermarket) (Tools → Aftermarket
Rhythm Cue Triggers, run saved Cue Deck sequences) and
[Timeline](https://github.com/myrqyry/timeline) (Tools → Timeline Rhythm
Triggers, start/stop playback). Both are independently disabled by
default, use state/mode matching, and do not retrigger on repeated
states or reconnects to the same state. The event is emitted on OBS's
GUI thread; consumers queue their actions to avoid reentrancy.

The opt-in frontend test uses a temporary OBS configuration, synthetic
localhost tosu data and the OBS WebSocket API to exercise actual scene
switching, mode precedence, item visibility, saved rules across restart,
transition isolation, manual override, disconnect and Studio Mode:

```sh
cmake --install build/obs --prefix "$PWD/build/obs/stage"
python3 obs/tests/director_frontend.py \
  "$PWD/build/obs/stage/jkps-overlay/bin/64bit/jkps-overlay.so" \
  "$PWD/build/obs/stage/jkps-overlay/data"
```

To additionally verify the real Aftermarket and Timeline consumers,
append the paths to their built .so files and Timeline's data directory,
in that order, to the same command. The fixture creates temporary rules,
a saved cue, and a scheduled Timeline scene action.

Requires OBS 32, xvfb-run and Python websocket-client for this optional
test only. The standard CTest suite also verifies the policy, provider
parsers and actual libobs scene-item actions.

### JKPS Companion

Add **JKPS Companion** as another native OBS source. It is a transparent
procedurally drawn mascot, with animated paws, input-directed gaze, a
moving tail, blinking, chord feedback and optional sleep after twelve
seconds of inactivity. The miniature controller follows the configured
grid and spans, with all key states and accents visible even during
larger chords. Paws follow the most recent active input on each side.
It does not claim to reproduce actual fingering or in-game judgments.

Choose **Follow JKPS Overlay** to reuse a visible regular JKPS source's
input timestamps, layout, per-key colors and resolved artwork accent.
Links use OBS source UUIDs, so renaming the source is safe. A hidden or
deleted linked source leaves an unavailable indicator and clears its
controller; it never silently falls back to independent input capture.
The link shares a bounded state snapshot and does not open a second
keyboard/controller connection or telemetry poller.

Alternatively choose **Independent inputs** and configure its own
bindings, game preset, device index, layout and optional local artwork
accent provider. The keyboard, drum-pad, arcade and guitar-deck styles
use the same logical layout. Taiko and guitar/arcade presets select
matching deck treatments automatically. Existing regular overlays can
reload a preset or preserve their current layout. Coat and eye colors,
label visibility, idle sleep and render size (50–200%) are editable
on the companion.

#### Characters and seeded creator

The **Character** menu includes Classic cat, Marshmallow rabbit, Ember
fox, Honey bear, Moss frog, Bubble axolotl and Pixel robot. These
are distinct procedural silhouettes (ears, gills, tails, face shapes
and robot visor), not recolored copies. Each uses the same input
controller and paw animation. Select **Seeded character creator**
and enter a name or number to reproducibly generate a species,
coat and eye palette, markings, accessory and proportions.
The v1 generator uses a fixed FNV-1a hash of the first 128 UTF-8 bytes
of the seed and stable integer mixing, without network access or a
random-number dependency. The same seed reproduces the same recipe;
animation still depends on live inputs and elapsed time.

Use **Markings** to select none, blaze, spots or stripes, and
**Accessory** to select none, bow, headphones or antenna.
Automatic selections use the preset or seed's own values.
Enable **Override preset coat and eye colors** to use custom colors;
Classic cat always retains its original user-configured colors.
Settings are saved with the OBS source; this is a parameterized creator,
not a general-purpose mesh editor or KuroCat skin importer.

The companion redraws at roughly 30 fps during activity and
10 fps while idle, only while visible; actual gameplay cost is not
benchmarked.

Inspired by the native procedural mascot approach of
[KuroCat](https://github.com/chanke17/KuroCat). JKPS Companion uses
original Cairo geometry and its existing configured-input model,
not KuroCat code, bundled assets, desktop capture or a browser.
Full KuroCat skin compatibility, pointer tracking, analog controller
poses, rigged character assets and optional audio are not implemented.
The companion controller is a miniature input deck, not a full
game-specific character rig. All characters use bounded procedural
Cairo geometry without loading image assets.

### osu!taiko and osu!catch presets

Select one of these from **Load key layout**. These presets fill editable
input and presentation settings, not the game's own bindings.

| Preset | Inputs, in binding order |
| --- | --- |
| osu!taiko · Z X C V | Z (left kat), X (left don), C (right don), V (right kat) |
| osu!taiko · D F J K | D (left kat), F (left don), J (right don), K (right kat) |
| osu!catch · arrows + Shift | Left, Right, left Shift (dash) |
| osu!catch · Z X + Shift | Z (left), X (right), left Shift (dash) |

Taiko uses circular blue rim/red center pads, punch animations and sparks,
individual press counts, a KPS graph and a color-matched
tap timeline. Catch uses a compact left / wide dash / right layout,
bounce animations, ribbon trails, distinct movement/dash colors and a
six-second hold-duration timeline.
Its tap-rate graph and individual counters start disabled because
movement is sustained rather than a series of discrete note hits.
The **Timeline shows held durations instead of tap marks** setting
is also available independently for other layouts. Completed and
ongoing holds are shown as duration bars, even when decorative key
trails are disabled. Hold history is limited to 12 seconds and 256
intervals per key; seeding an already-held key begins its displayed
interval at observation time without adding a press to the statistics.
The hold setting is preserved in portable skins. Other layout presets
switch back to tap markers. All layout and appearance settings remain
editable after loading; telemetry and artwork settings are not changed.

These presets visualize physical inputs, not in-game drum judgments,
fruit catches, hyperdash state or catcher position. Default bindings
follow the official [Taiko controls](https://osu.ppy.sh/wiki/en/Game_mode/osu%21taiko)
and [Catch controls](https://osu.ppy.sh/wiki/en/Game_mode/osu%21catch).
For alternative controls (including mouse dash), edit Inputs to match
your own game settings.

### Additional rhythm game presets

The key-layout picker also includes the following editable starting
configurations. The preset catalogue lives in `obs/game_presets.hpp`
and is checked for unique input bindings, valid geometry and colors.
Presets marked **map keys** are suggested keyboard arrangements:
configure the game to match, or edit JKPS's Inputs field to match your
existing settings.

| Game / family | Keyboard arrangement | Overlay treatment |
| --- | --- | --- |
| [Unnamed SDVX Clone / Sound Voltex](https://github.com/Drewol/unnamed-sdvx-clone#controls) | W/E and O/P lasers, D/F/J/K BT, C/M FX (USC defaults) | Three rows of cyan/magenta directional controls, BT buttons and wide FX buttons; hold timeline |
| [Clone Hero](https://wiki.clonehero.net/books/clone-hero-manual/page/controls) | A/S/J/K/L frets, Up/Down strum, H star power, semicolon whammy (keyboard defaults) | Colored frets, separate strum and utility row, hold timeline |
| [Muse Dash](https://musedash.fandom.com/wiki/How_to_play_guide_for_Muse_Dash) | D/F air, J/K ground | Two colored attack rows, pulse and hold timeline |
| Pump / OutFox single | Numpad 7/9/5/1/3 | Spatial five-panel pad |
| Pump / OutFox double | Q/E/S/Z/C and U/O/K/M/period | Two spatial five-panel pads |
| DDR / ITG single | Arrow keys | Spatial four-panel pad |
| DDR / ITG double | A/S/W/D and J/K/I/L | Two spatial four-panel pads |
| Quaver / Etterna 4K | D/F/J/K | Four hold-aware lanes with trails |
| [Quaver 7K](https://quavergame.com/docs/gameplay) | S/D/F/Space/J/K/L | Seven hold-aware lanes with trails |
| [Friday Night Funkin'](https://fridaynightfunkin.wiki.gg/wiki/Options) | A/S/W/D | Colored directional lanes, bounce animations and ghost trails |
| [Rhythm Doctor](https://fizzd.itch.io/rhythm-doctor) | Space | Wide single pulse key and tap timeline |
| [A Dance of Fire and Ice](https://store.steampowered.com/app/977950/A_Dance_of_Fire_and_Ice) | F/J | Two alternating tap pads with fire/ice colors; both keys represent the same game action |
| DJMAX 6B-style | S/D/F/J/K/L, both Shift keys for side tracks | Six main lanes and separate side-track keys |
| beatmania IIDX-style | Q/A scratch directions, S/D/F/Space/J/K/L | Scratch controls and staggered seven-key deck |
| pop'n music-style | Z/S/X/D/C/F/V/G/B | Staggered nine-button deck |

These are physical keyboard-input overlays, not game-state or song
integrations. For controller-based play, change Inputs to the appropriate
`PadN` or `PadAxisN+/-` bindings; actual button numbering varies.
USC laser directions, IIDX scratch directions and Clone Hero whammy
are digital keyboard states, not analog knob or axis positions.
KPS/counts measure physical presses, not scored notes. Sustained
inputs use hold-duration lanes, while one-button games use tap markers.
No game installation or network access is required to use these
presets, and existing source configurations are unchanged until you
choose one.

### Layout and appearance

Click **Edit visual layout…** in source Properties to open the native Qt editor.
Drag any configured input to an empty grid cell; select a key to adjust its
width, display label or accent (including alpha). Arrow keys nudge a selected
key while the grid has focus. Invalid overlaps and out-of-bounds drops are
rejected. **Automatic layout** restores the generated grid. OK saves changes
to this source; Cancel discards them. Use the Inputs field or a preset to
choose the actual keyboard, mouse or controller bindings first. The text
position and color fields remain available for importing precise layouts.


Leave **Custom positions** blank for an automatic grid. For a physical layout,
enter one zero-based `x:y[:width]` entry per key, in the same order as Keys.
For example, `w:W,a:A,s:S,d:D,space:SPACE` with positions
`1:0,0:1,1:1,2:1,0:2:3` makes a WASD cluster with a three-cell spacebar.
The grid supports 16 columns and eight rows. Invalid, overlapping or incomplete
positions fall back to the automatic grid, without dropping bindings.

**Load appearance** fills editable colors and animation settings (Classic,
Rose Quartz, Arcade, Monochrome, Mint Capsule). Choose Solid, Outline, Soft
gradient or Capsule independently. Set a font family, optional label size,
and optional per-key accent colors, such as `#ff6688,#66aaff,,#80e0b0`.
Blank or invalid entries inherit the main pressed color; `#RRGGBBAA` adds alpha.
The accents affect both pressed keys and trails. Trails can travel upward
or downward and fade with age. Release fade blends the key color back to idle
over 0–500 ms. Existing sources retain the original appearance by default.

**Show live KPS graph** draws a rolling 2–30 second activity history with
an adaptive vertical scale and a separate accent color. History uses 100 ms
bins for earlier samples and the exact current one-second count at the right
edge. It is bounded in memory and cleared by Reset. Turn off **Show keys
and trails** for a graph/statistics-only source. Styling, graph settings and
position edits do not reset input statistics; changing the key bindings does.

The source supports up to 32 configured inputs. Use X11 keysym names, or
common aliases such as Space, Enter, Esc, Ctrl, Shift and Alt (modifier
aliases resolve to the left key; use Shift_R etc. for the right key).
Mouse1/2/3 represent left/right/middle, Mouse4/5 represent back/forward,
WheelUp/Down/Left/Right represent scrolling, and XButtonN is an explicit
X11 button number. Invalid or duplicate physical bindings do not count.

### SVG key artwork

Select an input in **Edit visual layout…** and click **SVG artwork…**.
Choose a local idle SVG, an optional separate pressed SVG, and the artwork
mode: Icon inside keycap retains the normal background and Replace entire
keycap uses the vector silhouette with transparent surroundings. The
optional tint setting uses the configured text color when idle and the
pressed accent while held; icon tint automatically adjusts contrast
against the keycap fill. Disable tint to preserve original artwork colors.
The text label is optional; individual counters and press animations remain
independently configurable. The dialog previews both states.

If pressed artwork is empty or cannot be loaded, the idle artwork is reused;
missing idle artwork falls back to the standard keycap. Select **Reload SVG
artwork** in Properties after modifying an artwork file externally.
SVG assignments are stored by input name rather than grid position.
Files are referenced by path, not embedded in scene collections; keep the
files available when migrating settings. Only local regular SVG files up
to 512 KiB are read; no external file base URI is provided to librsvg.
Raster caches are bounded and rebuilt on artwork or geometry changes, not
during each animation frame. Arbitrary animated SVG playback is not supported.

### Portable JKPS skin packs

Inspired by the customization and preset workflow of
[Input Overlay](https://github.com/univrsal/input-overlay), JKPS supports
its own portable, versioned `.jkps-skin` files. In source Properties,
select **Skin export destination**, then **Export skin to selected file**.
To apply a pack, choose **Skin to import** and click **Import selected
skin**. Export includes key bindings, grid geometry, colors, typography,
animation, trail, graph and rhythm appearance, plus embedded idle and
pressed SVG artwork. Duplicate SVG bytes are stored only once. Import
validates the schema, setting types, layout and asset hashes before
changing source settings. Artwork is extracted into the module's
content-addressed `skin-assets` configuration directory, so moving or
deleting the original SVGs does not break a transferred skin.

Device paths, telemetry provider/connection settings and local skin file destinations
are not included. Import replaces the selected source's presentation and
bindings; it does not change your drivers or other sources. Each embedded
SVG is limited to 512 KiB, with a 16 MiB aggregate raw-artwork limit and a
24 MiB maximum pack size. Missing or invalid artwork is reported when
exporting. The native pack format is not a direct importer for Input
Overlay's JSON/texture atlas presets.

### Optional osu! telemetry and tablet visualization

Enable **Show osu! telemetry** and choose **Telemetry provider**:

- **tosu (HTTP v2)**: uses the documented
  [tosu v2 API](https://github.com/tosuapp/tosu/wiki/v2-websocket-api-response)
  at `http://127.0.0.1:24050/json/v2` by default. Polling uses bounded
  HTTP requests with short timeouts, no proxies or redirects.
- **StreamCompanion (WebSocket tokens)**: uses the documented
  [token subscription API](https://github.com/Piotrekol/StreamCompanion/blob/master/docs/docs/development/SC/api.md)
  at `ws://127.0.0.1:20727/tokens` by default, subscribing only to the
  needed tokens with bulk updates and a requested rate of 15 updates/sec.
  Partial messages are merged, play data is cleared on state changes,
  backward seeks/retries and map ID changes, and unchanged metadata
  is retained. Mods and current BPM are displayed when provided.

Run the selected telemetry service separately. Each provider has its own
configurable localhost port. Existing tosu settings remain compatible.
JKPS never reads game memory, modifies the game, installs hooks or sends
game inputs. Both providers feed the same native panel for map title,
artist, combo, accuracy, pp, unstable rate, recent signed hit errors
(up to 64), and approximate map progress. Missing fields display as
unavailable. Network I/O is performed on a worker thread, not the video
or graphics thread. Disconnecting, changing providers or hiding the source
clears published telemetry; a request already underway may finish.
StreamCompanion's Linux availability depends on its own platform support.
The manual rhythm reference grid remains separate; hit errors and
reported BPM are not an audio synchronization mechanism.

**Show beatmap difficulty and timing** adds an independent native panel
with the provider's relative difficulty/strain curve and a playback cursor.
StreamCompanion subscribes to `mapStrains` and `mapTimingPoints` only
when this panel is enabled. Its timing strip displays the last four
seconds of map time, with beat/subdivision marks restarting at actual
tempo changes. It uses the existing grid subdivision setting.
tosu v2 supplies the difficulty graph; the panel combines the maximum
available nonnegative skill strain per time sample, ignoring negative
padding. The v2 API does not expose explicit beat timing points here,
so its timing strip reports unavailable instead of guessing a phase
from common BPM. Both curves use a relative scale, not star rating or
a cross-provider absolute difficulty measure. Long curves are reduced
to at most 1024 samples while retaining peaks and endpoints. Beat
positions follow reported chart time, without extrapolation between
samples; they are not synchronized to the audio or physical input edges.
The map panel can be used without showing the keycaps or telemetry
metrics. Chart data clears on disconnect and provider changes.

### Beatmap artwork and adaptive colors

Choose **Beatmap artwork panel** in JKPS Properties:

- **Off** (default): no image panel.
- **Now playing card**: current background thumbnail, soft backdrop,
  song title, artist, difficulty, reported BPM and playback progress.
- **Artwork only**: a cropped, full-width image. Turn off keys,
  statistics, and the other panels to use JKPS as an artwork-only source.

Adjust the artwork height from 80 to 360 pixels. Enable **Use artwork
accent colors** independently to derive a representative accent from
the image and blend it with configured pressed-key, trail and graph
colors. Explicit per-key colors take precedence. Accent strength
controls the blend without rewriting any saved color settings. Enable
**Blurred artwork behind statistics and map panels** for an optional
low-resolution backdrop. All artwork features are opt-in.

Artwork is retrieved exclusively from the selected localhost provider:
tosu's `/files/beatmap/background` or StreamCompanion's
`/backgroundImage`. No local osu! paths are opened by JKPS. Artwork
identity is derived from reported map metadata. The image worker
debounces rapid song selection, fetches on identity changes, limits
responses to 8 MiB, accepts PNG/JPEG/WebP supported by Qt, checks
dimensions before decoding, and scales images to at most 640 pixels
on the longest side. The backdrop and palette are derived from a tiny
downsampled image. Fetching and decoding run separately from input,
telemetry, and graphics processing. The current image is cached in
memory per source and reused across presentation changes; no image is
written to disk. Missing artwork is retried at most twice after the
first attempt. Hiding the source, changing providers or disconnecting
invalidates the cached image. An already-started request may finish,
but a superseded result is discarded.

**Adaptive artwork theme** is a separate opt-in mode. It uses a
weighted hue histogram of the same tiny artwork sample to select a
primary hue and a materially distinct secondary hue when one exists.
Five coordinated roles (surface, secondary, accent, highlight, text)
are derived in OKLab with chroma reduction at fixed lightness and hue
for out-of-gamut colors. The theme colors key surfaces, inherited
accents, graph traces, panel backgrounds, text, and the now-playing
card. It takes precedence over accent-only mode, while explicit
per-key colors and untinted custom SVG artwork remain intact.
The existing strength slider blends runtime colors without changing
saved settings; zero strength restores the original styling. Key
labels use the preferred text color if it meets 4.5:1 contrast on
an opaque solid fill, otherwise the better of black and white.
For translucent, gradient, outlined, or custom replacement keycaps,
small opaque label backings protect readability over unknown scene
content. The black/white contrast bound applies to the opaque label
reference surface, not every antialiased pixel or arbitrary scene
background. Palette calculations happen once per artwork decode;
effective theme colors are resolved once per painted frame.

New artwork and inferred colors ease in over 400 ms using smoothstep
and perceptual OKLab color interpolation. Previous map
artwork is cleared immediately to avoid labeling a stale image as the
new map. This is a fade-in, not an old-to-new image crossfade. Current-
image routes are not content-addressed, so rapid provider-side map
changes can briefly race with metadata updates. Live-game verification
with either external provider remains necessary.

Enable **Show tablet position and pressure**, then select a readable
pen event device under `/dev/input`. The panel displays normalized
absolute pen position, tip contact, proximity and pressure. It opens
the Linux evdev device read-only, never grabs it, and does not install or
configure drivers. OpenTabletDriver must expose a compatible pressure-
capable pen event device, e.g. via Linux Artist Mode; its usual mouse-only
output cannot supply pressure. Device capabilities are checked, updates
are consumed in bounded batches, and disconnects clear the panel.
No permissions or driver settings are changed automatically.

The additional panels are opt-in and can be combined with existing keys or used
alone. They are inspired by [tosu](https://github.com/tosuapp/tosu) and
[OpenTabletDriver](https://github.com/OpenTabletDriver/OpenTabletDriver),
using their public interfaces rather than copying their implementations.
The tests cover documented API fixtures over real loopback HTTP and
WebSockets, incremental token updates, disconnect handling and native
hit-error rendering, local artwork fetch/decode, native now-playing and
artwork-only rendering, dynamic accent precedence, backdrop rendering,
cache invalidation, dual-hue palettes, OKLab round trips and gamut
mapping, contrast checks, native adaptive-theme color precedence,
and synthetic pen reports. The WebSocket integration
fixtures use Python 3 standard-library networking when Python is available.
Physical tablet behavior and live game compatibility with either provider
still need verification with those services available.

### Press animations

The **Press animation** control offers None (classic), Compression,
Spring, Ripple and Inner glow, plus the following press-triggered motions:

| Motion | Effect |
| --- | --- |
| Pop | Brief scale overshoot |
| Punch | Horizontal stretch and vertical squash |
| Bounce | Vertical rebound |
| Wobble | Damped rotation |
| Flash fill | Soft accent fill pulse |
| Edge pulse | Expanding inner-edge highlight |
| Lane pulse | Accent pulse extending into the trail area |

Compression and Spring respond to release as before; the new effects
use the press timestamp and work for subframe taps. Set the duration
from 80 to 650 ms and motion intensity from 0 to 100%. Effects are
clipped to their key cells to avoid overlapping neighbors.

### Trail effects

Choose a **Trail effect** independently of the press animation. Set
trail height, duration, upward/downward direction, opacity and detail
to suit your layout. Zero height removes the trail area; Off preserves
its geometry without painting a trail.

| Trail | Effect |
| --- | --- |
| Solid | Original duration bar |
| Ghost echoes | Separate fading silhouettes |
| Smear | Tapered streak |
| Ribbon | Layered sustained strip |
| Segmented sustain | Separated duration blocks |
| Sparks | Thin streak particles on each press |
| Particle burst | Deterministic radial spread |
| Wave | Undulating tapered strip |
| Glow wake | Layered translucent bands |
| Inertia / reverb | Fast launch with a decelerating, fading wake |
| Timed echoes | Delayed, progressively quieter press pulses |
| Fuzz / glitch | Continuous deterministic noisy trail shape |
| Tremolo bands | Periodic brightness bands along held or released trails |

Ghost/echo count, segmented detail, wave resolution, fuzz frequency, tremolo cycles and particles per press
use the **Trail detail / particle count** setting (1–8). All effects
use the existing input timestamps and configured accents. Expensive
trails are limited to the newest 32 visible intervals per lane, or
16 for particle effects. Particle, inertia and timed-echo lifetimes begin on press rather
than release. Inertia and echoes depend only on elapsed time and never modify input events, key counts, rhythm history or gameplay. Fuzz and tremolo are bounded spatial transforms of the existing hold trail. All four effects are inspired by the [Hidden Agenda HID effects pedal](https://github.com/dupontgu/hidden_agenda_pedal); the visual algorithms are independently implemented for the existing JKPS renderer. Saturated held trails and expired particles cease
requesting redraws; final expiry clears the previous frame. No extra
simulation threads, external assets or blur buffers are needed.
Actual gameplay rendering cost has not been benchmarked.

The specialized game presets now choose curated combinations: Taiko
punch/sparks, Catch bounce/ribbon, USC lane pulse/ribbon, Clone Hero
pop/ribbon, Muse Dash bounce/particles, Quaver punch/segmented,
FNF bounce/ghost, Rhythm Doctor edge pulse/wave, DJMAX lane
pulse/segmented, IIDX punch/smear and pop'n wobble. Spatial dance-pad
layouts retain zero trail height and use in-key pulses. Existing
sources default to classic solid trails and their existing animation.
The new effect settings round-trip through portable skins.

### Rhythm and timing visualization

Enable **Show rhythm timeline** for a scrolling, color-coded lane per
configured input. Set a 2–12 second window and lane height. The timeline
keeps individual press timestamps even when several keys are pressed
together. It can run on its own with keys, KPS graph and stats disabled.

The header shows the median of the last 16 inter-tap intervals and median
absolute deviation (MAD), in milliseconds. Presses within 20 ms of the
start of a tap group are treated as a chord for interval analysis, but all
presses remain visible on their individual lanes. A gap of more than two
seconds starts a new interval run; idle metrics expire. MAD is a measure of
interval variability, not a game accuracy score.

An optional **Reference BPM** and subdivisions setting draws a beat grid
anchored to the first recorded press after reset. The signed offset is
relative to the nearest grid subdivision, not the game's actual timing
judgment, song tempo or audio phase. Reset clears the phase and history.
Reference BPM 0 disables the beat grid and shows second markers instead.
The history is limited to 12 seconds or 2048 events, whichever is reached
first. Timeline animation is refreshed up to approximately 30 FPS while
history is visible or the reference grid is enabled.

### Gamepad and joystick inputs

Choose **Controller buttons 0–7** or **Controller axes + buttons**, or
combine keyboard, mouse and gamepad bindings in one source:

```
z:Z,x:X,Pad0:A,Pad1:B,PadAxis0-:←,PadAxis0+:→
```

`PadN` selects a zero-based button; `PadAxisN+` and `PadAxisN-` select
positive/negative directions of an axis. Axis directions count once when
crossing the press threshold (20–95%), with a 15 percentage-point hysteresis
band to avoid flickering and inflated counts near the threshold. Button and
axis numbers are device-specific, so use the labels and positions to match
your controller. Analog positions are represented as digital indicators,
not a continuous stick visualization.

The Linux joydev backend opens only the selected `/dev/input/jsN` device
(0–15), read-only and nonblocking, and only when controller bindings exist.
It requires normal user read permissions; it does not change permissions,
grab the controller, or inject inputs. Initial state is seeded without
counting presses. Disconnects release held controller indicators and retry
while visible; keyboard/mouse capture continues independently. One joystick
device is supported per source, and multiple sources can use different
devices. Native Wayland keyboard capture remains unsupported.

Only configured keyboard, mouse and controller inputs are retained as short-lived
input state, timestamps, and numeric statistics. No text is reconstructed,
saved, transmitted, or logged. XInput2 and configured controller events are consumed while the source
is showing (including preview); input devices close when not showing. Auto-repeat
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

The character test checks stable seeds, palette overrides, species variety
and bounded proportions. Native rendering tests exercise every built-in
character and seeded variants, including input feedback and transparency.
The model test checks repeat suppression, rolling KPS, sub-frame edges,
held durations, rolling rate history, reset and parsing. Rhythm tests cover chord grouping,
median/MAD, reference grid offsets, gap handling, bounded storage and
reset. Native rendering tests verify the lane colors, order, spacing
and reset of actual XInput2 taps. Layout tests check
wide keys, collision rejection, coordinate limits and RGBA parsing.
The joystick test uses real binary Linux joystick event records through
a nonblocking pipe to verify initial state, axis hysteresis, duplicates,
disconnects and resynchronization. An optional local device connection
probe is `build/obs/obs/jkps-gamepad-test --probe-device` (requires js0).
When XTest/Xvfb are available the
integration tests exercise actual XInput2 keyboard/mouse events and load
the native module into an isolated libobs OpenGL runtime, checking alpha,
pressed/released colors, every new press and trail effect, expiry and zero
intensity, both trail directions, preset callbacks, custom geometry,
per-key colors, release fades, graph rendering, retained history, reset
and continued keyboard operation with an unavailable controller.
SVG tests verify aspect ratio, alpha, tint, invalid/missing file handling,
and contrast. Native OBS rendering tests verify idle/pressed state changes,
transparent replacement, icon mode, tint and fallback. The Qt/Xvfb editor
test saves artwork through the actual nested dialog. The editor test exercises
the actual source Properties button,
drag/drop, width changes, label editing, collision rejection, source
geometry updates, cancel and no-op acceptance. The tests do not modify your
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

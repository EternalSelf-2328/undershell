# Local Themes (`themes/`)

`undershell` supports user-installed local theme/skin packs under:

```text
$XDG_CONFIG_HOME/undershell/themes/<id>/
```

(typically `~/.config/undershell/themes/<id>/`). No third-party assets are bundled in the repository; when no theme is installed or selected, widgets render identically to their native defaults.

## Folder layout

```text
~/.config/undershell/themes/my-theme/
├── theme.toml        # required manifest
├── fonts/            # optional .ttf / .otf fonts (registered via Fontconfig)
├── sprites/          # optional PNG sprites or a single shared sprite atlas
└── shaders/          # optional single-pass GLSL ES 3.00 fragment shaders
```

All asset paths in `theme.toml` must be relative paths inside the theme folder; absolute paths, `..` traversal and symlinks pointing outside the theme folder are rejected.

## Activating a theme

- **Directly from the editor's Gallery (1 click):** every valid theme in `themes/` automatically adds a card for each widget section it defines (`[clock]`, `[pet]`, `[now_playing]`, `[calendar]`, `[sysmon]`, `[weather]`, `[notes]`, `[activity]`, `[visualizer]`) inside the matching Gallery category, complete with the theme's color swatch. Clicking a card creates the widget pre-configured with `theme = "<id>"` (and `theme_speech = true` for `[pet]` when speech is enabled). When `themes/` is empty, the Gallery is unchanged.
  - Optional `label` / `label_es` inside any widget section customize the Gallery card's title (defaulting to `<ThemeName> · <Widget>`).
- **Globally** in `[general]` of `config.toml`:
  ```toml
  [general]
  theme = "my-theme"
  ```
- **Per widget** (`clock`, `now_playing`, `calendar`, `system`, `weather`, `notes`, `activity`, `pet`, `visualizer`):
  ```toml
  [[widget]]
  type = "now_playing"
  theme = "my-theme"   # "" inherits [general] theme; "none" forces native look
  ```
- **Live inspection / reload via IPC:**
  ```sh
  undershell msg themes
  undershell msg reload
  ```
- **Isolated testing:** `undershell` derives the themes directory from `$XDG_CONFIG_HOME`, so isolated runs automatically read `<XDG_CONFIG_HOME>/undershell/themes/` (for example `build/iso/cfg/undershell/themes/`).

## `theme.toml` format

Every section except `[meta]` is optional. Any omitted token falls back to the active desktop palette (Noctalia / Plasma / GNOME) and the widget's native drawing.

```toml
[meta]
version = 1
name = "My Theme"
name_es = "Mi Tema"
author = "you"
description = "Custom 9-slice frame, pixel-art atlas and overlay shader"

# Palette modes:
#   "noctalia" -> keep desktop palette
#   "blend"    -> interpolate desktop palette toward theme colors by blend_strength
#   "override" -> use theme colors directly where defined
[palette]
mode = "blend"
blend_strength = 0.65
surface = "#161822"
on_surface = "#e8ecf4"
primary = "#5ec2ff"
secondary = "#8f6bff"
tertiary = "#ff6b9d"
outline = "#3a4058"

[fonts]
dir = "fonts"
display = "MyDisplayFont"
ui = "MyUIFont"
mono = "MyMonoFont"

# Shared surface backdrop, ornaments and foreground overlay
[surface]
image = "sprites/atlas.png"
rect = [0, 0, 48, 48]         # optional atlas sub-rect [x, y, w, h] in texture px
slice = [12, 12, 12, 12]      # optional 9-slice borders [left, right, top, bottom] in px
slice_scale = 2.0             # visual scale for 9-slice borders (great with filter = "nearest")
filter = "nearest"            # "linear" (default) | "nearest" (crisp pixel art)
tint = "none"                 # "none" | "surface" | "primary" | "secondary" | "tertiary"
padding = [12, 12, 12, 12]
shader = "shaders/bg.glsl"              # optional background GLSL ES 3.00 shader
overlay_shader = "shaders/overlay.glsl" # optional foreground overlay (scanlines, sheen)
animated = false                        # false = 0 redraws when idle

[surface.top_ornament]
image = "sprites/atlas.png"
rect = [48, 0, 32, 16]
filter = "nearest"
anchor = "top_center"         # top_left | top_center | top_right | bottom_left | bottom_center | bottom_right | center
scale = 2.0
offset = [0, -8]
angle = 0.0                   # resting tilt in degrees
sway_deg = 3.0                # animated sway amplitude (degrees)
bob_px = 2.0                  # animated vertical float (px)
shadow = true                 # soft drop shadow beneath the ornament
shader = "shaders/foil.glsl"  # optional single-pass GLSL shader over the ornament

# Multiple animated corner/edge ornaments can be added with [[surface.ornaments]]:
[[surface.ornaments]]
image = "sprites/atlas.png"
rect = [48, 0, 32, 16]
anchor = "top_left"
offset = [-10, -8]
scale = 1.5
angle = -12.0
sway_deg = 2.5
bob_px = 2.0
shadow = true

# Any sprite key accepts either a plain path ("sprites/foo.png") or an inline table
# { image = "sprites/atlas.png", rect = [x,y,w,h], slice = [l,r,t,b], slice_scale = 1.0, filter = "nearest", tint = "none" }.

[clock]
dial = { image = "sprites/atlas.png", rect = [0, 48, 128, 128], filter = "nearest" }
hour_hand = { image = "sprites/atlas.png", rect = [128, 48, 16, 64], filter = "nearest" }
minute_hand = { image = "sprites/atlas.png", rect = [144, 48, 16, 80], filter = "nearest" }
second_hand = { image = "sprites/atlas.png", rect = [160, 48, 8, 88], filter = "nearest" }
pivot = [0.5, 0.82]           # normalized rotation pivot of the hands
split_badges = false          # true = two-tone contrasted badges behind hours/minutes
shader = "shaders/clock_bg.glsl"
overlay_shader = "shaders/overlay.glsl"
animated = false

[now_playing]
frame = { image = "sprites/atlas.png", rect = [0, 0, 48, 48], slice = [12, 12, 12, 12], slice_scale = 2.0, filter = "nearest" }
progress_bg = { image = "sprites/atlas.png", rect = [48, 16, 32, 8], slice = [4, 4, 2, 2] }
progress_fill = { image = "sprites/atlas.png", rect = [48, 24, 32, 8], slice = [4, 4, 2, 2] }
animated = false

[calendar]
frame = "sprites/cal_frame.png"
frame_slice = [16, 16, 16, 16]
today_badge = { image = "sprites/atlas.png", rect = [80, 0, 24, 24] }
animated = false

[sysmon]
frame = "sprites/sys_frame.png"
frame_slice = [14, 14, 14, 14]
bar_bg = { image = "sprites/atlas.png", rect = [48, 16, 32, 8], slice = [4, 4, 2, 2] }
bar_fill = { image = "sprites/atlas.png", rect = [48, 24, 32, 8], slice = [4, 4, 2, 2] }
bar_fill_alt = { image = "sprites/atlas.png", rect = [48, 32, 32, 8], slice = [4, 4, 2, 2] }
split_badges = false          # true = alternating primary/secondary beveled metric badges
animated = false

[weather]
shader = "shaders/bg.glsl"
overlay_shader = "shaders/overlay.glsl"
animated = false

[notes]
shader = "shaders/bg.glsl"
overlay_shader = "shaders/overlay.glsl"
animated = false

[activity]
shader = "shaders/bg.glsl"
overlay_shader = "shaders/overlay.glsl"
animated = false

# Themed animated companion for the `pet` widget
[pet]
image = "sprites/atlas.png"
rect = [0, 0, 64, 96]
filter = "nearest"
scale = 1.5
bob_px = 6.0                  # vertical float amplitude (px)
bob_hz = 0.55
sway_deg = 4.5                # gentle sway/tilt amplitude (degrees)
sway_hz = 0.35
pulse_strength = 0.14         # scale pulse on click or audio kick
shadow = true                 # projected shadow beneath the floating sprite
shader = "shaders/foil.glsl"  # optional single-pass shader over the sprite
animated = true

[pet.speech]
enabled = true
style = "pixel"               # pixel | rounded
bg = "#161822"
border = "#f5b700"
text = "#fff8e7"
font = "MyUIFont"             # defaults to [fonts].ui
font_size = 13
interval = 28.0               # seconds between automatic phrases (0 = click only)
duration = 6.0
typewriter_cps = 28.0         # characters/sec (0 = instant)
idle_phrases = ["Ready when you are.", "All systems nominal."]
music_phrases = ["Great beat!", "Turn it up!"]
low_battery_phrases = ["Running low on battery."]
high_cpu_phrases = ["CPU is working hard!"]

[visualizer]
shader = "shaders/viz.glsl"   # single-pass GLSL ES 3.00 fragment shader
texture = "sprites/lut.png"   # optional auxiliary texture bound to u_tex0
animated = true
idle_fps = 15
```

## Single-pass GLSL ES 3.00 shader contract

Custom `.glsl` files can either be a complete `#version 300 es` fragment shader or just a `void main()` function (in which case `undershell` prepends the standard header):

- `in vec2 v_uv;` (`0..1` across the widget rect, `y = 0` at the top)
- `out vec4 fragColor;` — must output **premultiplied RGBA** (`rgb <= a`)
- `uniform vec2 u_res;` — widget rect size in logical px
- `uniform float u_time;` — seconds (`0.0` when `animated = false`)
- `uniform float u_opacity;` — widget opacity (`0..1`)
- `uniform float u_energy;` / `uniform float u_flare;` — audio energy and kick flare (`0..1`)
- `uniform vec3 u_surface, u_on_surface, u_primary, u_secondary, u_tertiary;` — resolved theme palette
- `uniform sampler2D u_tex0;` — optional auxiliary texture
- `uniform sampler2D u_bands;` — `64×1` 1D spectrum texture (`r` channel, `0..1`, in `[visualizer]`)

If a shader fails to compile, `undershell` records the error (visible in `undershell msg themes` and in the inspector) until the file changes and falls back cleanly to the native widget.

## Performance notes (Intel HD 520)

- Pack multiple sprites into a single PNG atlas with `rect = [x, y, w, h]` to minimize VRAM and texture switches.
- Keep `animated = false` on static frames/overlays so idle widgets perform zero redraws.
- Keep custom shaders single-pass without heavy nested loops or multi-pass blurs.

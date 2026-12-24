## What's new in 1.10.0

- **Local theme and skin packs.** Load custom themes from
  `~/.config/undershell/themes/<id>/theme.toml` with GPU-cached PNG sprites,
  atlas sub-rects, 9-slice frames, animated ornaments, custom single-pass
  GLSL ES 3.00 shaders, theme-local fonts, and themed sprite companions across
  9 widget types, selectable directly from the widget inspector (`docs/THEMES.md`).
- **Handcrafted clocks and cultural faces.** Eight cultural clock faces with
  ornamental frames and authentic motifs, kuro-urushi lacquer, stone, and
  horology shaders, plus new `orbit` and `neon` faces, universal alignment,
  line spacing, and custom ornament sizing, thickness, and colors.
- **New GLES 3.00 shaders, looks, and particles.** Volumetric concert lasers,
  Fresnel thin-film bubbles, redesigned manhwa-style qi aura, anisotropic
  vinyl LP, analytic water ripples, Braun/Teenage Engineering cassette and
  pill music cards, system gauges, batched fireworks, depth-layered rain,
  lanterns, bokeh, falling leaves, feathers, stars, confetti, custom particle
  tints, and extra transparent particle layers.
- **Video wallpaper depth and palette.** Extract wallpaper palettes and accent
  colors from video frames, render filter overlays on videos, and run
  cancelable reference or on-demand dynamic depth on a dedicated worker.
- **Redesigned UI, editor, and in-app guide.** Modern translucent card system
  across widgets and editor, clean preview, resizable and foldable panels,
  exact geometry, alignment, box selection, keyboard focus regions
  (`F6`/`Ctrl+Tab`), IJKL navigation, visible focus rings, Eco-aware panel
  transitions, and a graphical in-app guide with vector illustrations and an
  interactive per-widget settings reference.
- **Music card text and lyrics.** Fixed-height overflow with 60 fps scroll
  animations in `now_playing`, preserved lyrics and media state across
  Noctalia MPRIS polls, and cleaned LRCLIB fallback search without caching
  transient network failures.

## Fixes

- **Pet dragging and monitor-edge roaming.** Use `zwp_relative_pointer_v1` and
  `wl_display_sync` for smooth 1:1 dragging without surface-lag feedback loops;
  align roaming bounds with the visible sprite and slide sprites inside clamped
  Wayland surfaces so native and themed pets reach all four monitor edges.
- **Wallpaper layering and ornaments.** Automatically re-stack widget surfaces
  above bottom-layer animated wallpaper daemons on wallpaper changes, keep
  editor label pills outside widget boxes, and clamp rotated theme ornaments
  with drop shadows inside the surface bounds.
- **UI, inspector, and widgets.** Resolved layout collisions, WCAG contrast
  issues, text clippings, modal scrims, Enter popover guards, duplicate clock
  dates, clock color picker/palette logic, ornament padding, clean preview,
  and `now_playing` idle/cache behavior.
- **Core stability and CI.** Hardened shutdown, video depth, media metadata,
  profiles, and IPC; disabled llvmpipe's fast path for the `themes` headless
  test so Mesa software rendering matches hardware output in CI.

## Install a prebuilt package

Download the one for your system below, then:

| System | Install |
|---|---|
| Arch Linux, CachyOS, EndeavourOS… | `sudo pacman -U undershell-*.pkg.tar.zst` |
| Fedora 43 / 44 | `sudo dnf install ./undershell-*.fc43.x86_64.rpm` (or `fc44`) |
| Debian 13 | `sudo apt install ./undershell_*_debian-13_amd64.deb` |
| Ubuntu 24.04 | `sudo apt install ./undershell_*_ubuntu-24.04_amd64.deb` |
| NixOS (x86_64) | Import the `.closure.xz` archive and install it into a Nix profile. See [installation](https://github.com/EternalSelf-2328/undershell/blob/main/docs/INSTALL.md#nixos). |
| Void Linux (x86_64 glibc or musl) | Index the matching `.xbps` and install it with XBPS. See [installation](https://github.com/EternalSelf-2328/undershell/blob/main/docs/INSTALL.md#void-linux). |

Start Undershell in your Wayland session. For systemd package installs use
`systemctl --user enable --now undershell`. On NixOS and Void you can start
`undershell` from the compositor's autostart. Open the editor with
`undershell msg edit`.

- The Ubuntu and Void packages are built without `undershell-depth`.
  Generating new subject-depth maps requires a compatible `undershell-depth`
  helper and ONNX Runtime installation.
- Wallpaper Engine scenes work in every package; their scripts (clocks and dates
  on a scene's text layers) are supported by the Arch and NixOS packages.
- `SHA256SUMS` lists every file's checksum: `sha256sum -c SHA256SUMS --ignore-missing`.
- Packages are x86_64 only. Anything else: build it from source (see Install in
  the README); `./update.sh` keeps a source build up to date.

// SPDX-License-Identifier: GPL-3.0-or-later
// Local user theme/skin packages under $XDG_CONFIG_HOME/undershell/themes/<id>/.
// Each theme is a folder containing a theme.toml manifest plus optional local
// sprites (PNG, with optional atlas sub-rect and 9-slice borders), fonts
// (registered via Fontconfig) and single-pass GLSL ES 3.00 shaders (background
// or foreground overlay).
//
// Zero third-party assets live in the repository: when no local theme is
// installed or selected, widgets render identically to their native defaults.
#pragma once

#include "common.hpp"
#include "gl.hpp"
#include "noctalia.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace undershell {

enum class ThemeFilter { Linear, Nearest };
enum class ThemePaletteMode { Noctalia, Blend, Override };
enum class ThemeTint { None, Surface, Primary, Secondary, Tertiary };

// A reference to a PNG sprite inside a theme folder. Supports optional atlas
// sub-rectangles (rect = [x, y, w, h] in texture px) and 9-slice scaling
// (slice = [left, right, top, bottom] in texture px, scaled by sliceScale).
struct SpriteRef {
  std::string path;                    // relative path inside the theme folder
  std::array<int, 4> rect{0, 0, 0, 0}; // [x, y, w, h] in texture px (w<=0 or h<=0 = full image)
  std::array<int, 4> slice{0, 0, 0, 0}; // [left, right, top, bottom] in texture px
  float sliceScale = 1.0F;             // visual scale for 9-slice borders (e.g. 2.0 for pixel art)
  ThemeFilter filter = ThemeFilter::Linear;
  ThemeTint tint = ThemeTint::None;

  [[nodiscard]] bool valid() const { return !path.empty(); }
  [[nodiscard]] bool hasRect() const { return rect[2] > 0 && rect[3] > 0; }
  [[nodiscard]] bool isNineSlice() const {
    return slice[0] > 0 || slice[1] > 0 || slice[2] > 0 || slice[3] > 0;
  }
};

// Optional decorative ornament attached to a surface or decorative widget.
struct OrnamentSpec {
  SpriteRef sprite;
  std::string align = "center"; // left | center | right
  float scale = 1.0F;
  float offsetX = 0.0F;
  float offsetY = 0.0F;

  [[nodiscard]] bool valid() const { return sprite.valid(); }
};

struct ResolvedThemeColors {
  Color surface;
  Color onSurface;
  Color primary;
  Color secondary;
  Color tertiary;
  Color outline;
};

struct ThemePalette {
  ThemePaletteMode mode = ThemePaletteMode::Noctalia;
  float blendStrength = 0.65F;
  bool hasSurface = false;
  bool hasOnSurface = false;
  bool hasPrimary = false;
  bool hasSecondary = false;
  bool hasTertiary = false;
  bool hasOutline = false;
  Color surface{};
  Color onSurface{};
  Color primary{};
  Color secondary{};
  Color tertiary{};
  Color outline{};

  [[nodiscard]] ResolvedThemeColors resolve(const NoctaliaState& base) const;
  [[nodiscard]] Color resolveTint(ThemeTint tint, const ResolvedThemeColors& colors) const;
};

struct ThemeFonts {
  std::string dir; // relative subfolder inside the theme folder (e.g. "fonts")
  std::string display;
  std::string ui;
  std::string mono;
};

struct ThemeSurface {
  SpriteRef frame;
  std::array<float, 4> padding{0, 0, 0, 0}; // [left, right, top, bottom] logical px
  std::string shader;                       // optional background GLSL ES 3.00 fragment shader
  std::string overlayShader;                // optional foreground overlay GLSL (scanlines, sheen)
  OrnamentSpec topOrnament;                 // optional top decorative ornament
  std::vector<OrnamentSpec> ornaments;      // optional additional decorative ornaments
  bool animated = false;                    // false = 0 redraws when idle
};

struct ThemeClock {
  SpriteRef dial;
  SpriteRef hourHand;
  SpriteRef minuteHand;
  SpriteRef secondHand;
  std::array<float, 2> pivot{0.5F, 0.82F};
  std::string shader;
  std::string overlayShader;
  bool animated = false;
};

struct ThemeNowPlaying {
  SpriteRef frame;
  SpriteRef artMask;
  SpriteRef progressBg;
  SpriteRef progressFill;
  SpriteRef iconPrev;
  SpriteRef iconPlay;
  SpriteRef iconPause;
  SpriteRef iconNext;
  std::string shader;
  std::string overlayShader;
  bool animated = false;
};

struct ThemeCalendar {
  SpriteRef frame;
  SpriteRef todayBadge;
  std::string shader;
  std::string overlayShader;
  bool animated = false;
};

struct ThemeSysmon {
  SpriteRef frame;
  SpriteRef barBg;
  SpriteRef barFill;
  std::string ringShader;
  std::string shader;
  std::string overlayShader;
  bool animated = false;
};

struct ThemeVisualizer {
  std::string shader;
  SpriteRef texture;
  bool animated = true;
  float idleFps = 15.0F;
};

struct ThemeSpec {
  std::string id;   // folder name: [a-z0-9_-]{1,32}
  std::string dir;  // canonical directory path
  std::string file; // path to theme.toml
  int version = 1;
  std::string name;
  std::string nameEs;
  std::string author;
  std::string description;
  ThemePalette palette;
  ThemeFonts fonts;
  ThemeSurface surface;
  ThemeClock clock;
  ThemeNowPlaying nowPlaying;
  ThemeCalendar calendar;
  ThemeSysmon sysmon;
  ThemeVisualizer visualizer;
  std::string error; // empty when valid
  uint64_t hash = 0; // hash of theme.toml content

  [[nodiscard]] bool ok() const { return error.empty(); }
};

// Validates and resolves a relative asset path inside themeDir, rejecting
// absolute paths, parent traversal (".."), backslashes, or symlinks escaping
// themeDir. Returns empty string and sets errorOut on failure.
[[nodiscard]] std::string resolveThemeAsset(const std::string& themeDir, const std::string& relPath,
                                            std::string* errorOut = nullptr);

// Parses a theme.toml file for a theme folder `id` located at `themeDir`.
// On syntax or path-confinement problems, returns a ThemeSpec with `error` set.
[[nodiscard]] ThemeSpec parseThemeToml(const std::string& id, const std::string& themeDir,
                                       const std::string& tomlText);

class ThemeLibrary {
public:
  void load(const std::string& userDir);
  // Rescans userDir if any theme folder or theme.toml changed; true when reloaded.
  bool refresh();
  [[nodiscard]] const std::vector<ThemeSpec>& all() const { return m_all; }
  [[nodiscard]] const ThemeSpec* find(const std::string& id) const;
  [[nodiscard]] const ThemeSpec* findValid(const std::string& id) const;
  [[nodiscard]] const std::string& dir() const { return m_dir; }

  // Records a runtime GL compile/load error until the theme hash changes.
  void markBroken(const std::string& id, uint64_t hash, const std::string& why);
  [[nodiscard]] std::string brokenWhy(const ThemeSpec& t) const;

  // Registers the theme's optional font directory with Fontconfig (once per dir+mtime).
  bool registerFonts(const ThemeSpec& t);

  // Global default theme id from [general] theme ("" = native).
  void setDefaultTheme(std::string id) { m_defaultTheme = std::move(id); }
  [[nodiscard]] const std::string& defaultTheme() const { return m_defaultTheme; }

private:
  [[nodiscard]] std::string stamp() const;
  std::string m_dir;
  std::string m_stamp;
  std::string m_defaultTheme;
  std::vector<ThemeSpec> m_all;
  std::map<std::string, std::pair<uint64_t, std::string>> m_broken;
  std::map<std::string, int64_t> m_registeredFonts;
};

ThemeLibrary& themeLibrary();
// Resolves the effective valid theme for a widget:
// widgetTheme == "none" -> nullptr; non-empty -> findValid(widgetTheme);
// empty -> findValid(themeLibrary().defaultTheme()).
[[nodiscard]] const ThemeSpec* resolveActiveTheme(const std::string& widgetTheme);
// $XDG_CONFIG_HOME/undershell/themes
std::string userThemesDir();

struct ThemeTexture {
  GLuint id = 0;
  int w = 0;
  int h = 0;
  ThemeFilter filter = ThemeFilter::Linear;
  int64_t mtime = 0;
};

struct ThemeShaderUniforms {
  float x = 0.0F;
  float y = 0.0F;
  float w = 0.0F;
  float h = 0.0F;
  float surfaceW = 0.0F;
  float surfaceH = 0.0F;
  float time = 0.0F;
  float opacity = 1.0F;
  float energy = 0.0F;
  float flare = 0.0F;
  ResolvedThemeColors colors{};
  const std::vector<float>* bands = nullptr; // optional 64-band spectrum for u_bands (0..1)
};

// GPU texture & single-pass shader cache for local themes.
// Keeps textures resident in VRAM (reloading only on mtime change) and draws
// sprites, atlas sub-rects, 9-slice frames and custom single-pass shaders on
// drawUnitQuad() with valid premultiplied alpha blending.
class ThemeRenderer {
public:
  ThemeRenderer() = default;
  ~ThemeRenderer();
  ThemeRenderer(const ThemeRenderer&) = delete;
  ThemeRenderer& operator=(const ThemeRenderer&) = delete;

  // Loads (or returns cached) GPU texture for an absolute PNG path.
  ThemeTexture getTexture(const std::string& absPath, ThemeFilter filter);

  // Draws a sprite or 9-slice frame (with optional atlas sub-rect and slice_scale)
  // in a single pass onto the current framebuffer (logical px coordinates).
  bool drawSprite(const ThemeSpec& theme, const SpriteRef& sprite, float x, float y, float w, float h,
                  float surfaceW, float surfaceH, const ResolvedThemeColors& colors, float opacity);

  // Draws a sprite rotated by `angleRad` (clockwise, radians) around normalized
  // pivot `(pivotX, pivotY)` within `[x, y, w, h]` (e.g. analog clock hands).
  bool drawRotatedSprite(const ThemeSpec& theme, const SpriteRef& sprite, float x, float y, float w,
                         float h, float pivotX, float pivotY, float angleRad, float surfaceW,
                         float surfaceH, const ResolvedThemeColors& colors, float opacity);

  // Draws a single-pass custom GLSL ES 3.00 fragment shader from the theme
  // (used for [surface].shader, [surface].overlay_shader, [visualizer].shader, etc.).
  bool drawShader(const ThemeSpec& theme, const std::string& relShaderPath, const ThemeShaderUniforms& u,
                  const SpriteRef* auxTexture = nullptr);

  // Draws themed backdrop (background shader + 9-slice/sprite frame).
  // Returns true if at least one themed backdrop layer was drawn.
  bool drawSurfaceBackdrop(const ThemeSpec& theme, const SpriteRef* widgetFrame,
                           const std::string& widgetBgShader, float x, float y, float w, float h,
                           float surfaceW, float surfaceH, const ResolvedThemeColors& colors,
                           float time, float opacity);

  // Draws themed foreground layers (top_ornament, ornaments, and overlay_shader).
  void drawSurfaceForeground(const ThemeSpec& theme, const std::string& widgetOverlayShader,
                             float x, float y, float w, float h, float surfaceW, float surfaceH,
                             const ResolvedThemeColors& colors, float time, float opacity);

  // Frees all cached GL textures and shader programs (requires current GL context).
  void releaseGl();

private:
  struct CachedShader {
    Program prog;
    int64_t mtime = 0;
    bool failed = false;
  };

  void ensureSpriteProgram();
  void uploadBands(const std::vector<float>& bands);

  Program m_spriteProg;
  GLuint m_bandsTex = 0;
  std::unordered_map<std::string, ThemeTexture> m_textures;
  std::unordered_map<std::string, CachedShader> m_shaders;
};

}  // namespace undershell

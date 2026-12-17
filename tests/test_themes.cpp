// SPDX-License-Identifier: GPL-3.0-or-later
#include "offscreen.hpp"
#include "text.hpp"
#include "themes.hpp"
#include "widget.hpp"

#include <GLES3/gl3.h>
#include <cairo.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace undershell;
namespace fs = std::filesystem;

static int fails = 0;
#define CHECK(cond)                                                                           \
  do {                                                                                        \
    if (!(cond)) {                                                                            \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                    \
      ++fails;                                                                                \
    }                                                                                         \
  } while (0)

static void writeText(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream f(p, std::ios::binary);
  f << text;
}

// Writes a synthetic 16x8 atlas PNG:
// - Left 8x8 ([0,0,8,8]): 2px red border, 4x4 blue center (for 9-slice + slice_scale test)
// - Right 8x8 ([8,0,8,8]): solid green (for atlas sub-rect & bleed test)
static bool writeSyntheticAtlas(const fs::path& p) {
  fs::create_directories(p.parent_path());
  cairo_surface_t* s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 16, 8);
  unsigned char* data = cairo_image_surface_get_data(s);
  const int stride = cairo_image_surface_get_stride(s);
  for (int y = 0; y < 8; ++y) {
    auto* row = reinterpret_cast<uint32_t*>(data + static_cast<size_t>(y) * stride);
    for (int x = 0; x < 16; ++x) {
      if (x < 8) {
        const bool border = (x < 2 || x >= 6 || y < 2 || y >= 6);
        // CAIRO_FORMAT_ARGB32 is premultiplied 0xAARRGGBB on LE
        row[x] = border ? 0xFFFF0000U : 0xFF0000FFU;
      } else {
        row[x] = 0xFF00FF00U;
      }
    }
  }
  cairo_surface_mark_dirty(s);
  const bool ok = cairo_surface_write_to_png(s, p.c_str()) == CAIRO_STATUS_SUCCESS;
  cairo_surface_destroy(s);
  return ok;
}

static std::array<uint8_t, 4> readPixel(int x, int y, int H) {
  uint8_t px[4]{};
  // GL origin is bottom-left; our logical y=0 is top.
  glReadPixels(x, H - 1 - y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
  return {px[0], px[1], px[2], px[3]};
}

int main() {
  const fs::path tmp = fs::temp_directory_path() / ("undershell-themes-test-" + std::to_string(::getpid()));
  std::error_code ec;
  fs::remove_all(tmp, ec);
  fs::create_directories(tmp);

  // 1. Empty / missing directory is a clean no-op
  {
    ThemeLibrary lib;
    lib.load((tmp / "does-not-exist").string());
    CHECK(lib.all().empty());
    CHECK(lib.find("anything") == nullptr);
    CHECK(!lib.refresh());
    CHECK(themeGalleryEntries(lib).empty());
  }

  // 2. Path confinement (absolute, .., backslash, symlink escape)
  {
    const fs::path themeDir = tmp / "themes" / "sec";
    const fs::path outsideFile = tmp / "outside.png";
    fs::create_directories(themeDir / "sprites");
    writeText(outsideFile, "nope");
    fs::create_symlink(outsideFile, themeDir / "sprites" / "escape.png", ec);

    std::string err;
    CHECK(resolveThemeAsset(themeDir.string(), "/etc/passwd", &err).empty());
    CHECK(resolveThemeAsset(themeDir.string(), "../outside.png", &err).empty());
    CHECK(resolveThemeAsset(themeDir.string(), "sprites/../../outside.png", &err).empty());
    CHECK(resolveThemeAsset(themeDir.string(), "sprites\\a.png", &err).empty());
    CHECK(resolveThemeAsset(themeDir.string(), "sprites/escape.png", &err).empty());
    CHECK(!resolveThemeAsset(themeDir.string(), "sprites/ok.png", &err).empty());
  }

  // 3. Full manifest parsing with atlas sub-rects, slice_scale, overlay_shader, ornaments
  const fs::path demoDir = tmp / "themes" / "pixel-demo";
  CHECK(writeSyntheticAtlas(demoDir / "sprites" / "atlas.png"));
  writeText(demoDir / "shaders" / "bg.glsl", R"(
void main() {
    fragColor = vec4(u_primary * u_opacity, u_opacity);
}
)");
  writeText(demoDir / "shaders" / "overlay.glsl", R"(
void main() {
    float scan = mod(floor(v_uv.y * u_res.y), 2.0) < 0.5 ? 0.5 : 0.0;
    fragColor = vec4(vec3(0.0), scan * u_opacity);
}
)");
  writeText(demoDir / "shaders" / "viz.glsl", R"(
void main() {
    float band = texture(u_bands, vec2(v_uv.x, 0.5)).r;
    float lum = clamp(band + u_flare * 0.25, 0.0, 1.0);
    fragColor = vec4(vec3(0.0, lum, 0.0) * u_opacity, u_opacity);
}
)");
  writeText(demoDir / "shaders" / "broken.glsl", "this is not valid glsl {{{");

  const std::string manifest = R"(
[meta]
version = 1
name = "Pixel Demo"
name_es = "Demo Pixel"
author = "tester"

[palette]
mode = "blend"
blend_strength = 0.5
surface = "#102030"
primary = "#ff0000"

[fonts]
dir = "fonts"
display = "TestDisplay"
ui = "TestUI"
mono = "TestMono"

[surface]
image = "sprites/atlas.png"
rect = [0, 0, 8, 8]
slice = [2, 2, 2, 2]
slice_scale = 2.0
filter = "nearest"
padding = [8, 8, 8, 8]
shader = "shaders/bg.glsl"
overlay_shader = "shaders/overlay.glsl"
animated = false

[surface.top_ornament]
image = "sprites/atlas.png"
rect = [8, 0, 8, 8]
filter = "nearest"
anchor = "top_center"
scale = 2.0
offset = [0, -4]
angle = -8.0
sway_deg = 3.0
bob_px = 2.0
shadow = true

[[surface.ornaments]]
image = "sprites/atlas.png"
rect = [8, 0, 8, 8]
anchor = "bottom_right"
scale = 1.0
offset = [-2, -2]
shadow = true

[clock]
label = "Retro Score Clock"
label_es = "Reloj Retro"
dial = { image = "sprites/atlas.png", rect = [0, 0, 8, 8], filter = "nearest" }
hour_hand = { image = "sprites/atlas.png", rect = [8, 0, 8, 8], filter = "nearest" }
minute_hand = { image = "sprites/atlas.png", rect = [8, 0, 8, 8], filter = "nearest" }
pivot = [0.5, 0.8]
split_badges = true

[sysmon]
split_badges = true
bar_fill_alt = { image = "sprites/atlas.png", rect = [8, 0, 8, 8] }

[pet]
image = "sprites/atlas.png"
rect = [8, 0, 8, 8]
filter = "nearest"
scale = 2.0
bob_px = 4.0
sway_deg = 5.0
pulse_strength = 0.15
shadow = true
animated = false

[pet.speech]
enabled = true
style = "pixel"
bg = "#102030"
border = "#ff0000"
text = "#ffffff"
interval = 10.0
duration = 5.0
typewriter_cps = 30.0
idle_phrases = ["Hello world!"]
music_phrases = ["Nice groove!"]

[now_playing]
frame = { image = "sprites/atlas.png", rect = [0, 0, 8, 8], slice = [2, 2, 2, 2], slice_scale = 2.0, filter = "nearest" }
progress_fill = { image = "sprites/atlas.png", rect = [8, 0, 8, 8] }
bar_slice = [1, 1, 1, 1]

[visualizer]
shader = "shaders/viz.glsl"
texture = "sprites/atlas.png"
animated = true
idle_fps = 12
)";
  writeText(demoDir / "theme.toml", manifest);

  // Also add a broken theme to verify graceful error isolation
  writeText(tmp / "themes" / "bad-theme" / "theme.toml", "not = [valid toml");

  ThemeLibrary lib;
  lib.load((tmp / "themes").string());
  CHECK(lib.all().size() == 2);

  const ThemeSpec* bad = lib.find("bad-theme");
  CHECK(bad != nullptr && !bad->ok());
  CHECK(lib.findValid("bad-theme") == nullptr);

  const ThemeSpec* demo = lib.findValid("pixel-demo");
  CHECK(demo != nullptr && demo->ok());
  if (demo) {
    CHECK(demo->name == "Pixel Demo");
    CHECK(demo->nameEs == "Demo Pixel");
    CHECK(demo->surface.frame.valid());
    CHECK(demo->surface.frame.hasRect());
    CHECK(demo->surface.frame.rect == (std::array<int, 4>{0, 0, 8, 8}));
    CHECK(demo->surface.frame.slice == (std::array<int, 4>{2, 2, 2, 2}));
    CHECK(std::abs(demo->surface.frame.sliceScale - 2.0F) < 1e-4F);
    CHECK(demo->surface.frame.filter == ThemeFilter::Nearest);
    CHECK(demo->surface.shader == "shaders/bg.glsl");
    CHECK(demo->surface.overlayShader == "shaders/overlay.glsl");
    CHECK(!demo->surface.animated);
    CHECK(demo->surface.topOrnament.valid());
    CHECK(demo->surface.topOrnament.sprite.rect == (std::array<int, 4>{8, 0, 8, 8}));
    CHECK(demo->surface.topOrnament.anchor == "top_center");
    CHECK(demo->surface.topOrnament.shadow);
    CHECK(demo->surface.ornaments.size() == 1);
    CHECK(demo->surface.ornaments[0].anchor == "bottom_right");
    CHECK(demo->clock.dial.hasRect());
    CHECK(demo->clock.splitBadges);
    CHECK(demo->sysmon.splitBadges);
    CHECK(demo->sysmon.barFillAlt.valid());
    CHECK(demo->pet.valid());
    CHECK(demo->pet.speech.enabled);
    CHECK(demo->pet.speech.idlePhrases.size() == 1);
    CHECK(demo->pet.speech.musicPhrases.size() == 1);

    // Gallery discovery: injects cards into matching categories with custom label/label_es and fallback
    {
      const auto entries = themeGalleryEntries(lib);
      CHECK(entries.size() == 5); // visualizer, now_playing, clock, system, pet
      bool sawClock = false, sawPet = false, sawViz = false, sawSys = false, sawNp = false;
      for (const auto& e : entries) {
        std::string wt, tid;
        CHECK(parseThemeGalleryKey(e.key, wt, tid));
        CHECK(wt == e.widgetType && tid == "pixel-demo");
        if (wt == "clock") {
          sawClock = true;
          CHECK(e.groupIndex == 1);
          CHECK(e.titleEn == "Retro Score Clock");
          CHECK(e.titleEs == "Reloj Retro");
        } else if (wt == "pet") {
          sawPet = true;
          CHECK(e.groupIndex == 2);
          CHECK(e.titleEn == "Pixel Demo · Companion");
        } else if (wt == "visualizer") {
          sawViz = true;
          CHECK(e.groupIndex == 0);
        } else if (wt == "system") {
          sawSys = true;
          CHECK(e.groupIndex == 1);
        } else if (wt == "now_playing") {
          sawNp = true;
          CHECK(e.groupIndex == 0);
        }
      }
      CHECK(sawClock && sawPet && sawViz && sawSys && sawNp);
      std::string dummyW, dummyT;
      CHECK(!parseThemeGalleryKey("clock", dummyW, dummyT));
      CHECK(!parseThemeGalleryKey("filter:fx", dummyW, dummyT));
    }
    CHECK(demo->nowPlaying.frame.isNineSlice());
    CHECK(demo->nowPlaying.progressFill.isNineSlice());
    CHECK(demo->visualizer.animated);
    CHECK(std::abs(demo->visualizer.idleFps - 12.0F) < 1e-4F);

    // 4. Palette resolution (blend 0.5 between Noctalia and theme primary)
    NoctaliaState noct;
    noct.palette["primary"] = Color{0.0F, 0.0F, 1.0F, 1.0F};
    const ResolvedThemeColors rc = demo->palette.resolve(noct);
    CHECK(std::abs(rc.primary.r - 0.5F) < 0.02F);
    CHECK(std::abs(rc.primary.b - 0.5F) < 0.02F);
  }

  // 5. Hot-reload via refresh()
  CHECK(!lib.refresh());
  std::this_thread::sleep_for(std::chrono::milliseconds(20));
  writeText(demoDir / "theme.toml", manifest + "\n# touched\n");
  CHECK(lib.refresh());
  demo = lib.findValid("pixel-demo");
  CHECK(demo != nullptr);

  // 6. Headless GLES 3.00 GPU rendering tests (atlas sub-rect, 9-slice, slice_scale, shaders)
  Headless gl;
  CHECK(gl.ok());
  if (gl.ok() && demo) {
    constexpr int W = 32, H = 32;
    GLuint tex = 0, fbo = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glViewport(0, 0, W, H);

    ThemeRenderer renderer;
    const ResolvedThemeColors colors = demo->palette.resolve(testPalette());

    // 6a. Texture cache returns identical GLuint on repeated lookups
    const std::string atlasAbs = resolveThemeAsset(demo->dir, "sprites/atlas.png");
    const ThemeTexture t1 = renderer.getTexture(atlasAbs, ThemeFilter::Nearest);
    const ThemeTexture t2 = renderer.getTexture(atlasAbs, ThemeFilter::Nearest);
    CHECK(t1.id != 0 && t1.id == t2.id && t1.w == 16 && t1.h == 8);

    // 6b. 9-slice from atlas sub-rect [0,0,8,8] with slice=[2,2,2,2] and slice_scale=2.0 -> 4px border
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(renderer.drawSprite(*demo, demo->surface.frame, 0, 0, W, H, W, H, colors, 1.0F));
    const auto pCorner = readPixel(1, 1, H);
    const auto pScaledBorder = readPixel(3, 3, H); // still inside 2*2=4px scaled red border!
    const auto pCenter = readPixel(16, 16, H);     // inside blue center!
    CHECK(pCorner[0] > 240 && pCorner[1] < 15 && pCorner[2] < 15 && pCorner[3] > 240);
    CHECK(pScaledBorder[0] > 240 && pScaledBorder[1] < 15 && pScaledBorder[2] < 15);
    CHECK(pCenter[0] < 15 && pCenter[1] < 15 && pCenter[2] > 240 && pCenter[3] > 240);

    // 6c. Ornament sub-rect [8,0,8,8] renders pure green with zero bleed
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    CHECK(renderer.drawSprite(*demo, demo->surface.topOrnament.sprite, 8, 8, 16, 16, W, H, colors, 1.0F));
    const auto pOrn = readPixel(16, 16, H);
    CHECK(pOrn[0] < 15 && pOrn[1] > 240 && pOrn[2] < 15 && pOrn[3] > 240);

    // 6d. Single-pass background shader + overlay_shader (scanlines)
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    ThemeShaderUniforms u;
    u.x = 0;
    u.y = 0;
    u.w = W;
    u.h = H;
    u.surfaceW = W;
    u.surfaceH = H;
    u.opacity = 1.0F;
    u.colors = colors;
    u.colors.primary = Color{1.0F, 0.0F, 0.0F, 1.0F};
    CHECK(renderer.drawShader(*demo, demo->surface.shader, u));
    const auto pBg = readPixel(16, 16, H);
    CHECK(pBg[0] > 240 && pBg[1] < 15 && pBg[2] < 15 && pBg[3] > 240);

    CHECK(renderer.drawShader(*demo, demo->surface.overlayShader, u));
    const auto pScanDark = readPixel(16, 0, H);
    const auto pScanClear = readPixel(16, 1, H);
    CHECK(pScanDark[0] < pScanClear[0]); // scanline darkened even row

    // 6e. Broken shader fails gracefully and records error without crashing
    CHECK(!renderer.drawShader(*demo, "shaders/broken.glsl", u));
    CHECK(!themeLibrary().brokenWhy(*demo).empty());

    // 7. End-to-end widget integration: calendar, system (bars), now_playing
    // Point themeLibrary() at our synthetic temp themes directory.
    themeLibrary().load((tmp / "themes").string());
    themeLibrary().setDefaultTheme("");
    TextRenderer::registerBundledFonts();
    TextRenderer tr;

    auto renderWidgetThemed = [&](const char* type, const char* extraToml, int sampleX = 1, int sampleY = 1) {
      auto w = createWidget(type);
      CHECK(w != nullptr);
      WidgetConfig wc;
      wc.type = type;
      wc.width = W;
      wc.height = H;
      wc.options = toml::parse(std::string("theme = 'pixel-demo'\n") + extraToml);
      w->configure(wc, testPalette());
      TickContext tc;
      CHECK(!w->animating(tc)); // animated = false -> 0 idle redraws
      glClearColor(0, 0, 0, 0);
      glClear(GL_COLOR_BUFFER_BIT);
      DrawContext dc;
      dc.w = W;
      dc.h = H;
      dc.scale = 1.0F;
      dc.text = &tr;
      w->draw(dc);
      return readPixel(sampleX, sampleY, H);
    };

    // Each widget draws the synthetic red 9-slice border along its frame edge
    const auto pCal = renderWidgetThemed("calendar", "date = '2026-10-15'\n");
    CHECK(pCal[0] > 100 && pCal[3] > 200);
    const auto pSys = renderWidgetThemed("system", "layout = 'bars'\n");
    CHECK(pSys[0] > 100 && pSys[3] > 200);
    // now_playing 'sheet' (560x302) is vertically centered in 32x32, so sample left border at y = H/2
    const auto pNp = renderWidgetThemed("now_playing", "layout = 'sheet'\n", 1, H / 2);
    CHECK(pNp[0] > 100 && pNp[3] > 200);

    // Phase 3: clock with themed dial + rotated hands (animated = false -> 0 idle redraws)
    const auto pClk = renderWidgetThemed("clock", "face = 'analog'\n", W / 2, H / 2);
    CHECK(pClk[3] > 200); // opaque dial + hands rendered at center

    // Phase 4/5: weather, notes, activity themed rendering (animated = false -> 0 idle redraws)
    const auto pWx = renderWidgetThemed("weather", "layout = 'now'\n");
    CHECK(pWx[0] > 100 && pWx[3] > 200);
    const auto pNotes = renderWidgetThemed("notes", "plate = 'paper'\n");
    CHECK(pNotes[0] > 100 && pNotes[3] > 200);
    const auto pAct = renderWidgetThemed("activity", "layout = 'grid'\n");
    CHECK(pAct[0] > 100 && pAct[3] > 200);

    // Themed pet companion: renders sprite, stays idle when animated=false, reacts to click with speech bubble
    {
      auto pet = createWidget("pet");
      CHECK(pet != nullptr);
      WidgetConfig wc;
      wc.type = "pet";
      wc.width = W;
      wc.height = H;
      wc.options = toml::parse("theme = 'pixel-demo'\ntheme_speech = true\n");
      pet->configure(wc, testPalette());
      TickContext tc;
      CHECK(!pet->animating(tc)); // animated = false, no pulse/bubble -> 0 idle redraws
      // Simulate tap -> triggers pulse + contextual speech bubble
      PointerEvent press{PointerEvent::Press, W * 0.5F, H * 0.5F, 0x110};
      PointerEvent rel{PointerEvent::Release, W * 0.5F, H * 0.5F, 0x110};
      CHECK(pet->onPointer(press));
      CHECK(pet->onPointer(rel));
      CHECK(pet->animating(tc)); // pulse + bubble active
      glClearColor(0, 0, 0, 0);
      glClear(GL_COLOR_BUFFER_BIT);
      DrawContext dc;
      dc.w = W;
      dc.h = H;
      dc.scale = 1.0F;
      dc.text = &tr;
      pet->draw(dc);
      const auto pPet = readPixel(W / 2, H - 12, H);
      CHECK(pPet[1] > 100 && pPet[3] > 200); // green synthetic companion sprite rendered
    }

    // Phase 3: visualizer with single-pass local GLSL shader reading u_bands + u_flare
    {
      auto viz = createWidget("visualizer");
      CHECK(viz != nullptr);
      WidgetConfig wc;
      wc.type = "visualizer";
      wc.width = W;
      wc.height = H;
      wc.options = toml::parse("theme = 'pixel-demo'\nstyle = 'bars'\n");
      viz->configure(wc, testPalette());
      std::vector<float> bands(64, 0.85F);
      TickContext tc;
      tc.dt = 1.0 / 60.0;
      tc.audio.bands = &bands;
      tc.audio.silent = false;
      tc.audio.energy = 0.8;
      tc.audio.kicks = 1;
      tc.audio.kickStrength = 0.9;
      viz->tick(tc);
      CHECK(viz->animating(tc));
      glClearColor(0, 0, 0, 0);
      glClear(GL_COLOR_BUFFER_BIT);
      DrawContext dc;
      dc.w = W;
      dc.h = H;
      dc.scale = 1.0F;
      dc.text = &tr;
      viz->draw(dc);
      const auto pViz = readPixel(4, H / 2, H);
      // viz.glsl outputs green channel proportional to u_bands + u_flare (clear of top_center ornament)
      CHECK(pViz[1] > 100 && pViz[0] < 20 && pViz[3] > 200);
    }

    // Global [general] theme inheritance + per-widget "none" opt-out
    themeLibrary().setDefaultTheme("pixel-demo");
    CHECK(resolveActiveTheme("") != nullptr);
    CHECK(resolveActiveTheme("none") == nullptr);
    themeLibrary().setDefaultTheme("");

    // Isolated XDG_CONFIG_HOME discovery (used by build/iso)
    const char* prevXdg = std::getenv("XDG_CONFIG_HOME");
    const std::string savedXdg = prevXdg ? prevXdg : "";
    const fs::path isoCfg = tmp / "iso-cfg";
    setenv("XDG_CONFIG_HOME", isoCfg.c_str(), 1);
    CHECK(userThemesDir() == (isoCfg / "undershell" / "themes").string());
    if (prevXdg) setenv("XDG_CONFIG_HOME", savedXdg.c_str(), 1);
    else unsetenv("XDG_CONFIG_HOME");

    tr.releaseGl();
    renderer.releaseGl();
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &tex);
  }

  fs::remove_all(tmp, ec);
  if (fails) {
    std::fprintf(stderr, "test_themes: %d failure(s)\n", fails);
    return 1;
  }
  return 0;
}

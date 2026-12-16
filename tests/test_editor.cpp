// Editor geometry: magnet snapping, screen bounds, grid.
#include "check.hpp"
#include "anchor.hpp"
#include "common.hpp"
#include "config.hpp"
#include "geom.hpp"
#include "schema.hpp"
#include "snap.hpp"

#include <cmath>
#include <filesystem>

using namespace undershell;

int main() {
  WidgetConfig shape;
  shape.type = "shape";
  CHECK(!optionApplies(shape, "wallpaper_feather") && optionApplies(shape, "color"));
  shape.options.insert("fill", "wallpaper_clone");
  CHECK(optionApplies(shape, "wallpaper_feather") && !optionApplies(shape, "color"));
  CHECK(!optionApplies(shape, "depth") && !optionApplies(shape, "depth_level"));
  shape.options.insert("glow", 0.5);
  CHECK(!optionApplies(shape, "color") && !optionApplies(shape, "glow"));
  double d = 0, g = 0;
  // a box whose left edge is 5 px right of the screen centre snaps onto it
  CHECK(snapAxis({965, 1065, 1165}, {0, 960, 1920}, 8, d, g));
  CHECK(d == -5 && g == 960);
  // the closest candidate wins (centre 3 px away beats edge 6 px away)
  CHECK(snapAxis({100, 203, 306}, {106, 200}, 8, d, g));
  CHECK(d == -3 && g == 200);
  // nothing within the threshold
  CHECK(!snapAxis({100, 150, 200}, {0, 960}, 8, d, g));

  // a widget flung far off-screen stays reachable (the bug that lost it)
  int x = -1072, y = 1056, w = 1088, h = 352;
  clampBox(x, y, w, h, 1920, 1080);
  CHECK(x + w >= 272 && y <= 1080 - 88);  // a quarter of it still visible
  // on-screen positions are untouched; partial overhang is allowed
  x = -100, y = 900, w = 800, h = 240;
  clampBox(x, y, w, h, 1920, 1080);
  CHECK(x == -100 && y == 900);
  // sizes are bounded
  x = 0, y = 0, w = 10, h = 5;
  clampBox(x, y, w, h, 1920, 1080);
  CHECK(w == 48 && h == 32);
  w = 9000, h = 9000;
  clampBox(x, y, w, h, 1920, 1080);
  CHECK(w == 3840 && h == 2160);

  CHECK(snapToGrid(23, 16) == 16);
  CHECK(snapToGrid(25, 16) == 32);
  CHECK(snapToGrid(-9, 16) == -16);
  CHECK(snapToGrid(7, 0) == 7);
  // rotation: unturned boxes are unchanged
  WidgetConfig c;
  c.x = 100, c.y = 200, c.width = 400, c.height = 100;
  Box b = surfaceBox(c);
  CHECK(b.x == 100 && b.y == 200 && b.w == 400 && b.h == 100);
  // a quarter turn swaps the bounds about the same centre (300, 250)
  c.rotation = 90;
  b = visualBox(c);
  CHECK(b.w == 100 && b.h == 400 && b.x == 250 && b.y == 50);
  // local <-> output are inverse, and +angle turns clockwise (y down)
  double ox = 0, oy = 0, lx = 0, ly = 0;
  toOutput(c, 400, 50, ox, oy);  // the right edge's middle ends up below the centre
  CHECK(std::abs(ox - 300) < 1e-9 && std::abs(oy - 450) < 1e-9);
  c.rotation = 33;
  toOutput(c, 17, 83, ox, oy);
  toLocal(c, ox, oy, lx, ly);
  CHECK(std::abs(lx - 17) < 1e-9 && std::abs(ly - 83) < 1e-9);
  CHECK(insideWidget(c, 300, 250));
  c.rotation = 45;  // the unturned corner is outside once turned
  CHECK(!insideWidget(c, 102, 202));
  CHECK(normalizeDegrees(190) == -170 && normalizeDegrees(-180) == 180 && normalizeDegrees(540) == 180);

  // perspective: the mapping is exact both ways; leaning back narrows the top
  {
    WidgetConfig w3;
    w3.x = 100, w3.y = 100, w3.width = 400, w3.height = 200;
    w3.tiltX = 30;
    w3.rotation = 10;
    CHECK(warped(w3) && rotated(w3));
    double qx[4], qy[4];
    w3.rotation = 0;
    widgetCorners(w3, qx, qy);
    CHECK(qx[1] - qx[0] < qx[2] - qx[3]);   // top edge shorter than the bottom
    CHECK(qy[3] - qy[0] < 200);             // and the box shorter
    w3.rotation = 10;
    w3.skewX = 15;
    double ox = 0, oy = 0, lx = 0, ly = 0;
    toOutput(w3, 37, 151, ox, oy);
    toLocal(w3, ox, oy, lx, ly);
    CHECK(std::abs(lx - 37) < 1e-6 && std::abs(ly - 151) < 1e-6);
    widgetCorners(w3, qx, qy);
    toOutput(w3, 400, 200, ox, oy);         // the homography lands on the corners
    CHECK(std::abs(ox - qx[2]) < 1e-6 && std::abs(oy - qy[2]) < 1e-6);
    const Box vb = visualBox(w3);
    for (int i = 0; i < 4; ++i) CHECK(qx[i] >= vb.x && qx[i] <= vb.x + vb.w && qy[i] >= vb.y && qy[i] <= vb.y + vb.h);
  }

  {
    // ── mesh warp ──
    WidgetConfig m;
    m.x = 100, m.y = 50, m.width = 300, m.height = 120;
    m.meshed = true;
    m.meshN = 3;
    const double qx[4] = {100, 400, 400, 100}, qy[4] = {50, 50, 170, 170};
    meshShape(qx, qy, 3, "flat", 0, m.mesh);
    // a flat mesh is the box itself, smooth or straight, inside and on the border
    for (bool smooth : {true, false}) {
      m.meshSmooth = smooth;
      for (double u : {0.0, 0.3, 0.5, 1.0})
        for (double v : {0.0, 0.7, 1.0}) {
          double x = 0, y = 0;
          meshEval(m, u, v, x, y);
          CHECK(std::abs(x - (100 + 300 * u)) < 1e-6 && std::abs(y - (50 + 120 * v)) < 1e-6);
        }
    }
    // the smooth surface passes through every point, also when bent
    m.meshSmooth = true;
    meshShape(qx, qy, 3, "bulge", 80, m.mesh);
    for (int j = 0; j < 3; ++j)
      for (int i = 0; i < 3; ++i) {
        double x = 0, y = 0;
        meshEval(m, i / 2.0, j / 2.0, x, y);
        CHECK(std::abs(x - m.mesh[2 * (j * 3 + i)]) < 1e-6 && std::abs(y - m.mesh[2 * (j * 3 + i) + 1]) < 1e-6);
      }
    // a bulge reaches past its corners' box; the surface box holds it all
    const Box vb = visualBox(m);
    CHECK(vb.x < 100 && vb.y < 50 && vb.x + vb.w > 400 && vb.y + vb.h > 170);
    // output -> widget -> output, on an arc
    meshShape(qx, qy, 3, "arc", 60, m.mesh);
    for (double u : {0.1, 0.5, 0.9})
      for (double v : {0.2, 0.8}) {
        double x = 0, y = 0, lx = 0, ly = 0;
        meshEval(m, u, v, x, y);
        toLocal(m, x, y, lx, ly);
        CHECK(std::abs(lx - u * m.width) < 0.5 && std::abs(ly - v * m.height) < 0.5);
        CHECK(insideWidget(m, x, y));
      }
    CHECK(!insideWidget(m, 10, 10));  // far off the surface
    // the arc bends the middle up, the corners stay where they are
    double mx = 0, my = 0;
    meshEval(m, 0.5, 0.0, mx, my);
    CHECK(my < 50 - 20);
    double cx[4], cy[4];
    widgetCorners(m, cx, cy);
    CHECK(cx[0] == 100 && cy[0] == 50 && cx[2] == 400 && cy[2] == 170);
    // straight: the edges between points are straight lines
    m.meshSmooth = false;
    double ax = 0, ay = 0, bx = 0, by = 0, hx = 0, hy = 0;
    meshEval(m, 0.0, 0.0, ax, ay);
    meshEval(m, 0.5, 0.0, bx, by);
    meshEval(m, 0.25, 0.0, hx, hy);
    CHECK(std::abs(hx - (ax + bx) / 2) < 1e-6 && std::abs(hy - (ay + by) / 2) < 1e-6);
    // resampling to 5 x 5 keeps the shape
    m.meshSmooth = true;
    WidgetConfig r = m;
    meshResample(m, 5, r.mesh);
    r.meshN = 5;
    for (double u : {0.0, 0.25, 0.5, 1.0}) {
      double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
      meshEval(m, u, 0.5, x1, y1);
      meshEval(r, u, 0.5, x2, y2);
      CHECK(std::abs(x1 - x2) < 1.5 && std::abs(y1 - y2) < 1.5);
    }
    // the mesh moves with the wallpaper across screen sizes
    const double before = m.mesh[8];
    mapWidget(m, SpaceMap{0.5, 10, 0.5, 20});
    CHECK(std::abs(m.mesh[8] - (before * 0.5 + 10)) < 1e-9);
    // the render size follows the shape's edges
    int fw = 0, fh = 0;
    meshShape(qx, qy, 3, "flat", 0, m.mesh);
    mapWidget(m, SpaceMap{});
    meshFitSize(m, fw, fh);
    CHECK(fw == 300 && fh == 120);
  }
  {
    // the shape modes in the config: new keys, and older blocks read as before
    const std::string dir = std::filesystem::temp_directory_path() / "undershell-test-shape";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string path = dir + "/config.toml";
    writeFileAtomic(path,
                    "[general]\n\n[[widget]]\nid = \"a\"\nx = 10\ny = 20\nwidth = 100\nheight = 50\nwarp = \"mesh\"\n"
                    "mesh_grid = 4\nmesh_between = \"straight\"\n\n"
                    "[[widget]]\nid = \"b\"\npin_corners = true\n\n"
                    "[[widget]]\nid = \"c\"\ntilt_x = 20\n\n"
                    "[[widget]]\nid = \"d\"\ntilt_x = 20\nwarp = \"none\"\n");
    const Config cfg = Config::load(path);
    CHECK(cfg.widgets.size() == 4);
    const WidgetConfig& a = cfg.widgets[0];
    CHECK(a.meshed && !a.pinned && a.meshN == 4 && !a.meshSmooth);
    CHECK(a.mesh[0] == 10 && a.mesh[1] == 20 && a.mesh[2 * 15] == 110 && a.mesh[2 * 15 + 1] == 70);  // a flat grid on the box
    CHECK(cfg.widgets[1].pinned && !cfg.widgets[1].meshed);
    CHECK(cfg.widgets[2].tiltX == 20);                       // a tilt that is set: tilt mode
    CHECK(cfg.widgets[3].tiltX == 0 && !warped(cfg.widgets[3]));  // kept in the file, not applied
    // the visualizer's own "shape" (its bars) is not the warp mode
    writeFileAtomic(path, "[[widget]]\nid = \"v\"\ntype = \"visualizer\"\nshape = \"square\"\nwarp = \"mesh\"\n");
    const Config vc = Config::load(path);
    CHECK(vc.widgets.size() == 1 && vc.widgets[0].meshed);
    CHECK(VisualizerConfig::fromTable(vc.widgets[0].options).shape == "square");
    std::filesystem::remove_all(dir);
  }

  // the inspector shows only the options a widget uses as it is set now
  {
    auto shows = [](const char* type, const char* options, const char* key) {
      WidgetConfig c;
      c.type = type;
      c.options = toml::parse(options);
      return optionApplies(c, key);
    };
    // a bar's width and corners only where there are bars
    CHECK(shows("visualizer", "style = 'bars'", "thickness") && shows("visualizer", "style = 'bars'", "shape"));
    CHECK(shows("visualizer", "style = 'radial'", "thickness") && shows("visualizer", "style = 'radial'", "shape"));
    CHECK(shows("visualizer", "style = 'dots'", "thickness") && !shows("visualizer", "style = 'dots'", "shape"));
    for (const char* look : {"style = 'wave'", "style = 'ribbon'", "style = 'curtain'", "style = 'line'", "style = 'orb'", "style = 'spiral'"})
      CHECK(!shows("visualizer", look, "thickness") && !shows("visualizer", look, "shape"));
    // colours from the playing album: wherever palette roles colour a widget
    auto hasKey = [](const char* type, const char* key) {
      return std::ranges::any_of(schemaFor(type), [&](const PropSpec& p) { return p.key == key; });
    };
    for (const char* t : {"visualizer", "clock", "shape", "text", "lyrics", "calendar", "notes", "weather"})
      CHECK(hasKey(t, "colors_from"));
    for (const char* t : {"now_playing", "filter", "image", "scene"}) CHECK(!hasKey(t, "colors_from"));  // the card has accent_source
    // the system monitor: Fahrenheit with the temperature, the disk's path with the disk
    CHECK(shows("system", "", "fahrenheit") && !shows("system", "show_temp = false", "fahrenheit"));
    CHECK(!shows("system", "", "disk_path") && shows("system", "show_disk = true", "disk_path"));
    CHECK(hasKey("system", "colors_from") && hasKey("system", "interval"));
    // the wallpaper widget's depth plane: when it cuts its picture, or particles
    // hide behind the subject, or an effect keeps to the subject or the background
    CHECK(!shows("filter", "depth = false", "depth_level") && shows("filter", "depth = true", "depth_level"));
    CHECK(shows("filter", "pt_petals = true\npt_petals_behind = true", "depth_level"));
    CHECK(!shows("filter", "pt_petals = false\npt_petals_behind = true", "depth_level"));  // a system that is off
    CHECK(!shows("filter", "pt_petals = true\npt_petals_mask = 'paint1'", "depth_level"));
    CHECK(shows("filter", "fx_waves = true\nfx_waves_mask = 'subject'", "depth_level"));
    CHECK(!shows("filter", "fx_waves = true\nfx_waves_mask = 'below'", "depth_level"));
    // the reflection: under a baseline at the bottom
    CHECK(shows("visualizer", "style = 'wave'", "reflection"));
    // now_playing text-only overflow and scroll speed rules
    CHECK(shows("now_playing", "layout = 'text'", "text_overflow"));
    CHECK(!shows("now_playing", "layout = 'sheet'", "text_overflow"));
    CHECK(!shows("now_playing", "layout = 'text'\ntext_overflow = 'fit'", "text_scroll_speed"));
    CHECK(!shows("now_playing", "layout = 'text'\ntext_overflow = 'clip'", "text_scroll_speed"));
    for (const char* ov : {"marquee", "bounce", "slide", "wave"}) {
      const std::string opt = std::string("layout = 'text'\ntext_overflow = '") + ov + "'";
      CHECK(shows("now_playing", opt.c_str(), "text_scroll_speed"));
    }
    CHECK(!shows("visualizer", "style = 'wave'\ngrow = 'center'", "reflection"));
    CHECK(!shows("visualizer", "style = 'split'", "reflection") && !shows("visualizer", "style = 'line'", "reflection"));
    // Do not offer several names for the same split orientation, nor a
    // centre option that curtain ignores. Saved aliases remain readable.
    const PropSpec splitGrow = visualizerGrowProperty("split");
    CHECK(splitGrow.options == std::vector<std::string>({"center", "left"}));
    CHECK(splitGrow.labelEs == "Orientación" && splitGrow.defText == "center");
    CHECK(visualizerGrowValue("split", "up") == "center");
    CHECK(visualizerGrowValue("split", "down") == "center");
    CHECK(visualizerGrowValue("split", "right") == "left");
    CHECK(visualizerGrowValue("curtain", "center") == "up");
    CHECK(visualizerGrowProperty("curtain").options == std::vector<std::string>({"up", "down", "left", "right"}));
    CHECK(visualizerGrowProperty("bars").options.size() == 5);
    // the shared colours: classic looks, halo, vortex; the others when they take the theme's
    CHECK(shows("visualizer", "style = 'bars'", "color_mode") && shows("visualizer", "style = 'halo'", "color_mode"));
    for (const char* look : {"style = 'sfx'", "style = 'rain'", "style = 'neon'", "style = 'terminal'", "style = 'tv'", "style = 'fireworks'"})
      CHECK(!shows("visualizer", look, "color_mode") && !shows("visualizer", (std::string(look) + "\ncolor_mode = 'custom'").c_str(), "color"));
    CHECK(!shows("visualizer", "style = 'fire'", "color_mode") && shows("visualizer", "style = 'fire'\nfire_colors = 'theme'", "color_mode"));
    CHECK(shows("visualizer", "style = 'muzzle'\nmuzzle_colors = 'theme'", "color_mode"));
    CHECK(!shows("visualizer", "style = 'muzzle'\nmuzzle_colors = 'theme'\nmuzzle_style = 'manga'", "color_mode"));
    CHECK(shows("visualizer", "style = 'muzzle'", "halo_pulse") && !shows("visualizer", "style = 'muzzle'\nmuzzle_style = 'manga'", "halo_pulse"));
    const char* themedBolt = "style = 'electric'\nelectric_colors = 'theme'\ncolor_mode = 'gradient'";
    CHECK(shows("visualizer", themedBolt, "color") && !shows("visualizer", themedBolt, "color2"));
    // the new looks bring their colours; their rows where they do something
    for (const char* look : {"style = 'pond'", "style = 'aura'", "style = 'stars'", "style = 'pixels'"})
      CHECK(!shows("visualizer", look, "color_mode") && !shows("visualizer", look, "bars"));
    CHECK(shows("visualizer", "style = 'pond'", "pond_flatten") && !shows("visualizer", "style = 'pond'\npond_form = 'line'", "pond_flatten"));
    CHECK(shows("visualizer", "style = 'stars'", "stars_shooting") && !shows("visualizer", "style = 'stars'\nstars_mode = 'warp'", "stars_shooting"));
    CHECK(!shows("visualizer", "style = 'stars'", "stars_speed") && shows("visualizer", "style = 'stars'\nstars_mode = 'warp'", "stars_speed"));
    // the pixels: their own colours, the word's size and font once there is a word
    CHECK(shows("visualizer", "style = 'pixels'", "pixels_text") && !shows("visualizer", "style = 'pixels'", "bars"));
    CHECK(!shows("visualizer", "style = 'pixels'", "pixels_text_size") && shows("visualizer", "style = 'pixels'\npixels_text = 'HI'", "pixels_text_size"));
    CHECK(!shows("visualizer", "style = 'pixels'", "pixels_font") && shows("visualizer", "style = 'pixels'\npixels_text = 'HI'", "pixels_font"));
    // snow over a picture, not over the snow
    CHECK(!shows("visualizer", "style = 'tv'", "tv_static") && shows("visualizer", "style = 'tv'\ntv_mode = 'media'", "tv_static"));
    // clocks: seconds where they are drawn, 12/24 h wherever the hour is digits
    CHECK(!shows("clock", "face = 'banner'", "seconds") && shows("clock", "face = 'bighour'", "seconds"));
    CHECK(shows("clock", "face = 'bighour'", "clock_24h") && shows("clock", "face = 'outline'", "clock_24h"));
    CHECK(!shows("clock", "face = 'analog'", "clock_24h"));
    // the accent, the ink and the language where something takes them
    CHECK(shows("clock", "face = 'bighour'", "accent") && !shows("clock", "face = 'bighour'\ndate = 'none'", "accent"));
    CHECK(!shows("clock", "face = 'metal'\ndate = 'none'", "accent") && shows("clock", "face = 'metal'\ndate = 'none'", "ink"));
    CHECK(shows("clock", "face = 'column'\ndate = 'none'", "accent"));  // its minutes
    CHECK(!shows("clock", "face = 'metal'\ndate = 'none'\naccent = 'custom'", "accent_color"));
    CHECK(!shows("clock", "face = 'digital'\ndate = 'none'", "language") && shows("clock", "face = 'digital'", "language"));
    CHECK(shows("clock", "face = 'goodnight'\ndate = 'none'", "language"));
    // cultural ornaments & dedicated cultural faces
    CHECK(!shows("clock", "face = 'digital'", "ornament_detail") &&
          shows("clock", "face = 'digital'\nornament = 'japanese'", "ornament_detail"));
    CHECK(!shows("clock", "face = 'digital'", "ornament_layout") &&
          shows("clock", "face = 'digital'\nornament = 'japanese'", "ornament_layout"));
    CHECK(!shows("clock", "face = 'japanese'", "ornament_layout") &&
          shows("clock", "face = 'japanese'\nornament = 'roman'", "ornament_layout"));
    CHECK(!shows("clock", "face = 'digital'", "ornament_scale") &&
          shows("clock", "face = 'digital'\nornament = 'greek'", "ornament_scale") &&
          shows("clock", "face = 'digital'\nornament = 'greek'", "ornament_thickness") &&
          shows("clock", "face = 'digital'\nornament = 'greek'", "ornament_color"));
    CHECK(shows("clock", "face = 'goodnight'\ndate = 'none'\nornament = 'japanese'\nornament_color = '#aa2121'", "accent"));
    CHECK(shows("clock", "face = 'digital'\ndate = 'none'\nink = '#ffffff'\naccent = 'custom'\naccent_color = '#ff0000'", "colors_from"));
    CHECK(shows("clock", "face = 'japanese'", "ornament_detail") &&
          shows("clock", "face = 'roman'", "ornament_detail"));
    CHECK(!shows("clock", "face = 'roman'", "clock_24h") && !shows("clock", "face = 'roman'", "seconds"));
    CHECK(!shows("clock", "face = 'medieval'", "date") && shows("clock", "face = 'medieval'", "language"));
    CHECK(shows("clock", "face = 'bighour'\ndate = 'none'\nornament = 'greek'", "accent"));
    // universal clock customisation options
    CHECK(shows("clock", "face = 'metal'\ndate = 'none'", "align") &&
          shows("clock", "face = 'metal'\ndate = 'none'", "valign") &&
          shows("clock", "face = 'metal'\ndate = 'none'", "seconds") &&
          shows("clock", "face = 'digital'\ndate = 'none'", "font") &&
          shows("clock", "face = 'digital'\ndate = 'none'", "font_weight") &&
          shows("clock", "face = 'digital'\ndate = 'none'", "italic") &&
          shows("clock", "face = 'digital'\ndate = 'none'", "letter_spacing") &&
          shows("clock", "face = 'digital'\ndate = 'none'", "colon_style") &&
          shows("clock", "face = 'digital'\ndate = 'none'", "leading_zero"));
    CHECK(!shows("clock", "face = 'analog'\ndate = 'none'", "font") &&
          shows("clock", "face = 'analog'\ndate = 'inline'", "font") &&
          !shows("clock", "face = 'analog'\ndate = 'none'", "colon_style") &&
          !shows("clock", "face = 'flip'\ndate = 'none'", "leading_zero"));
    CHECK(!shows("clock", "face = 'digital'\ndate = 'none'", "date_position") &&
          shows("clock", "face = 'digital'\ndate = 'inline'", "date_position"));
    CHECK(!shows("clock", "face = 'metal'\ndate = 'none'", "shadow_color") &&
          shows("clock", "face = 'metal'\ndate = 'none'\nshadow = 0.5", "shadow_color"));
    CHECK(!shows("clock", "face = 'metal'\ndate = 'none'", "plate_color") &&
          shows("clock", "face = 'metal'\ndate = 'none'\nplate = 'glass'", "plate_color") &&
          shows("clock", "face = 'metal'\ndate = 'none'\nplate = 'glass'", "plate_opacity") &&
          shows("clock", "face = 'metal'\ndate = 'none'\nplate = 'glass'", "plate_radius"));
    // the card: a sleeve's shape needs the sleeve; the album colour something to tint
    CHECK(!shows("now_playing", "layout = 'sheet'\nshow_cover = false", "cover_shape"));
    CHECK(shows("now_playing", "layout = 'text'", "accent_source") && !shows("now_playing", "layout = 'text'\nplate = 'glass'", "accent_source"));
    CHECK(!shows("now_playing", "layout = 'tile'\nplate = 'none'\nshow_rail = false\nshow_transport = false", "accent_source"));
  }

  // a quad that folds (three corners in a line, or one past the line of two
  // others) has no perspective: squareToQuad and the mesh laid on it stay finite
  {
    struct Quad { double x[4], y[4]; };
    const Quad folded[] = {
        {{0, 100, 200, 0}, {0, 0, 0, 100}},      // 0,1,2 in a line
        {{0, 100, 100, 100}, {0, 0, 50, 100}},   // 1,2,3
        {{0, 100, 100, 0}, {0, 0, 100, 0}},      // 0,1,3
        {{0, 100, 0, 0}, {0, 0, 50, 100}},       // 0,2,3
        {{0, 0, 100, 200}, {0, 0, 0, 0}},        // all four
        {{0, 100, 30, 0}, {0, 0, 30, 100}},      // concave: corner 2 inside
    };
    for (const Quad& q : folded) {
      const Homography hg = squareToQuad(q.x, q.y);
      bool finite = true;
      for (const double v : hg.m) finite = finite && std::isfinite(v);
      double mesh[2 * WidgetConfig::kMeshMax * WidgetConfig::kMeshMax];
      meshShape(q.x, q.y, WidgetConfig::kMeshMax, "flat", 0, mesh);
      for (const double v : mesh) finite = finite && std::isfinite(v) && std::abs(v) < 1000;
      CHECK(finite);
    }
    // a quad that does not fold keeps its four corners exactly
    const double qx[4] = {0, 100, 120, -10}, qy[4] = {0, 10, 90, 100};
    const Homography hg = squareToQuad(qx, qy);
    const double s[4] = {0, 1, 1, 0}, t[4] = {0, 0, 1, 1};
    for (int i = 0; i < 4; ++i) {
      double x = 0, y = 0;
      hg.apply(s[i], t[i], x, y);
      CHECK(std::abs(x - qx[i]) < 1e-6 && std::abs(y - qy[i]) < 1e-6);
    }
  }

  // widget label placement: stays outside the widget when near the top edge,
  // clears the rotation knob and toolbar, and falls back to right/left for tall widgets
  {
    const LabelAvoid leftBar{12, 58, 44, 700};
    auto overlaps = [](float ax, float ay, float aw, float ah, float bx, float by, float bw, float bh) {
      return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
    };
    // 1. Enough room above: sits above the rotation knob without overlapping the widget
    const LabelPos p1 = placeWidgetLabel(293, 196, 128, 32, 240, 16, 1920, 1080, 37, leftBar);
    CHECK(p1.y + 16 + 5 <= 196 - 37);
    CHECK(!overlaps(p1.x - 10, p1.y - 5, 260, 26, 293, 196, 128, 32));

    // 2. Near the top edge (the bug): flips below the widget instead of covering it
    const LabelPos p2 = placeWidgetLabel(293, 58, 128, 32, 240, 16, 1920, 1080, 37, leftBar);
    CHECK(p2.y - 5 >= 58 + 32);
    CHECK(!overlaps(p2.x - 10, p2.y - 5, 260, 26, 293, 58, 128, 32));

    // 3. Tall widget spanning top-to-bottom: moves to the right, clear of the widget
    const LabelPos p3 = placeWidgetLabel(120, 10, 300, 1050, 200, 16, 1920, 1080, 0, leftBar);
    CHECK(p3.x - 10 >= 120 + 300);
    CHECK(!overlaps(p3.x - 10, p3.y - 5, 220, 26, 120, 10, 300, 1050));

    // 4. Tall widget on the right edge: moves to the left, clear of the widget
    const LabelPos p4 = placeWidgetLabel(1600, 10, 300, 1050, 200, 16, 1920, 1080, 0, leftBar);
    CHECK(p4.x + 200 + 10 <= 1600);
    CHECK(!overlaps(p4.x - 10, p4.y - 5, 220, 26, 1600, 10, 300, 1050));

    // 5. Widget near the right edge: pill stays inside screen bounds
    const LabelPos p5 = placeWidgetLabel(1820, 200, 100, 40, 240, 16, 1920, 1080, 0, leftBar);
    CHECK(p5.x + 240 + 10 <= 1920 - 8);

    // 6. Widget just under a top horizontal toolbar: flips below instead of hitting the bar
    const LabelAvoid topBar{460, 50, 1000, 44};
    const LabelPos p6 = placeWidgetLabel(700, 110, 200, 60, 200, 16, 1920, 1080, 0, topBar);
    CHECK(p6.y - 5 >= 110 + 60);
    CHECK(!overlaps(p6.x - 10, p6.y - 5, 220, 26, topBar.x, topBar.y, topBar.w, topBar.h));
  }

  return TEST_RESULT();
}

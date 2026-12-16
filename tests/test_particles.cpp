// Particles: the JSON format and what it refuses, the simulation (births,
// deaths, bounds, the level's counts, the music), the person's folder, the
// inspector rows and (with GL) drawing over the wallpaper.
#include "check.hpp"
#include "weatherfeed.hpp"
#include "jobs.hpp"
#include "filter.hpp"
#include "gl.hpp"
#include "noctalia.hpp"
#include "offscreen.hpp"
#include "particles.hpp"
#include "perf.hpp"

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <unistd.h>

using namespace undershell;
namespace fs = std::filesystem;

static bool hasRow(const std::vector<PropSpec>& rows, const std::string& key) {
  for (const auto& r : rows)
    if (r.key == key) return true;
  return false;
}

// every particle drawn this instant: x, y (1080-high units) of each
static std::vector<std::pair<float, float>> where(const ParticleSystem& s, const MusicLevels& m = {}) {
  std::vector<float> buf;
  const size_t n = s.fill(buf, 16.0F / 9, m);
  std::vector<std::pair<float, float>> out;
  for (size_t i = 0; i < n; ++i) out.emplace_back(buf[i * 12], buf[i * 12 + 1]);
  return out;
}

int main() {
  const fs::path dir = fs::temp_directory_path() / ("undershell-particles-" + std::to_string(getpid()));
  fs::create_directories(dir / "undershell/particles");
  setenv("XDG_CONFIG_HOME", dir.c_str(), 1);  // never the person's own folders
  setenv("XDG_DATA_HOME", dir.c_str(), 1);
  setPerfKnobs(knobsFor(PerfLevel::High));

  // the built-in systems: all well formed
  ParticleLibrary& lib = particleLibrary();
  CHECK(lib.all().size() == 14);
  std::set<std::string> ids;
  for (const auto& d : lib.all()) {
    if (!d.error.empty()) std::fprintf(stderr, "%s: %s\n", d.id.c_str(), d.error.c_str());
    CHECK(d.error.empty() && ids.insert(d.id).second && d.nameEs != d.id);
  }
  CHECK(lib.find("sparks") && lib.find("sparks")->additive && lib.find("sparks")->react > 0);
  CHECK(lib.find("lanterns") && lib.find("lanterns")->additive);
  CHECK(lib.find("bokeh") && lib.find("bokeh")->additive);

  // A TOML nan uses the option's default and still lets the system emit.
  ParticleField normal, nonFinite;
  normal.configure(toml::parse("pt_snow = true\n"), testPalette());
  nonFinite.configure(toml::parse("pt_snow = true\npt_snow_amount = nan\n"), testPalette());
  CHECK(normal.count() > 0 && nonFinite.count() == normal.count());

  // Custom tint recolours particles cleanly (even white or green on warm-coloured leaves)
  {
    const ParticleDef* leaves = lib.find("leaves");
    CHECK(leaves != nullptr);
    ParticleSettings sWhite, sGreen, sDef;
    sWhite.customTint = true;
    sWhite.tint = Color::fromHex("#ffffff");
    sGreen.customTint = true;
    sGreen.tint = Color::fromHex("#22cc44");
    ParticleSystem psDef(*leaves, sDef, 42), psWhite(*leaves, sWhite, 42), psGreen(*leaves, sGreen, 42);
    std::vector<float> bDef, bWhite, bGreen;
    CHECK(psDef.fill(bDef, 16.0F / 9, {}) > 0);
    CHECK(psWhite.fill(bWhite, 16.0F / 9, {}) > 0);
    CHECK(psGreen.fill(bGreen, 16.0F / 9, {}) > 0);
    auto rgbAt = [](const std::vector<float>& b) {
      for (size_t i = 0; i + 11 < b.size(); i += 12)
        if (b[i + 7] > 0.2F) return std::array<float, 3>{b[i + 4] / b[i + 7], b[i + 5] / b[i + 7], b[i + 6] / b[i + 7]};
      return std::array<float, 3>{0, 0, 0};
    };
    const auto dRgb = rgbAt(bDef), wRgb = rgbAt(bWhite), gRgb = rgbAt(bGreen);
    CHECK(dRgb[0] > dRgb[2] * 2.0F);  // default: warm autumn
    CHECK(wRgb[0] > 0.85F && wRgb[1] > 0.85F && wRgb[2] > 0.85F && std::abs(wRgb[0] - wRgb[2]) < 0.01F);  // white
    CHECK(gRgb[1] > gRgb[0] * 3.0F && gRgb[1] > gRgb[2] * 2.0F);  // green
  }

  // what the format refuses
  CHECK(!parseParticles("x", "{ nope").error.empty());
  CHECK(!parseParticles("x", R"({"sprite": "cube"})").error.empty());
  CHECK(!parseParticles("x", R"({"operators": [{"type": "teleport"}]})").error.empty());
  CHECK(!parseParticles("Bad", "{}").error.empty());
  const ParticleDef plain = parseParticles("x", R"({"max": 99999, "init": {"alpha": [0.2, 7]}})");
  CHECK(plain.error.empty() && plain.max == 5000 && plain.alpha[1] == 1);  // clamped

  // snow: already falling when it starts, inside the screen, under its cap
  ParticleSettings s;
  ParticleSystem snow(*lib.find("snow"), s, 7);
  const auto p0 = where(snow);
  CHECK(p0.size() > 100 && snow.count() <= 700);
  bool inside = true;
  for (const auto& [x, y] : p0) inside = inside && x > -0.2F * 1920 && x < 1.2F * 1920 && y > -0.25F * 1080 && y < 1.25F * 1080;
  CHECK(inside);
  // it falls: the mean height goes down the screen
  auto meanY = [](const std::vector<std::pair<float, float>>& v) {
    double m = 0;
    for (const auto& p : v) m += p.second;
    return v.empty() ? 0.0 : m / static_cast<double>(v.size());
  };
  // (a fresh system: a prewarmed one is already as low on average as it gets)
  const ParticleDef drop = parseParticles("drop", R"({"max": 400, "rate": 400, "prewarm": 0,
      "emitter": {"origin": [0.5, 0.0], "size": [1, 0.02]}, "init": {"lifetime": 5, "speed": 500, "direction": 90}})");
  ParticleSystem rain(drop, s, 3);
  rain.advance(0.1, 16.0F / 9, {});
  const double y0 = meanY(where(rain));
  for (int i = 0; i < 6; ++i) rain.advance(1.0 / 60, 16.0F / 9, {});
  CHECK(meanY(where(rain)) > y0);
  // amount and the level scale how many there can be
  ParticleSettings half = s;
  half.amount = 0.5F;
  ParticleSystem fewer(*lib.find("snow"), half, 7);
  CHECK(fewer.count() <= 350 && fewer.count() < snow.count());
  setPerfKnobs(knobsFor(PerfLevel::Eco));
  ParticleSystem eco(*lib.find("snow"), s, 7);
  CHECK(eco.count() <= static_cast<size_t>(700 * knobsFor(PerfLevel::Eco).particles) + 1);
  setPerfKnobs(knobsFor(PerfLevel::High));
  // short lives end: nothing new is born, everything is gone after its lifetime
  const ParticleDef brief = parseParticles("brief", R"({"max": 50, "rate": 0, "prewarm": 0, "init": {"lifetime": 0.2}})");
  ParticleSystem none(brief, s, 1);
  for (int i = 0; i < 30; ++i) none.advance(1.0 / 60, 16.0F / 9, {});
  CHECK(none.count() == 0);
  // the beat drives the sparks (with "with the music" on)
  ParticleSettings loud = s;
  loud.react = 1;
  ParticleSystem quiet(*lib.find("sparks"), loud, 5), beat(*lib.find("sparks"), loud, 5);
  MusicLevels kick;
  kick.v = {0.8F, 0.5F, 0.3F, 1.0F};
  kick.live = true;
  for (int i = 0; i < 30; ++i) {
    quiet.advance(1.0 / 60, 16.0F / 9, {});
    beat.advance(1.0 / 60, 16.0F / 9, kick);
  }
  CHECK(beat.count() > quiet.count() * 3);

  // the person's folder: a new system and a broken one
  std::ofstream(dir / "undershell/particles/hearts.json")
      << R"({"name": {"en": "Hearts", "es": "Corazones"}, "sprite": "petal", "rate": 5, "max": 30})";
  std::ofstream(dir / "undershell/particles/oops.json") << "{ broken";
  CHECK(lib.refresh());
  CHECK(lib.find("hearts") && lib.find("hearts")->nameEs == "Corazones" && !lib.find("hearts")->file.empty());
  CHECK(lib.find("oops") && !lib.find("oops")->error.empty());
  CHECK(!lib.refresh());

  // rows: a switch each; the options of those on
  toml::table opts;
  opts.insert_or_assign("pt_snow", true);
  const auto rows = particleRows(opts, false);
  CHECK(rows[0].kind == PropSpec::Header && hasRow(rows, removeKey("pt_snow")) && hasRow(rows, "pt_snow_amount") &&
        hasRow(rows, "pt_snow_behind"));
  CHECK(!hasRow(rows, "pt_rain") && !hasRow(rows, removeKey("pt_rain")) && rows.back().key == "_pt_add");
  CHECK(!hasRow(rows, "pt_rain_amount") && !hasRow(rows, "pt_snow_split") && !hasRow(rows, "pt_snow_paint"));
  CHECK(hasRow(particleRows(toml::table{}, true), "pt_rain"));  // every switch, for lookups
  for (const auto& r : particleRows(opts, true))
    if (r.key == "pt_oops") CHECK(r.labelEn.find("(error)") != std::string::npos);
  // every built-in kind is in one of the picker's groups
  for (const ParticleDef& d : particleLibrary().all())
    if (d.file.empty()) CHECK(std::ranges::any_of(kParticleGroups, [&](const PickerGroup& g) { return *g.id && d.category == g.id; }));
  opts.insert_or_assign("pt_snow_mask", "paint2");
  CHECK(hasRow(particleRows(opts, false), "pt_snow_paint"));

  // the real weather: rain, snow, drops, snow on things and mist follow the sky
  {
    toml::table own;
    own.insert_or_assign("pt_rain_amount", 2.0);  // the person wants it heavier
    own.insert_or_assign("pt_rain_behind", true);
    own.insert_or_assign("fx_mist", true);         // the weather owns the mist
    const toml::table rain = weatherOptions(own, Sky::Rain, 0);
    CHECK(rain["pt_rain"].value_or(false) && rain["pt_rain_amount"].value_or(0.0) == 2.4 && rain["pt_rain_behind"].value_or(false));
    CHECK(rain["fx_droplets"].value_or(false) && !rain["pt_snow"].value_or(true) && !rain["fx_mist"].value_or(true));
    const toml::table clear = weatherOptions(own, Sky::Clear, 0);
    CHECK(!clear["pt_rain"].value_or(true) && !clear["fx_droplets"].value_or(true) && !clear["fx_snowcap"].value_or(true));
    CHECK(clear["pt_rain_behind"].value_or(false));  // its other options stay
    const toml::table snow0 = weatherOptions(own, Sky::Snow, 0), snow10 = weatherOptions(own, Sky::Snow, 10),
                      snow60 = weatherOptions(own, Sky::Snow, 60);
    CHECK(snow0["pt_snow"].value_or(false) && !snow0["fx_snowcap"].value_or(true));  // nothing lies yet
    CHECK(snow10["fx_snowcap"].value_or(false) && std::abs(snow10["fx_snowcap_amount"].value_or(0.0) - 0.4) < 1e-9);
    CHECK(std::abs(snow60["fx_snowcap_amount"].value_or(0.0) - 0.8) < 1e-9);  // and stops thickening
    const toml::table fog = weatherOptions({}, Sky::Fog, 0), cloud = weatherOptions({}, Sky::Cloudy, 0);
    CHECK(fog["fx_mist"].value_or(false) && fog["fx_mist_look"].value_or(std::string()) == "fog");
    CHECK(cloud["fx_mist_look"].value_or(std::string()) == "shadows");
  }

  // with GL: over the wallpaper, and gone when off
  Headless gl;
  if (gl.ok()) {
    Image wall;
    wall.w = 160, wall.h = 90;
    wall.rgba.assign(160 * 90 * 4, 255);
    for (size_t i = 0; i < wall.rgba.size(); i += 4) wall.rgba[i] = 20, wall.rgba[i + 1] = 30, wall.rgba[i + 2] = 60;
    const std::string png = (dir / "wall.png").string();
    CHECK(writePng(wall, png, false));
    const NoctaliaState pal = testPalette();
    toml::table o;
    o.insert_or_assign("style", "custom");
    o.insert_or_assign("brightness", 0.001);  // the picture, as good as untouched (a neutral filter draws nothing)
    const Image base = renderWidget("filter", o, 320, 180, pal, 1000, 1, 3.0, nullptr, png);
    for (const auto& d : builtinParticles()) {
      toml::table one = o;
      one.insert_or_assign(particleKey(d.id), true);
      one.insert_or_assign(particleKey(d.id, "amount"), 3.0);
      const Image img = renderWidget("filter", one, 320, 180, pal, 1000, 30, 3.0, nullptr, png);
      const double diff = imageDiff(img, base);
      if (!(diff > 0.005)) std::fprintf(stderr, "%s changed the picture by %.3f\n", d.id.c_str(), diff);
      CHECK(diff > 0.005);  // dust and embers are small: a little
    }
    // the real weather on the wallpaper: rain where the report says so, with nothing turned on by hand
    {
      Jobs jobs(1);
      WeatherService svc(jobs);
      WeatherReport r;
      r.state = WeatherReport::State::Ready;
      r.code = 63;  // moderate rain
      svc.setForTest("Quito", false, false, r);
      toml::table w = o;
      w.insert_or_assign("weather_fx", true);
      w.insert_or_assign("weather_location", "Quito");
      const Image wet = renderWidget("filter", w, 320, 180, pal, 1000, 30, 3.0, &svc, png);
      r.code = 0;  // clear: nothing over the picture
      svc.setForTest("Quito", false, false, r);
      const Image dry = renderWidget("filter", w, 320, 180, pal, 1000, 30, 3.0, &svc, png);
      std::fprintf(stderr, "weather: rain changes the picture by %.3f, a clear sky by %.3f\n", imageDiff(wet, base), imageDiff(dry, base));
      CHECK(imageDiff(wet, base) > 0.05 && imageDiff(dry, base) < 0.01);
    }
    // only below the line: the top as it was
    toml::table below = o;
    below.insert_or_assign("pt_snow", true);
    below.insert_or_assign("pt_snow_amount", 3.0);
    below.insert_or_assign("pt_snow_mask", "below");
    below.insert_or_assign("pt_snow_split", 0.5);
    const Image half = renderWidget("filter", below, 320, 180, pal, 1000, 30, 3.0, nullptr, png);
    double up = 0, down = 0;
    for (int y = 0; y < 180; ++y)
      for (int x = 0; x < 320; ++x)
        for (int k = 0; k < 3; ++k) {
          const size_t i = (static_cast<size_t>(y) * 320 + x) * 4 + k;
          const int d = std::abs(half.rgba[i] - base.rgba[i]);
          if (y < 80) up += d;
          if (y > 100) down += d;
        }
    CHECK(up < 1 && down > 100);

    // behind the subject, against a depth field: the left half at 0.5, the
    // right half at 0.95. Only what is nearer than the widget's plane hides
    // the particles, so at the plane 0.72 the left half is background and
    // keeps them all; at 0.3 it is subject too.
    std::vector<unsigned char> field(160 * 90);
    for (int y = 0; y < 90; ++y)
      for (int x = 0; x < 160; ++x) field[static_cast<size_t>(y) * 160 + x] = x < 80 ? 128 : 242;
    GLuint fieldTex = 0;
    glGenTextures(1, &fieldTex);
    glBindTexture(GL_TEXTURE_2D, fieldTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, 160, 90, 0, GL_RED, GL_UNSIGNED_BYTE, field.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    toml::table snow = o;
    snow.insert_or_assign("pt_snow", true);
    snow.insert_or_assign("pt_snow_amount", 3.0);
    // how much the snow shows on each side (the same particles every time: same seed, same ticks)
    auto sides = [&](const toml::table& opts, float level, double& left, double& right) {
      const Image img = renderWidget("filter", opts, 320, 180, pal, 1000, 30, 3.0, nullptr, png, 0, fieldTex, level);
      left = right = 0;
      for (int y = 0; y < 180; ++y)
        for (int x = 0; x < 320; ++x)
          for (int k = 0; k < 3; ++k) {
            const size_t i = (static_cast<size_t>(y) * 320 + x) * 4 + k;
            const int d = std::abs(img.rgba[i] - base.rgba[i]);
            if (x < 150) left += d;
            if (x > 170) right += d;
          }
    };
    double frontL = 0, frontR = 0, behindL = 0, behindR = 0, lowL = 0, lowR = 0;
    sides(snow, 0.72F, frontL, frontR);
    toml::table behind = snow;
    behind.insert_or_assign("pt_snow_behind", true);
    sides(behind, 0.72F, behindL, behindR);
    sides(behind, 0.30F, lowL, lowR);
    std::fprintf(stderr, "snow behind: front %.0f/%.0f, plane .72 %.0f/%.0f, plane .30 %.0f/%.0f\n", frontL, frontR, behindL,
                 behindR, lowL, lowR);
    CHECK(frontL > 1000 && frontR > 1000);
    CHECK(behindL > frontL * 0.97);   // the background beyond the plane hides none
    CHECK(behindR < frontR * 0.75);   // the subject hides the farther ones
    CHECK(lowL < behindL * 0.6);      // a farther plane: the left half is subject now
    glDeleteTextures(1, &fieldTex);

    // a painted mask with nothing painted yet: everywhere, not nowhere
    toml::table unpainted = snow;
    unpainted.insert_or_assign("pt_snow_mask", "paint1");
    double maskL = 0, maskR = 0;
    sides(unpainted, 0.72F, maskL, maskR);
    CHECK(maskL > frontL * 0.97 && maskR > frontR * 0.97);

    // moving wallpaper (video): particles and light effects still draw over a transparent surface
    {
      FilterWidget fw;
      WidgetConfig wcfg;
      wcfg.id = "filter";
      wcfg.type = "filter";
      wcfg.options.insert_or_assign("style", "custom");
      wcfg.options.insert_or_assign("pt_leaves", true);
      wcfg.options.insert_or_assign("pt_leaves_amount", 3.0);
      wcfg.options.insert_or_assign("fx_aurora", true);
      fw.configure(wcfg, pal);
      for (int k = 0; k < 20; ++k) {
        TickContext tc;
        tc.now = 100.0 + k / 30.0;
        tc.dt = 1.0 / 30.0;
        fw.tick(tc);
      }
      GLuint fbo = 0, tex = 0;
      glGenTextures(1, &tex);
      glBindTexture(GL_TEXTURE_2D, tex);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 320, 180, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
      glGenFramebuffers(1, &fbo);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
      glViewport(0, 0, 320, 180);
      glClearColor(0, 0, 0, 0);
      glClear(GL_COLOR_BUFFER_BIT);
      DrawContext dc;
      dc.w = 320;
      dc.h = 180;
      dc.outputW = 320;
      dc.outputH = 180;
      dc.scale = 1;
      dc.now = 101.0;
      dc.movingWallpaper = true;
      dc.wallpaper = (dir / "fake.mp4").string();
      fw.draw(dc);
      std::vector<std::uint8_t> px(320 * 180 * 4);
      glReadPixels(0, 0, 320, 180, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      glDeleteFramebuffers(1, &fbo);
      glDeleteTextures(1, &tex);
      size_t lit = 0, clear = 0;
      for (size_t i = 0; i < px.size(); i += 4) {
        if (px[i] > 10 || px[i + 1] > 10 || px[i + 2] > 10 || px[i + 3] > 10) ++lit;
        if (px[i + 3] < 200) ++clear;
      }
      std::fprintf(stderr, "moving overlay: lit=%zu clear=%zu\n", lit, clear);
      CHECK(lit > 500 && clear > 1000);  // drew leaves/aurora without covering the video opaquely

      // particles-only layer on a still wallpaper also stays transparent so multiple layers stack cleanly
      FilterWidget layer2;
      WidgetConfig wcfg2;
      wcfg2.id = "filter-2";
      wcfg2.type = "filter";
      wcfg2.options.insert_or_assign("style", "custom");
      wcfg2.options.insert_or_assign("pt_leaves", true);
      wcfg2.options.insert_or_assign("pt_leaves_amount", 3.0);
      layer2.configure(wcfg2, pal);
      for (int k = 0; k < 20; ++k) {
        TickContext tc;
        tc.now = 100.0 + k / 30.0;
        tc.dt = 1.0 / 30.0;
        layer2.tick(tc);
      }
      GLuint fbo2 = 0, tex2 = 0;
      glGenTextures(1, &tex2);
      glBindTexture(GL_TEXTURE_2D, tex2);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 320, 180, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
      glGenFramebuffers(1, &fbo2);
      glBindFramebuffer(GL_FRAMEBUFFER, fbo2);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex2, 0);
      glViewport(0, 0, 320, 180);
      glClearColor(0, 0, 0, 0);
      glClear(GL_COLOR_BUFFER_BIT);
      DrawContext dc2;
      dc2.w = 320;
      dc2.h = 180;
      dc2.outputW = 320;
      dc2.outputH = 180;
      dc2.scale = 1;
      dc2.now = 101.0;
      dc2.movingWallpaper = false;
      dc2.wallpaper = png;
      layer2.draw(dc2);
      std::vector<std::uint8_t> px2(320 * 180 * 4);
      glReadPixels(0, 0, 320, 180, GL_RGBA, GL_UNSIGNED_BYTE, px2.data());
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      glDeleteFramebuffers(1, &fbo2);
      glDeleteTextures(1, &tex2);
      size_t lit2 = 0, clear2 = 0;
      for (size_t i = 0; i < px2.size(); i += 4) {
        if (px2[i + 3] > 10) ++lit2;
        if (px2[i + 3] == 0) ++clear2;
      }
      CHECK(lit2 > 500 && clear2 > 30000);
    }
  } else {
    std::fputs("no surfaceless EGL: GL part skipped\n", stderr);
  }
  fs::remove_all(dir);
  return TEST_RESULT();
}

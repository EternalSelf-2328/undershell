// SPDX-License-Identifier: GPL-3.0-or-later
// The editor's inspector (the selected widget's options, edited live) and the
// gallery (add a widget). Everything writes through the config file, which
// stays the single source of truth; the in-memory options are updated at the
// same time so a change shows on the very next frame.
#include "app.hpp"
#include "schema.hpp"
#include "effects.hpp"
#include "filter.hpp"
#include "particles.hpp"
#include "themes.hpp"
#include "wallset.hpp"
#include "wallstore.hpp"
#include "wescene.hpp"
#include "notes.hpp"
#include "petframes.hpp"
#include "petlife.hpp"
#include "colorpick.hpp"
#include "textwidget.hpp"

#include <climits>
#include <cmath>
#include "clockparts.hpp"
#include "m3shapes.hpp"
#include "nowplaying.hpp"

#include <fontconfig/fontconfig.h>
#include <glib.h>
#include <linux/input-event-codes.h>
#include <cstring>
#include <array>
#include <filesystem>
#include <regex>
#include <xkbcommon/xkbcommon.h>

namespace undershell {

namespace {
namespace fs = std::filesystem;
constexpr float kPanelW = 320, kRowH = 30, kColorRowH = 54, kHeadH = 46, kFootH = 46, kLabelW = 134;
constexpr double kCoalesceProp = 1.0;

Color withAlphaC(Color c, float a) {
  c.a *= a;
  return c;
}

// the current value of an option as text, falling back to the schema default
std::string valueText(const toml::table& opts, const PropSpec& p) {
  const toml::node* n = opts.get(p.key);
  switch (p.kind) {
    case PropSpec::Enum:
    case PropSpec::Color:
    case PropSpec::Text:
    case PropSpec::Font: {
      const std::string v = n && n->is_string() ? n->value_or(p.defText) : p.defText;
      if (p.key == "grow") return visualizerGrowValue(opts["style"].value_or(std::string("bars")), v);
      if (p.key == "theme" && v == "none" && themeLibrary().defaultTheme().empty()) return "";
      return v.empty() ? p.defText : v;  // "" = the design default
    }
    case PropSpec::Bool: return (n && n->is_boolean() ? n->value_or(p.def != 0) : p.def != 0) ? "true" : "false";
    case PropSpec::Number: {
      double v = p.def;
      if (n) v = n->value_or(p.def);
      if (p.integer) return std::to_string(static_cast<long>(std::lround(v)));
  return p.step < 0.095 ? std::format("{:.2f}", v) : std::format("{:.1f}", v);  // as many decimals as a step has
    }
    case PropSpec::Action:
    case PropSpec::Element:
    case PropSpec::File:
    case PropSpec::Header: return {};
  }
  return {};
}

double numberOf(const toml::table& opts, const PropSpec& p) {
  const toml::node* n = opts.get(p.key);
  return n ? n->value_or(p.def) : p.def;
}

// stores a TOML-formatted value into an options table
void storeOption(toml::table& t, const std::string& key, const std::string& tomlValue) {
  if (!tomlValue.empty() && tomlValue.front() == '[') {  // an array (corner pin points)
    try {
      auto parsed = toml::parse("v = " + tomlValue);
      if (auto* a = parsed["v"].as_array()) t.insert_or_assign(key, *a);
    } catch (const std::exception&) {
    }
    return;
  }
  if (tomlValue.size() >= 2 && tomlValue.front() == '"') {
    try {
      auto parsed = toml::parse("v = " + tomlValue);
      if (const auto* s = parsed["v"].as_string()) {
        t.insert_or_assign(key, s->get());
        return;
      }
    } catch (const std::exception&) {
    }
    t.insert_or_assign(key, tomlValue.substr(1, tomlValue.size() - 2));
  } else if (tomlValue == "true" || tomlValue == "false") t.insert_or_assign(key, tomlValue == "true");
  else if (!tomlValue.empty()) {
    // inf, nan and out-of-range numbers are valid TOML: this runs inside a
    // libwayland callback, where an escaping exception ends the process
    try {
      if (tomlValue.find_first_of(".eE") != std::string::npos) t.insert_or_assign(key, std::stod(tomlValue));
      else t.insert_or_assign(key, static_cast<int64_t>(std::stoll(tomlValue)));
    } catch (const std::exception&) {
    }
  }
}

std::string formatNumber(const PropSpec& p, double v) {
  v = std::clamp(std::round((v - p.min) / p.step) * p.step + p.min, p.min, p.max);
  if (p.integer) return std::to_string(static_cast<long>(std::lround(v)));
  return p.step < 0.095 ? std::format("{:.2f}", v) : std::format("{:.1f}", v);  // as many decimals as a step has
}

// The inspector's rows for a widget: its type's options, and for a clock on
// an editable structure an "Elements" section: one row per element (show,
// order, open) and the open element's own options. `expanded` "*" opens all
// (used to find any key's default).
}  // namespace

// Whether an option does anything for the widget as it is now configured
// (its look, face, colour mode…): the inspector hides the rest.
bool optionApplies(const WidgetConfig& c, const std::string& key) {
  const toml::table& o = c.options;
  const std::string themeOpt = o["theme"].value_or(std::string{});
  const ThemeSpec* activeTheme = resolveActiveTheme(themeOpt);
  if (key == "theme") {
    auto& lib = themeLibrary();
    lib.refresh();
    if (!themeOpt.empty() && !(themeOpt == "none" && lib.defaultTheme().empty())) return true;
    for (const ThemeSpec& th : lib.all())
      if (themeSupportsWidget(th, c.type)) return true;
    return false;
  }
  const bool themeOverridesPalette = activeTheme && activeTheme->palette.mode == ThemePaletteMode::Override;
  const bool frameLook = c.type == "visualizer" && !(activeTheme && !activeTheme->visualizer.shader.empty()) &&
                         o["style"].value_or(std::string()) == "frame";
  const std::string mode = c.meshed ? "mesh" : c.pinned ? "pin" : o["warp"].value_or(std::string(warped(c) ? "tilt" : "none"));
  if (key.starts_with("scene_")) {
    if (c.type == "filter" || c.type == "scene" || c.type == "pet" ||
        (c.type == "visualizer" && o["style"].value_or(std::string()) == "frame"))
      return false;
    const auto mode = o["scene_motion"].value_or(std::string("none"));
    if (key == "scene_motion") return true;
    if (key == "scene_period") return mode == "loop";
    if (key == "scene_from" || key == "scene_until" || key == "scene_fade") return mode == "night";
    return mode != "none";
  }
  if (key == "warp") return !frameLook;  // a frame owns the whole screen
  if (key == "layer") return false;      // the Layers panel orders the widgets
  if (key == "rotation" && handPlaced(c)) return false;  // the points decide the shape
  if (key == "tilt_x" || key == "tilt_y" || key == "skew") return !frameLook && mode == "tilt";
  if (key == "perspective") return mode == "tilt" && (std::abs(c.tiltX) > 0.01 || std::abs(c.tiltY) > 0.01);  // only a tilt is seen in depth
  if (key == "muzzle_colors") return o["muzzle_style"].value_or(std::string("flash")) != "manga";  // ink is black and white
  if (key == "electric_colors" || key == "electric_glow") return o["electric_style"].value_or(std::string("flash")) != "manga";
  if (key == "tv_fit" || key == "tv_speed" || key == "tv_zap" || key == "tv_files") {  // only where your videos are
    const std::string m = o["tv_mode"].value_or(std::string("static"));
    return m == "media" || m == "channels";
  }
  if (key == "tv_static") return o["tv_mode"].value_or(std::string("static")) != "static";  // it is all snow already
  if (key == "fw_colors") return o["fw_style"].value_or(std::string("flash")) != "manga";
  if (key == "neon_font") return o["neon_shape"].value_or(std::string("text")) == "text";
  if (key == "ripple_colors") return o["ripple_style"].value_or(std::string("flash")) != "manga";
  if (key == "rain_lightning") return o["rain_kind"].value_or(std::string("rain")) == "rain";
  if (key == "lines_clear") return o["lines_form"].value_or(std::string("focus")) == "focus";
  if (key == "sfx_colors") return o["sfx_style"].value_or(std::string("comic")) != "manga";  // manga letters in black and white
  if (key.starts_with("mesh_")) {
    if (!c.meshed) return false;
    if (key == "mesh_amount") {
      const std::string preset = o["mesh_preset"].value_or(std::string("flat"));
      return preset != "flat" && preset != "custom";
    }
    return true;
  }
  auto in = [](const std::string& v, std::initializer_list<const char*> list) {
    for (const char* x : list)
      if (v == x) return true;
    return false;
  };
  if (c.type == "visualizer") {
    if (activeTheme && !activeTheme->visualizer.shader.empty()) {
      if (key == "depth_level") return o["depth"].value_or(true);
      return in(key, {"theme", "gain", "smoothing", "fps", "opacity", "rotation", "depth", "depth_level", "layer", "idle"});
    }
    const std::string look = o["style"].value_or(std::string("bars"));
    const bool own = in(look, {"halo", "vortex", "fire", "muzzle", "electric", "sfx", "speedlines", "rain", "ripples", "neon", "fireworks", "terminal", "tv",
                               "pond", "aura", "stars", "pixels", "life", "lava", "globe", "lasers", "bubbles"});  // the newer looks draw their own way
    const bool polar = in(look, {"radial", "orb", "spiral"});
    const bool linear = !own && !polar && look != "frame";
    const std::string mode = o["color_mode"].value_or(std::string("theme"));
    // the shared colours: every classic look, the halo and the vortex; the
    // fire, the muzzle flash and electricity only when set to the theme's
    // (electricity takes one colour); the other looks bring their own
    const bool manga = (look == "muzzle" ? o["muzzle_style"] : o["electric_style"]).value_or(std::string("flash")) == "manga";
    const bool shared = !own || in(look, {"halo", "vortex"}) ||
                        (look == "fire" && o["fire_colors"].value_or(std::string("fire")) == "theme") ||
                        (look == "muzzle" && !manga && o["muzzle_colors"].value_or(std::string("fire")) == "theme") ||
                        (look == "electric" && !manga && o["electric_colors"].value_or(std::string("blue")) == "theme");
    if (key == "color_mode") return shared;
    if (key == "color") return shared && mode != "theme";
    if (key == "color2") return shared && mode == "gradient" && look != "electric";
    if (in(key, {"bars", "glow", "idle_wave"})) return !own;
    // a bar's width and corners: the looks drawn in bars (the dots are discs)
    if (key == "thickness") return in(look, {"bars", "split", "dots", "segments", "frame", "radial"});
    if (key == "shape") return in(look, {"bars", "split", "segments", "frame", "radial"});
    // mirrored below a baseline at the bottom: not split nor the line, which float
    if (key == "reflection")
      return in(look, {"bars", "dots", "segments", "wave", "ribbon", "curtain"}) && o["grow"].value_or(std::string("up")) == "up";
    if (key == "halo_pulse" && look == "muzzle") return !manga;  // the ember is the realistic flash's
    // the perspective flattens the ring; shooting stars cross the sky; only the warp flies
    if (key == "pond_flatten") return o["pond_form"].value_or(std::string("ring")) == "ring";
    if (key == "stars_shooting") return o["stars_mode"].value_or(std::string("field")) == "field";
    if (key == "stars_speed") return o["stars_mode"].value_or(std::string("field")) == "warp";
    // the word's size and font, once there is a word
    if (in(key, {"pixels_text_size", "pixels_font"})) return !o["pixels_text"].value_or(std::string{}).empty();
    if (in(key, {"grow", "mirror"})) return linear;
    if (key == "segments") return look == "segments";
    if (key == "peaks") return in(look, {"bars", "segments", "frame"});
    if (key == "spin") return polar;
    if (key == "rotation") return look != "frame";
    if (key == "depth_level") return o["depth"].value_or(true);
    return true;
  }
  if (c.type == "clock") {
    if (activeTheme && activeTheme->clock.dial.valid()) {
      if (key == "seconds") return activeTheme->clock.secondHand.valid();
      if (key == "depth_level") return o["depth"].value_or(true);
      return in(key, {"theme", "seconds", "opacity", "rotation", "depth", "depth_level", "layer"});
    }
    const bool themedBg = activeTheme && themeHasBackdropFor(*activeTheme, "clock");
    if (themedBg && in(key, {"plate", "plate_color", "plate_opacity", "plate_radius"})) return false;
    if (themeOverridesPalette && key == "colors_from") return false;
    const std::string face = o["face"].value_or(std::string("digital"));
    // the date strip under the face takes the accent, the ink and the words
    const bool strip = face != "stacked" && face != "medieval" && o["date"].value_or(std::string("inline")) != "none";
    // an editable structure paints its parts in the colours they name
    const ClockStructure* cs = clockStructure(face);
    auto partsIn = [&](const char* colour) {
      if (cs)
        for (const auto& e : clockElements(o, *cs))
          if (e.show && e.color == colour) return true;
      return false;
    };
    const bool hasOrnament = o["ornament"].value_or(std::string("none")) != "none";
    const bool cultural = in(face, {"chinese", "japanese", "korean", "medieval", "islamic", "egyptian", "greek", "roman"});
    const bool accented = strip || hasOrnament || cultural || face == "flip" || partsIn("accent") || (!cs && face != "bighour");  // flip's cards are edged in it
    const std::string accentVal = o["accent"].value_or(std::string("primary"));
    const bool inkNeeded = !cs || strip || hasOrnament || partsIn("ink") || (accented && accentVal == "mono");
    if (key == "ornament_layout" || key == "ornament_scale" || key == "ornament_thickness" || key == "ornament_color")
      return hasOrnament;
    if (key == "ornament_detail") return hasOrnament || cultural;
    if (key == "date") return face != "stacked" && face != "medieval";
    if (key == "date_position") return strip;
    const bool hasText = face != "analog" || strip;
    if (key == "font" || key == "font_weight" || key == "italic" || key == "letter_spacing" || key == "shadow")
      return hasText;
    if (key == "shadow_color") return hasText && o["shadow"].value_or(0.0) > 0.001;
    if (key == "plate_color" || key == "plate_opacity" || key == "plate_radius")
      return o["plate"].value_or(std::string("none")) != "none";
    if (key == "colon_style") return !in(face, {"analog", "roman", "column", "japanese", "bighour"});
    if (key == "leading_zero") return !in(face, {"analog", "roman", "flip"});
    if (key == "seconds")
      return in(face, {"bighour", "column", "digital", "flip", "grand", "minimal", "metal", "stacked", "goodnight",
                       "chinese", "japanese", "korean", "medieval", "islamic", "egyptian", "greek"});
    if (key == "clock_24h") return face != "analog" && face != "roman";
    if (key == "accent") return accented;
    if (key == "accent_color") return accented && accentVal == "custom";
    if (key == "ink") return inkNeeded;
    if (key == "language") return strip || in(face, {"bighour", "metal", "stacked", "goodnight", "medieval"});  // weekdays, months, greetings
    if (key == "weather") return face == "metal";
    if (key == "fahrenheit") return face == "metal" && o["weather"].value_or(true);
    if (key == "depth_level") return o["depth"].value_or(true);
    return true;
  }
  if (c.type == "filter") {
    const FilterConfig f = FilterConfig::fromTable(o);
    if (key == "tint") return f.tintAmount > 0;
    if (key == "dark" || key == "light") return f.duotone;
    if (key == "weather_location") return o["weather_fx"].value_or(false);
    if (key == "depth_level") {  // the plane cuts the picture ("Background only"), and splits subject from background
      if (o["depth"].value_or(false)) return true;  // for particles behind it and effects on either side
      for (const auto& [k, v] : o) {
        const std::string_view key2 = k.str();
        if (key2.starts_with("pt_") && key2.ends_with("_behind") && v.value_or(false) &&
            o[key2.substr(0, key2.size() - 7)].value_or(false))
          return true;
        if (key2.starts_with("fx_") && key2.ends_with("_mask") && o[key2.substr(0, key2.size() - 5)].value_or(false)) {
          const std::string m = v.value_or(std::string());
          if (m == "background" || m == "subject") return true;
        }
      }
      return false;
    }
    return true;
  }
  if (c.type == "weather") {
    if (activeTheme && themeHasBackdropFor(*activeTheme, "weather") && key == "plate") return false;
    if (themeOverridesPalette && key == "colors_from") return false;
    if (key == "place") return o["layout"].value_or(std::string("now")) == "now" || o["layout"].value_or(std::string("now")) == "card";
    if (key == "depth_level") return o["depth"].value_or(true);
    return true;
  }
  if (c.type == "pet") {
    const bool themedPet = activeTheme && activeTheme->pet.valid();
    if (key == "theme_speech") return themedPet && activeTheme->pet.speech.enabled;
    if (themedPet) {
      if (key == "notify_ignore" || key == "bubble_seconds") return o["notify"].value_or(std::string("title")) != "off";
      return in(key, {"theme", "theme_speech", "interact", "notify", "notify_ignore", "bubble_seconds",
                      "greet", "battery", "hourly", "breaks", "opacity", "layer"});
    }
    const PetKind kind = petKind(o["species"].value_or(std::string("sprout")));
    const bool sprout = kind == PetKind::Sprout;
    if (key == "color" || key == "sprout" || key == "colors_from") return sprout;
    if (sprout && (key == "variant" || key == "paint" || key.ends_with("_color"))) return false;
    if (key == "variant") return o["paint"].value_or(std::string("variant")) == "variant";
    // painted frames: only a species that has them in some style shows the choice
    const std::string id = o["species"].value_or(std::string("sprout"));
    const bool painted = isRigPet(kind) && (frameAtlas(id, FrameStyle::Chibi) || frameAtlas(id, FrameStyle::Pixel));
    if (key == "art") return painted;
    // your own colours, part by part; a drawn or painted companion has two to move (its main and second colour)
    if (key.ends_with("_color"))
      return o["paint"].value_or(std::string("variant")) == "custom" && ((isRigPet(kind) && !painted) || key == "body_color" || key == "mark_color");
    if (key == "notify_ignore" || key == "bubble_seconds") return o["notify"].value_or(std::string("title")) != "off";
    return true;
  }
  if (c.type == "activity") {
    if (activeTheme && themeHasBackdropFor(*activeTheme, "activity") && key == "plate") return false;
    if (themeOverridesPalette && key == "colors_from") return false;
    if (key == "depth_level") return o["depth"].value_or(true);
    return true;
  }
  if (c.type == "system") {
    if (activeTheme && themeHasBackdropFor(*activeTheme, "system") && key == "plate") return false;
    if (themeOverridesPalette && key == "colors_from") return false;
    if (key == "fahrenheit") return o["show_temp"].value_or(true);
    if (key == "disk_path") return o["show_disk"].value_or(false);
    if (key == "depth_level") return o["depth"].value_or(true);
    return true;
  }
  if (c.type == "notes") {
    const bool themedBg = activeTheme && themeHasBackdropFor(*activeTheme, "notes");
    if (themedBg && (key == "plate" || key == "paper")) return false;
    if (themeOverridesPalette && key == "colors_from") return false;
    if (key == "paper") return o["plate"].value_or(std::string("paper")) == "paper";
    if (key == "depth_level") return o["depth"].value_or(true);
    return true;
  }
  if (c.type == "calendar") {
    if (activeTheme && themeHasBackdropFor(*activeTheme, "calendar") && key == "plate") return false;
    if (themeOverridesPalette && key == "colors_from") return false;
    if (key == "week_numbers") return o["layout"].value_or(std::string("month")) == "month";
    if (key == "agenda_days") return o["layout"].value_or(std::string("month")) == "agenda";
    if (key == "first_day" || key == "weekends") {
      const std::string l = o["layout"].value_or(std::string("month"));
      return l != "day" && l != "agenda";
    }
    if (key == "depth_level") return o["depth"].value_or(true);
    return true;
  }
  if (c.type == "lyrics" && key == "transition") return o["layout"].value_or(std::string("lines")) == "line";
  if (c.type == "text" || c.type == "lyrics") {
    if (key == "data_key") return !o["data_file"].value_or(std::string()).empty();
    const TextConfig t = TextConfig::fromTable(o);  // what its style leaves out counts too
    if (key == "color") return t.fill == "solid" || t.fill == "gradient";
    if (key == "color2" || key == "angle") return t.fill == "gradient";
    if (key == "outline_color") return t.outline > 0;
    if (key == "shadow_color") return t.shadow > 0;
    if (key == "glow_color") return t.glow > 0 || t.react == "glow";
    if (key == "extrude_color" || key == "extrude_angle") return t.extrude > 0;
    if (key == "speed") return t.animation != "none" || t.fill == "rainbow";
    if (key == "depth_level") return o["depth"].value_or(true);
    return true;
  }
  if (c.type == "diorama") {
    if (key == "weather_location") return o["style"].value_or(std::string("aquarium")) == "rainy_room";
    if (key == "depth_level") return o["depth"].value_or(true);
    return true;
  }
  if (c.type == "image") {
    if (key == "photo_interval") return !o["photo_folder"].value_or(std::string()).empty();
    if (key == "corner") return o["cut"].value_or(std::string("none")) == "none";
    if (key == "outline_color") return o["outline"].value_or(0.0) > 0 || o["outline"].value_or(int64_t{0}) > 0;
    if (key == "depth_level") return o["depth"].value_or(true);
    return true;
  }
  if (c.type == "shape") {
    const std::string shape = o["shape"].value_or(std::string("rect"));
    const std::string fill = o["fill"].value_or(std::string("solid"));
    if (key == "sides") return shape == "polygon" || shape == "star";
    if (key == "sharpness") return shape == "star";
    if (key == "corner") return in(shape, {"rect", "triangle", "polygon", "star", "line"});
    if (key == "thickness") return shape == "ring" || shape == "line";
    if (key == "arc") return shape == "ring";
    if (key == "wallpaper_feather") return fill == "wallpaper_clone";
    if (fill == "wallpaper_clone" &&
        in(key, {"depth", "depth_level", "stroke", "stroke_color", "glow", "shadow", "react", "spin", "color", "colors_from"}))
      return false;
    if (key == "color") return fill != "none" || o["glow"].value_or(0.0) > 0;
    if (key == "color2") return fill == "gradient" || fill == "radial";
    if (key == "angle") return fill == "gradient";
    if (key == "stroke_color") return o["stroke"].value_or(0.0) > 0 || o["stroke"].value_or(int64_t{0}) > 0;
    if (key == "depth_level") return o["depth"].value_or(true);
    return true;
  }
  if (c.type == "now_playing") {
    const std::string layout = o["layout"].value_or(std::string("sheet"));
    // a cover of one's own: how it is used, once there is one
    if (key == "cover_file_use" || key == "cover_file_motion")
      return layout != "text" && o["show_cover"].value_or(true) && !o["cover_file"].value_or(std::string()).empty();
    // the text layout is the track and nothing else: its fonts, the artist's
    // share of it, where it sits, and the plate
    if (in(key, {"text_form", "text_align", "text_valign", "text_overflow"})) return layout == "text";
    if (key == "text_scroll_speed") {
      if (layout != "text") return false;
      const std::string ov = c.options["text_overflow"].value_or(std::string("fit"));
      return in(ov, {"marquee", "bounce", "slide", "wave"});
    }
    // the album's colour tints the plate, the rail, the play button and the sheet's lyrics and spectrum
    if (key == "accent_source") {
      if (layout == "poster" || o["plate"].value_or(std::string("cover")) == "cover") return true;
      if (layout == "text") return false;
      return o["show_rail"].value_or(true) || o["show_transport"].value_or(true) ||
             (layout == "sheet" && (o["show_lyrics"].value_or(true) || o["show_viz"].value_or(true))) || layout == "cyber";
    }
    if (layout == "text") {
      const bool animOverflow = o["text_overflow"].value_or(std::string("fit")) != "fit" &&
                                o["text_overflow"].value_or(std::string("fit")) != "clip";
      const bool themedBg = activeTheme && themeHasBackdropFor(*activeTheme, "now_playing");
      return in(key, {"theme", "layout", "plate", "show_artist", "title_font", "artist_font", "artist_size", "accent_source", "ink",
                      "opacity", "rotation", "depth", "depth_level", "layer", "fps"}) &&
             (!themedBg || key != "plate") &&
             (key != "fps" || animOverflow) &&
             (key != "depth_level" || o["depth"].value_or(true)) &&
             (!in(key, {"artist_size", "artist_font"}) || o["show_artist"].value_or(true));
    }
    // only the sheet has a column beside the sleeve; the cyber console puts
    // the spectrum on its foot instead, as a data stream
    if (key == "show_lyrics") return layout == "sheet";
    if (key == "show_viz") return in(layout, {"sheet", "cyber"});
    if (key == "viz") return in(layout, {"sheet", "cyber"}) && o["show_viz"].value_or(true);
    if (key == "lyrics_style") return layout == "sheet" && o["show_lyrics"].value_or(true);
    if (key == "show_cover") return !in(layout, {"poster", "cassette"});  // they wear their own artwork/chrome
    if (key == "show_open") return in(layout, {"sheet", "cyber"});
    if (key == "show_pulse") return in(layout, {"sheet", "portrait", "cyber"}) && o["show_cover"].value_or(true);

    if (key == "rail_style") return o["show_rail"].value_or(true);
    if (in(key, {"artist_size", "artist_font"})) return o["show_artist"].value_or(true);
    if (in(key, {"time_size", "time_font"})) return o["show_time"].value_or(true);
    // the record is a disc and the poster is the whole card: neither is cut to a shape
    if (key == "cover_shape") return !in(layout, {"vinyl", "poster", "cassette", "pill"}) && o["show_cover"].value_or(true);
    if (key == "plate")
      return !(activeTheme && themeHasBackdropFor(*activeTheme, "now_playing")) && !in(layout, {"poster", "cyber", "cassette"});  // they wear their own
    if (key == "depth_level") return o["depth"].value_or(true);
    return true;
  }
  if (key == "depth_level") return o["depth"].value_or(true);
  return true;
}

namespace {


// A list of paths as the inspector shows it: one row per entry, named by its
// file (a folder ends in "/"), or a hint when the list is empty.
std::vector<std::string> pathList(const toml::table& opts, const std::string& key) {
  std::vector<std::string> out;
  if (const toml::array* a = opts[key].as_array()) {
    for (auto&& n : *a)
      if (auto v = n.value<std::string>(); v && !v->empty()) out.push_back(*v);
  } else if (auto v = opts[key].value<std::string>(); v && !v->empty()) {
    out.push_back(*v);
  }
  return out;
}

// paths back to a TOML array, on one line: ["~/Videos/a.mp4", "~/GIFs/"]
std::string pathsText(const std::vector<std::string>& paths) {
  std::string out = "[";
  for (const std::string& p : paths) {
    out += out.size() > 1 ? ", \"" : "\"";
    for (unsigned char c : p) {
      if (c == '"' || c == '\\') out += '\\', out += static_cast<char>(c);
      else if (c < 0x20 || c == 0x7f) out += std::format("\\u{:04X}", c);
      else out += static_cast<char>(c);
    }
    out += '"';
  }
  return out + "]";
}

std::vector<PropSpec> fileRows(const toml::table& opts, const std::string& key, const char* emptyEn, const char* emptyEs) {
  std::vector<PropSpec> rows;
  const std::vector<std::string> paths = pathList(opts, key);
  for (size_t i = 0; i < paths.size(); ++i) {
    const fs::path p = expandHome(paths[i]);
    std::error_code ec;
    const bool folder = fs::is_directory(p, ec);
    std::string name = (p.has_filename() ? p.filename() : p.parent_path().filename()).string();
    if (folder) name += "/";
    PropSpec r;
    r.kind = PropSpec::File;
    r.key = key;
    r.defText = paths[i];
    r.def = static_cast<double>(i);
    r.labelEn = r.labelEs = name;
    if (!fs::exists(p, ec)) {
      r.labelEn += "  (missing)";
      r.labelEs += "  (no existe)";
    }
    rows.push_back(std::move(r));
  }
  if (rows.empty()) {
    PropSpec r;
    r.kind = PropSpec::File;
    r.key = key;
    r.def = -1;
    r.labelEn = emptyEn;
    r.labelEs = emptyEs;
    rows.push_back(std::move(r));
  }
  return rows;
}

std::vector<PropSpec> inspectorRowsOwn(const Widget& w, const std::string& expanded);

// a widget's own rows, then its animated effects (the wallpaper widget
// places its own, near the top)
// a Wallpaper Engine scene: the properties its author offers, as rows
std::vector<PropSpec> sceneRows(const Widget& w) {
  using K = PropSpec::Kind;
  std::vector<PropSpec> rows;
  const WeProject* p = weProjectCached(w.cfg.options["scene"].value_or(std::string()));
  if (!p || p->props.empty()) return rows;
  PropSpec head;
  head.kind = K::Header;
  head.key = "_scene_props";
  head.labelEn = "The scene's properties";
  head.labelEs = "Propiedades de la escena";
  rows.push_back(head);
  for (const WeProperty& wp : p->props) {
    PropSpec r;
    r.key = wp.key;
    r.labelEn = r.labelEs = wp.label;
    if (wp.type == "bool") {
      r.kind = K::Bool, r.min = 0, r.max = 1, r.step = 1, r.def = wp.value == "true" ? 1 : 0;
    } else if (wp.type == "slider") {
      r.kind = K::Number, r.min = wp.min, r.max = wp.max, r.step = wp.step;
      r.def = std::clamp(std::atof(wp.value.c_str()), wp.min, wp.max);
    } else if (wp.type == "combo") {
      r.kind = K::Enum;
      for (const auto& [v, l] : wp.options) r.options.push_back(v), r.optionNames.emplace_back(l, l);
      r.defText = wp.value;
    } else {  // a colour: its default as #rrggbb
      r.kind = K::Color;
      float c[3] = {1, 1, 1};
      std::sscanf(wp.value.c_str(), "%f %f %f", &c[0], &c[1], &c[2]);
      r.defText = std::format("#{:02x}{:02x}{:02x}", std::clamp(static_cast<int>(c[0] * 255), 0, 255),
                              std::clamp(static_cast<int>(c[1] * 255), 0, 255), std::clamp(static_cast<int>(c[2] * 255), 0, 255));
    }
    rows.push_back(std::move(r));
  }
  return rows;
}

std::vector<PropSpec> inspectorRows(const Widget& w, const std::string& expanded) {
  std::vector<PropSpec> s = inspectorRowsOwn(w, expanded);
  if (w.cfg.type == "scene") {
    const std::vector<PropSpec> props = sceneRows(w);
    s.insert(s.end(), props.begin(), props.end());
  }
  if (w.cfg.type != "filter") {
    std::vector<PropSpec> fx = effectRows(w.cfg.options, expanded == "*", true);
    s.insert(s.end(), fx.begin(), fx.end());
  }
  return s;
}

std::vector<PropSpec> inspectorRowsOwn(const Widget& w, const std::string& expanded) {
  using K = PropSpec::Kind;
  std::vector<PropSpec> s;
  std::vector<PropSpec> all = schemaFor(w.cfg.type);
  if (w.cfg.type == "text" || w.cfg.type == "lyrics" || w.cfg.type == "filter") {
    // a key the block leaves out shows its style's value
    const std::string styleName =
        w.cfg.options["style"].value_or(std::string(w.cfg.type == "filter" ? "warm" : "plain"));
    const auto& preset = w.cfg.type == "filter" ? FilterWidget::preset(styleName) : TextWidget::preset(styleName);
    for (auto& p : all)
      if (auto it = preset.find(p.key); it != preset.end()) {
        const std::string& v = it->second;
        if (p.kind == K::Number) p.def = std::atof(v.c_str());
        else if (p.kind == K::Bool) p.def = v == "true" ? 1 : 0;
        else if (v.size() >= 2) p.defText = v.substr(1, v.size() - 2);
      }
  }
  if (w.cfg.type == "shape") {
    using K = PropSpec::Kind;
    all.insert(all.begin() + 1, {K::Action, "_browse_shapes", "Browse shapes…", "Ver formas…"});
    if (w.cfg.options["fill"].value_or(std::string()) == "wallpaper_clone") {
      const bool chosen = ShapeConfig::fromTable(w.cfg.options).wallpaperSample.has_value();
      const auto fill = std::ranges::find(all, "fill", &PropSpec::key);
      all.insert(fill + 1, {K::Action, "_wallpaper_sample", chosen ? "Change source area…" : "Choose source area…",
                            chosen ? "Cambiar zona de origen…" : "Elegir zona de origen…"});
    }
  }
  if (w.cfg.type == "visualizer")
    for (auto& p : all)
      if (p.key == "grow") p = visualizerGrowProperty(w.cfg.options["style"].value_or(std::string("bars")));
  // shape, for every widget: a mode, then that mode's own controls
  all.push_back({K::Enum, "warp", "Mode", "Modo", {"none", "tilt", "pin", "mesh"}, 0, 0, 0, 0, "none"});
  all.push_back({K::Number, "tilt_x", "Lean back °", "Inclinar atrás °", {}, -70, 70, 0.5, 0});
  all.push_back({K::Number, "tilt_y", "Lean sideways °", "Inclinar de lado °", {}, -70, 70, 0.5, 0});
  all.push_back({K::Number, "skew", "Skew °", "Sesgo °", {}, -60, 60, 0.5, 0});
  all.push_back({K::Number, "perspective", "Distance", "Distancia", {}, 1.2, 20, 0.1, 2.5});
  all.push_back({K::Enum, "mesh_preset", "Base shape", "Forma base", {"flat", "arc", "bulge", "flag", "cylinder", "wave"}, 0, 0, 0,
                 0, "flat"});
  all.push_back({K::Number, "mesh_amount", "Curvature", "Curvatura", {}, -100, 100, 1, 40, "", true});
  all.push_back({K::Enum, "mesh_grid", "Points", "Puntos", {"3", "4", "5"}, 0, 0, 0, 0, "3"});
  all.push_back({K::Enum, "mesh_between", "Between points", "Entre puntos", {"smooth", "straight"}, 0, 0, 0, 0, "smooth"});
  all.push_back({K::Action, "mesh_reset", "Reset mesh", "Restablecer malla"});
  if (w.cfg.type == "pet") {
    // its variants are its species' own; your own colours start from the variant's
    const PetKind kind = petKind(w.cfg.options["species"].value_or(std::string("sprout")));
    const std::string id = w.cfg.options["species"].value_or(std::string("sprout"));
    const FrameStyle style = w.cfg.options["art"].value_or(std::string("chibi")) == "pixel" ? FrameStyle::Pixel : FrameStyle::Chibi;
    // painted frames are tinted like the drawn ones, so they share the drawn ones' variants
    const RigKind* rig = rigKind(kind) && !frameAtlasOrOther(id, style) ? rigKind(kind) : nullptr;
    const std::vector<RigPreset>& presets = rig ? rig->presets : classicTints();
    const std::string chosen = w.cfg.options["variant"].value_or(std::string());
    const RigPreset* base = &presets.front();
    for (const RigPreset& v : presets)
      if (v.id == chosen) base = &v;
    for (auto& p : all) {
      if (p.key == "variant") {
        p.options.clear(), p.optionNames.clear();
        for (const RigPreset& v : presets) p.options.emplace_back(v.id), p.optionNames.emplace_back(std::string(v.en), std::string(v.es));
        p.defText = std::string(presets.front().id);
      }
      const Color* slot = p.key == "body_color" ? &base->palette.body : p.key == "belly_color" ? &base->palette.belly : p.key == "mark_color" ? &base->palette.mark
                        : p.key == "eye_color" ? &base->palette.eyes : p.key == "detail_color" ? &base->palette.extra : nullptr;
      if (slot && rig) p.defText = toHex(*slot);
    }
  }
  for (auto& p : all) {
    if (p.key != "theme") continue;
    auto& lib = themeLibrary();
    lib.refresh();
    p.kind = K::Enum;
    p.options.clear();
    p.optionNames.clear();
    const std::string& defId = lib.defaultTheme();
    const std::string curId = w.cfg.options["theme"].value_or(std::string{});
    p.options.emplace_back("");
    if (defId.empty()) {
      p.optionNames.emplace_back("Native", "Nativo");
    } else {
      const ThemeSpec* defTh = lib.findValid(defId);
      const auto defLbl = defTh ? themeLabelForWidget(*defTh, w.cfg.type) : std::pair<std::string, std::string>{defId, defId};
      p.optionNames.emplace_back("Global (" + defLbl.first + ")", "Global (" + defLbl.second + ")");
      p.options.emplace_back("none");
      p.optionNames.emplace_back("Native", "Nativo");
    }
    for (const ThemeSpec& th : lib.all()) {
      const bool supports = themeSupportsWidget(th, w.cfg.type);
      const bool selected = (curId == th.id);
      if (!supports && !selected) continue;
      p.options.push_back(th.id);
      const std::string why = lib.brokenWhy(th);
      if (why.empty()) {
        const auto lbl = themeLabelForWidget(th, w.cfg.type);
        p.optionNames.push_back(lbl);
      } else {
        p.optionNames.emplace_back(th.name + " (error)", th.nameEs + " (error)");
      }
    }
    p.defText = "";
  }
  for (const PropSpec& p : layerMotionProperties()) all.push_back(p);
  for (const auto& p : all)
    if (expanded == "*" || optionApplies(w.cfg, p.key)) s.push_back(p);
  const ThemeSpec* activeTheme = resolveActiveTheme(w.cfg.options["theme"].value_or(std::string{}));
  const bool themedViz = w.cfg.type == "visualizer" && activeTheme && !activeTheme->visualizer.shader.empty();
  const std::string look =
      (w.cfg.type == "visualizer" && !themedViz) ? w.cfg.options["style"].value_or(std::string()) : std::string();
  if (w.cfg.type == "notes") {
    // write on it, or open its file in a text editor
    s.insert(s.begin(), PropSpec{K::Action, "_note", "Write on it", "Escribir en la nota", {"write", "open"}});
  }
  if (w.cfg.type == "text") {
    const auto file = w.cfg.options["data_file"].value_or(std::string());
    PropSpec pick{K::Action, "data_file", file.empty() ? "Choose data file…" : "Change data file…",
                                          file.empty() ? "Elegir archivo de datos…" : "Cambiar archivo de datos…"};
    PropSpec name{K::File, "data_file", "Text or JSON · reloads on change", "Texto o JSON · se actualiza al cambiar"};
    name.def = file.empty() ? -1 : 0;
    name.defText = file;
    if (!file.empty()) {
      const fs::path path = expandHome(file);
      std::error_code ec;
      name.labelEn = name.labelEs = path.filename().string();
      if (!fs::is_regular_file(path, ec)) {
        name.labelEn += " (unavailable)";
        name.labelEs += " (no disponible)";
      }
    }
    s.insert(s.begin(), {pick, name});
    const auto content = w.cfg.options["text"].value_or(std::string("undershell"));
    if (!file.empty() && content.find("{data}") == std::string::npos)
      s.insert(s.begin() + 2, PropSpec{K::Action, "_insert_data", "Insert data into text", "Insertar dato en el texto"});
  }
  if (w.cfg.type == "image") {
    // the picture: a button that opens the desktop's chooser, then its name (× takes it out)
    const std::string file = w.cfg.options["file"].value_or(std::string());
    PropSpec pick{K::Action, "file", "Choose a single image…", "Elegir una sola imagen…"};
    PropSpec name;
    name.kind = K::File;
    name.key = "file";
    name.def = file.empty() ? -1 : 0;
    name.defText = file;
    std::error_code ec;
    const fs::path p = expandHome(file);
    name.labelEn = file.empty() ? "PNG, JPG, GIF, WebP, APNG or a video" : p.filename().string();
    name.labelEs = file.empty() ? "PNG, JPG, GIF, WebP, APNG o un video" : p.filename().string();
    if (!file.empty() && !fs::exists(p, ec)) name.labelEn += "  (missing)", name.labelEs += "  (no existe)";
    const std::string folder = w.cfg.options["photo_folder"].value_or(std::string());
    PropSpec pickFolder{K::Action, "photo_folder", folder.empty() ? "Start a slideshow…" : "Change slideshow folder…",
                                                 folder.empty() ? "Iniciar pase de fotos…" : "Cambiar carpeta del pase…"};
    PropSpec folderName;
    folderName.kind = K::File;
    folderName.key = "photo_folder";
    folderName.def = folder.empty() ? -1 : 0;
    folderName.defText = folder;
    const fs::path dir = fs::path(expandHome(folder)).lexically_normal();
    const auto basename = dir.filename().empty() ? dir.parent_path().filename().string() : dir.filename().string();
    folderName.labelEn = folder.empty() ? "Shows the folder's photos in order" : basename + " · slideshow";
    folderName.labelEs = folder.empty() ? "Muestra en orden las fotos de una carpeta" : basename + " · pase de fotos";
    if (!folder.empty() && !fs::is_directory(dir, ec)) {
      folderName.labelEn = basename + " · folder unavailable";
      folderName.labelEs = basename + " · carpeta no disponible";
    }
    s.insert(s.begin(), {pick, name, pickFolder, folderName});
  }
  if (w.cfg.type == "now_playing" && w.cfg.options["layout"].value_or(std::string("sheet")) != "text" &&
      w.cfg.options["show_cover"].value_or(true)) {
    // a cover of one's own (a GIF, a video, a picture): the chooser, then its name (× takes it out)
    const std::string file = w.cfg.options["cover_file"].value_or(std::string());
    PropSpec pick{K::Action, "cover_file", "Choose a cover (GIF, video)…", "Elegir portada (GIF, video)…"};
    pick.indent = true;
    PropSpec name;
    name.kind = K::File;
    name.key = "cover_file";
    name.def = file.empty() ? -1 : 0;
    name.defText = file;
    name.indent = true;
    std::error_code ec;
    const fs::path p = expandHome(file);
    name.labelEn = file.empty() ? "The song's artwork" : p.filename().string();
    name.labelEs = file.empty() ? "La carátula de la canción" : p.filename().string();
    if (!file.empty() && !fs::exists(p, ec)) name.labelEn += "  (missing)", name.labelEs += "  (no existe)";
    auto at = std::find_if(s.begin(), s.end(), [](const PropSpec& r) { return r.key == "show_cover"; });
    if (at != s.end()) s.insert(at + 1, {pick, name});
  }
  auto afterStyle = [&] {
    auto it = std::find_if(s.begin(), s.end(), [](const PropSpec& r) { return r.key == "style"; });
    if (it != s.end()) return it + 1;
    auto th = std::find_if(s.begin(), s.end(), [](const PropSpec& r) { return r.key == "theme"; });
    return th != s.end() ? th + 1 : s.begin();
  };
  if (w.cfg.type == "visualizer") {
    // with nothing playing: follow [general] idle, or its own choice
    std::vector<PropSpec> idle = {
        {K::Enum, "idle", "With no music", "Sin música", {"auto", "show", "hide", "demo"}, 0, 0, 0, 0, "auto"}};
    s.insert(afterStyle(), idle.begin(), idle.end());
  }
  if (look == "fire") {
    std::vector<PropSpec> f = {
        {K::Enum, "fire_shape", "Shape", "Forma", {"bonfire", "wall"}, 0, 0, 0, 0, "bonfire"},
        {K::Enum, "fire_colors", "Colours", "Colores", {"fire", "theme"}, 0, 0, 0, 0, "fire"},
        {K::Number, "fire_height", "Height", "Altura", {}, 0.1, 1, 0.05, 0.6},
        {K::Number, "fire_turbulence", "Turbulence", "Turbulencia", {}, 0, 1, 0.05, 0.55},
        {K::Number, "fire_spectrum", "Spectrum shape", "Forma del espectro", {}, 0, 1, 0.05, 0.5},
        {K::Number, "fire_sparks", "Sparks", "Chispas", {}, 0, 1, 0.05, 0.6},
        {K::Number, "fire_speed", "Speed", "Velocidad", {}, 0.1, 3, 0.05, 1},
        {K::Number, "halo_pulse", "Pulse (groove)", "Pulso (ritmo)", {}, 0, 1, 0.05, 0.7},
        {K::Number, "halo_breathe", "Breathing", "Respiración", {}, 0, 1, 0.05, 0.6},
        {K::Number, "halo_hits", "Beat flare", "Llamarada", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "muzzle") {
    std::vector<PropSpec> m = {
        {K::Enum, "muzzle_style", "Drawn as", "Dibujo", {"flash", "manga"}, 0, 0, 0, 0, "flash"},
        {K::Enum, "muzzle_colors", "Colours", "Colores", {"fire", "theme"}, 0, 0, 0, 0, "fire"},
        {K::Number, "muzzle_length", "Reach", "Alcance", {}, 0.3, 1, 0.05, 0.85},
        {K::Number, "muzzle_spikes", "Side spikes", "Puntas laterales", {}, 0, 6, 1, 4, "", true},
        {K::Number, "muzzle_sparks", "Sparks", "Chispas", {}, 0, 1, 0.05, 0.6},
        {K::Number, "muzzle_smoke", "Smoke", "Humo", {}, 0, 1, 0.05, 0.5},
        {K::Number, "halo_pulse", "Ember (groove)", "Brasa (ritmo)", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), m.begin(), m.end());
  }
  if (look == "tv") {
    std::vector<PropSpec> f = {
        {K::Enum, "tv_mode", "Shows", "Muestra", {"static", "colorbars", "nosignal", "media", "channels"}, 0, 0, 0, 0, "static"},
        {K::Action, "tv_files", "+ Files", "+ Archivos", {"files", "folder"}},
        {K::Number, "tv_glitch", "Beat interference", "Ruido al golpe", {}, 0, 1, 0.05, 0.6},
        {K::Number, "tv_speed", "Speed with music", "Velocidad al ritmo", {}, 0, 1, 0.05, 0.5},
        {K::Number, "tv_zap", "Channel changes", "Cambio de canal", {}, 0, 1, 0.05, 0.5},
        {K::Number, "tv_static", "Snow over it", "Nieve encima", {}, 0, 1, 0.02, 0.06},
        {K::Bool, "tv_vhs", "VHS tape", "Cinta VHS", {}, 0, 1, 1, 0},
        {K::Bool, "tv_poweroff", "Off in silence", "Apagar en silencio", {}, 0, 1, 1, 1},
        {K::Number, "tv_glow", "Glow", "Brillo", {}, 0, 1, 0.05, 0.5},
        {K::Number, "tv_scan", "Scanlines", "Líneas de barrido", {}, 0, 1, 0.05, 0.5},
        {K::Number, "tv_flicker", "Flicker", "Parpadeo", {}, 0, 1, 0.05, 0.2},
        {K::Number, "tv_curve", "Tube curve", "Curvatura", {}, 0, 1, 0.05, 0.3},
        {K::Number, "tv_background", "Screen glass", "Fondo de pantalla", {}, 0, 1, 0.05, 0.9},
    };
    // your files, one row each under the buttons, then how they are shown
    std::vector<PropSpec> files = fileRows(w.cfg.options, "tv_files", "No files yet: add videos or GIFs",
                                           "Sin archivos: añade videos o GIFs");
    files.push_back({K::Enum, "tv_fit", "Picture", "Imagen", {"fill", "fit"}, 0, 0, 0, 0, "fill"});
    f.insert(f.begin() + 2, files.begin(), files.end());
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "terminal") {
    std::vector<PropSpec> f = {
        {K::Enum, "term_mode", "Shows", "Muestra", {"code", "spectrum", "matrix", "monitor"}, 0, 0, 0, 0, "code"},
        {K::Enum, "term_color", "Phosphor", "Fósforo", {"green", "amber", "white", "theme"}, 0, 0, 0, 0, "green"},
        {K::Number, "term_size", "Text size", "Tamaño de letra", {}, 0.5, 2, 0.05, 1},
        {K::Number, "term_glow", "Glow", "Brillo", {}, 0, 1, 0.05, 0.6},
        {K::Number, "term_scan", "Scanlines", "Líneas de barrido", {}, 0, 1, 0.05, 0.5},
        {K::Number, "term_flicker", "Flicker", "Parpadeo", {}, 0, 1, 0.05, 0.2},
        {K::Number, "term_curve", "Tube curve", "Curvatura", {}, 0, 1, 0.05, 0.3},
        {K::Number, "term_background", "Screen glass", "Fondo de pantalla", {}, 0, 1, 0.05, 0.85},
        {K::Number, "halo_hits", "Beat flash", "Destello al golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "fireworks") {
    std::vector<PropSpec> f = {
        {K::Enum, "fw_kind", "Kind", "Tipo", {"mix", "peony", "willow", "ring"}, 0, 0, 0, 0, "mix"},
        {K::Enum, "fw_style", "Drawn as", "Dibujo", {"flash", "manga"}, 0, 0, 0, 0, "flash"},
        {K::Enum, "fw_colors", "Colours", "Colores", {"classic", "theme"}, 0, 0, 0, 0, "classic"},
        {K::Number, "fw_amount", "Amount", "Cantidad", {}, 0, 1, 0.05, 0.7},
        {K::Number, "fw_size", "Size", "Tamaño", {}, 0.3, 1.6, 0.05, 1},
        {K::Number, "halo_hits", "Beat burst", "Fuerza del golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "neon") {
    std::vector<PropSpec> f = {
        {K::Enum, "neon_shape", "Shape", "Forma", {"text", "heart", "star", "circle", "bolt", "note", "arrow"}, 0, 0, 0, 0, "text"},
        {K::Color, "neon_color", "Colour", "Color", {}, 0, 0, 0, 0, "#ff3fa4"},
        {K::Font, "neon_font", "Font", "Fuente", {}, 0, 0, 0, 0, "auto"},
        {K::Number, "neon_size", "Size", "Tamaño", {}, 0.3, 1, 0.05, 0.8},
        {K::Number, "neon_flicker", "Failing tubes", "Tubos que fallan", {}, 0, 1, 0.05, 0.3},
        {K::Number, "halo_hits", "Beat flash", "Destello al golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "pond") {
    std::vector<PropSpec> f = {
        {K::Enum, "pond_form", "Wave", "Onda", {"ring", "line"}, 0, 0, 0, 0, "ring"},
        {K::Enum, "pond_colors", "Colours", "Colores", {"water", "theme"}, 0, 0, 0, 0, "water"},
        {K::Number, "pond_flatten", "Perspective", "Perspectiva", {}, 0, 0.9, 0.05, 0.45},
        {K::Number, "pond_size", "Size", "Tamaño", {}, 0.3, 1, 0.05, 0.9},
        {K::Number, "pond_rings", "Waves at once", "Ondas a la vez", {}, 1, 4, 1, 1, "", true},
        {K::Number, "halo_hits", "Beat wave", "Onda al golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "aura") {
    std::vector<PropSpec> f = {
        {K::Enum, "aura_form", "Shape", "Forma", {"orb", "ring", "rise"}, 0, 0, 0, 0, "orb"},
        {K::Enum, "aura_colors", "Colours", "Colores", {"arcane", "holy", "frost", "nature", "infernal", "void", "theme"}, 0, 0, 0, 0,
         "arcane"},
        {K::Number, "aura_size", "Size", "Tamaño", {}, 0.1, 0.7, 0.02, 0.32},
        {K::Number, "aura_reach", "Flames", "Llamas", {}, 0.1, 1, 0.05, 0.45},
        {K::Number, "aura_motes", "Motes of light", "Destellos", {}, 0, 1, 0.05, 0.35},
        {K::Number, "aura_speed", "Speed", "Velocidad", {}, 0.2, 3, 0.1, 1},
        {K::Number, "halo_hits", "Beat flare", "Llamarada al golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "bubbles") {
    std::vector<PropSpec> f = {
        {K::Enum, "bubbles_colors", "Colours", "Colores", {"theme", "ocean", "neon"}, 0, 0, 0, 0, "theme"},
        {K::Number, "bubbles_count", "How many", "Cantidad", {}, 12, 80, 2, 36, "", true},
        {K::Number, "bubbles_size", "Size", "Tamaño", {}, 0.5, 2, 0.1, 1},
        {K::Number, "bubbles_speed", "Speed", "Velocidad", {}, 0.2, 3, 0.1, 1},
        {K::Number, "halo_hits", "Beat burst", "Fuerza del golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "lasers") {
    std::vector<PropSpec> f = {
        {K::Enum, "lasers_mode", "Rig", "Montaje", {"cross", "fan", "stage"}, 0, 0, 0, 0, "cross"},
        {K::Enum, "lasers_colors", "Colours", "Colores", {"theme", "neon", "concert"}, 0, 0, 0, 0, "theme"},
        {K::Number, "lasers_beams", "Beams", "Haces", {}, 4, 16, 1, 8, "", true},
        {K::Number, "lasers_speed", "Speed", "Velocidad", {}, 0.2, 3, 0.1, 1},
        {K::Number, "lasers_width", "Beam width", "Ancho", {}, 0.5, 2.5, 0.1, 1},
        {K::Number, "halo_hits", "Beat burst", "Fuerza del golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "stars") {
    std::vector<PropSpec> f = {
        {K::Enum, "stars_mode", "Stars", "Estrellas", {"field", "warp", "constellation"}, 0, 0, 0, 0, "field"},
        {K::Enum, "stars_colors", "Colours", "Colores", {"night", "gold", "theme"}, 0, 0, 0, 0, "night"},
        {K::Number, "stars_count", "How many", "Cantidad", {}, 20, 400, 10, 140, "", true},
        {K::Number, "stars_size", "Size", "Tamaño", {}, 0.4, 2.5, 0.1, 1},
        {K::Number, "stars_speed", "Speed", "Velocidad", {}, 0.2, 3, 0.1, 1},
        {K::Bool, "stars_shooting", "Shooting stars", "Estrellas fugaces", {}, 0, 1, 1, 1},
        {K::Number, "halo_hits", "Beat burst", "Fuerza del golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "pixels") {
    std::vector<PropSpec> f = {
        {K::Text, "pixels_text", "Word", "Palabra", {}, 0, 0, 0, 0, ""},
        {K::Number, "pixels_text_size", "Word height", "Alto de la palabra", {}, 5, 30, 1, 15, "", true},
        {K::Font, "pixels_font", "Font", "Fuente", {}, 0, 0, 0, 0, "auto"},
        {K::Enum, "pixels_colors", "Colours", "Colores", {"frost", "theme"}, 0, 0, 0, 0, "frost"},
        {K::Number, "pixels_cell", "Pixel size", "Tamaño del píxel", {}, 4, 40, 1, 11, "", true},
        {K::Number, "pixels_density", "Density", "Densidad", {}, 0, 1, 0.05, 0.5},
        {K::Number, "pixels_hole", "Empty middle", "Centro vacío", {}, 0, 0.9, 0.02, 0.42},
        {K::Bool, "pixels_spectrum", "Music columns", "Columnas al ritmo", {}, 0, 1, 1, 1},
        {K::Bool, "pixels_spot", "Wandering light", "Luz que pasea", {}, 0, 1, 1, 1},
        {K::Bool, "pixels_stamps", "Beat squares", "Cuadros al golpe", {}, 0, 1, 1, 1},
        {K::Number, "halo_hits", "Beat force", "Fuerza del golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "life") {
    std::vector<PropSpec> f = {
        {K::Number, "life_cell", "Cell size", "Tamaño de celda", {}, 4, 40, 1, 9, "", true},
        {K::Number, "life_speed", "Generations/s", "Generaciones/s", {}, 1, 30, 1, 8, "", true},
        {K::Number, "life_trail", "Trail", "Estela", {}, 0, 1, 0.05, 0.6},
        {K::Number, "halo_hits", "Seeds on the beat", "Semillas al golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "globe") {
    std::vector<PropSpec> f = {
        {K::Number, "globe_lat", "Your latitude", "Tu latitud", {}, -90, 90, 0.5, -999},
        {K::Number, "globe_lon", "Your longitude", "Tu longitud", {}, -180, 180, 0.5, -999},
        {K::Number, "globe_spin", "Turn °/s", "Giro °/s", {}, 0, 60, 1, 6},
        {K::Number, "globe_tilt", "Tilt °", "Inclinación °", {}, -60, 60, 1, 18},
        {K::Number, "globe_size", "Size", "Tamaño", {}, 0.3, 1, 0.05, 0.9},
        {K::Number, "globe_dots", "Dots", "Puntos", {}, 40, 300, 10, 140, "", true},
        {K::Number, "globe_ocean", "Sea", "Mar", {}, 0, 1, 0.05, 0.25},
        {K::Bool, "globe_daynight", "Day and night", "Día y noche", {}, 0, 1, 1, 1},
        {K::Number, "halo_hits", "Rings on the beat", "Ondas al golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "lava") {
    std::vector<PropSpec> f = {
        {K::Enum, "lava_colors", "Colours", "Colores", {"classic", "neon", "ocean", "theme"}, 0, 0, 0, 0, "classic"},
        {K::Bool, "lava_glass", "In its glass", "En su vidrio", {}, 0, 1, 1, 1},
        {K::Number, "lava_blobs", "Blobs", "Gotas", {}, 3, 14, 1, 8, "", true},
        {K::Number, "lava_speed", "Speed", "Velocidad", {}, 0.2, 3, 0.1, 1},
        {K::Number, "halo_hits", "Beat push", "Empujón al golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "ripples") {
    std::vector<PropSpec> f = {
        {K::Enum, "ripple_style", "Drawn as", "Dibujo", {"flash", "manga"}, 0, 0, 0, 0, "flash"},
        {K::Enum, "ripple_colors", "Colours", "Colores", {"water", "theme"}, 0, 0, 0, 0, "water"},
        {K::Number, "ripple_flatten", "Perspective", "Perspectiva", {}, 0, 0.9, 0.05, 0.6},
        {K::Number, "ripple_rings", "Rings", "Anillos", {}, 1, 4, 1, 3, "", true},
        {K::Number, "ripple_size", "Size", "Tamaño", {}, 0.2, 1, 0.05, 0.6},
        {K::Number, "ripple_amount", "Drops between", "Gotas entre golpes", {}, 0, 1, 0.05, 0.3},
        {K::Number, "halo_hits", "Beat drop", "Gota al golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "rain") {
    std::vector<PropSpec> f = {
        {K::Enum, "rain_kind", "Falling", "Cae", {"rain", "snow", "petals"}, 0, 0, 0, 0, "rain"},
        {K::Enum, "rain_colors", "Colours", "Colores", {"classic", "theme"}, 0, 0, 0, 0, "classic"},
        {K::Number, "rain_amount", "Amount", "Cantidad", {}, 0, 1, 0.05, 0.5},
        {K::Number, "rain_wind", "Wind", "Viento", {}, -1, 1, 0.05, 0.2},
        {K::Number, "rain_speed", "Speed", "Velocidad", {}, 0.3, 2, 0.05, 1},
        {K::Bool, "rain_lightning", "Far lightning", "Relámpagos lejanos", {}, 0, 1, 1, 0},
        {K::Number, "halo_hits", "Beat gust", "Ráfaga al golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "speedlines") {
    std::vector<PropSpec> f = {
        {K::Enum, "lines_form", "Form", "Forma", {"focus", "parallel"}, 0, 0, 0, 0, "focus"},
        {K::Enum, "lines_color", "Colour", "Color", {"black", "white", "theme"}, 0, 0, 0, 0, "black"},
        {K::Number, "lines_amount", "Amount", "Cantidad", {}, 0, 1, 0.05, 0.6},
        {K::Number, "lines_clear", "Clear centre", "Centro libre", {}, 0, 0.9, 0.05, 0.45},
        {K::Number, "lines_width", "Thickness", "Grosor", {}, 0.3, 3, 0.05, 1},
        {K::Number, "halo_hits", "Beat rush", "Golpe", {}, 0, 1, 0.05, 0.7},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "sfx") {
    std::vector<PropSpec> f = {
        {K::Enum, "sfx_language", "Language", "Idioma", {"mix", "english", "japanese", "korean", "chinese"}, 0, 0, 0, 0, "mix"},
        {K::Enum, "sfx_style", "Drawn as", "Dibujo", {"comic", "manga"}, 0, 0, 0, 0, "comic"},
        {K::Enum, "sfx_colors", "Colours", "Colores", {"classic", "theme"}, 0, 0, 0, 0, "classic"},
        {K::Bool, "sfx_burst", "Burst behind", "Estallido detrás", {}, 0, 1, 1, 1},
        {K::Number, "sfx_size", "Size", "Tamaño", {}, 0.3, 2.5, 0.05, 1},
        {K::Number, "sfx_amount", "Amount", "Cantidad", {}, 0, 1, 0.05, 0.6},
        {K::Font, "sfx_font", "Font", "Fuente", {}, 0, 0, 0, 0, "auto"},
    };
    s.insert(afterStyle(), f.begin(), f.end());
  }
  if (look == "electric") {
    std::vector<PropSpec> e = {
        {K::Enum, "electric_form", "Form", "Forma", {"arc", "bolts", "plasma"}, 0, 0, 0, 0, "arc"},
        {K::Enum, "electric_style", "Drawn as", "Dibujo", {"flash", "manga"}, 0, 0, 0, 0, "flash"},
        {K::Enum, "electric_colors", "Colours", "Colores", {"blue", "theme"}, 0, 0, 0, 0, "blue"},
        {K::Number, "electric_amount", "Amount", "Cantidad", {}, 0, 1, 0.05, 0.5},
        {K::Number, "electric_branches", "Branches", "Ramas", {}, 0, 1, 0.05, 0.5},
        {K::Number, "electric_glow", "Glow", "Brillo", {}, 0, 1, 0.05, 0.6},
        {K::Number, "electric_width", "Thickness", "Grosor", {}, 0.3, 3, 0.05, 1},
        {K::Number, "halo_hits", "Beat flash", "Destello al golpe", {}, 0, 1, 0.05, 0.7},
        {K::Number, "halo_breathe", "Follows the music", "Sigue la música", {}, 0, 1, 0.05, 0.6},
    };
    s.insert(afterStyle(), e.begin(), e.end());
  }
  if (look == "vortex") {
    // the vortex's shape, then the halo's music (it shares the halo's motion)
    std::vector<PropSpec> v = {
        {K::Enum, "vortex_mode", "Mode", "Modo", {"inward", "outward", "inside", "inside_out"}, 0, 0, 0, 0, "inward"},
        {K::Number, "halo_inner", "Horizon size", "Tamaño horizonte", {}, 0.1, 1.4, 0.05, 0.7},
        {K::Number, "vortex_reach", "Reach", "Alcance", {}, 1.1, 6, 0.1, 1.9},
        {K::Number, "vortex_arms", "Arms", "Brazos", {}, 1, 12, 1, 3, "", true},
        {K::Number, "vortex_twist", "Twist", "Torsión", {}, 0, 8, 0.1, 3.4},
        {K::Number, "vortex_turbulence", "Turbulence", "Turbulencia", {}, 0, 1, 0.05, 0.45},
        {K::Number, "vortex_speed", "Spin speed", "Velocidad de giro", {}, 0, 3, 0.05, 0.35},
        {K::Bool, "vortex_clockwise", "Clockwise", "Sentido horario", {}, 0, 1, 1, 0},
        {K::Number, "vortex_ring", "Ring", "Anillo", {}, 0, 1, 0.05, 1},
        {K::Number, "halo_width", "Horizon line", "Línea horizonte", {}, 0.003, 0.15, 0.001, 0.012},
        {K::Number, "halo_bloom", "Glow strength", "Intensidad", {}, 0, 2, 0.05, 0.8},
        {K::Number, "halo_pulse", "Pulse (groove)", "Pulso (ritmo)", {}, 0, 1, 0.05, 0.7},
        {K::Number, "halo_breathe", "Breathing", "Respiración", {}, 0, 1, 0.05, 0.6},
        {K::Number, "halo_hits", "Beat flash", "Destello al golpe", {}, 0, 1, 0.05, 0.7},
        {K::Bool, "halo_waves", "Beat waves", "Ondas al golpe", {}, 0, 1, 1, 1},
    };
    s.insert(afterStyle(), v.begin(), v.end());
  }
  if (look == "halo") {
    // the halo's own options, right after the look
    std::vector<PropSpec> halo = {
        {K::Enum, "halo_form", "Shape", "Forma", m3ShapeNames(), 0, 0, 0, 0, "circle"},
        {K::Number, "halo_inner", "Size", "Tamaño", {}, 0.1, 1.4, 0.05, 0.7},
        {K::Number, "halo_width", "Line width", "Grosor de línea", {}, 0.003, 0.15, 0.001, 0.012},
        {K::Number, "halo_spread", "Glow reach", "Alcance del halo", {}, 0.01, 0.4, 0.01, 0.09},
        {K::Number, "halo_bloom", "Glow strength", "Intensidad", {}, 0, 2, 0.05, 0.8},
        {K::Number, "halo_pulse", "Pulse (groove)", "Pulso (ritmo)", {}, 0, 1, 0.05, 0.7},
        {K::Number, "halo_breathe", "Breathing", "Respiración", {}, 0, 1, 0.05, 0.6},
        {K::Number, "halo_hits", "Beat flash", "Destello al golpe", {}, 0, 1, 0.05, 0.7},
        {K::Bool, "halo_waves", "Beat waves", "Ondas al golpe", {}, 0, 1, 1, 1},
        {K::Number, "halo_aurora", "Aurora", "Aurora", {}, 0, 1, 0.05, 0},
    };
    s.insert(afterStyle(), halo.begin(), halo.end());
  }
  // a look's own rows go in after the shared ones were sifted: sift them too
  if (expanded != "*") std::erase_if(s, [&w](const PropSpec& p) { return !optionApplies(w.cfg, p.key); });
  if (w.cfg.type == "filter") {
    // the animated effects, last: built from each effect's own header
    const std::vector<PropSpec> fx = effectRows(w.cfg.options, expanded == "*");
    s.insert(s.end(), fx.begin(), fx.end());
    const std::vector<PropSpec> pt = particleRows(w.cfg.options, expanded == "*");
    s.insert(s.end(), pt.begin(), pt.end());
    return s;
  }
  if (w.cfg.type != "clock") return s;
  if (activeTheme && activeTheme->clock.dial.valid()) return s;
  const std::string face = w.cfg.options["face"].value_or(std::string("digital"));
  const ClockStructure* cs = clockStructure(face);
  PropSpec head;
  head.kind = K::Header;
  head.key = "_elements";
  if (!cs) {
    head.labelEn = "Classic face: no editable parts";
    head.labelEs = "Cara clásica: sin partes editables";
    s.push_back(head);
    return s;
  }
  head.labelEn = "Elements";
  head.labelEs = "Elementos";
  s.push_back(head);
  // each structure's own options
  if (face == "goodnight") {
    const bool dayFont = !w.cfg.options["goodnight_day_font"].value_or(std::string()).empty();
    s.push_back({K::Enum, "goodnight_day_style", "Weekday drawn as", "Día dibujado con", {"strokes", "font"}, 0, 0, 0, 0,
                 dayFont ? "font" : "strokes"});
  }
  if (face == "column") {
    s.push_back({K::Number, "column_leading", "Line overlap", "Interlineado", {}, -0.6, 0.4, 0.01, -0.2});
  }
  if (face == "flip") {
    s.push_back({K::Number, "flip_radius", "Card corners", "Esquinas", {}, 0, 0.5, 0.01, 0.16});
    s.push_back({K::Bool, "flip_pulse", "Pulsing separator", "Separador que late", {}, 0, 1, 1, 1});
  }
  if (face == "metal")
    s.push_back({K::Enum, "metal_separator", "Separator", "Separador", {"bar", "dot", "slash", "dash", "space"}, 0, 0, 0, 0, "bar"});
  if (face == "stacked") {
    s.push_back({K::Number, "stacked_gap", "Line gap", "Separación", {}, 0, 60, 1, 5, "", true});
    s.push_back({K::Enum, "stacked_date_format", "Date format", "Formato de fecha", {"long", "short", "numeric"}, 0, 0, 0, 0, "long"});
  }
  static const std::vector<std::string> inks = {"ink", "accent", "primary", "secondary", "tertiary", "on_surface",
                                                "#e2342a", "#f5c96b", "#7fc8ff", "#ffffff"};
  for (const ClockElement& e : clockElements(w.cfg.options, *cs)) {
    PropSpec row;
    row.kind = K::Element;
    row.key = e.spec->id;
    row.labelEn = e.spec->labelEn;
    row.labelEs = e.spec->labelEs;
    row.face = face;
    if (!cs->orderable) row.options = {"fixed"};  // no order arrows
    s.push_back(row);
    if (expanded != "*" && expanded != e.spec->id) continue;
    auto key = [&](const char* prop) { return elementKey(face, e.spec->id, prop); };
    auto add = [&](PropSpec p) {
      p.indent = true;
      s.push_back(std::move(p));
    };
    if (e.spec->kind == ClockElementSpec::Rule) {
      add({K::Number, key("size"), "Length ×", "Largo ×", {}, 0.2, 4, 0.05, 1});
      add({K::Number, key("thickness"), "Thickness", "Grosor", {}, 0.5, 12, 0.5, 2});
    } else if (e.spec->kind == ClockElementSpec::Box) {
      add({K::Number, key("size"), "Size ×", "Tamaño ×", {}, 0.3, 3, 0.05, 1});
      add({K::Color, key("color"), "Colour", "Color",
           {"card", "ink", "accent", "primary", "secondary", "tertiary", "on_surface", "#e2342a", "#1c1c22", "#ffffff"}, 0, 0, 0, 0,
           e.spec->color});
      continue;
    } else {
      PropSpec font;
      font.kind = K::Font;
      font.key = key("font");
      font.labelEn = "Font";
      font.labelEs = "Fuente";
      font.defText = e.spec->family;
      add(font);
      add({K::Number, key("size"), "Size ×", "Tamaño ×", {}, 0.2, 4, 0.05, 1});
      add({K::Enum, key("weight"), "Weight", "Peso", weightNames(), 0, 0, 0, 0, weightName(e.spec->weight)});
      add({K::Number, key("spacing"), "Spacing", "Espaciado", {}, -10, 40, 0.5, e.spec->spacing});
      add({K::Enum, key("case"), "Capitals", "Mayúsculas", {"auto", "upper", "normal"}, 0, 0, 0, 0, "auto"});
    }
    add({K::Color, key("color"), "Colour", "Color", inks, 0, 0, 0, 0, e.spec->color});
  }
  return s;
}

// The rows, grouped into titled sections in one order for every widget:
// look, colour, music, time & data (clocks), placement; a clock structure's
// Elements stay last, as they are.
std::vector<PropSpec> inspectorSchema(const Widget& w, const std::string& expanded) {
  std::vector<PropSpec> rows = inspectorRows(w, expanded);
  if (expanded == "*") return rows;  // a lookup of defaults, not a layout
  size_t split = rows.size();
  for (size_t i = 0; i < rows.size(); ++i)
    if (rows[i].kind == PropSpec::Header) {
      split = i;
      break;
    }
  auto in = [](const std::string& v, std::initializer_list<const char*> list) {
    for (const char* x : list)
      if (v == x) return true;
    return false;
  };
  auto section = [&](const std::string& k) {
    if (w.cfg.type == "shape" && k == "fill") return 0;
    if (in(k, {"color_mode", "color", "color2", "colors_from", "accent", "accent_color", "ornament_color", "ink", "accent_source", "fire_colors", "muzzle_colors", "electric_colors", "sfx_colors", "neon_color", "alert", "fill", "angle", "outline_color", "shadow_color", "plate_color", "glow_color", "extrude_color"})) return 1;
    if (in(k, {"gain", "smoothing", "idle", "halo_pulse", "halo_breathe", "halo_hits", "halo_waves", "fps", "react"})) return 2;
    if (in(k, {"clock_24h", "seconds", "colon_style", "leading_zero", "date_position", "language", "weather", "fahrenheit", "fallback", "offset", "first_day", "weekends",
               "week_numbers", "show_cpu", "show_ram", "show_gpu", "show_temp", "show_net", "show_disk", "show_battery", "disk_path",
               "interval", "weather_fx", "weather_location", "weeks", "folders", "author", "show_total"}))
      return 3;
    if (k.starts_with("scene_")) return 6;
    if (in(k, {"file", "photo_folder", "photo_interval", "data_file", "data_key", "_insert_data"})) return 7;
    if (in(k, {"opacity", "rotation", "depth", "depth_level", "layer"})) return 4;
    if (in(k, {"warp", "tilt_x", "tilt_y", "skew", "perspective", "mesh_preset", "mesh_amount", "mesh_grid", "mesh_between",
               "mesh_reset"}))
      return 5;
    return 0;  // the look and its shape
  };
  static const char* titles[8][2] = {{"Look", "Estilo"}, {"Colour", "Color"}, {"Music", "Música"},
                                     {"Time & data", "Hora y datos"}, {"Placement", "Colocación"},
                                     {"Shape", "Forma"}, {"Scene animation", "Animación de escena"}, {"Source", "Origen"}};
  std::vector<PropSpec> out;
  for (const int sec : {7, 0, 1, 2, 3, 4, 5, 6}) {
    std::vector<PropSpec> part;
    for (size_t i = 0; i < split; ++i)
      if (section(rows[i].key) == sec) part.push_back(rows[i]);
    if (part.empty()) continue;
    PropSpec h;
    h.kind = PropSpec::Header;
    h.key = std::string("_sec") + std::to_string(sec);
    h.labelEn = titles[sec][0];
    h.labelEs = titles[sec][1];
    out.push_back(h);
    out.insert(out.end(), part.begin(), part.end());
  }
  out.insert(out.end(), rows.begin() + static_cast<long>(split), rows.end());
  if (w.cfg.type == "filter") {
    // what this widget is mostly for, the effects, right under its style;
    // the colour sliders after them, under a title of their own
    auto fx = std::ranges::find_if(out, [](const PropSpec& p) { return p.key == "_effects"; });
    auto style = std::ranges::find_if(out, [](const PropSpec& p) { return p.key == "style"; });
    if (fx != out.end() && style != out.end() && style < fx) {
      std::vector<PropSpec> moved(fx, out.end());
      out.erase(fx, out.end());
      PropSpec colour;
      colour.kind = PropSpec::Header;
      colour.key = "_colour_filter";
      colour.labelEn = "Colour filter";
      colour.labelEs = "Filtro de color";
      moved.push_back(colour);
      style = std::ranges::find_if(out, [](const PropSpec& p) { return p.key == "style"; });
      out.insert(style + 1, moved.begin(), moved.end());
    }
  }
  return out;
}

const char* typeName(const std::string& type, bool es) {
  if (type == "diorama") return "Diorama";
  if (type == "instrument") return es ? "Instrumentos de audio" : "Audio instruments";
  if (type == "visualizer") return es ? "Visualizador" : "Visualizer";
  if (type == "clock") return es ? "Reloj" : "Clock";
  if (type == "now_playing") return es ? "Música" : "Now playing";
  if (type == "shape") return es ? "Forma" : "Shape";
  if (type == "image") return es ? "Imagen" : "Image";
  if (type == "text") return es ? "Texto" : "Text";
  if (type == "lyrics") return es ? "Letras" : "Lyrics";
  if (type == "calendar") return es ? "Calendario" : "Calendar";
  if (type == "notes") return es ? "Notas" : "Notes";
  if (type == "weather") return es ? "Clima" : "Weather";
  if (type == "system") return es ? "Sistema" : "System";
  if (type == "activity") return es ? "Actividad" : "Activity";
  if (type == "pet") return es ? "Mascota" : "Pet";
  if (type == "filter") return es ? "Fondo y efectos" : "Wallpaper & effects";
  if (type == "scene") return "Wallpaper Engine";  // the same in both languages, and it fits a gallery card
  return "Widget";
}
}  // namespace

std::string App::displayLayerName(const Widget& w) const {
  if (!w.cfg.name.empty()) return w.cfg.name;
  const std::string base = typeName(w.cfg.type, spanishUi());
  if (w.cfg.id == w.cfg.type) return base;
  if (w.cfg.id.starts_with(w.cfg.type)) {
    const std::string suffix = w.cfg.id.substr(w.cfg.type.size());
    if (!suffix.empty() && std::ranges::all_of(suffix, [](unsigned char ch) { return std::isdigit(ch) != 0; }))
      return base + " " + suffix;
  }
  return w.cfg.id;
}

// ── widget lifecycle (gallery, duplicate, delete) ───────────────────────────

void App::openWalls() {
  m_wallsOpen = true;
  m_savesOpen = m_galleryOpen = m_helpOpen = m_guideOpen = false;
  m_wallsNote.clear();
  if (!m_thumbs) m_thumbs = std::make_unique<ThumbCache>();
  const std::string current = m_uiOutput ? m_noctalia.state().wallpaperFor(m_uiOutput->name) : std::string();
  m_wallPics = galleryPictures(galleryDirs(m_config.wallpaperDirs, current));
  m_wallWork = galleryWorkshop();
  // the current one in view
  for (size_t i = 0; i < m_wallPics.size(); ++i)
    if (m_wallPics[i].path == current) m_wallsScroll = static_cast<int>(i / 3);
}

// a picture: set through the program that draws the wallpaper (a scene on
// this screen makes way); a Workshop wallpaper: undershell-wall's wallpaper
// when it runs, else a scene widget plays it
void App::pickWall(size_t index) {
  const bool es = spanishUi();
  const Output* o = m_uiOutput;
  Widget* scene = nullptr;
  for (auto& w : m_widgets)
    if (w->cfg.type == "scene" && w->output == o) scene = w.get();
  if (m_wallsTab == 0) {
    if (index >= m_wallPics.size()) return;
    m_wallsNote = setWallpaper(m_wallPics[index].path + (o ? " " + o->name : std::string()));
    if (es && m_wallsNote.rfind("wallpaper set through ", 0) == 0) {
      std::string rest = m_wallsNote.substr(22);
      if (const auto p = rest.find(" (it has one wallpaper for every screen)"); p != std::string::npos)
        rest = rest.substr(0, p) + " (un solo fondo para todas las pantallas)";
      m_wallsNote = "Puesto con " + rest;
    }
    if (scene && m_wallsNote.rfind("error", 0) != 0) {
      removeWidget(*scene);  // the picture shows now, not the scene over it
      m_wallsNote += es ? " · la escena se quitó (Ctrl+Z la devuelve)" : " · the scene was taken away (Ctrl+Z brings it back)";
    }
    return;
  }
  if (index >= m_wallWork.size()) return;
  const GalleryItem& it = m_wallWork[index];
  // undershell-wall makes it the wallpaper, like a picture. The scene widget
  // stays (or comes) only to hold its properties in the inspector: it never
  // applies the scene itself
  if (scenesGoToWallDaemon()) {
    spawnArgv(wallDaemonApplyScene(it.workshop, o ? o->name : std::string()));
    US_INFO("wallpaper set through undershell-wall: {}{}", it.workshop, o ? " on " + o->name : std::string());
    m_refreshNoctAt = nowSeconds() + 0.6;
    m_wallsNote = (es ? "Puesto con undershell-wall: " : "Set through undershell-wall: ") + it.label +
                  (es ? " · sus opciones, en el inspector" : " · its options are in the inspector");
    const std::string value = "\"" + it.workshop + "\"";
    if (scene) {
      setProp(*scene, "scene", value);
      selectIds({scene->cfg.id});
    } else {
      const std::string id = addWidget("scene", "", INT_MIN, INT_MIN, true);  // selected once it is in
      if (!id.empty()) Config::setKey(m_configPath, id, "scene", value);
    }
    return;
  }
  const std::string value = "\"" + it.workshop + "\"";
  if (scene) {
    setProp(*scene, "scene", value);
  } else {
    const std::string id = addWidget("scene", "", INT_MIN, INT_MIN, true);
    if (id.empty() || !Config::setKey(m_configPath, id, "scene", value)) {
      m_wallsNote = es ? "error: no se pudo escribir la configuración" : "error: could not write the config";
      return;
    }
  }
  m_wallsNote = (es ? "Cargando " : "Loading ") + it.label;
}

std::string App::addWidget(const std::string& type, const std::string& look, int x, int y, bool record) {
  const Output* o = m_outputs.empty() ? nullptr : m_outputs.front().get();
  if (m_pointerEdit) o = m_pointerEdit->output;
  const int ow = o ? static_cast<int>(o->logicalW()) : 1920, oh = o ? static_cast<int>(o->logicalH()) : 1080;
  std::string id = type;
  for (int n = 2;; ++n) {
    bool taken = false;
    for (auto& c : m_config.widgets) taken = taken || c.id == id;
    if (!taken) break;
    id = type + std::to_string(n);
  }
  // sizes designed on a 1080-px-high screen, scaled to this one
  const double k = std::clamp(oh / 1080.0, 0.5, 3.0);
  float dw = type == "visualizer" ? 1000 : 560, dh = type == "clock" ? 240 : 280;
  if (type == "shape" || type == "image") dw = dh = 300;
  if (type == "diorama") dw = 480, dh = 300;
  if (type == "text") dw = 640, dh = 180;
  if (type == "lyrics") dw = 820, dh = 260;
  if (type == "notes") dw = 340, dh = 380;
  // detailed 128 px sprites at 2x; the rigged ones' 96 grid at 3x
  if (type == "pet") dw = dh = look.empty() || look == "sprout" ? 96 : isRigPet(petKind(look)) ? 288 : 256;
  if (type == "activity") {  // its layout sets its shape
    if (look == "weeks") dw = 520, dh = 160;
    else dw = 720, dh = 170;
  }
  if (type == "system") {  // its layout sets its shape
    if (look == "bars" || look == "text") dw = 420, dh = 240;
    else if (look == "graph") dw = 460, dh = 320;
    else dw = 620, dh = 170;
  }
  if (type == "weather") {
    if (look == "card") dw = 420, dh = 330;
    else if (look == "week") dw = 700, dh = 220;
    else if (look == "hours") dw = 660, dh = 170;
    else dw = 400, dh = 160;
  }
  if (type == "calendar") {  // its layout sets its shape
    if (look == "week") dw = 620, dh = 170;
    else if (look == "day") dw = 260, dh = 300;
    else if (look == "agenda") dw = 380, dh = 460;
    else dw = 380, dh = 360;
  }
  if (type == "now_playing") nowPlayingDesignSize(look, dw, dh);  // its layout sets its shape
  const int w = static_cast<int>(std::lround(dw * k));
  const int h = static_cast<int>(std::lround(dh * k));
  if (x == INT_MIN) x = (ow - w) / 2;
  if (y == INT_MIN) y = (oh - h) / 2;
  if (o) {
    // Cascade newly added widgets when another widget already sits at the same center.
    for (int step = 0; step < 8; ++step) {
      const int cx = x + w / 2, cy = y + h / 2;
      bool collides = false;
      for (const auto& existing : m_config.widgets) {
        if (!existing.output.empty() && existing.output != o->name) continue;
        if (std::abs((existing.x + existing.width / 2) - cx) < 24 && std::abs((existing.y + existing.height / 2) - cy) < 24) {
          collides = true;
          break;
        }
      }
      if (!collides) break;
      x = std::clamp(x + 32, 16, std::max(16, ow - w - 16));
      y = std::clamp(y + 32, 72, std::max(72, oh - h - 16));
    }
  }
  const std::string block = Config::defaultBlock(type, id, o ? o->name : "", x, y, w, h, look, ow, oh);
  if (!Config::appendBlock(m_configPath, block)) return {};
  WidgetConfig placeholder;  // keeps ids unique before the reload lands
  placeholder.id = id;
  m_config.widgets.push_back(placeholder);
  if (record) {
    EditOp op;
    op.kind = "add";
    op.id = id;
    op.block = block;
    m_undo.push_back(op);
    m_redo.clear();
  }
  m_pendingSelect = id;
  m_reloadConfigAt = nowSeconds() + 0.05;
  return id;
}

bool App::removeWidget(Widget& w) {
  std::string block;
  if (!Config::removeBlock(m_configPath, w.cfg.id, &block)) return false;
  EditOp op;
  op.kind = "remove";
  op.id = w.cfg.id;
  op.block = block;
  m_undo.push_back(op);
  m_redo.clear();
  if (m_selected == &w) {
    closeWallpaperPatch();
    m_selected = nullptr;
  }
  if (m_pointerWidget == &w) m_pointerWidget = nullptr;
  m_reloadConfigAt = nowSeconds() + 0.02;
  markEditDirty();
  return true;
}

void App::duplicateWidget(Widget& w) {
  std::string block = Config::blockText(m_configPath, w.cfg.id);
  if (block.empty()) return;
  // "visualizer-2" copies to "visualizer-3", not "visualizer-2-2"
  const std::string base = std::regex_replace(w.cfg.id, std::regex(R"(-\d+$)"), "");
  std::string id = base;
  for (int n = 2;; ++n) {
    bool taken = false;
    for (auto& c : m_config.widgets) taken = taken || c.id == id;
    if (!taken) break;
    id = base + "-" + std::to_string(n);
  }
  // the copy: new id, offset 32 px so it is visibly separate
  WidgetConfig moved = w.cfg;
  moved.x += 32;
  moved.y += 32;
  for (int i = 0; i < 4; ++i) moved.pin[2 * i] += 32, moved.pin[2 * i + 1] += 32;
  for (int i = 0; i < moved.meshN * moved.meshN; ++i) moved.mesh[2 * i] += 32, moved.mesh[2 * i + 1] += 32;
  mapWidget(moved, w.toScreen.inverse());  // the block is in its own space
  block = Config::retargetBlock(block, id, moved.x, moved.y);
  if (moved.pinned) block = Config::setBlockKey(block, "pin", pinText(moved.pin));
  if (moved.meshed) block = Config::setBlockKey(block, "mesh", pointsText(moved.mesh, 2 * moved.meshN * moved.meshN));
  if (!Config::appendBlock(m_configPath, block)) return;
  WidgetConfig placeholder;
  placeholder.id = id;
  m_config.widgets.push_back(placeholder);
  EditOp op;
  op.kind = "add";
  op.id = id;
  op.block = block;
  m_undo.push_back(op);
  m_redo.clear();
  m_pendingSelect = id;
  m_reloadConfigAt = nowSeconds() + 0.05;
}

// A text's style: its keys come back to the style's own (one undo step)
void App::setTextStyle(Widget& w, const std::string& style) {
  std::string text;
  if (!readFileChecked(m_configPath, text)) return;
  EditOp op;
  op.kind = "layout";
  op.block = Config::widgetBlocks(text);
  m_undo.push_back(op);
  m_redo.clear();
  m_lastOpKind.clear();
  std::string blocks;
  for (std::string b : Config::splitBlocks(Config::widgetBlocks(text))) {
    if (Config::blockId(b) == w.cfg.id) {
      for (const auto& [k, v] : (w.cfg.type == "filter" ? FilterWidget::preset(style) : TextWidget::preset(style))) b = Config::setBlockKey(b, k, "");
      b = Config::setBlockKey(b, "style", "\"" + style + "\"");
    }
    if (!blocks.empty()) blocks += "\n";
    blocks += b;
    if (!blocks.ends_with("\n")) blocks += "\n";
  }
  writeFileAtomic(m_configPath, Config::replaceWidgetBlocks(text, blocks));
  for (const auto& [k, v] : (w.cfg.type == "filter" ? FilterWidget::preset(style) : TextWidget::preset(style))) w.cfg.options.erase(k);
  w.cfg.options.insert_or_assign("style", style);
  if (w.impl) w.impl->configure(w.cfg, paletteFor(w));
  w.needsRender = true;
  markEditDirty();
}

void App::setProp(Widget& w, const std::string& key, const std::string& tomlValue) {
  if ((w.cfg.type == "text" || w.cfg.type == "lyrics" || w.cfg.type == "filter") && key == "style" && tomlValue.size() >= 2 &&
      tomlValue.front() == '"') {
    setTextStyle(w, tomlValue.substr(1, tomlValue.size() - 2));
    return;
  }
  const toml::node* before = w.cfg.options.get(key);
  EditOp op;
  op.kind = "prop";
  op.id = w.cfg.id;
  op.key = key;
  op.value = before ? Config::tomlText(*before) : std::string();
  // a slider burst on one key is one undo step
  const double now = nowSeconds();
  const bool coalesce = m_lastOpKind == "prop:" + key && m_lastOpId == w.cfg.id && now - m_lastOpAt < kCoalesceProp;
  if (!coalesce) {
    m_undo.push_back(op);
    m_redo.clear();
  }
  m_lastOpKind = "prop:" + key;
  m_lastOpId = w.cfg.id;
  m_lastOpAt = now;
  applyProp(w, key, tomlValue);
  if (key == "theme" && w.cfg.type == "pet") {
    const std::string tid =
        tomlValue.size() >= 2 && tomlValue.front() == '"' ? tomlValue.substr(1, tomlValue.size() - 2) : std::string{};
    const ThemeSpec* th = resolveActiveTheme(tid);
    if (th && th->pet.valid() && (w.cfg.width < 220 || w.cfg.height < 220)) {
      w.cfg.width = std::max(w.cfg.width, 280);
      w.cfg.height = std::max(w.cfg.height, 290);
      persist(w);
      placeLayer(w);
      w.needsRender = true;
    }
  }
}

void App::reshapeMesh(Widget& w, const std::string& preset, double amount, int gridSize) {
  // the corners first, read with the grid the points are laid out in now
  double qx[4], qy[4];
  widgetCorners(w.cfg, qx, qy);
  if (gridSize > 0) w.cfg.meshN = gridSize;
  // a flag or a wave needs points mid-way to bend through: at least 5 x 5
  if ((preset == "flag" || preset == "wave") && w.cfg.meshN < 5) w.cfg.meshN = 5;
  setQuietly(w, "mesh_grid", std::format("\"{}\"", w.cfg.meshN));
  meshShape(qx, qy, w.cfg.meshN, preset, amount, w.cfg.mesh);
  setQuietly(w, "mesh", pointsText(toStored(w).mesh, 2 * w.cfg.meshN * w.cfg.meshN));
  int nw = 0, nh = 0;
  meshFitSize(w.cfg, nw, nh);
  if (nw != w.cfg.width || nh != w.cfg.height) {
    w.cfg.width = nw;
    w.cfg.height = nh;
    persist(w);
  }
  placeLayer(w);
  w.needsRender = true;
}

// The desktop's file chooser for the TV's files: what is picked goes after
// what the list has (each once), written home-relative ("~/…") like a person
// would. The editor steps aside so the dialog gets the keyboard.
void App::pickFiles(Widget& w, bool folders, const std::string& key) {
  const bool es = spanishUi();
  const bool data = key == "data_file";
  const bool one = data || key == "file" || key == "cover_file" || key == "photo_folder";  // one picture: the image widget's, the music card's cover
  FilePicker::Request req;
  req.folders = folders;
  req.multiple = !one;
  if (data) {
    req.title = es ? "Elegir archivo de datos" : "Choose a data file";
    req.filterName = es ? "Texto y JSON" : "Text and JSON";
    req.mimes = {"text/plain", "text/csv", "text/markdown", "application/json"};
  } else if (one) {
    req.title = key == "photo_folder" ? (es ? "Carpeta de fotos" : "Photo folder")
                                    : (es ? "Imagen, sticker, GIF o video" : "Picture, sticker, GIF or video");
    req.filterName = es ? "Imágenes y videos" : "Pictures and videos";
    req.mimes = {"image/*", "video/*"};
  } else {
    req.title = folders ? (es ? "Carpetas de videos o GIFs" : "Folders of videos or GIFs") : (es ? "Videos o GIFs" : "Videos or GIFs");
    req.filterName = es ? "Videos y GIFs" : "Videos and GIFs";
    req.mimes = {"video/*", "image/gif", "image/webp", "image/apng"};
  }
  std::vector<const char*> exts = {"gif", "mp4", "webm", "mkv", "mov", "avi", "m4v", "apng", "webp"};
  if (data) exts = {"txt", "json", "csv", "log", "md"};
  else if (one) exts.insert(exts.end(), {"png", "jpg", "jpeg", "svg", "avif", "bmp", "tif", "tiff"});
  for (const char* x : exts) {
    std::string up = x;
    for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    req.patterns.push_back(std::string("*.") + x);
    req.patterns.push_back("*." + up);
  }
  req.allName = es ? "Todos los archivos" : "All files";
  // open where the latest file still there is, else the pictures or videos folder
  const std::vector<std::string> have = one ? std::vector<std::string>{w.cfg.options[key].value_or(std::string())}
                                            : pathList(w.cfg.options, key);
  std::error_code ec;
  for (auto it = have.rbegin(); it != have.rend() && req.startDir.empty(); ++it) {
    if (it->empty()) continue;
    fs::path at = expandHome(*it);
    if (!fs::is_directory(at, ec)) at = at.parent_path();
    if (fs::is_directory(at, ec)) req.startDir = at.string();
  }
  if (req.startDir.empty())
    if (const char* v = g_get_user_special_dir(one ? G_USER_DIRECTORY_PICTURES : G_USER_DIRECTORY_VIDEOS); v && fs::is_directory(v, ec))
      req.startDir = v;
  m_pickNote.clear();
  setEditorAside(true);
  const std::string id = w.cfg.id;
  const bool opened = m_picker.open(std::move(req), [this, id, es, key, one, data](std::vector<std::string> paths, std::string error) {
    setEditorAside(false);
    markEditDirty();
    if (!error.empty()) {
      US_WARN("file chooser: {}", error);
      m_pickNote = es ? "Instala xdg-desktop-portal-gtk o zenity" : "Install xdg-desktop-portal-gtk or zenity";
      return;
    }
    Widget* target = nullptr;
    for (auto& ww : m_widgets)
      if (ww->cfg.id == id) target = ww.get();
    if (!target || paths.empty()) return;  // gone, or cancelled
    const std::string home = expandHome("~");
    auto tilde = [&](std::string p) {
      if (!home.empty() && home != "/" && p.starts_with(home + "/")) p = "~" + p.substr(home.size());
      return p;
    };
    m_lastOpKind.clear();
    if (one) {
      std::ostringstream value;
      value << toml::toml_formatter(toml::value(tilde(paths.front())), toml::format_flags::allow_unicode_strings);
      setProp(*target, key, value.str());
      if (data) {
        const auto content = target->cfg.options["text"].value_or(std::string("undershell"));
        if (content.empty() || content == "undershell") {
          setProp(*target, "text", "\"{data}\"");
        }
      }
      return;
    }
    std::vector<std::string> list = pathList(target->cfg.options, key);
    for (const std::string& p : paths)
      if (std::find(list.begin(), list.end(), tilde(p)) == list.end()) list.push_back(tilde(p));
    setProp(*target, key, pathsText(list));
  });
  if (!opened) setEditorAside(false);
  markEditDirty();
}

void App::setQuietly(Widget& w, const std::string& key, const std::string& tomlValue) {
  storeOption(w.cfg.options, key, tomlValue);
  Config::setKey(m_configPath, w.cfg.id, key, tomlValue);
}

// writes a value without recording undo (setProp and undo/redo use it)
void App::applyProp(Widget& w, const std::string& key, const std::string& tomlValue) {
  if (depthLocked() && (key == "depth" || key == "depth_level")) return;  // locked under a scene wallpaper
  std::string v = tomlValue;
  if (v.empty() && key == "wallpaper_sample") v = "[]";
  if (v.empty() && key == "tv_files") v = "[]";  // a list: empty, not a default
  if (v.empty() && (key == "file" || key == "cover_file" || key == "photo_folder" || key == "data_file"))
    v = "\"\"";  // an unset source has no path
  if (v.empty())  // "absent before": restore the schema default
    for (const auto& p : inspectorSchema(w, "*"))
      if (key == p.key)
        v = p.kind == PropSpec::Number ? formatNumber(p, p.def)
            : p.kind == PropSpec::Bool ? (p.def != 0 ? "true" : "false")
                                       : "\"" + p.defText + "\"";
  if (v.empty() && w.cfg.type == "clock") {
    // a structure's own keys that are not options: order and visibility
    const std::string face = w.cfg.options["face"].value_or(std::string("digital"));
    if (const ClockStructure* cs = clockStructure(face)) {
      if (key == face + "_order") {
        std::string order;
        for (const auto& e : cs->elements) order += (order.empty() ? "" : ",") + std::string(e.id);
        v = "\"" + order + "\"";
      } else if (key.size() > 5 && key.ends_with("_show")) {
        v = "true";
      }
    }
  }
  if (v.empty()) return;
  storeOption(w.cfg.options, key, v);
  if (key == "depth") w.cfg.depth = v == "true";
  if (key == "layer") {
    try {
      w.cfg.layer = std::clamp(std::stoi(v), -999, 999);
    } catch (const std::exception&) {
    }
    restack();
  }
  if (key == "hidden" || key == "locked") {
    (key == "hidden" ? w.cfg.hidden : w.cfg.locked) = v == "true";
    if (key == "hidden") {
      if (w.cfg.hidden) destroySurface(w);  // nothing drawn, nothing kept on the GPU
      else if (!w.surface) createSurface(w);
      restack();
    }
  }
  if (key == "name" || key == "group") {
    const toml::node* n = w.cfg.options.get(key);
    (key == "name" ? w.cfg.name : w.cfg.group) = n && n->is_string() ? n->as_string()->get() : std::string();
  }
  if (key == "depth_level") {
    try {
      w.cfg.depthLevel = std::clamp(std::stod(v), 0.0, 100.0);
    } catch (const std::exception&) {
    }
  }
  if (key == "pin_corners") {
    const bool on = v == "true";
    if (on && !w.cfg.pinned) {
      // start from where the widget is now drawn
      double qx[4], qy[4];
      widgetCorners(w.cfg, qx, qy);
      const toml::array* a = w.cfg.options["pin"].as_array();
      if (!a || a->size() != 8) {
        for (int i = 0; i < 4; ++i) w.cfg.pin[2 * i] = qx[i], w.cfg.pin[2 * i + 1] = qy[i];
        const std::string stored = pinText(toStored(w).pin);
        storeOption(w.cfg.options, "pin", stored);
        Config::setKey(m_configPath, w.cfg.id, "pin", stored);
      } else {
        for (size_t i = 0; i < 4; ++i) {
          w.cfg.pin[2 * i] = w.toScreen.ax * (*a)[2 * i].value_or(0.0) + w.toScreen.bx;
          w.cfg.pin[2 * i + 1] = w.toScreen.ay * (*a)[2 * i + 1].value_or(0.0) + w.toScreen.by;
        }
      }
    }
    w.cfg.pinned = on;
    m_pinCorner = -1;
    placeLayer(w);
  }
  if (key == "pin") {
    try {
      auto parsed = toml::parse("v = " + v);
      if (const toml::array* a = parsed["v"].as_array(); a && a->size() == 8)
        for (size_t i = 0; i < 4; ++i) {
          w.cfg.pin[2 * i] = w.toScreen.ax * (*a)[2 * i].value_or(0.0) + w.toScreen.bx;
          w.cfg.pin[2 * i + 1] = w.toScreen.ay * (*a)[2 * i + 1].value_or(0.0) + w.toScreen.by;
        }
      if (w.cfg.pinned) placeLayer(w);
    } catch (const std::exception&) {
    }
  }
  auto unquoted = [](const std::string& t) { return t.size() >= 2 && t.front() == '"' ? t.substr(1, t.size() - 2) : t; };
  if (key == "warp") {
    // the new shape starts from where the widget is drawn now
    const std::string mode = unquoted(v);
    double qx[4], qy[4];
    widgetCorners(w.cfg, qx, qy);
    w.cfg.pinned = mode == "pin";
    w.cfg.meshed = mode == "mesh";
    if (mode == "tilt") {  // the stored tilt comes back
      auto num = [&](const char* k) { return w.cfg.options[k].value_or(0.0); };
      w.cfg.tiltX = std::clamp(num("tilt_x"), -70.0, 70.0);
      w.cfg.tiltY = std::clamp(num("tilt_y"), -70.0, 70.0);
      w.cfg.skewX = std::clamp(num("skew"), -60.0, 60.0);
    } else {
      w.cfg.tiltX = w.cfg.tiltY = w.cfg.skewX = 0;  // kept in the file, not applied
    }
    if (w.cfg.pinned) {
      for (int i = 0; i < 4; ++i) w.cfg.pin[2 * i] = qx[i], w.cfg.pin[2 * i + 1] = qy[i];
      setQuietly(w, "pin", pinText(toStored(w).pin));
    }
    m_pinCorner = -1;
    if (w.cfg.meshed) {
      meshShape(qx, qy, w.cfg.meshN, "flat", 0, w.cfg.mesh);  // its corners are where the widget was
      reshapeMesh(w, "flat", 0);
      setQuietly(w, "mesh_preset", "\"flat\"");
    } else {
      placeLayer(w);
    }
  }
  if ((key == "mesh_preset" || key == "mesh_amount") && w.cfg.meshed) {
    const std::string preset = w.cfg.options["mesh_preset"].value_or(std::string("flat"));
    if (preset != "custom") reshapeMesh(w, preset, w.cfg.options["mesh_amount"].value_or(40.0));
  }
  if (key == "mesh_grid" && w.cfg.meshed) {
    const int n = std::clamp(std::atoi(unquoted(v).c_str()), 3, WidgetConfig::kMeshMax);
    if (n != w.cfg.meshN) {
      const std::string preset = w.cfg.options["mesh_preset"].value_or(std::string("flat"));
      if (preset == "custom") {  // hand-placed: keep the surface, more or fewer points on it
        double pts[2 * WidgetConfig::kMeshMax * WidgetConfig::kMeshMax];
        meshResample(w.cfg, n, pts);
        w.cfg.meshN = n;
        std::copy_n(pts, 2 * n * n, w.cfg.mesh);
        setQuietly(w, "mesh", pointsText(toStored(w).mesh, 2 * n * n));
        placeLayer(w);
      } else {  // a preset: laid again exactly at the new size
        reshapeMesh(w, preset, w.cfg.options["mesh_amount"].value_or(40.0), n);
      }
    }
  }
  if (key == "mesh_between") {
    w.cfg.meshSmooth = unquoted(v) != "straight";
    placeLayer(w);
  }
  if (key == "mesh") {
    try {
      auto parsed = toml::parse("v = " + v);
      const size_t pts = static_cast<size_t>(w.cfg.meshN * w.cfg.meshN);
      if (const toml::array* a = parsed["v"].as_array(); a && a->size() == 2 * pts)
        for (size_t i = 0; i < pts; ++i) {
          w.cfg.mesh[2 * i] = w.toScreen.ax * (*a)[2 * i].value_or(0.0) + w.toScreen.bx;
          w.cfg.mesh[2 * i + 1] = w.toScreen.ay * (*a)[2 * i + 1].value_or(0.0) + w.toScreen.by;
        }
      if (w.cfg.meshed) placeLayer(w);
    } catch (const std::exception&) {
    }
  }
  if (key == "tilt_x" || key == "tilt_y" || key == "skew" || key == "perspective") {
    try {
      const double d = std::stod(v);
      if (key == "tilt_x") w.cfg.tiltX = std::clamp(d, -70.0, 70.0);
      else if (key == "tilt_y") w.cfg.tiltY = std::clamp(d, -70.0, 70.0);
      else if (key == "skew") w.cfg.skewX = std::clamp(d, -60.0, 60.0);
      else w.cfg.perspective = std::clamp(d, 1.2, 20.0);
      placeLayer(w);
    } catch (const std::exception&) {
    }
  }
  if (key == "rotation") {
    try {
      setRotation(w, std::stod(v));
    } catch (const std::exception&) {
    }
  }
  if (w.impl) w.impl->configure(w.cfg, paletteFor(w));
  w.needsRender = true;
  w.drewEmpty = false;
  // close the colour picker if the option it was editing no longer applies (or the face/style changed)
  if (!m_colorPickFor.empty() && m_selected == &w &&
      (key == "face" || key == "style" || !optionApplies(w.cfg, m_colorPickFor)))
    closeColorPick();
  // pins are output points: the file keeps them in the block's own space
  Config::setKey(m_configPath, w.cfg.id, key,
                 key == "pin"    ? pinText(toStored(w).pin)
                 : key == "mesh" ? pointsText(toStored(w).mesh, 2 * w.cfg.meshN * w.cfg.meshN)
                                 : v);
  markEditDirty();
}

// ── layout ──────────────────────────────────────────────────────────────────
// Everything the editor draws on top: the floating toolbar (add, undo, redo,
// magnet, grid, widget chips, help, done), its tooltip, the gallery under the
// add button, the shortcuts card and the inspector of the selected widget.

namespace {
constexpr float kBarY = 50, kBarH = 46, kBtn = 34, kGap = 6, kSep = 14, kChipH = 30;
// the Profiles (saved layouts) panel
constexpr float kSavesW = 540, kSavesHead = 86, kSaveRowH = 70, kSavePitch = 76;
constexpr int kSaveRowsMax = 5;
// the depth brush panel
constexpr float kPaintW = 300, kPaintH = 530;
// the Layers panel
constexpr float kLayersW = 288, kLayersHead = 50, kLayerRowH = 32, kLayerPitch = 34, kLayersFoot = 50;
const char* kToolKeys[5][3] = {{"front", "Al frente", "To front"},
                               {"back", "Al fondo", "To back"},
                               {"match", "Igualar", "Match"},
                               {"erase", "Borrar", "Erase"},
                               {"smooth", "Suavizar", "Smooth"}};
const char* kSelectKeys[4][3] = {{"brush", "Pincel", "Brush"}, {"wand", "Varita", "Wand"}, {"lasso", "Lazo", "Lasso"}, {"hand", "Mano", "Hand"}};

bool isLayerControl(App::UiControl::Type t) {
  using T = App::UiControl::Type;
  return t == T::LayerRow || t == T::LayerEye || t == T::LayerLock || t == T::LayerFold || t == T::LayerGroup ||
         t == T::LayerUngroup || t == T::LayerUp || t == T::LayerDown;
}

bool isSaveControl(App::UiControl::Type t) {
  using T = App::UiControl::Type;
  return t == T::SaveNew || t == T::SaveLoad || t == T::SaveOverwrite || t == T::SaveRename || t == T::SaveDelete ||
         t == T::SaveRow || t == T::SceneBundle;
}

// the gallery, by kind: what each title gathers. "filter:fx" and "filter:pt"
// open the wallpaper's widget on its effects or particles
struct GalleryGroup {
  const char *en, *es;
  std::vector<std::string> items;
};
const std::vector<GalleryGroup>& galleryGroups() {
  static const std::vector<GalleryGroup> groups = {
      {"Music", "Música", {"visualizer", "instrument", "lyrics", "now_playing"}},
      {"Time & info", "Hora e información", {"clock", "calendar", "weather", "system", "activity", "notes"}},
      {"Decoration", "Decoración", {"text", "shape", "image", "diorama", "pet"}},
      {"Wallpaper", "Fondo de pantalla", {"filter", "filter:fx", "filter:pt", "scene"}},
  };
  return groups;
}
constexpr float kGalleryHead = 26;  // a group's title in the gallery and the picker

const char* chipIcon(const std::string& type) {
  if (type == "filter:fx") return "sparkle";
  if (type == "filter:pt") return "particles";
  if (type == "shape") return "shape";
  if (type == "image") return "image";
  if (type == "text") return "text";
  if (type == "lyrics") return "lyrics";
  if (type == "calendar") return "calendar";
  if (type == "notes") return "notes";
  if (type == "weather") return "weather";
  if (type == "system") return "system";
  if (type == "activity") return "activity";
  if (type == "pet") return "pet";
  if (type == "filter") return "filter";
  if (type == "scene") return "scene";
  if (type == "instrument") return "instrument";
  if (type == "diorama") return "diorama";
  return type == "clock" ? "clock" : (type == "now_playing" ? "music" : "bars");
}

std::string tipFor(App::UiControl::Type t, bool es) {
  using T = App::UiControl::Type;
  switch (t) {
    case T::Plus: return es ? "Agregar widget" : "Add widget";
    case T::Undo: return es ? "Deshacer  (Ctrl+Z)" : "Undo  (Ctrl+Z)";
    case T::Redo: return es ? "Rehacer  (Ctrl+Shift+Z)" : "Redo  (Ctrl+Shift+Z)";
    case T::Magnet: return es ? "Imán: alinear con bordes, centro y otros widgets" : "Magnet: snap to edges, centre and widgets";
    case T::Grid: return es ? "Cuadrícula" : "Grid";
    case T::CleanView: return es ? "Vista previa limpia  (Espacio)" : "Clean preview  (Space)";
    case T::Guide: return es ? "Guía y novedades" : "Guide and what's new";
    case T::Help: return es ? "Ajustes y atajos" : "Settings and shortcuts";
    case T::Collapse: return es ? "Minimizar / expandir" : "Fold / unfold";
    case T::Saves: return es ? "Escenas, reglas y perfiles" : "Scenes, rules and profiles";
    case T::Walls: return es ? "Fondos: tus imágenes y el Workshop de Wallpaper Engine" : "Wallpapers: your pictures and Wallpaper Engine's Workshop";
    case T::Layers: return es ? "Capas: orden, grupos, ocultar y bloquear" : "Layers: order, groups, hide and lock";
    case T::LayerEye: return es ? "Mostrar / ocultar (oculto no gasta nada)" : "Show / hide (hidden costs nothing)";
    case T::LayerLock: return es ? "Bloquear: no se toma ni se mueve en el escritorio" : "Lock: not picked or moved on the desktop";
    case T::LayerGroup: return es ? "Agrupar la selección  (Ctrl+G)" : "Group the selection  (Ctrl+G)";
    case T::LayerUngroup: return es ? "Desagrupar  (Ctrl+Shift+G)" : "Ungroup  (Ctrl+Shift+G)";
    case T::LayerUp: return es ? "Subir  (RePág; Shift: al frente)" : "Forward  (PgUp; Shift: to the front)";
    case T::LayerDown: return es ? "Bajar  (AvPág; Shift: al fondo)" : "Backward  (PgDn; Shift: to the back)";
    case T::Paint:
      return es ? "Pincel de profundidad y de máscaras (no disponible con fondos animados)" : "Depth and mask brush (not with moving wallpapers)";
    case T::PaintZoomIn: return es ? "Acercar (rueda o +)" : "Zoom in (wheel or +)";
    case T::PaintZoomOut: return es ? "Alejar (rueda o −)" : "Zoom out (wheel or −)";
    case T::PaintZoomReset: return es ? "Tamaño real (0)" : "Actual size (0)";
    case T::PaintTarget:
      return es ? "Profundidad, o una de las 4 máscaras de los efectos (en cada efecto: Dónde → Pintura N)"
                : "The depth, or one of the 4 effect masks (in each effect: Where → Painted N)";
    case T::SaveOverwrite: return es ? "Sobrescribir con lo que hay en pantalla" : "Overwrite with what is on screen";
    case T::SaveRename: return es ? "Renombrar" : "Rename";
    case T::SaveDelete: return es ? "Eliminar (clic otra vez para confirmar)" : "Delete (click again to confirm)";
    case T::Done: return es ? "Terminar  (Esc)" : "Done  (Esc)";
    default: return {};
  }
}
}  // namespace

void App::layoutUi(const EditSurface& e) {
  m_scrollInfo.clear();
  m_ui.clear();
  m_uiOutput = e.output;
  if (m_wallPatchPicking) return;
  const float W = static_cast<float>(e.w), H = static_cast<float>(e.h);
  if (cleanPreview()) {
    if (m_cleanPreview) {
      const float pw = 166, ph = 34;
      m_ui.push_back({UiControl::CleanView, {W - pw - 18, H - ph - 18, pw, ph}, -1, "restore"});
    }
    return;
  }
  const TextStyle chipText{.family = "Space Grotesk", .size = 13, .weight = 600};

  // ── toolbar: a row (automatic, or placed by hand) or a column against a side ──
  // Automatic: centred at the top, or at the bottom while a widget lies under
  // it at the top. Dragged by its grip anywhere it stays there; let go near
  // the left or right edge it stands up as a column there. A double click on
  // the grip gives it back to the automatic place.
  struct Item {
    UiControl::Type type;
    float w;  // its length along the bar
    std::string value;
  };
  const bool manual = m_panelPos.count("toolbar") > 0;
  const int side = manual ? m_barSide : 0;  // -1 left column, 1 right column, 0 a row
  const bool vertical = side != 0;
  std::vector<Item> items = {{UiControl::Plus, kBtn, ""},   {UiControl::Panel, kSep, "sep"},
                             {UiControl::Undo, kBtn, ""},   {UiControl::Redo, kBtn, ""},
                             {UiControl::Panel, kSep, "sep"}, {UiControl::Magnet, kBtn, ""},
                             {UiControl::Grid, kBtn, ""},   {UiControl::CleanView, kBtn, ""},
                             {UiControl::Panel, kSep, "sep"},
                             {UiControl::Saves, vertical || W < 560 ? kBtn : 104.0F, ""},  {UiControl::Walls, kBtn, ""},  {UiControl::Layers, kBtn, ""},
                             {UiControl::Paint, kBtn, ""},  {UiControl::Panel, kSep, "sep"}};
  // a chip per widget while they fit on a row (the Layers panel lists them all)
  std::vector<Item> chips;
  float chipsW = 0;
  for (auto& w : m_widgets) {
    if (!w->impl || w->output != e.output || w->cfg.hidden) continue;
    float tw = 0, th = 0, b = 0;
    TextRenderer::measure(displayLayerName(*w), chipText, tw, th, b);
    chips.push_back({UiControl::Chip, tw + 44, w->cfg.id});
    chipsW += tw + 44 + kGap;
  }
  float fixedW = 24 + kSep + kBtn + kBtn + kGap + 44 + 2 * kGap + 18;
  for (auto& it : items) fixedW += it.w + kGap;
  if (!vertical && fixedW + chipsW + kSep + kGap <= W - 24) {
    items.insert(items.end(), chips.begin(), chips.end());
    items.push_back({UiControl::Panel, kSep, "sep"});
  }
  items.push_back({UiControl::Guide, kBtn, ""});
  items.push_back({UiControl::Help, kBtn, ""});
  items.push_back({UiControl::Done, vertical ? kBtn : kBtn + 44, ""});
  constexpr float kGrip = 22;  // the grip at the bar's start
  float total = kGrip + 4;
  for (auto& it : items) total += it.w + kGap;
  total += 12 - kGap;
  float bx = std::round((W - total) / 2), by = kBarY;
  if (vertical) {
    // a column: as wide as the row is tall, against its side
    bx = side < 0 ? 12.0F : W - kBarH - 12;
    by = std::clamp(m_panelPos["toolbar"].second, 12.0F, std::max(12.0F, H - total - 12));
  } else if (manual) {
    const auto [mx, my] = m_panelPos["toolbar"];
    bx = std::clamp(mx, 0.0F, std::max(0.0F, W - total));
    by = std::clamp(my, 0.0F, std::max(0.0F, H - kBarH));
  } else {
    // at the top, unless a widget lies there: then the bottom (and back once
    // the top is clear; it stays up when both edges are taken)
    const float bottomY = H - kBarH - 24;
    auto covered = [&](float y) {
      const Rect r{bx - 12, y - 12, total + 24, kBarH + 24};
      for (auto& w : m_widgets) {
        if (!w->impl || w->output != e.output || w->cfg.hidden || w->impl->fullscreen()) continue;
        const Box vb = visualBox(w->cfg);
        if (vb.x < r.x + r.w && r.x < vb.x + vb.w && vb.y < r.y + r.h && r.y < vb.y + vb.h) return true;
      }
      return false;
    };
    bool& bottom = m_barBottom[e.output ? e.output->name : std::string()];
    if (!bottom && covered(kBarY) && !covered(bottomY)) bottom = true;
    else if (bottom && (!covered(kBarY) || covered(bottomY))) bottom = covered(kBarY) && !covered(bottomY);
    by = bottom ? bottomY : kBarY;
  }
  m_barY = by;
  m_barSide = side;
  // the room the panels have: beside a column, or above / below a row
  m_areaLeft = side < 0 ? bx + kBarH + 12 : 12.0F;
  m_areaRight = side > 0 ? bx - 12 : W - 12;
  const bool barBelow = !vertical && by + kBarH / 2 > H / 2;
  m_barBelow = barBelow;
  m_areaTop = vertical ? 14.0F : barBelow ? 14.0F : by + kBarH + 14;
  m_areaBottom = vertical ? H - 16 : barBelow ? by - 12 : H - 16;
  m_barRect = vertical ? Rect{bx, by, kBarH, total} : Rect{bx, by, total, kBarH};
  m_ui.push_back({UiControl::Panel, m_barRect, -1, "toolbar"});
  m_ui.push_back({UiControl::PanelGrab, vertical ? Rect{bx, by, kBarH, kGrip + 4} : Rect{bx, by, kGrip + 4, kBarH}, -1, "toolbar"});
  float x = (vertical ? by : bx) + kGrip + 4;
  Rect addRect, savesRect;
  for (auto& it : items) {
    const float h = it.type == UiControl::Chip ? kChipH : kBtn;
    const Rect r = vertical ? Rect{bx + (kBarH - kBtn) / 2, x, kBtn, it.w} : Rect{x, by + (kBarH - h) / 2, it.w, h};
    if (it.value != "sep") m_ui.push_back({it.type, r, -1, it.value});
    if (it.type == UiControl::Plus) addRect = r;
    if (it.type == UiControl::Saves) savesRect = r;
    x += it.w + kGap;
  }

  // ── inspector of the selected widget ──
  Widget* w = m_selected;
  if (!m_savesOpen && !m_guideOpen && w && w->output == e.output && w->impl && !multiSelected()) {  // several picked: the Layers panel
    m_inspSchema = inspectorSchema(*w, m_elExpanded);
    if (m_sceneAnimationInspector) {
      std::erase_if(m_inspSchema, [](const PropSpec& p) { return !p.key.starts_with("scene_") && p.key != "_sec6"; });
      m_inspSchema.push_back({PropSpec::Action, "_all_widget_settings", "All widget settings", "Todos los ajustes del widget"});
    }
    if (!m_pickNote.empty()) {  // why the chooser did not open, under the files
      size_t at = 0;
      for (size_t i = 0; i < m_inspSchema.size(); ++i)
        if (m_inspSchema[i].kind == PropSpec::File) at = i + 1;
      if (at > 0) {
        PropSpec note;
        note.kind = PropSpec::File;
        note.key = "_note";
        note.def = -1;
        note.labelEn = note.labelEs = m_pickNote;
        m_inspSchema.insert(m_inspSchema.begin() + static_cast<long>(at), note);
      }
    }
    // under "depth": fetch the model, or dynamic video depth controls
    if (w->cfg.type == "filter") {
      for (size_t i = 0; i < m_inspSchema.size(); ++i)
        if (m_inspSchema[i].key == "_pt_add") {
          PropSpec layerBtn;
          layerBtn.kind = PropSpec::Action;
          layerBtn.key = "_pt_layer";
          layerBtn.labelEn = "+ New particle layer";
          layerBtn.labelEs = "+ Nueva capa de partículas";
          m_inspSchema.insert(m_inspSchema.begin() + static_cast<long>(i) + 1, layerBtn);
          break;
        }
    }
    if (w->cfg.depth && !depthLocked() && m_config.depthModel) {
      for (size_t i = 0; i < m_inspSchema.size(); ++i)
        if (m_inspSchema[i].key == "depth") {
          size_t insertAt = i + 1;
          if (m_depthGen.needsModel() || m_depthGen.downloading() || m_depthGen.computing()) {
            PropSpec fetch;
            fetch.kind = PropSpec::Action;
            fetch.key = "_depth_model";
            m_inspSchema.insert(m_inspSchema.begin() + static_cast<long>(insertAt), fetch);
            ++insertAt;
          }
          const std::string vwall = currentVideoWallpaper(w->output);
          if (!vwall.empty() && m_depthGen.canRun()) {
            PropSpec vd;
            vd.kind = PropSpec::Action;
            vd.key = "_depth_video";
            const bool hasDyn = !m_depthGen.videoComputing() && w->output && m_depth.hasVideoTrack(w->output->name);
            if (m_depthGen.videoComputing()) vd.options = {"progress", "cancel"};
            else if (hasDyn) vd.options = {"rebuild", "clear"};
            m_inspSchema.insert(m_inspSchema.begin() + static_cast<long>(insertAt), vd);
          }
          break;
        }
    }
    // Compact exact geometry & 1-click alignment section for non-fullscreen widgets
    if (!w->impl->fullscreen() && !w->cfg.locked) {
      PropSpec gh;
      gh.kind = PropSpec::Header;
      gh.key = "_geom_hdr";
      gh.labelEn = "Geometry";
      gh.labelEs = "Geometría";
      m_inspSchema.push_back(gh);
      PropSpec xywh;
      xywh.kind = PropSpec::Action;
      xywh.key = "_geom_xywh";
      m_inspSchema.push_back(xywh);
      PropSpec al;
      al.kind = PropSpec::Action;
      al.key = "_geom_align";
      m_inspSchema.push_back(al);
    }
    const auto& schema = m_inspSchema;
    auto panelWFor = [&](const std::string& name, float defW, float minW, float maxW) {
      if (auto it = m_panelSize.find(name); it != m_panelSize.end() && it->second.first > 0)
        return std::clamp(it->second.first, minW, std::max(minW, maxW));
      return defW;
    };
    auto panelHLimFor = [&](const std::string& name, float defMax, float minH, float maxH) {
      if (auto it = m_panelSize.find(name); it != m_panelSize.end() && it->second.second > 0)
        return std::clamp(it->second.second, minH, std::max(minH, maxH));
      return defMax;
    };
    const float inspW = panelWFor("inspector", kPanelW, 260, std::min(560.0F, W - 24));
    // the rows start 6 px under the title (drawUi and the controls below):
    // that and as much under the last row count too, or the last row stays
    // a few px under the footer, never wholly visible, and so never clickable
    float contentH = kHeadH + kFootH + 12;
    bool secFolded = false;
    for (const auto& p : schema) {
      if (p.kind == PropSpec::Header) {
        secFolded = m_foldedSections.contains(w->cfg.type + ":" + p.labelEn);
        contentH += kRowH;
        continue;
      }
      if (secFolded) continue;
      contentH += p.kind == PropSpec::Color ? kColorRowH : kRowH;
    }
    const float top = m_areaTop;
    const float maxH = panelHLimFor("inspector", m_areaBottom - top, 180, m_areaBottom - top);
    const bool folded = m_collapsed.count("inspector") > 0;  // only the title shows
    const float panelH = folded ? kHeadH + 6 : std::min(contentH, maxH);
    const float placeH = std::min(contentH, maxH);  // placed as if open, so folding does not move it
    if (!folded) m_inspScroll = std::clamp(m_inspScroll, 0.0F, std::max(0.0F, contentH - placeH));
    float px, py;
    if (w->impl->fullscreen()) {  // a frame owns the screen: dock at the right
      px = W - inspW - 24;
      py = top;
    } else {
      // beside what is seen (turned, warped or pinned), never over it
      const Box vb = visualBox(w->cfg);
      px = static_cast<float>(vb.x + vb.w) + 16;
      if (px + inspW > W - 12) px = static_cast<float>(vb.x) - 16 - inspW;
      if (px < 12) px = W - inspW - 16;
      // never over the toolbar standing as a column at a side
      px = std::clamp(px, m_areaLeft, std::max(m_areaLeft, m_areaRight - inspW));
      const bool clone = w->cfg.type == "shape" && w->cfg.options["fill"].value_or(std::string()) == "wallpaper_clone";
      py = clone ? top : std::clamp(static_cast<float>(vb.y), top, std::max(top, m_areaBottom - placeH));
      if (handPlaced(w->cfg)) {
        // a point under the panel could not be grabbed: take the far side of the screen instead
        const double* hp = handlePoints(w->cfg);
        auto covers = [&](float x0) {
          for (int i = 0; i < handleCount(w->cfg); ++i)
            if (hp[2 * i] > x0 - 20 && hp[2 * i] < x0 + inspW + 20 && hp[2 * i + 1] > py - 20 && hp[2 * i + 1] < py + placeH + 20)
              return true;
          return false;
        };
        if (covers(px)) px = (vb.x + vb.w / 2.0F > W / 2) ? 16 : W - inspW - 16;
      }
    }
    if (auto it = m_panelPos.find("inspector"); it != m_panelPos.end()) {  // where the user put it
      px = std::clamp(it->second.first, 0.0F, std::max(0.0F, W - inspW));
      py = std::clamp(it->second.second, 0.0F, std::max(0.0F, H - panelH));  // folded, it may sit low
    }
    m_ui.push_back({UiControl::Panel, {px, py, inspW, panelH}, -1, "inspector"});
    m_ui.push_back({UiControl::PanelGrab, {px, py, inspW, kHeadH}, -1, "inspector"});  // drag by the title
    m_ui.push_back({UiControl::Collapse, {px + inspW - 58, py + 11, 24, 24}, -1, "inspector"});
    if (!folded) {
      float y = py + kHeadH - m_inspScroll + 6;  // same origin as drawUi
      auto visible = [&](const Rect& r) { return r.y >= py + kHeadH - 2 && r.y + r.h <= py + panelH - kFootH + 2; };
      const float cx = px + kLabelW + 14, cw = inspW - kLabelW - 28;
      bool rowFolded = false;
      for (size_t i = 0; i < schema.size(); ++i) {
        const auto& p = schema[i];
        const int idx = static_cast<int>(i);
        if (p.kind == PropSpec::Header) {
          const std::string sk = w->cfg.type + ":" + p.labelEn;
          rowFolded = m_foldedSections.contains(sk);
          Rect hr{px + 10, y + 2, inspW - 20, kRowH - 4};
          if (visible(hr)) m_ui.push_back({UiControl::SectionToggle, hr, idx, sk});
          y += kRowH;
          continue;
        }
        if (rowFolded) continue;
        if (p.kind == PropSpec::Enum) {
          Rect prev{cx, y + 4, 24, 22}, next{cx + cw - 24, y + 4, 24, 22};
          if (visible(prev)) {
            m_ui.push_back({UiControl::Prev, prev, idx});
            m_ui.push_back({UiControl::Next, {cx + 24, y + 4, cw - 48, 22}, idx});
            m_ui.push_back({UiControl::Next, next, idx});
          }
          y += kRowH;
        } else if (p.kind == PropSpec::Bool) {
          Rect t{cx + cw - 38, y + 5, 38, 20};
          const bool locked = depthLocked() && std::string_view(p.key) == "depth";
          if (visible(t) && !locked) m_ui.push_back({UiControl::Toggle, t, idx});
          y += kRowH;
        } else if (p.kind == PropSpec::Number) {
          Rect sr{cx, y + 5, cw - 46, 20};
          Rect nr{cx + cw - 44, y + 3, 44, 24};
          const bool locked = depthLocked() && std::string_view(p.key) == "depth_level";
          if (visible(sr) && !locked) {
            m_ui.push_back({UiControl::Slider, sr, idx});
            m_ui.push_back({UiControl::NumberEdit, nr, idx, p.key});
          }
          y += kRowH;
        } else if (p.kind == PropSpec::Element) {
          Rect show{cx + cw - 38, y + 5, 38, 20};
          if (visible(show)) {
            m_ui.push_back({UiControl::ElemExpand, {px + 8, y, kLabelW + cw - 104, kRowH}, idx});
            if (p.options.empty()) {  // "fixed": the structure keeps its layout
              m_ui.push_back({UiControl::ElemUp, {cx + cw - 38 - 58, y + 4, 24, 22}, idx});
              m_ui.push_back({UiControl::ElemDown, {cx + cw - 38 - 32, y + 4, 24, 22}, idx});
            }
            m_ui.push_back({UiControl::ElemShow, show, idx});
          }
          y += kRowH;
        } else if (p.kind == PropSpec::Font) {
          Rect f{cx, y + 3, cw, 24};
          if (visible(f)) m_ui.push_back({UiControl::FontPick, f, idx});
          y += kRowH;
        } else if (p.kind == PropSpec::Text) {
          Rect f{cx, y + 3, cw, 24};
          if (visible(f)) m_ui.push_back({UiControl::TextField, f, idx});
          y += kRowH;
        } else if (p.kind == PropSpec::Action && p.key == "_geom_xywh") {
          const float bw = (inspW - 32 - 18) / 4;
          const char* keys[4] = {"_x", "_y", "_w", "_h"};
          for (int k = 0; k < 4; ++k) {
            Rect r{px + 16 + k * (bw + 6), y + 3, bw, 24};
            if (visible(r)) m_ui.push_back({UiControl::NumberEdit, r, idx, keys[k]});
          }
          y += kRowH;
        } else if (p.kind == PropSpec::Action && p.key == "_geom_align") {
          const float bw = (inspW - 32 - 25) / 6;
          const char* modes[6] = {"left", "center_h", "right", "top", "center_v", "bottom"};
          for (int k = 0; k < 6; ++k) {
            Rect r{px + 16 + k * (bw + 5), y + 3, bw, 24};
            if (visible(r)) m_ui.push_back({UiControl::AlignBtn, r, idx, modes[k]});
          }
          y += kRowH;
        } else if (p.kind == PropSpec::Action && p.key.starts_with("_remove:")) {
          Rect r{px + inspW - 16 - 76, y + 3, 76, 24};  // the name, then "Remove" at the end
          if (visible(r)) m_ui.push_back({UiControl::Action, r, idx});
          y += kRowH;
        } else if (p.kind == PropSpec::Action) {
          Rect r{px + 16, y + 3, inspW - 32, 24};
          if (visible(r)) {
            if (p.options.size() == 2) {  // two buttons side by side
              const float half = (r.w - 8) / 2;
              m_ui.push_back({UiControl::Action, {r.x, r.y, half, r.h}, idx, p.options[0]});
              m_ui.push_back({UiControl::Action, {r.x + half + 8, r.y, half, r.h}, idx, p.options[1]});
            } else {
              m_ui.push_back({UiControl::Action, r, idx});
            }
          }
          y += kRowH;
        } else if (p.kind == PropSpec::File) {
          Rect x{px + inspW - 16 - 24, y + 3, 24, 24};
          if (p.def >= 0 && visible(x)) m_ui.push_back({UiControl::FileRemove, x, idx});
          y += kRowH;
        } else {
          const auto& sw = p.options.empty() ? colorSwatches() : p.options;
          const size_t slots = sw.size() + 1;  // the swatches, then the picker
          const float size = 20, gap = (inspW - 28 - slots * size) / (slots - 1);
          for (size_t k = 0; k < sw.size(); ++k) {
            Rect r{px + 14 + k * (size + gap), y + 26, size, size};
            if (visible(r)) m_ui.push_back({UiControl::Swatch, r, idx, sw[k]});
          }
          Rect more{px + 14 + sw.size() * (size + gap), y + 26, size, size};
          if (visible(more)) m_ui.push_back({UiControl::ColorMore, more, idx});
          y += kColorRowH;
        }
      }
      const float fy = py + panelH - kFootH + 8;
      m_ui.push_back({UiControl::Duplicate, {px + 14, fy, (inspW - 38) / 2, 30}});
      m_ui.push_back({UiControl::Delete, {px + 24 + (inspW - 38) / 2, fy, (inspW - 38) / 2, 30}});
      addScrollBar("inspector", {px + inspW - 10, py + kHeadH + 4, 5, panelH - kHeadH - kFootH - 8}, contentH - kHeadH - kFootH,
                   placeH - kHeadH - kFootH, m_inspScroll);
      // resize handles: right edge (1), bottom edge (2), corner (3) — keep clear of the scrollbar thumb
      m_ui.push_back({UiControl::PanelResize, {px + inspW - 3, py + kHeadH, 7, std::max(0.0F, panelH - kHeadH - 14)}, 1, "inspector"});
      m_ui.push_back({UiControl::PanelResize, {px + 14, py + panelH - 5, std::max(0.0F, inspW - 28), 8}, 2, "inspector"});
      m_ui.push_back({UiControl::PanelResize, {px + inspW - 14, py + panelH - 14, 16, 16}, 3, "inspector"});
    }
  }

  // ── floating alignment bar when multiple widgets are selected ──
  if (multiSelected() && !m_paintMode && !m_savesOpen && !m_helpOpen && !m_guideOpen && m_selected && m_selected->output == e.output) {
    const char* modes[8] = {"left", "hcenter", "right", "top", "vcenter", "bottom", "same_w", "same_h"};
    const float bw = 42, gap = 5, padX = 10;
    const float aw = 8 * bw + 7 * gap + 2 * padX, ah = 36;
    const float ax = std::clamp((W - aw) / 2, 12.0F, std::max(12.0F, W - aw - 12));
    const float ay = m_barBelow ? std::max(14.0F, m_barY - ah - 10) : m_areaTop;
    m_ui.push_back({UiControl::Panel, {ax, ay, aw, ah}, -1, "alignbar"});
    for (int k = 0; k < 8; ++k)
      m_ui.push_back({UiControl::AlignBtn, {ax + padX + k * (bw + gap), ay + 6, bw, 24}, -1, modes[k]});
  }

  // ── layers panel (docked left, or right of the inspector's side) ──
  if (m_layersOpen && !m_paintMode) {
    const auto rows = layerItems(e.output);
    const float top = m_areaTop;
    const int n = static_cast<int>(rows.size());
    float layW = kLayersW;
    float layMaxH = m_areaBottom - top;
    if (auto it = m_panelSize.find("layers"); it != m_panelSize.end()) {
      if (it->second.first > 0) layW = std::clamp(it->second.first, 240.0F, std::max(240.0F, std::min(520.0F, W - 24)));
      if (it->second.second > 0) layMaxH = std::clamp(it->second.second, 180.0F, std::max(180.0F, m_areaBottom - top));
    }
    m_layerRows = std::max(3, static_cast<int>((layMaxH - kLayersHead - kLayersFoot - 8) / kLayerPitch));
    m_layersScroll = std::clamp(m_layersScroll, 0, std::max(0, n - m_layerRows));
    const int shown = std::min(m_layerRows, n - m_layersScroll);
    const bool folded = m_collapsed.count("layers") > 0;
    const float ph = folded ? kLayersHead + 6
                            : kLayersHead + std::max(1, shown) * kLayerPitch + 8 + kLayersFoot + (m_layersScroll + shown < n ? 18.0F : 0.0F);
    float px = 24, py = top;
    for (const UiControl& c : m_ui)
      if (c.type == UiControl::Panel && c.value == "inspector" && c.r.x < px + layW && px < c.r.x + c.r.w)
        px = W - layW - 24;
    if (auto it = m_panelPos.find("layers"); it != m_panelPos.end()) {
      px = std::clamp(it->second.first, 0.0F, std::max(0.0F, W - layW));
      py = std::clamp(it->second.second, 0.0F, std::max(0.0F, H - ph));
    }
    m_ui.push_back({UiControl::Panel, {px, py, layW, ph}, -1, "layers"});
    m_ui.push_back({UiControl::PanelGrab, {px, py, layW, kLayersHead}, -1, "layers"});
    m_ui.push_back({UiControl::Collapse, {px + layW - 58, py + 13, 24, 24}, -1, "layers"});
    if (!folded) {
      float y = py + kLayersHead;
      for (int k = 0; k < shown; ++k) {
        const int i = m_layersScroll + k;
        const LayerItem& it = rows[static_cast<size_t>(i)];
        const std::string key = it.w ? "w:" + it.w->cfg.id : "g:" + it.group;
        const Rect row{px + 8, y, layW - 16, kLayerRowH};
        m_ui.push_back({UiControl::LayerRow, row, i, key});
        if (!it.w) m_ui.push_back({UiControl::LayerFold, {row.x + 2, row.y + 4, 24, 24}, i, key});
        m_ui.push_back({UiControl::LayerEye, {row.x + row.w - 56, row.y + 4, 24, 24}, i, key});
        m_ui.push_back({UiControl::LayerLock, {row.x + row.w - 28, row.y + 4, 24, 24}, i, key});
        y += kLayerPitch;
      }
      const float fy = py + ph - kLayersFoot + 8, bw = (layW - 28 - 18) / 4;
      const UiControl::Type foot[] = {UiControl::LayerGroup, UiControl::LayerUngroup, UiControl::LayerUp, UiControl::LayerDown};
      for (int k = 0; k < 4; ++k) m_ui.push_back({foot[k], {px + 14 + k * (bw + 6), fy, bw, 32}});
      addScrollBar("layers", {px + layW - 10, py + kLayersHead, 5, std::max(1, shown) * kLayerPitch - 2}, static_cast<float>(n),
                   static_cast<float>(m_layerRows), static_cast<float>(m_layersScroll));
      m_ui.push_back({UiControl::PanelResize, {px + layW - 3, py + kLayersHead, 7, std::max(0.0F, ph - kLayersHead - 14)}, 1, "layers"});
      m_ui.push_back({UiControl::PanelResize, {px + 14, py + ph - 5, std::max(0.0F, layW - 28), 8}, 2, "layers"});
      m_ui.push_back({UiControl::PanelResize, {px + layW - 14, py + ph - 14, 16, 16}, 3, "layers"});
    }
  }

  // ── depth brush panel (docked left) ──
  if (m_paintMode) {
    float px = std::max(24.0F, m_areaLeft), py = m_areaTop;
    // not over the inspector: the other side of the screen
    for (const UiControl& c : m_ui)
      if (c.type == UiControl::Panel && c.value == "inspector" && c.r.x < px + kPaintW && px < c.r.x + c.r.w)
        px = c.r.x + c.r.w / 2 < W / 2 ? W - kPaintW - 24 : 24;
    if (auto it = m_panelPos.find("paint"); it != m_panelPos.end()) {
      px = std::clamp(it->second.first, 0.0F, std::max(0.0F, W - kPaintW));
      py = it->second.second;
    }
    py = std::clamp(py, 0.0F, std::max(0.0F, H - kPaintH - 8));  // a short screen: up over the toolbar's row
    const bool folded = m_collapsed.count("paint") > 0;
    m_ui.push_back({UiControl::Panel, {px, py, kPaintW, folded ? 56.0F : kPaintH}, -1, "paint"});
    m_ui.push_back({UiControl::PanelGrab, {px, py, kPaintW, 48}, -1, "paint"});
    m_ui.push_back({UiControl::Collapse, {px + kPaintW - 58, py + 16, 24, 24}, -1, "paint"});
    if (!folded) {
      // what it paints: the depth, or one of the four effect masks
      const float dw = 104, mw = (kPaintW - 28 - dw - 4 * 6) / 4;
      m_ui.push_back({UiControl::PaintTarget, {px + 14, py + 80, dw, 30}, -1, "0"});
      for (int t = 1; t <= 4; ++t)
        m_ui.push_back({UiControl::PaintTarget, {px + 14 + dw + 6 + (t - 1) * (mw + 6), py + 80, mw, 30}, -1, std::to_string(t)});
      const float sw4 = (kPaintW - 28 - 18) / 4;
      for (int t = 0; t < 4; ++t)
        m_ui.push_back({UiControl::PaintSelect, {px + 14 + t * (sw4 + 6), py + 136, sw4, 48}, -1, std::to_string(t)});
      const float aw = (kPaintW - 28 - 12) / 3;
      if (m_paintTarget > 0) {  // a mask: add or take out
        const float hw = (kPaintW - 28 - 6) / 2;
        for (int t = 0; t < 2; ++t) m_ui.push_back({UiControl::PaintTool, {px + 14 + t * (hw + 6), py + 216, hw, 34}, -1, std::to_string(t)});
      } else {
        for (int t = 0; t < 5; ++t)
          m_ui.push_back({UiControl::PaintTool, {px + 14 + (t % 3) * (aw + 6), py + 216 + (t / 3) * 40, aw, 34}, -1, std::to_string(t)});
      }
      if (m_selectTool <= 1) m_ui.push_back({UiControl::PaintSize, {px + 14, py + 324, kPaintW - 28 - 60, 20}});
      if (m_selectTool == 0 || m_selectTool == 2) m_ui.push_back({UiControl::PaintSmart, {px + kPaintW - 14 - 38, py + 358, 38, 20}});
      m_ui.push_back({UiControl::PaintZoomOut, {px + 14, py + 392, 34, 30}});
      m_ui.push_back({UiControl::PaintZoomIn, {px + 14 + 34 + 70, py + 392, 34, 30}});
      m_ui.push_back({UiControl::PaintZoomReset, {px + kPaintW - 14 - 56, py + 392, 56, 30}});
      const float hb = (kPaintW - 28 - 8) / 2;
      m_ui.push_back({UiControl::PaintUndo, {px + 14, py + 434, hb, 32}});
      m_ui.push_back({UiControl::PaintClear, {px + 22 + hb, py + 434, hb, 32}});
    }
  }

  // ── popovers last: drawn on top, hit first ──
  if (m_galleryOpen) {
    // by kind, each under its title: two columns, or three or four when two
    // would not fit the screen's height
    const auto& groups = galleryGroups();
    auto heightFor = [&](int cols) {
      float h = 10;
      for (const GalleryGroup& g : groups) h += kGalleryHead + ((static_cast<int>(g.items.size()) + cols - 1) / cols) * 70.0F;
      return h;
    };
    const float room = vertical ? H - 24 : m_areaBottom - m_areaTop;
    int cols = 2;
    while (cols < 4 && heightFor(cols) > room) ++cols;
    const float cardW = 266.0F, cardPitch = 274.0F;
    const float pw = cols * cardPitch + 8;
    const float ph = heightFor(cols);
    float gx = std::clamp(addRect.x - 10, 12.0F, std::max(12.0F, W - pw - 12));
    float gy = barBelow ? m_barY - 10 - ph : m_barY + kBarH + 10;
    if (vertical) {  // beside the column, level with the button
      gx = side < 0 ? m_barRect.x + m_barRect.w + 10 : m_barRect.x - 10 - pw;
      gy = std::clamp(addRect.y - 8, 12.0F, std::max(12.0F, H - ph - 12));
    }
    m_ui.push_back({UiControl::Panel, {gx, gy, pw, ph}, -1, "gallery"});
    float y = gy + 8;
    for (size_t g = 0; g < groups.size(); ++g) {
      m_ui.push_back({UiControl::Panel, {gx + 8, y, pw - 16, kGalleryHead}, static_cast<int>(g), "gallery-head"});
      y += kGalleryHead;
      const auto& items = groups[g].items;
      for (size_t i = 0; i < items.size(); ++i)
        m_ui.push_back({UiControl::GalleryItem, {gx + 8 + (i % cols) * cardPitch, y + (i / cols) * 70.0F, cardW, 62}, -1, items[i]});
      y += ((items.size() + cols - 1) / cols) * 70.0F;
    }
  }
  // the effect / particle picker, beside the inspector it was opened from
  if (!m_addPicker.empty() && !(m_selected && m_selected->cfg.id == m_addPickerFor) && m_pendingSelect != m_addPickerFor)
    m_addPicker.clear();  // the widget it was for is no longer the one in the inspector
  if (m_addPicker == "shape" && m_selected && m_selected->output == e.output) {
    Rect insp{};
    for (const UiControl& c : m_ui)
      if (c.type == UiControl::Panel && c.value == "inspector") insp = c.r;
    const float panelW = std::min(342.0F, std::max(1.0F, m_areaRight - m_areaLeft));
    const float available = m_areaBottom - m_areaTop;
    constexpr float pitch = 36, heading = 44;
    const auto& names = ShapeWidget::shapes();
    const int rows = (static_cast<int>(names.size()) + 1) / 2;
    m_shapePickerRows = std::clamp(static_cast<int>((available - heading - 28) / pitch), 1, rows);
    m_shapePickerScroll = std::clamp(m_shapePickerScroll, 0, rows - m_shapePickerRows);
    const float panelH = heading + m_shapePickerRows * pitch + 26;
    float x = insp.x - panelW - 10;
    if (x < m_areaLeft) x = insp.x + insp.w + 10;
    x = std::clamp(x, m_areaLeft, std::max(m_areaLeft, m_areaRight - panelW));
    const float y = std::clamp(insp.y, m_areaTop, std::max(m_areaTop, m_areaBottom - panelH));
    m_ui.push_back({UiControl::Panel, {x, y, panelW, panelH}, -1, "shape-picker"});
    const float cellW = (panelW - 32) / 2;
    for (int row = 0; row < m_shapePickerRows; ++row)
      for (int col = 0; col < 2; ++col) {
        const int i = 2 * (m_shapePickerScroll + row) + col;
        if (static_cast<size_t>(i) >= names.size()) break;
        m_ui.push_back({UiControl::AddPick, {x + 12 + col * (cellW + 8), y + heading + row * pitch, cellW, 30}, i, names[i]});
      }
  } else if (!m_addPicker.empty() && m_addPicker != "shape" && m_selected) {
    Rect insp{};
    for (const UiControl& c : m_ui)
      if (c.type == UiControl::Panel && c.value == "inspector") insp = c.r;
    const bool fx = m_addPicker == "fx";
    struct Pick {
      std::string key, category;
    };
    std::vector<Pick> picks;
    if (fx) {
      for (const EffectSpec& e : effectLibrary().all())
        if (effectLibrary().brokenWhy(e).empty() && !m_selected->cfg.options[effectKey(e.id)].value_or(false))
          picks.push_back({effectKey(e.id), e.category});
    } else {
      for (const ParticleDef& d : particleLibrary().all())
        if (d.error.empty() && !m_selected->cfg.options[particleKey(d.id)].value_or(false))
          picks.push_back({particleKey(d.id), d.category});
    }
    const std::span<const PickerGroup> groups = fx ? std::span<const PickerGroup>(kEffectGroups) : std::span<const PickerGroup>(kParticleGroups);
    auto groupOf = [&](const std::string& category) {
      for (size_t g = 0; g + 1 < groups.size(); ++g)
        if (category == groups[g].id) return g;
      return groups.size() - 1;  // the person's own, and any kind undershell does not know
    };
    constexpr float kPickW = 300, kChipW = 134, kChipH = 30, kChipPitch = 36;
    float ph = 48 + 10;
    for (size_t g = 0; g < groups.size(); ++g) {
      const auto n = std::ranges::count_if(picks, [&](const Pick& p) { return groupOf(p.category) == g; });
      if (n > 0) ph += kGalleryHead + ((n + 1) / 2) * kChipPitch;
    }
    if (picks.empty()) ph += 30;
    float px = insp.w > 0 ? insp.x - kPickW - 10 : W - kPickW - 24;
    if (px < 12) px = insp.x + insp.w + 10;
    const float py = std::clamp(insp.w > 0 ? insp.y : m_areaTop, 12.0F, std::max(12.0F, H - ph - 12));
    m_ui.push_back({UiControl::Panel, {px, py, kPickW, ph}, -1, "addpicker"});
    float y = py + 48;
    for (size_t g = 0; g < groups.size(); ++g) {
      int k = 0;
      for (const Pick& p : picks) {
        if (groupOf(p.category) != g) continue;
        if (k == 0) {
          m_ui.push_back({UiControl::Panel, {px + 12, y, kPickW - 24, kGalleryHead}, static_cast<int>(g), "addpicker-head"});
          y += kGalleryHead;
        }
        m_ui.push_back({UiControl::AddPick, {px + 12 + (k % 2) * (kChipW + 8), y + (k / 2) * kChipPitch, kChipW, kChipH}, -1, p.key});
        ++k;
      }
      if (k > 0) y += ((k + 1) / 2) * kChipPitch;
    }
  }
  if (m_savesOpen && m_sceneTab != 2) layoutScenes(savesRect);
  if (m_savesOpen && m_sceneTab == 2) {
    const float saveW = std::min(kSavesW, std::max(1.0F, W - 24));
    const int n = static_cast<int>(m_saves.size());
    // as many rows as the screen has room for
    m_saveRows = std::clamp(static_cast<int>((m_areaBottom - m_areaTop - kSavesHead - 94 - 28) / kSavePitch), 1, kSaveRowsMax);
    const int kSaveRows = m_saveRows;
    m_saveScroll = std::clamp(m_saveScroll, 0, std::max(0, n - kSaveRows));
    const int shown = std::min(kSaveRows, n - m_saveScroll);
    const float sh = kSavesHead + 94 + (n == 0 ? 56 : shown * kSavePitch) + 10 + (n > kSaveRows ? 18 : 0);
    float sx = std::clamp(savesRect.x + savesRect.w / 2 - saveW / 2, 12.0F, W - saveW - 12);
    float sy = barBelow ? m_barY - 10 - sh : m_barY + kBarH + 10;
    if (vertical) {
      sx = side < 0 ? m_barRect.x + m_barRect.w + 10 : m_barRect.x - 10 - saveW;
      sy = std::clamp(savesRect.y - 8, 12.0F, std::max(12.0F, H - sh - 12));
    }
    m_ui.push_back({UiControl::Panel, {sx, sy, saveW, sh}, -1, "saves"});
    const float tabW = (saveW - 44) / 3;
    int tab = 0;
    for (const char* name : {"composition", "automation", "profiles"}) {
      m_ui.push_back({UiControl::SceneAction, {sx + 14 + tab * (tabW + 8), sy + 43, tabW, 34}, -1, name});
      ++tab;
    }
    m_ui.push_back({UiControl::SaveNew, {sx + 14, sy + kSavesHead, saveW - 28, 38}});
    const float bundleW = (saveW - 36) / 2;
    m_ui.push_back({UiControl::SceneBundle, {sx + 14, sy + kSavesHead + 44, bundleW, 34}, -1, "import"});
    m_ui.push_back({UiControl::SceneBundle, {sx + 22 + bundleW, sy + kSavesHead + 44, bundleW, 34}, -1, "export"});
    float ry = sy + kSavesHead + 94;
    for (int k = 0; k < shown; ++k) {
      const SavedLayout& sv = m_saves[static_cast<size_t>(m_saveScroll + k)];
      const Rect row{sx + 14, ry, saveW - 28, kSaveRowH};
      m_ui.push_back({UiControl::SaveRow, row, -1, sv.id});
      float bx = row.x + row.w - 10 - 28;
      const float by = row.y + (row.h - 28) / 2;
      m_ui.push_back({UiControl::SaveDelete, {bx, by, 28, 28}, -1, sv.id});
      bx -= 32;
      m_ui.push_back({UiControl::SaveRename, {bx, by, 28, 28}, -1, sv.id});
      bx -= 32;
      m_ui.push_back({UiControl::SaveOverwrite, {bx, by, 28, 28}, -1, sv.id});
      bx -= 74;
      m_ui.push_back({UiControl::SaveLoad, {bx, by, 68, 28}, -1, sv.id});
      ry += kSavePitch;
    }
    addScrollBar("saves", {sx + saveW - 9, sy + kSavesHead + 94, 5, shown * kSavePitch - 6}, static_cast<float>(n),
                 static_cast<float>(kSaveRows), static_cast<float>(m_saveScroll));
  }
  // ── the wallpaper gallery ──
  if (m_wallsOpen) {
    constexpr float kCardW = 640, kHead = 108, kCellW = 196, kCellH = 128, kGap = 10;
    constexpr int kCols = 3;
    Rect wallsRect{};
    for (const UiControl& c : m_ui)
      if (c.type == UiControl::Walls) wallsRect = c.r;
    const auto& items = m_wallsTab == 0 ? m_wallPics : m_wallWork;
    const int n = static_cast<int>(items.size()), rowsAll = (n + kCols - 1) / kCols;
    m_wallRows = std::clamp(static_cast<int>((m_areaBottom - m_areaTop - kHead - 60) / (kCellH + kGap)), 1, 4);
    m_wallsScroll = std::clamp(m_wallsScroll, 0, std::max(0, rowsAll - m_wallRows));
    const int shownRows = std::max(1, std::min(m_wallRows, rowsAll - m_wallsScroll));
    const float ch = kHead + shownRows * (kCellH + kGap) + 34;
    float cx = std::clamp(wallsRect.x + wallsRect.w / 2 - kCardW / 2, 12.0F, W - kCardW - 12);
    float cy = barBelow ? m_barY - 10 - ch : m_barY + kBarH + 10;
    if (vertical) {
      cx = side < 0 ? m_barRect.x + m_barRect.w + 10 : m_barRect.x - 10 - kCardW;
      cy = std::clamp(wallsRect.y - 8, 12.0F, std::max(12.0F, H - ch - 12));
    }
    m_ui.push_back({UiControl::Panel, {cx, cy, kCardW, ch}, -1, "walls"});
    m_ui.push_back({UiControl::WallTab, {cx + 16, cy + 58, 150, 32}, -1, "0"});
    m_ui.push_back({UiControl::WallTab, {cx + 172, cy + 58, 150, 32}, -1, "1"});
    for (int r = 0; r < shownRows; ++r)
      for (int k = 0; k < kCols; ++k) {
        const int i = (m_wallsScroll + r) * kCols + k;
        if (i >= n) break;
        m_ui.push_back({UiControl::WallItem, {cx + 16 + k * (kCellW + kGap), cy + kHead + r * (kCellH + kGap), kCellW, kCellH}, -1, std::to_string(i)});
      }
    addScrollBar("walls", {cx + kCardW - 9, cy + kHead, 5, shownRows * (kCellH + kGap) - kGap}, static_cast<float>(rowsAll),
                 static_cast<float>(m_wallRows), static_cast<float>(m_wallsScroll));
  }
  if (!m_fontPickFor.empty() && m_selected) {
    Rect insp;
    for (const UiControl& c : m_ui)
      if (c.type == UiControl::Panel && c.value == "inspector") insp = c.r;
    const float fw = 340, top = m_areaTop;
    const float fh = std::min(540.0F, m_areaBottom - top);
    float fx = insp.x - 12 - fw;
    if (fx < 12) fx = std::min(W - fw - 12, insp.x + insp.w + 12);
    m_ui.push_back({UiControl::Panel, {fx, top, fw, fh}, -1, "fonts"});
    m_ui.push_back({UiControl::FontClose, {fx + fw - 40, top + 12, 28, 28}});
    const auto fonts = filteredFonts();
    const int rows = std::max(1, static_cast<int>((fh - 132) / 34));  // room for the hint at the bottom
    m_fontScroll = std::clamp(m_fontScroll, 0, std::max(0, static_cast<int>(fonts.size()) + 1 - rows));
    float y = top + 92;
    for (int k = 0; k < rows; ++k) {
      const int i = m_fontScroll + k - 1;  // row 0: the design font
      if (i >= static_cast<int>(fonts.size())) break;
      m_ui.push_back({UiControl::FontItem, {fx + 10, y, fw - 20, 32}, -1, i < 0 ? std::string() : fonts[static_cast<size_t>(i)]});
      y += 34;
    }
    addScrollBar("fonts", {fx + fw - 8, top + 92, 5, rows * 34.0F - 2}, static_cast<float>(fonts.size() + 1), static_cast<float>(rows),
                 static_cast<float>(m_fontScroll));
  }
  if (!m_colorPickFor.empty() && m_selected) {
    Rect insp;
    for (const UiControl& c : m_ui)
      if (c.type == UiControl::Panel && c.value == "inspector") insp = c.r;
    const float fw = 300, fh = 338, top = m_areaTop;
    float fx = insp.x - 12 - fw;
    if (fx < 12) fx = std::min(W - fw - 12, insp.x + insp.w + 12);
    m_ui.push_back({UiControl::Panel, {fx, top, fw, fh}, -1, "colors"});
    m_ui.push_back({UiControl::ColorClose, {fx + fw - 40, top + 12, 28, 28}});
    m_ui.push_back({UiControl::ColorSV, {fx + 14, top + 50, 222, 150}});
    m_ui.push_back({UiControl::ColorHue, {fx + 246, top + 50, 40, 150}});
    m_ui.push_back({UiControl::ColorHex, {fx + 52, top + 214, 96, 30}});
    m_ui.push_back({UiControl::ColorDrop, {fx + 156, top + 214, 130, 30}});
    // the wallpaper's own colours, then the ones used lately
    if (m_wallSample)
      for (size_t k = 0; k < std::min<size_t>(8, m_wallSample->dominant.size()); ++k)
        m_ui.push_back({UiControl::ColorPreset, {fx + 100 + k * 24.0F, top + 266, 20, 20}, -1, toHex(m_wallSample->dominant[k])});
    for (size_t k = 0; k < std::min<size_t>(8, m_recentColors.size()); ++k)
      m_ui.push_back({UiControl::ColorPreset, {fx + 100 + k * 24.0F, top + 300, 20, 20}, -1, m_recentColors[k]});
  }
  if (m_helpOpen) {
    constexpr int kHelpHalf = 12;
    const float hw = 600, hh = 54.0F + kHelpHalf * 30.0F + 18.0F + 96.0F;
    const Rect card{std::round((W - hw) / 2),
                    m_barSide != 0 ? std::round((H - hh) / 2) : m_barBelow ? std::max(8.0F, m_barY - 10 - hh) : m_barY + kBarH + 10, hw, hh};
    m_ui.push_back({UiControl::Panel, card, -1, "help"});
    // the interface language, at the foot of the card
    const float bw = 112, bx = card.x + card.w - 20 - 3 * bw - 8;
    const char* langs[] = {"system", "en", "es"};
    for (int i = 0; i < 3; ++i)
      m_ui.push_back({UiControl::Language, {bx + i * (bw + 4), card.y + hh - 44, bw, 28}, -1, langs[i]});
    // the performance profile, above it
    const float pw = 86, px = card.x + card.w - 20 - 5 * pw - 16;
    const char* levels[] = {"auto", "eco", "balanced", "high", "ultra"};
    for (int i = 0; i < 5; ++i)
      m_ui.push_back({UiControl::Perf, {px + i * (pw + 4), card.y + hh - 88, pw, 28}, -1, levels[i]});
    // quick jump to the graphical guide in the header of the shortcuts card
    m_ui.push_back({UiControl::Guide, {card.x + card.w - 122, card.y + 12, 102, 26}, -1, "help-guide"});
  }
  layoutGuide(W, H);
  // Keep panel keyboard focus valid after layout rebuilds
  if (m_galleryOpen) {
    if (m_panelFocus < 0 || static_cast<size_t>(m_panelFocus) >= m_ui.size() ||
        m_ui[static_cast<size_t>(m_panelFocus)].type != UiControl::GalleryItem) {
      m_panelFocus = -1;
      for (size_t i = 0; i < m_ui.size(); ++i)
        if (m_ui[i].type == UiControl::GalleryItem) {
          m_panelFocus = static_cast<int>(i);
          break;
        }
    }
  } else if (m_focusRegion == UiFocusRegion::Layers && m_layersOpen && !m_collapsed.contains("layers")) {
    auto isLayerFocus = [](UiControl::Type t) {
      return t == UiControl::LayerRow || t == UiControl::LayerGroup || t == UiControl::LayerUngroup ||
             t == UiControl::LayerUp || t == UiControl::LayerDown;
    };
    if (m_panelFocus < 0 || static_cast<size_t>(m_panelFocus) >= m_ui.size() ||
        !isLayerFocus(m_ui[static_cast<size_t>(m_panelFocus)].type)) {
      m_panelFocus = -1;
      for (size_t i = 0; i < m_ui.size(); ++i)
        if (isLayerFocus(m_ui[i].type)) {
          m_panelFocus = static_cast<int>(i);
          break;
        }
    }
  }
}

void App::layoutGallery(float, float) {}

// ── the colour picker ──

void App::openColorPick(Widget& w, const PropSpec& p) {
  if (m_colorPickFor == p.key) {  // its "+" again: closes it
    closeColorPick();
    return;
  }
  m_fontPickFor.clear();
  // start from what the row shows now (a palette role, a clock's own ink, a hex)
  const NoctaliaState& pal = paletteFor(w);
  const std::string v = valueText(w.cfg.options, p);
  const Color c = v == "card"                ? Color{0.02F, 0.02F, 0.025F, 1}
                  : (v == "accent" || v == "auto") && w.impl ? w.impl->accent()
                  : v == "ink" ? pal.color(w.cfg.options["ink"].value_or(std::string("on_surface")))
                               : pal.color(v, Color::fromHex("#e2342a"));
  m_colorPickFor = p.key;
  m_cp = toHsv(c);
  m_cpHex.clear();
  m_cpTyping = m_eyedrop = false;
  if (!m_recentLoaded) {
    m_recentColors = loadRecentColors();
    m_recentLoaded = true;
  }
  requestWallSample();
  markEditDirty();
}

void App::closeColorPick() {
  if (m_colorPickFor.empty() && !m_eyedrop) return;
  if (m_eyedrop) setCursor("default");
  m_colorPickFor.clear();
  m_cpHex.clear();
  m_cpTyping = m_eyedrop = false;
  m_wallSample.reset();  // ~8 MB: only while the picker is open
  m_wallSampleWanted.clear();
  markEditDirty();
}

// the picker's colour into the widget; `remember`: a choice made (a release,
// a click, Enter), kept among the recent colours
void App::applyPickedColor(bool remember) {
  if (!m_selected || m_colorPickFor.empty()) return;
  const std::string hex = toHex(fromHsv(m_cp));
  if (m_selected->cfg.options[m_colorPickFor].value_or(std::string()) != hex) setProp(*m_selected, m_colorPickFor, "\"" + hex + "\"");
  if (remember) {
    pushRecentColor(m_recentColors, hex);
    saveRecentColors(m_recentColors);
  }
  markEditDirty();
}

// The wallpaper of the monitor being edited, decoded off the main thread for
// the eyedropper and its dominant colours.
void App::requestWallSample() {
  const Output* o = m_uiOutput ? m_uiOutput : (m_outputs.empty() ? nullptr : m_outputs.front().get());
  if (!o) return;
  const std::string wall = m_noctalia.state().wallpaperFor(o->name);
  if (wall.empty() || wall == m_wallSampleWanted) return;
  m_wallSampleWanted = wall;
  if (m_wallSampleBusy) return;  // the one being read asks again when it lands
  m_wallSampleBusy = true;
  m_jobs.run([this, wall]() -> Jobs::Done {
    auto sample = std::make_shared<WallpaperSample>();
    const bool ok = sampleWallpaper(wall, 1920, *sample);
    return [this, wall, ok, sample]() {
      m_wallSampleBusy = false;
      if (m_colorPickFor.empty() && !m_eyedrop) return;  // closed meanwhile
      if (wall != m_wallSampleWanted) {  // another wallpaper since: read that one
        m_wallSampleWanted.clear();
        requestWallSample();
        return;
      }
      if (ok) m_wallSample = sample;
      markEditDirty();
    };
  });
}

std::string App::wallpaperPatchPath(const Output* output) const {
  if (!output || m_motion || m_noctalia.state().sceneOutputs.contains(output->name)) return {};
  const auto path = m_noctalia.state().wallpaperFor(output->name);
  return path.starts_with("color:") || isVideoPath(path) ? std::string() : path;
}

void App::closeWallpaperPatch() {
  if (!m_wallPatchPicking) return;
  m_wallPatchPicking = false;
  m_wallPatchPath.clear();
  m_wallPatchW = m_wallPatchH = 0;
  m_wallPatchRetryAt = 0;
  setCursor("default");
  markEditDirty();
}

void App::pickWallpaperPatch() {
  if (!m_selected || !m_pointerEdit || m_pointerEdit->output != m_selected->output || m_wallPatchW <= 0) return;
  const auto* output = m_pointerEdit->output;
  if (m_wallPatchPath != wallpaperPatchPath(output)) return;
  double u, v;
  if (!wallpaperUv(m_px, m_py, output->logicalW(), output->logicalH(), m_wallPatchW, m_wallPatchH,
                   m_noctalia.state().fillMode, u, v)) return;
  m_lastOpKind.clear();  // each donor selection can be undone on its own
  setProp(*m_selected, "wallpaper_sample", std::format("[{:.9f}, {:.9f}]", u, v));
  closeWallpaperPatch();
}

bool App::shapePickerKey(uint32_t key) {
  if (!m_selected || modActive(XKB_MOD_NAME_CTRL) || modActive(XKB_MOD_NAME_ALT)) return false;
  const auto& names = ShapeWidget::shapes();
  const int last = static_cast<int>(names.size()) - 1;
  int delta = 0;
  switch (key) {
    case KEY_LEFT: case KEY_J: delta = -1; break;
    case KEY_RIGHT: case KEY_L: delta = 1; break;
    case KEY_UP: case KEY_I: delta = -2; break;
    case KEY_DOWN: case KEY_K: delta = 2; break;
    case KEY_PAGEUP: delta = -2 * m_shapePickerRows; break;
    case KEY_PAGEDOWN: delta = 2 * m_shapePickerRows; break;
    case KEY_TAB: delta = modActive(XKB_MOD_NAME_SHIFT) ? -1 : 1; break;
    case KEY_ENTER: case KEY_KPENTER:
      if (m_shapePickerFocus >= 0) {
        setProp(*m_selected, "shape", "\"" + names[m_shapePickerFocus] + "\"");
        m_addPicker.clear();
        markEditDirty();
        return true;
      }
      delta = 1;
      break;
    default: return false;
  }
  m_shapePickerFocus = m_shapePickerFocus < 0 ? std::min(last, m_shapePickerScroll * 2) :
                      std::clamp(m_shapePickerFocus + delta, 0, last);
  const int row = m_shapePickerFocus / 2;
  m_shapePickerScroll = std::clamp(m_shapePickerScroll, std::max(0, row - m_shapePickerRows + 1), row);
  markEditDirty();
  return true;
}

bool App::eyedropAt(const Output* o, double x, double y, Color& out, double* pu, double* pv) const {
  if (!o || !m_wallSample || m_wallSample->rgba.empty()) return false;
  if (m_noctalia.state().wallpaperFor(o->name) != m_wallSample->path) return false;
  const WallpaperSample& s = *m_wallSample;
  double u = 0, v = 0;
  if (!wallpaperUv(x, y, o->logicalW(), o->logicalH(), s.w, s.h, m_noctalia.state().fillMode, u, v)) return false;
  u -= std::floor(u);  // a repeated wallpaper
  v -= std::floor(v);
  const int px = std::clamp(static_cast<int>(u * s.w), 0, s.w - 1), py = std::clamp(static_cast<int>(v * s.h), 0, s.h - 1);
  const std::uint8_t* p = &s.rgba[(static_cast<size_t>(py) * s.w + px) * 4];
  out = {p[0] / 255.F, p[1] / 255.F, p[2] / 255.F, 1};
  if (pu) *pu = u;
  if (pv) *pv = v;
  return true;
}

// typing while the picker is open: a hex colour (applied at six digits, or
// three and Enter); Ctrl+V pastes one; Esc steps back
bool App::colorKey(uint32_t key) {
  if (key == KEY_ESC) {
    if (m_eyedrop) {
      m_eyedrop = false;
      setCursor("default");
    } else if (m_cpTyping) {
      m_cpTyping = false;
      m_cpHex.clear();
    } else {
      closeColorPick();
    }
    markEditDirty();
    return false;
  }
  Color c;
  if (key == KEY_ENTER || key == KEY_KPENTER) {
    if (m_cpTyping && parseHex(m_cpHex, c)) {
      m_cp = toHsv(c);
      applyPickedColor(true);
    }
    m_cpTyping = false;
    m_cpHex.clear();
    markEditDirty();
    return false;
  }
  if (key == KEY_BACKSPACE) {
    if (m_cpTyping && !m_cpHex.empty()) m_cpHex.pop_back();
    markEditDirty();
    return true;
  }
  if (key == KEY_V && modActive(XKB_MOD_NAME_CTRL)) {
    if (parseHex(runCommand("wl-paste --no-newline 2>/dev/null", 2), c)) {
      m_cp = toHsv(c);
      m_cpTyping = false;
      m_cpHex.clear();
      applyPickedColor(true);
    }
    return false;
  }
  if (!m_xkbState || modActive(XKB_MOD_NAME_CTRL)) return false;
  char buf[16] = {};
  const int n = xkb_state_key_get_utf8(m_xkbState, key + 8, buf, sizeof buf);
  if (n != 1 || !(std::isxdigit(static_cast<unsigned char>(buf[0])) || buf[0] == '#')) return false;
  if (!m_cpTyping) {
    m_cpTyping = true;
    m_cpHex.clear();
  }
  if (buf[0] != '#' && m_cpHex.size() < 6) m_cpHex += static_cast<char>(std::tolower(static_cast<unsigned char>(buf[0])));
  if (m_cpHex.size() == 6 && parseHex(m_cpHex, c)) {
    m_cp = toHsv(c);
    applyPickedColor(true);
    m_cpTyping = false;
    m_cpHex.clear();
  }
  markEditDirty();
  return true;
}

void App::releaseColorGl() {
  for (GLuint* t : {&m_svTex, &m_hueTex, &m_loupeTex})
    if (*t) {
      glDeleteTextures(1, t);
      *t = 0;
    }
  m_svTexHue = -1;
}

// the families whose name contains the search text (any case)
std::vector<std::string> App::filteredFonts() const {
  if (m_fontFilter.empty()) return m_fontList;
  gchar* needle = g_utf8_casefold(m_fontFilter.c_str(), -1);
  std::vector<std::string> out;
  for (const auto& f : m_fontList) {
    gchar* hay = g_utf8_casefold(f.c_str(), -1);
    if (std::strstr(hay, needle)) out.push_back(f);
    g_free(hay);
  }
  g_free(needle);
  return out;
}

// typing while the font picker is open searches it; Enter takes the first
// match, Esc closes
bool App::fontKey(uint32_t key) {
  if (key == KEY_ESC) {
    m_fontPickFor.clear();
    markEditDirty();
    return false;
  }
  if (key == KEY_ENTER || key == KEY_KPENTER) {
    const auto fonts = filteredFonts();
    if (!fonts.empty() && m_selected) {
      setProp(*m_selected, m_fontPickFor, "\"" + fonts.front() + "\"");
      if (m_fontPickFor == "goodnight_day_font") setProp(*m_selected, "goodnight_day_style", "\"font\"");
    }
    markEditDirty();
    return false;
  }
  if (key == KEY_BACKSPACE) {
    while (!m_fontFilter.empty()) {
      const unsigned char c = static_cast<unsigned char>(m_fontFilter.back());
      m_fontFilter.pop_back();
      if ((c & 0xC0) != 0x80) break;
    }
    m_fontScroll = 0;
    markEditDirty();
    return true;
  }
  if (key == KEY_UP || key == KEY_DOWN) {
    m_fontScroll = std::max(0, m_fontScroll + (key == KEY_UP ? -1 : 1));
    markEditDirty();
    return true;
  }
  if (!m_xkbState || modActive(XKB_MOD_NAME_CTRL)) return false;
  char buf[16] = {};
  const int n = xkb_state_key_get_utf8(m_xkbState, key + 8, buf, sizeof buf);
  if (n > 0 && static_cast<unsigned char>(buf[0]) >= 0x20 && buf[0] != 0x7f && m_fontFilter.size() < 40) {
    m_fontFilter += std::string(buf, static_cast<size_t>(n));
    m_fontScroll = 0;
    markEditDirty();
    return true;
  }
  return false;
}

int App::uiHit(double x, double y) const {
  // last matching control wins (controls are listed after their plate)
  int hit = -1;
  for (size_t i = 0; i < m_ui.size(); ++i)
    if (m_ui[i].r.contains(static_cast<float>(x), static_cast<float>(y))) hit = static_cast<int>(i);
  return hit;
}

// ── scroll bars ─────────────────────────────────────────────────────────────
// A thin bar at the right of a panel that scrolls: drag the thumb, or click
// the track to jump there (and keep dragging).

namespace {
float thumbLength(float trackH, float visible, float total) { return std::max(28.0F, trackH * std::min(1.0F, visible / std::max(1.0F, total))); }
}  // namespace

void App::addScrollBar(const std::string& panel, Rect track, float total, float visible, float pos) {
  if (total <= visible + 0.5F || track.h < 40) return;
  m_scrollInfo[panel] = {track, total, visible, pos};
  m_ui.push_back({UiControl::ScrollBar, {track.x - 3, track.y, track.w + 6, track.h}, -1, panel});
}

void App::scrollDragTo(double y) {
  auto it = m_scrollInfo.find(m_scrollDrag);
  if (it == m_scrollInfo.end()) return;
  const ScrollInfo& s = it->second;
  const float th = thumbLength(s.track.h, s.visible, s.total);
  const float t = std::clamp((static_cast<float>(y) - m_scrollGrab - s.track.y) / std::max(1.0F, s.track.h - th), 0.0F, 1.0F);
  const float pos = t * (s.total - s.visible);
  const int row = static_cast<int>(std::lround(pos));
  if (m_scrollDrag == "inspector") m_inspScroll = pos;
  else if (m_scrollDrag == "fonts") m_fontScroll = row;
  else if (m_scrollDrag == "layers") m_layersScroll = row;
  else if (m_scrollDrag == "saves") m_saveScroll = row;
  else if (m_scrollDrag == "walls") m_wallsScroll = row;
  else if (m_scrollDrag == "guide") m_guideScroll = pos;
  markEditDirty();
}

// ── interaction ─────────────────────────────────────────────────────────────

bool App::uiPress(int index, double x) {
  if (index < 0 || index >= static_cast<int>(m_ui.size())) return false;
  const UiControl c = m_ui[static_cast<size_t>(index)];
  Widget* w = m_selected;
  // a click anywhere but the name being typed keeps that name; a delete stays
  // armed only for the very next click
  if (!(c.type == UiControl::SaveRow && c.value == m_renaming)) commitRename();
  if (!(c.type == UiControl::LayerRow && c.value == m_layerRenaming)) commitLayerRename();
  if (c.type != UiControl::Action) endNote();
  if (c.type != UiControl::TextField) commitField();
  if (c.type != UiControl::NumberEdit) commitNumEdit();
  if (c.type != UiControl::SaveDelete) m_confirmDelete.clear();
  if (c.type != UiControl::PaintClear) m_confirmClear = false;
  switch (c.type) {
    case UiControl::CleanView:
      m_cleanPreview = !m_cleanPreview;
      markEditDirty();
      return true;
    case UiControl::PanelResize: {
      const double now = nowSeconds();
      if (now - m_panelResizeClickAt < 0.35 && m_panelResizeName == c.value) {
        m_panelSize.erase(c.value);
        m_panelResizeClickAt = 0;
        savePanelPlaces();
        markEditDirty();
        return true;
      }
      m_panelResizeClickAt = now;
      m_panelResizeName = c.value;
      m_panelResizeEdge = c.prop;
      m_pressX = m_px;
      m_pressY = m_py;
      m_panelResizeW = kPanelW;
      m_panelResizeH = 420;
      for (const UiControl& p : m_ui)
        if (p.type == UiControl::Panel && p.value == c.value) {
          m_panelResizeW = p.r.w;
          m_panelResizeH = p.r.h;
          break;
        }
      m_drag = Drag::PanelResize;
      setCursor(c.prop == 1 ? "ew-resize" : c.prop == 2 ? "ns-resize" : "nwse-resize");
      return true;
    }
    case UiControl::SectionToggle:
      commitField();
      commitNumEdit();
      closeColorPick();
      m_fontPickFor.clear();
      if (!m_foldedSections.erase(c.value)) m_foldedSections.insert(c.value);
      savePanelPlaces();
      markEditDirty();
      return true;
    case UiControl::NumberEdit:
      if (w) {
        commitNumEdit();
        m_numEditFor = w->cfg.id;
        m_numEditKey = c.value;
        m_numEditReplace = true;
        if (c.value == "_x") m_numEditText = std::to_string(w->cfg.x);
        else if (c.value == "_y") m_numEditText = std::to_string(w->cfg.y);
        else if (c.value == "_w") m_numEditText = std::to_string(w->cfg.width);
        else if (c.value == "_h") m_numEditText = std::to_string(w->cfg.height);
        else if (c.prop >= 0 && c.prop < static_cast<int>(m_inspSchema.size()))
          m_numEditText = valueText(w->cfg.options, m_inspSchema[static_cast<size_t>(c.prop)]);
        markEditDirty();
      }
      return true;
    case UiControl::AlignBtn:
      alignWidgets(c.value);
      return true;
    case UiControl::Paint:
      if (!depthLocked()) setPaintMode(!m_paintMode);  // no depth to paint under a scene wallpaper
      return true;
    case UiControl::PanelGrab: {
      // a double click puts the panel back where it goes by itself
      const double now = nowSeconds();
      if (now - m_panelClickAt < 0.35 && m_panelDrag == c.value) {
        m_panelPos.erase(c.value);
        if (c.value == "toolbar") m_barSide = 0;
        m_panelClickAt = 0;
        savePanelPlaces();
        markEditDirty();
        return true;
      }
      m_panelClickAt = now;
      m_drag = Drag::Panel;
      m_panelDrag = c.value;
      m_panelGrabX = static_cast<float>(m_px) - c.r.x;
      m_panelGrabY = static_cast<float>(m_py) - c.r.y;
      setCursor("grabbing");
      return true;
    }
    case UiControl::FontClose:
      m_fontPickFor.clear();
      markEditDirty();
      return true;
    case UiControl::ColorClose:
      closeColorPick();
      return true;
    case UiControl::ScrollBar:
      if (auto it = m_scrollInfo.find(c.value); it != m_scrollInfo.end()) {
        const ScrollInfo& s = it->second;
        const float th = thumbLength(s.track.h, s.visible, s.total);
        const float ty = s.track.y + (s.track.h - th) * (s.pos / std::max(1.0F, s.total - s.visible));
        const auto py = static_cast<float>(m_py);
        // on the thumb: taken where it was grabbed; on the track: the thumb's middle jumps there
        m_scrollGrab = py >= ty && py <= ty + th ? py - ty : th / 2;
        m_scrollDrag = c.value;
        m_drag = Drag::Scroll;
        scrollDragTo(m_py);
      }
      return true;
    case UiControl::ColorSV:
    case UiControl::ColorHue:  // dragged like a slider: live, one undo step
      m_drag = Drag::Slider;
      m_sliderControl = index;
      m_cpTyping = false;
      uiDrag(x);
      return true;
    case UiControl::ColorHex:
      m_cpTyping = true;
      m_cpHex.clear();
      markEditDirty();
      return true;
    case UiControl::ColorDrop:
      m_eyedrop = !m_eyedrop;
      if (m_eyedrop) requestWallSample();
      markEditDirty();
      return true;
    case UiControl::ColorPreset: {
      Color col;
      if (parseHex(c.value, col)) {
        m_cp = toHsv(col);
        m_cpTyping = false;
        applyPickedColor(true);
      }
      return true;
    }
    case UiControl::FontItem:
      if (w && !m_fontPickFor.empty()) {
        setProp(*w, m_fontPickFor, "\"" + c.value + "\"");  // "" = the design font
        if (m_fontPickFor == "goodnight_day_font") setProp(*w, "goodnight_day_style", c.value.empty() ? "\"strokes\"" : "\"font\"");
      }
      markEditDirty();
      return true;
    case UiControl::PaintTool:
      if (m_paintTarget > 0) m_maskTool = std::clamp(std::atoi(c.value.c_str()), 0, 1);
      else m_paintTool = std::clamp(std::atoi(c.value.c_str()), 0, 4);
      markEditDirty();
      return true;
    case UiControl::PaintTarget:
      paintEnd();
      m_paintTarget = std::clamp(std::atoi(c.value.c_str()), 0, 4);
      m_confirmClear = false;
      for (auto& ww : m_widgets) ww->needsRender = true;
      markEditDirty();
      return true;
    case UiControl::PaintSelect:
      m_selectTool = std::clamp(std::atoi(c.value.c_str()), 0, 3);
      m_lasso.clear();
      markEditDirty();
      return true;
    case UiControl::PaintZoomIn:
    case UiControl::PaintZoomOut:
      if (m_uiOutput) paintZoom(c.type == UiControl::PaintZoomIn ? 1.5 : 1 / 1.5, m_uiOutput->logicalW() / 2, m_uiOutput->logicalH() / 2);
      return true;
    case UiControl::PaintZoomReset:
      m_zoom = 1;
      markEditDirty();
      return true;
    case UiControl::PaintSize:
      m_drag = Drag::Slider;
      m_sliderControl = index;
      uiDrag(x);
      return true;
    case UiControl::PaintSmart:
      m_smartBrush = !m_smartBrush;
      markEditDirty();
      return true;
    case UiControl::PaintUndo:
      paintUndo();
      return true;
    case UiControl::PaintClear:
      if (m_confirmClear) {
        paintClear();
        m_confirmClear = false;
      } else {
        m_confirmClear = true;
      }
      markEditDirty();
      return true;
    case UiControl::Layers:
      m_layersOpen = !m_layersOpen;
      markEditDirty();
      return true;
    case UiControl::LayerRow:
    case UiControl::LayerFold:
    case UiControl::LayerEye:
    case UiControl::LayerLock: {
      const bool header = c.value.starts_with("g:");
      const std::string key = c.value.substr(2);
      std::vector<Widget*> members;
      if (header) members = groupMembers(m_uiOutput, key);
      else
        for (auto& ww : m_widgets)
          if (ww->cfg.id == key) members.push_back(ww.get());
      if (members.empty()) return true;
      if (c.type == UiControl::LayerFold) {
        if (!m_foldedGroups.erase(key)) m_foldedGroups.insert(key);
      } else if (c.type == UiControl::LayerEye) {
        const bool anyShown = std::any_of(members.begin(), members.end(), [](Widget* m) { return !m->cfg.hidden; });
        setHidden(members, anyShown);
      } else if (c.type == UiControl::LayerLock) {
        const bool anyFree = std::any_of(members.begin(), members.end(), [](Widget* m) { return !m->cfg.locked; });
        setLocked(members, anyFree);
      } else {
        // a second click names it; a click picks it (Shift: adds it); a drag moves it in the stack
        const double now = nowSeconds();
        if (m_layerPress == c.value && now - m_layerClickAt < 0.35) {
          m_layerRenaming = c.value;
          m_layerRenameText = header ? key : layerName(*members.front());
          m_layerClickAt = 0;
          markEditDirty();
          return true;
        }
        m_layerClickAt = now;
        Widget* lead = header ? members.back() : members.front();  // a group: its front member
        if (modActive(XKB_MOD_NAME_SHIFT)) toggleSelected(lead);
        else if (header) selectGroup(lead);
        else if (!(isSelected(lead) && multiSelected())) selectOnly(lead);  // a row of the selection keeps it, to drag it all
        m_drag = Drag::Layer;
        m_layerPress = c.value;
        m_layerPressY = m_py;
        m_layerMoved = false;
        m_layerDrop = -1;
      }
      markEditDirty();
      return true;
    }
    case UiControl::LayerGroup:
      groupSelection();
      return true;
    case UiControl::LayerUngroup:
      ungroupSelection();
      return true;
    case UiControl::LayerUp:
    case UiControl::LayerDown:
      raiseSelection((c.type == UiControl::LayerUp ? 1 : -1) * (modActive(XKB_MOD_NAME_SHIFT) ? 2 : 1));
      return true;
    case UiControl::Walls:
      if (m_wallsOpen) m_wallsOpen = false;
      else openWalls();
      markEditDirty();
      return true;
    case UiControl::WallTab:
      m_wallsTab = std::clamp(std::atoi(c.value.c_str()), 0, 1);
      m_wallsScroll = 0;
      m_wallsNote.clear();
      markEditDirty();
      return true;
    case UiControl::WallItem:
      pickWall(static_cast<size_t>(std::atoi(c.value.c_str())));
      markEditDirty();
      return true;
    case UiControl::Saves:
      if (m_savesOpen) {
        m_savesOpen = false;
        m_sceneDraft.reset();
        m_sceneField.clear();
        markEditDirty();
      } else openScenes();
      return true;
    case UiControl::SceneAction:
      return sceneAction(c);
    case UiControl::SaveNew: {
      const std::string id = saveLayout("");
      if (!id.empty()) {
        m_renaming = id;  // type a name right away (Enter keeps "Profile N")
        m_renameText.clear();
        m_saveScroll = 0;
      }
      markEditDirty();
      return true;
    }
    case UiControl::SceneBundle:
      chooseSceneBundle(c.value == "import");
      return true;
    case UiControl::SaveLoad:  // onto the monitor it is loaded from
      loadSave(c.value, m_uiOutput ? m_uiOutput->name : std::string());
      return true;
    case UiControl::SaveOverwrite:
      overwriteSave(c.value);
      return true;
    case UiControl::SaveRename:
      for (const auto& sv : m_saves)
        if (sv.id == c.value) {
          m_renaming = sv.id;
          m_renameText = sv.name;
        }
      markEditDirty();
      return true;
    case UiControl::SaveDelete:
      if (m_confirmDelete == c.value) {
        deleteSave(c.value);
        m_confirmDelete.clear();
      } else {
        m_confirmDelete = c.value;
      }
      markEditDirty();
      return true;
    case UiControl::SaveRow:
      markEditDirty();
      return true;
    case UiControl::Plus:
      m_galleryOpen = !m_galleryOpen;
      m_helpOpen = m_guideOpen = m_savesOpen = false;
      m_focusRegion = m_galleryOpen ? UiFocusRegion::Gallery : UiFocusRegion::Canvas;
      m_panelFocus = -1;
      markEditDirty();
      return true;
    case UiControl::GalleryItem:
      m_focusRegion = UiFocusRegion::Canvas;
      m_panelFocus = -1;
      if (c.value == "scene") {  // an empty scene shows nothing: choose one from the Workshop first
        openWalls();
        m_wallsTab = 1;
        m_wallsScroll = 0;
      } else if (c.value.starts_with("filter")) {
        // the colour filter, the effects and the particles all live in the
        // wallpaper's widget: the one on this screen, or a new one (which
        // leaves the colours alone when it comes for effects or particles)
        const Output* o = m_pointerEdit ? m_pointerEdit->output : m_uiOutput;
        Widget* f = nullptr;
        for (auto& ww : m_widgets)
          if (ww->cfg.type == "filter" && (!o || ww->output == o)) f = ww.get();
        std::string id;
        if (f) {
          id = f->cfg.id;
          selectIds({id});
        } else {
          id = addWidget("filter", c.value == "filter" ? "" : "custom", INT_MIN, INT_MIN, true);
        }
        m_addPicker = c.value == "filter:fx" ? "fx" : c.value == "filter:pt" ? "pt" : "";
        m_addPickerFor = id;
        m_galleryOpen = false;
      } else {
        addWidget(c.value, "", INT_MIN, INT_MIN, true);
        m_galleryOpen = false;
      }
      markEditDirty();
      return true;
    case UiControl::AddPick:
      if (w && !c.value.empty()) {
        if (m_addPicker == "shape") setProp(*w, "shape", "\"" + c.value + "\"");
        else setProp(*w, c.value, "true");
      }
      m_addPicker.clear();
      markEditDirty();
      return true;
    case UiControl::Undo: undo(); return true;
    case UiControl::Redo: redo(); return true;
    case UiControl::Magnet:
      m_snapOn = !m_snapOn;
      markEditDirty();
      return true;
    case UiControl::Grid:
      m_gridOn = !m_gridOn;
      markEditDirty();
      return true;
    case UiControl::Help:
      m_helpOpen = !m_helpOpen;
      m_galleryOpen = m_guideOpen = m_savesOpen = false;
      markEditDirty();
      return true;
    case UiControl::Guide:
      if (m_guideOpen && c.value != "help-guide") {
        m_guideOpen = false;
        markEditDirty();
      } else {
        openGuide();
      }
      return true;
    case UiControl::GuideTab:
      m_guideTab = std::clamp(c.prop, 0, 5);
      m_guideScroll = 0;
      markEditDirty();
      return true;
    case UiControl::GuideWidget:
      m_guideWidget = std::clamp(c.prop, 0, 9);
      m_guideScroll = 0;
      markEditDirty();
      return true;
    case UiControl::GuideNav:
      m_guideTab = (m_guideTab + c.prop + 6) % 6;
      m_guideScroll = 0;
      markEditDirty();
      return true;
    case UiControl::GuideClose:
      m_guideOpen = false;
      markEditDirty();
      return true;
    case UiControl::GuideOpenHelp:
      m_guideOpen = false;
      m_helpOpen = true;
      markEditDirty();
      return true;
    case UiControl::Done: setEditMode(false); return true;
    case UiControl::Chip:
      for (auto& ww : m_widgets)
        if (ww->cfg.id == c.value) selectOnly(ww.get());
      markEditDirty();
      return true;
    case UiControl::Action:
      if (w && c.prop >= 0 && c.prop < static_cast<int>(m_inspSchema.size())) {
        const std::string& key = m_inspSchema[static_cast<size_t>(c.prop)].key;
        if (key.starts_with("_remove:")) {
          setProp(*w, key.substr(8), "false");
          markEditDirty();
          return true;
        }
        if (key == "_fx_add" || key == "_pt_add") {  // the picker beside the inspector, or closed again
          const std::string kind = key.substr(1, 2);
          const bool same = m_addPicker == kind && m_addPickerFor == w->cfg.id;
          m_addPicker = same ? std::string() : kind;
          m_addPickerFor = w->cfg.id;
          markEditDirty();
          return true;
        }
        if (key == "_pt_layer") {  // a separate transparent particle layer (e.g. leaves in front + behind)
          const std::string id = addWidget("filter", "custom", INT_MIN, INT_MIN, true);
          m_addPicker = "pt";
          m_addPickerFor = id;
          markEditDirty();
          return true;
        }
      }
      if (w && c.prop >= 0 && c.prop < static_cast<int>(m_inspSchema.size()) && m_inspSchema[static_cast<size_t>(c.prop)].key == "mesh_reset") {
        m_lastOpKind.clear();
        setProp(*w, "mesh_preset", "\"flat\"");  // laid flat again on its corners (one undo step)
      }
      if (w && c.prop >= 0 && c.prop < static_cast<int>(m_inspSchema.size()) && m_inspSchema[static_cast<size_t>(c.prop)].key == "tv_files" &&
          !m_picker.busy())
        pickFiles(*w, c.value == "folder");
      if (w && c.prop >= 0 && c.prop < static_cast<int>(m_inspSchema.size()) && !m_picker.busy()) {
        const auto& key = m_inspSchema[static_cast<size_t>(c.prop)].key;
        if (key == "file" || key == "cover_file" || key == "photo_folder" || key == "data_file") pickFiles(*w, key == "photo_folder", key);
        else if (key == "_browse_shapes") {
          m_addPicker = m_addPicker == "shape" ? "" : "shape";
          m_addPickerFor = w->cfg.id;
          const auto& names = ShapeWidget::shapes();
          const auto current = std::ranges::find(names, w->cfg.options["shape"].value_or(std::string("rect")));
          m_shapePickerFocus = current == names.end() ? 0 : static_cast<int>(current - names.begin());
          m_shapePickerScroll = m_shapePickerFocus / 2;
        } else if (key == "_wallpaper_sample" && !wallpaperPatchPath(w->output).empty()) {
          closeColorPick();
          m_addPicker.clear();
          m_wallPatchPicking = true;
          m_wallPatchW = m_wallPatchH = 0;
          m_wallPatchPath.clear();
          setCursor("crosshair");
        } else if (key == "_all_widget_settings") {
          m_sceneAnimationInspector = false;
          m_inspScroll = 0;
          markEditDirty();
        } else if (key == "_insert_data") {
          const auto current = w->cfg.options["text"].value_or(std::string());
          std::ostringstream value;
          value << toml::toml_formatter(toml::value(current.empty() ? "{data}" : current + "\n{data}"),
                                        toml::format_flags::allow_unicode_strings);
          setProp(*w, "text", value.str());
        }
      }
      if (w && c.prop >= 0 && c.prop < static_cast<int>(m_inspSchema.size()) && m_inspSchema[static_cast<size_t>(c.prop)].key == "_note") {
        if (c.value == "open") {  // in the desktop's text editor; the file is watched
          endNote();
          const std::string path = NotesWidget::pathFor(w->cfg.id, w->cfg.options["file"].value_or(std::string()));
          std::error_code ec;
          fs::create_directories(fs::path(path).parent_path(), ec);
          if (!fs::exists(path, ec)) writeFileAtomic(path, "");
          const gchar* argv[] = {"xdg-open", path.c_str(), nullptr};
          g_spawn_async(nullptr, const_cast<gchar**>(argv), nullptr,
                        static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL),
                        nullptr, nullptr, nullptr, nullptr);
        } else if (m_noteFor == w->cfg.id) {
          endNote();
        } else {
          beginNote(*w);
        }
      }
      if (w && c.prop >= 0 && c.prop < static_cast<int>(m_inspSchema.size())) {
        // an effect's painted mask: the brush, open on that mask
        const PropSpec& p = m_inspSchema[static_cast<size_t>(c.prop)];
        if ((p.key.starts_with("fx_") || p.key.starts_with("pt_")) && p.key.ends_with("_paint") && p.defText.starts_with("paint") && !depthLocked()) {
          m_paintTarget = std::clamp(std::atoi(p.defText.c_str() + 5), 1, 4);
          setPaintMode(true);
          for (auto& ww : m_widgets) ww->needsRender = true;
        }
      }
      if (c.prop >= 0 && c.prop < static_cast<int>(m_inspSchema.size()) && m_inspSchema[static_cast<size_t>(c.prop)].key == "_depth_model" &&
          m_depthGen.needsModel())
        m_depthGen.download();
      if (c.prop >= 0 && c.prop < static_cast<int>(m_inspSchema.size()) && m_inspSchema[static_cast<size_t>(c.prop)].key == "_depth_video") {
        if (m_depthGen.videoComputing()) {
          if (c.value == "cancel") {
            m_depthGen.cancelVideo();
            showToast(spanishUi() ? "Cálculo cancelado" : "Depth build cancelled");
          }
        } else {
          const std::string vwall = currentVideoWallpaper(w ? w->output : nullptr);
          if (!vwall.empty()) {
            const std::string sha = m_depth.sha256Of(vwall);
            if (c.value == "clear") {
              DepthGen::removeUsvd(sha);
              updateDepth();
            } else {
              m_depthGen.computeVideo(vwall, sha, 6, 252);
            }
          }
        }
      }
      markEditDirty();
      return true;
    case UiControl::FileRemove:
      if (w && c.prop >= 0 && c.prop < static_cast<int>(m_inspSchema.size())) {
        const PropSpec p = m_inspSchema[static_cast<size_t>(c.prop)];
        if (p.key == "file" || p.key == "cover_file" || p.key == "photo_folder" || p.key == "data_file") {  // the image widget's picture, the music card's cover
          m_lastOpKind.clear();
          setProp(*w, p.key, "\"\"");
          m_pickNote.clear();
          markEditDirty();
          return true;
        }
        std::vector<std::string> paths = pathList(w->cfg.options, p.key);
        const auto i = static_cast<size_t>(p.def);
        if (i < paths.size()) {
          paths.erase(paths.begin() + static_cast<long>(i));
          m_lastOpKind.clear();
          setProp(*w, p.key, pathsText(paths));
        }
      }
      m_pickNote.clear();
      markEditDirty();
      return true;
    case UiControl::Collapse:
      if (!m_collapsed.erase(c.value)) m_collapsed.insert(c.value);
      markEditDirty();
      return true;
    case UiControl::Perf:
      if (c.value != m_config.performance && Config::setGeneral(m_configPath, "performance", "\"" + c.value + "\"")) {
        loadConfig();
        updatePerf(nowSeconds());
      }
      markEditDirty();
      return true;
    case UiControl::Language:
      if (c.value != uiLanguage()) {
        setUiLanguage(c.value);
        m_config.language = c.value;
        Config::setGeneral(m_configPath, "language", "\"" + c.value + "\"");
        for (auto& ww : m_widgets)  // clocks with language = "system" follow it
          if (ww->impl) {
            ww->impl->configure(ww->cfg, paletteFor(*ww));
            ww->needsRender = true;
          }
      }
      markEditDirty();
      return true;
    case UiControl::Panel:
      if (c.value == "fonts") return true;  // the search field lives on the plate
      return true;  // plates swallow clicks (the help card closes from its button, Esc or a click outside)
    case UiControl::Duplicate:
      if (w) duplicateWidget(*w);
      return true;
    case UiControl::Delete:
      if (w) removeWidget(*w);
      return true;
    default: break;
  }
  if (!w || c.prop < 0) return true;
  const auto& schema = m_inspSchema;
  if (c.prop >= static_cast<int>(schema.size())) return true;
  const PropSpec p = schema[static_cast<size_t>(c.prop)];  // a copy: setProp may regenerate the list
  if (c.type == UiControl::ElemExpand) {
    m_elExpanded = m_elExpanded == p.key ? std::string() : p.key;
    m_fontPickFor.clear();
    markEditDirty();
    return true;
  }
  if (c.type == UiControl::ElemShow || c.type == UiControl::ElemUp || c.type == UiControl::ElemDown) {
    const ClockStructure* cs = clockStructure(p.face);
    if (!cs) return true;
    const auto els = clockElements(w->cfg.options, *cs);
    std::vector<std::string> ids;
    bool shown = true;
    for (const auto& e : els) {
      ids.push_back(e.spec->id);
      if (p.key == e.spec->id) shown = e.show;
    }
    if (c.type == UiControl::ElemShow) {
      setProp(*w, elementKey(p.face, p.key, "show"), shown ? "false" : "true");
      return true;
    }
    const auto it = std::find(ids.begin(), ids.end(), p.key);
    const long i = it - ids.begin(), j = c.type == UiControl::ElemUp ? i - 1 : i + 1;
    if (it == ids.end() || j < 0 || j >= static_cast<long>(ids.size())) return true;
    std::swap(ids[static_cast<size_t>(i)], ids[static_cast<size_t>(j)]);
    std::string order;
    for (const auto& id : ids) order += (order.empty() ? "" : ",") + id;
    setProp(*w, p.face + "_order", "\"" + order + "\"");
    return true;
  }
  if (c.type == UiControl::ColorMore) {
    if (w) openColorPick(*w, p);
    return true;
  }
  if (c.type == UiControl::TextField) {
    if (m_fieldKey == p.key && m_fieldFor == w->cfg.id) return true;  // already typing here
    commitField();
    m_fieldFor = w->cfg.id;
    m_fieldKey = p.key;
    m_fieldOrig = valueText(w->cfg.options, p);
    m_fieldText = m_fieldOrig;
    m_fontPickFor.clear();
    markEditDirty();
    return true;
  }
  if (c.type == UiControl::FontPick) {
    // fonts installed since last time show up without a restart
    if (TextRenderer::refreshFonts()) {
      m_fontList.clear();
      m_text.collect(0);  // drop text drawn with the old fallbacks
      for (auto& ww : m_widgets) {
        if (ww->impl) ww->impl->configure(ww->cfg, paletteFor(*ww));
        ww->needsRender = true;
      }
    }
    if (m_fontList.empty()) {
      // every installed family, once (the bundled ones are registered too)
      FcPattern* pat = FcPatternCreate();
      FcObjectSet* os = FcObjectSetBuild(FC_FAMILY, nullptr);
      if (FcFontSet* fs = FcFontList(nullptr, pat, os)) {
        for (int k = 0; k < fs->nfont; ++k) {
          FcChar8* fam = nullptr;
          if (FcPatternGetString(fs->fonts[k], FC_FAMILY, 0, &fam) == FcResultMatch && fam) m_fontList.emplace_back(reinterpret_cast<char*>(fam));
        }
        FcFontSetDestroy(fs);
      }
      FcObjectSetDestroy(os);
      FcPatternDestroy(pat);
      std::sort(m_fontList.begin(), m_fontList.end(), [](const std::string& a, const std::string& b) {
        return g_ascii_strcasecmp(a.c_str(), b.c_str()) < 0;
      });
      m_fontList.erase(std::unique(m_fontList.begin(), m_fontList.end()), m_fontList.end());
    }
    m_fontPickFor = m_fontPickFor == p.key ? std::string() : p.key;
    closeColorPick();
    m_fontFilter.clear();
    m_fontScroll = 0;
    markEditDirty();
    return true;
  }
  if (c.type == UiControl::Prev || c.type == UiControl::Next) {
    const int n = static_cast<int>(p.options.size());
    if (n <= 0) return true;
    const std::string cur = valueText(w->cfg.options, p);
    int i = 0;
    for (size_t k = 0; k < p.options.size(); ++k)
      if (p.options[k] == cur) i = static_cast<int>(k);
    i = ((i + (c.type == UiControl::Next ? 1 : -1)) % n + n) % n;
    setProp(*w, p.key, "\"" + p.options[static_cast<size_t>(i)] + "\"");
  } else if (c.type == UiControl::Toggle) {
    setProp(*w, p.key, valueText(w->cfg.options, p) == "true" ? "false" : "true");
  } else if (c.type == UiControl::Swatch) {
    setProp(*w, p.key, "\"" + c.value + "\"");
    if (m_colorPickFor == p.key) closeColorPick();
  } else if (c.type == UiControl::Slider) {
    m_drag = Drag::Slider;
    m_sliderControl = index;
    // Shift: nudge from the current value, one step per 4 px, instead of
    // jumping to where the pointer is
    m_sliderFine = modActive(XKB_MOD_NAME_SHIFT);
    m_sliderX = x;
    m_sliderStart = numberOf(w->cfg.options, p);
    if (!m_sliderFine) uiDrag(x);
  }
  return true;
}

void App::uiDrag(double x) {
  if (m_sliderControl < 0 || m_sliderControl >= static_cast<int>(m_ui.size())) return;
  const UiControl& c = m_ui[static_cast<size_t>(m_sliderControl)];
  if (c.type == UiControl::ColorSV || c.type == UiControl::ColorHue) {
    if (c.type == UiControl::ColorSV) {
      m_cp.s = std::clamp((m_px - c.r.x) / c.r.w, 0.0, 1.0);
      m_cp.v = 1 - std::clamp((m_py - c.r.y) / c.r.h, 0.0, 1.0);
    } else {
      m_cp.h = std::clamp((m_py - c.r.y) / c.r.h, 0.0, 1.0) * 359.99;
    }
    applyPickedColor(false);  // remembered among the recent ones on release
    return;
  }
  if (c.type == UiControl::PaintSize) {
    const double t = std::clamp((x - c.r.x) / c.r.w, 0.0, 1.0);
    if (m_selectTool == 1) m_wandTolerance = static_cast<float>(std::max(0.02, t));
    else m_brush = 6 + t * t * (320 - 6);  // finer control at small sizes
    markEditDirty();
    return;
  }
  if (!m_selected) return;
  const auto& schema = m_inspSchema;
  if (c.prop < 0 || c.prop >= static_cast<int>(schema.size())) return;
  const PropSpec& p = schema[static_cast<size_t>(c.prop)];
  const double t = std::clamp((x - c.r.x) / c.r.w, 0.0, 1.0);
  const std::string v = formatNumber(p, m_sliderFine ? m_sliderStart + std::round((x - m_sliderX) / 4.0) * p.step
                                                     : p.min + t * (p.max - p.min));
  if (v != valueText(m_selected->cfg.options, p)) setProp(*m_selected, p.key, v);
}

bool App::uiScroll(double x, double y, int step) {
  const int hit = uiHit(x, y);
  if (hit < 0) return false;
  const UiControl c = m_ui[static_cast<size_t>(hit)];
  if (m_addPicker == "shape" && (c.value == "shape-picker" || c.type == UiControl::AddPick)) {
    m_shapePickerScroll += step;
    m_shapePickerFocus = -1;
    markEditDirty();
    return true;
  }
  if (c.value == "layers" || isLayerControl(c.type)) {
    const int before = m_layersScroll;
    m_layersScroll = std::max(0, m_layersScroll + step);  // clamped when laid out
    if (m_layersScroll != before) markEditDirty();
    return true;
  }
  if (c.value == "walls" || c.type == UiControl::WallItem || c.type == UiControl::WallTab) {
    const int before = m_wallsScroll;
    m_wallsScroll = std::max(0, m_wallsScroll + step);  // clamped when laid out
    if (m_wallsScroll != before) markEditDirty();
    return true;
  }
  if (c.value == "scene-panel" || c.type == UiControl::SceneAction) {
    if (m_sceneTab != 2) {
      m_sceneScroll = std::max(0, m_sceneScroll + step);
      markEditDirty();
    }
    return true;
  }
  if (c.value == "guide" || c.type == UiControl::GuideTab || c.type == UiControl::GuideWidget ||
      c.type == UiControl::GuideNav || c.type == UiControl::GuideClose || c.type == UiControl::GuideOpenHelp) {
    m_guideScroll = std::max(0.0F, m_guideScroll + step * 44.0F);
    markEditDirty();
    return true;
  }
  if (c.value == "saves" || isSaveControl(c.type)) {
    const int before = m_saveScroll;
    m_saveScroll = std::clamp(m_saveScroll + step, 0, std::max(0, static_cast<int>(m_saves.size()) - m_saveRows));
    if (m_saveScroll != before) markEditDirty();
    return true;
  }
  Widget* w = m_selected;
  if (c.value == "fonts" || c.type == UiControl::FontItem || c.type == UiControl::FontClose) {
    m_fontScroll = std::max(0, m_fontScroll + step * 3);
    markEditDirty();
    return true;
  }
  const bool isPropRow = c.type == UiControl::Slider || c.type == UiControl::NumberEdit || c.type == UiControl::Prev ||
                         c.type == UiControl::Next || c.type == UiControl::Toggle || c.type == UiControl::Swatch ||
                         c.type == UiControl::ColorMore || c.type == UiControl::Action || c.type == UiControl::TextField;
  if (w && isPropRow && c.prop >= 0 && c.prop < static_cast<int>(m_inspSchema.size())) {
    const PropSpec p = m_inspSchema[static_cast<size_t>(c.prop)];
    if (p.kind == PropSpec::Number) {
      setProp(*w, p.key, formatNumber(p, numberOf(w->cfg.options, p) + (step > 0 ? -p.step : p.step)));
      return true;
    }
    if (p.kind == PropSpec::Enum && !p.options.empty()) {
      const std::string cur = valueText(w->cfg.options, p);
      int idx = 0;
      for (size_t k = 0; k < p.options.size(); ++k)
        if (p.options[k] == cur) idx = static_cast<int>(k);
      const int n = static_cast<int>(p.options.size());
      idx = ((idx + (step > 0 ? 1 : -1)) % n + n) % n;
      setProp(*w, p.key, "\"" + p.options[static_cast<size_t>(idx)] + "\"");
      return true;
    }
  }
  if (c.value == "inspector" || isPropRow) {
    m_inspScroll += step * 36.0F;  // scroll a tall inspector
    markEditDirty();
  }
  return true;  // the wheel over any editor chrome never reaches widgets
}

// ── drawing ─────────────────────────────────────────────────────────────────

namespace {
// small line icons (1.6 px strokes), centred on (cx, cy)
void icon(Canvas& c, const std::string& name, float cx, float cy, Color col) {
  const float w = 1.7F;
  if (name == "plus") {
    c.segment(cx - 7, cy, cx + 7, cy, 2.2F, col);
    c.segment(cx, cy - 7, cx, cy + 7, 2.2F, col);
  } else if (name == "undo" || name == "redo") {
    const float s = name == "undo" ? 1.0F : -1.0F;
    c.arc(cx, cy + 1, 6, w, name == "undo" ? 0.0F : 3.1416F, name == "undo" ? 3.1416F : 6.2832F, col, true);
    c.triangle(cx - s * 6.0F - 3.5F, cy - 5, cx - s * 6.0F + 3.5F, cy - 5, cx - s * 6.0F, cy + 1, col);
  } else if (name == "magnet") {
    c.arc(cx, cy, 6, 3.2F, 1.5708F, 4.7124F, col, false);
    c.segment(cx - 6, cy, cx - 6, cy - 6, 3.2F, col, false);
    c.segment(cx + 6, cy, cx + 6, cy - 6, 3.2F, col, false);
    c.roundRect(cx - 7.6F, cy - 8.5F, 3.2F, 2.6F, 0, Color{1, 1, 1, col.a});
    c.roundRect(cx + 4.4F, cy - 8.5F, 3.2F, 2.6F, 0, Color{1, 1, 1, col.a});
  } else if (name == "grid") {
    for (int i = -1; i <= 1; ++i) {
      c.segment(cx - 7, cy + i * 4.5F, cx + 7, cy + i * 4.5F, 1.3F, col, false);
      c.segment(cx + i * 4.5F, cy - 7, cx + i * 4.5F, cy + 7, 1.3F, col, false);
    }
  } else if (name == "help") {
    // a gear (the card holds the language, the performance and the shortcuts):
    // eight teeth that start inside the ring, so they read as one piece
    for (int k = 0; k < 8; ++k) {
      const float a = static_cast<float>(k) * 0.7854F, ca = std::cos(a), sa = std::sin(a);
      c.segment(cx + ca * 4.8F, cy + sa * 4.8F, cx + ca * 7.7F, cy + sa * 7.7F, 3.0F, col, false);
    }
    c.circle(cx, cy, 5.6F, Color{0, 0, 0, 0}, 2.3F, col);
  } else if (name == "info") {
    c.circle(cx, cy, 6.8F, Color{0, 0, 0, 0}, 1.6F, col);
    c.circle(cx, cy - 3.0F, 1.15F, col);
    c.segment(cx, cy - 0.5F, cx, cy + 3.9F, 1.75F, col);
  } else if (name == "check") {
    c.segment(cx - 6, cy, cx - 2, cy + 4.5F, 2.2F, col);
    c.segment(cx - 2, cy + 4.5F, cx + 6.5F, cy - 5, 2.2F, col);
  } else if (name == "bars") {
    const float h[] = {6, 11, 8};
    for (int i = 0; i < 3; ++i) c.roundRect(cx - 5 + i * 4, cy + 5 - h[i], 2.4F, h[i], 1.2F, col);
  } else if (name == "clock") {
    c.circle(cx, cy, 6, Color{0, 0, 0, 0}, 1.6F, col);
    c.segment(cx, cy, cx, cy - 3.5F, 1.5F, col);
    c.segment(cx, cy, cx + 2.8F, cy + 1.2F, 1.5F, col);
  } else if (name == "music") {
    c.circle(cx - 2.5F, cy + 3.5F, 2.4F, col);
    c.segment(cx - 0.6F, cy + 3.5F, cx - 0.6F, cy - 5.5F, 1.5F, col, false);
    c.segment(cx - 0.6F, cy - 5.5F, cx + 4.5F, cy - 3.5F, 1.8F, col, false);
  } else if (name == "copy") {
    c.roundRect(cx - 5, cy - 3, 8, 9, 2, Color{0, 0, 0, 0}, 1.4F, col);
    c.roundRect(cx - 2, cy - 6, 8, 9, 2, Color{0, 0, 0, 0}, 1.4F, col);
  } else if (name == "save") {
    // a floppy disk
    c.roundRect(cx - 6.5F, cy - 6.5F, 13, 13, 2.2F, Color{0, 0, 0, 0}, 1.5F, col);
    c.roundRect(cx - 3.5F, cy - 6.5F, 6.5F, 4.2F, 0.8F, Color{0, 0, 0, 0}, 1.3F, col);
    c.roundRect(cx - 3.8F, cy + 1.2F, 7.6F, 4.6F, 1, col);
  } else if (name == "brush") {
    c.segment(cx + 5.5F, cy - 6.5F, cx - 0.5F, cy + 0.5F, 2.2F, col);
    c.circle(cx - 3.0F, cy + 3.5F, 3.4F, col);
  } else if (name == "wand") {
    c.segment(cx - 6, cy + 6, cx + 3, cy - 3, 2.2F, col);
    c.segment(cx + 5, cy - 8, cx + 5, cy - 4, 1.4F, col);
    c.segment(cx + 3, cy - 6, cx + 7, cy - 6, 1.4F, col);
    c.circle(cx + 7.5F, cy + 1.5F, 1.1F, col);
    c.circle(cx - 1.5F, cy - 7.0F, 1.1F, col);
  } else if (name == "lasso") {
    c.circle(cx, cy - 1.5F, 6.5F, Color{0, 0, 0, 0}, 1.5F, col);
    c.segment(cx - 3.5F, cy + 4, cx - 5.5F, cy + 8, 1.5F, col);
  } else if (name == "hand") {
    c.roundRect(cx - 5, cy - 1, 10, 8, 3, Color{0, 0, 0, 0}, 1.5F, col);
    for (int k = 0; k < 3; ++k) c.segment(cx - 3.5F + k * 3.5F, cy - 1, cx - 3.5F + k * 3.5F, cy - 7 + (k == 1 ? -1.0F : 0.0F), 1.5F, col);
    c.segment(cx - 5, cy + 2, cx - 8, cy - 1, 1.5F, col);
  } else if (name == "smooth") {
    c.circle(cx, cy, 7, withAlphaC(col, 0.25F));
    c.circle(cx, cy, 4.5F, withAlphaC(col, 0.5F));
    c.circle(cx, cy, 2.2F, col);
  } else if (name == "minus") {
    c.segment(cx - 6, cy, cx + 6, cy, 2.2F, col);
  } else if (name == "front" || name == "back") {
    // two stacked cards, the highlighted one in front or behind
    const bool front = name == "front";
    c.roundRect(cx - 7, cy - 6, 9, 9, 2, front ? Color{0, 0, 0, 0} : col, 1.4F, col);
    c.roundRect(cx - 2, cy - 2, 9, 9, 2, front ? col : Color{0.075F, 0.075F, 0.085F, 1}, 1.4F, col);
  } else if (name == "match") {
    c.circle(cx - 3.5F, cy, 3.6F, Color{0, 0, 0, 0}, 1.5F, col);
    c.circle(cx + 3.5F, cy, 3.6F, col);
    c.segment(cx - 7.5F, cy + 6.5F, cx + 7.5F, cy + 6.5F, 1.4F, col);
  } else if (name == "erase") {
    c.roundRect(cx - 6, cy - 3, 12, 7, 2, Color{0, 0, 0, 0}, 1.5F, col);
    c.segment(cx - 1, cy - 3, cx - 1, cy + 4, 1.4F, col);
    c.segment(cx - 7, cy + 6.5F, cx + 7, cy + 6.5F, 1.4F, col);
  } else if (name == "pencil") {
    c.segment(cx - 4.5F, cy + 4.5F, cx + 4.2F, cy - 4.2F, 2.6F, col);
    c.triangle(cx - 6.5F, cy + 6.5F, cx - 6.1F, cy + 3.0F, cx - 3.0F, cy + 6.1F, col);
  } else if (name == "layers") {
    // three sheets: the top one whole, the edges of the two below it
    for (int k = 2; k >= 1; --k) {
      const float y = cy - 3.5F + k * 3.5F;
      c.segment(cx - 7, y, cx, y + 3.5F, 1.5F, col);
      c.segment(cx, y + 3.5F, cx + 7, y, 1.5F, col);
    }
    c.triangle(cx - 7, cy - 3.5F, cx, cy - 7, cx + 7, cy - 3.5F, col);
    c.triangle(cx - 7, cy - 3.5F, cx, cy, cx + 7, cy - 3.5F, col);
  } else if (name == "eye" || name == "eyeoff") {
    // an almond from two arcs and a solid iris; struck through when hidden
    c.arc(cx, cy + 4.6F, 9, 1.6F, -1.03F, 1.03F, col, true);
    c.arc(cx, cy - 4.6F, 9, 1.6F, 3.1416F - 1.03F, 3.1416F + 1.03F, col, true);
    if (name == "eye") c.circle(cx, cy, 2.7F, col);
    else c.segment(cx - 6, cy - 6, cx + 6, cy + 6, 1.7F, col);
  } else if (name == "lock" || name == "unlock") {
    // the body, and the shackle: closed into it, or lifted with only its left leg in
    c.roundRect(cx - 6, cy - 1, 12, 8.5F, 2, col);
    const float sy = name == "lock" ? cy - 4 : cy - 6.5F;
    c.arc(cx, sy, 3.8F, 1.8F, -1.5708F, 1.5708F, col, false);
    c.segment(cx - 3.8F, sy, cx - 3.8F, cy - 0.5F, 1.8F, col, false);
    c.segment(cx + 3.8F, sy, cx + 3.8F, name == "lock" ? cy - 0.5F : sy + 1.5F, 1.8F, col, false);
  } else if (name == "group" || name == "ungroup") {
    // a square and a dot held in one frame (group), or pulled apart with a dotted gap between them (ungroup)
    if (name == "group") {
      c.roundRect(cx - 7.5F, cy - 7.5F, 15, 15, 3, Color{0, 0, 0, 0}, 1.5F, col);
      c.roundRect(cx - 4.5F, cy - 4.5F, 5, 5, 1.2F, col);
      c.circle(cx + 2.2F, cy + 2.2F, 2.6F, col);
    } else {
      c.roundRect(cx - 8, cy - 8, 6.5F, 6.5F, 1.4F, col);
      c.circle(cx + 4.8F, cy + 4.8F, 3.3F, col);
      for (int k = 0; k < 3; ++k) c.circle(cx - 2.2F + k * 2.2F, cy + 2.2F - k * 2.2F, 0.8F, withAlphaC(col, 0.7F));
    }
  } else if (name == "up" || name == "down") {
    const float s = name == "up" ? -1.0F : 1.0F;
    c.segment(cx, cy - s * 6, cx, cy + s * 6, 1.8F, col);
    c.segment(cx, cy + s * 6, cx - 4.5F, cy + s * 1.5F, 1.8F, col);
    c.segment(cx, cy + s * 6, cx + 4.5F, cy + s * 1.5F, 1.8F, col);
  } else if (name == "shape") {  // a square behind a circle
    c.roundRect(cx - 7, cy - 7, 9, 9, 2, Color{0, 0, 0, 0}, 1.5F, col);
    c.circle(cx + 2.5F, cy + 2.5F, 4.8F, col);
  } else if (name == "image") {  // a picture: a frame, a sun and a hill
    c.roundRect(cx - 7, cy - 6, 14, 12, 2.5F, Color{0, 0, 0, 0}, 1.5F, col);
    c.circle(cx + 2.5F, cy - 2.2F, 1.6F, col);
    c.triangle(cx - 5.5F, cy + 4.5F, cx - 1.5F, cy - 0.5F, cx + 2.5F, cy + 4.5F, col);
  } else if (name == "diorama") {
    c.roundRect(cx - 8, cy - 6, 16, 12, 3, Color{0, 0, 0, 0}, 1.4F, col);
    c.arc(cx, cy + 2, 4, 1.5F, -1.4F, 0.9F, col);
    c.circle(cx + 3, cy - 2, 1, col);
  } else if (name == "instrument") {
    c.roundRect(cx - 8, cy - 6, 16, 12, 2.5F, Color{0, 0, 0, 0}, 1.4F, col);
    c.wave(cx - 6, cx + 6, cy, 2.4F, 8.0F, 0, 1.2F, col);
  } else if (name == "scene") {  // a frame with layers stacked in it
    c.roundRect(cx - 7, cy - 6, 14, 12, 2.5F, Color{0, 0, 0, 0}, 1.5F, col);
    c.segment(cx - 4, cy - 1, cx + 4, cy - 1, 1.5F, col);
    c.segment(cx - 4, cy + 2.5F, cx + 4, cy + 2.5F, 1.5F, col);
  } else if (name == "sparkle") {  // a four-pointed star and a small one
    c.triangle(cx - 2, cy - 1, cx + 2, cy - 1, cx, cy - 8, col);
    c.triangle(cx - 2, cy - 1, cx + 2, cy - 1, cx, cy + 6, col);
    c.triangle(cx - 1, cy - 3, cx - 1, cy + 1, cx - 7, cy - 1, col);
    c.triangle(cx + 1, cy - 3, cx + 1, cy + 1, cx + 7, cy - 1, col);
    c.circle(cx + 5, cy + 5, 1.6F, col);
  } else if (name == "particles") {  // a few dots drifting down
    c.circle(cx - 4, cy - 4, 1.8F, col);
    c.circle(cx + 3, cy - 5, 1.4F, col);
    c.circle(cx + 0.5F, cy, 2.0F, col);
    c.circle(cx - 5, cy + 4, 1.4F, col);
    c.circle(cx + 5, cy + 4.5F, 1.8F, col);
  } else if (name == "filter") {  // a frame half in colour
    c.roundRect(cx - 7, cy - 6, 14, 12, 2.5F, Color{0, 0, 0, 0}, 1.5F, col);
    c.triangle(cx - 6, cy + 5, cx + 6, cy - 5, cx + 6, cy + 5, col);
  } else if (name == "pet") {  // a round little creature with a sprout
    c.roundRect(cx - 7, cy - 3, 14, 10, 4.5F, Color{0, 0, 0, 0}, 1.5F, col);
    c.circle(cx - 3, cy + 1, 1.2F, col);
    c.circle(cx + 3, cy + 1, 1.2F, col);
    c.segment(cx, cy - 3, cx, cy - 7, 1.4F, col);
    c.circle(cx + 2, cy - 7.5F, 1.6F, col);
  } else if (name == "activity") {  // a little grid of days, some filled
    for (int i = 0; i < 9; ++i) {
      const float x = cx - 6 + static_cast<float>(i % 3) * 5, y = cy - 6 + static_cast<float>(i / 3) * 5;
      if (i == 1 || i == 5 || i == 6 || i == 8) c.roundRect(x - 1.8F, y - 1.8F, 3.6F, 3.6F, 0.8F, col);
      else c.roundRect(x - 1.8F, y - 1.8F, 3.6F, 3.6F, 0.8F, Color{0, 0, 0, 0}, 1.1F, col);
    }
  } else if (name == "system") {  // a gauge: an arc and its needle
    c.arc(cx, cy + 2, 7, 1.6F, 4.19F, 8.38F, col, true);  // from 8 o'clock to 4 (angles from 12, clockwise)
    c.segment(cx, cy + 2, cx + 4, cy - 3, 1.6F, col);
    c.circle(cx, cy + 2, 1.8F, col);
  } else if (name == "weather") {  // a sun behind a cloud
    c.circle(cx - 2.5F, cy - 2.5F, 4, col);
    c.circle(cx - 1, cy + 2.5F, 3.3F, Color{0, 0, 0, 0}, 1.5F, col);
    c.circle(cx + 3, cy + 1.5F, 3.8F, Color{0, 0, 0, 0}, 1.5F, col);
    c.segment(cx - 3.5F, cy + 6, cx + 6, cy + 6, 1.5F, col);
  } else if (name == "notes") {  // a sticky note with its corner turned
    c.triangle(cx + 2, cy + 7, cx + 7, cy + 2, cx + 2, cy + 2, col);
    c.segment(cx - 7, cy - 7, cx + 7, cy - 7, 1.5F, col, false);
    c.segment(cx - 7, cy - 7, cx - 7, cy + 7, 1.5F, col, false);
    c.segment(cx + 7, cy - 7, cx + 7, cy + 2, 1.5F, col, false);
    c.segment(cx - 7, cy + 7, cx + 2, cy + 7, 1.5F, col, false);
    c.segment(cx - 4, cy - 3, cx + 4, cy - 3, 1.3F, col);
    c.segment(cx - 4, cy + 0.5F, cx + 1, cy + 0.5F, 1.3F, col);
  } else if (name == "calendar") {  // a page with its rings and a marked day
    c.roundRect(cx - 7, cy - 5.5F, 14, 12.5F, 2.5F, Color{0, 0, 0, 0}, 1.5F, col);
    c.segment(cx - 7, cy - 1.5F, cx + 7, cy - 1.5F, 1.4F, col, false);
    c.segment(cx - 3.5F, cy - 8, cx - 3.5F, cy - 4, 1.6F, col);
    c.segment(cx + 3.5F, cy - 8, cx + 3.5F, cy - 4, 1.6F, col);
    c.roundRect(cx + 0.5F, cy + 1.5F, 3.5F, 3, 0.8F, col);
  } else if (name == "lyrics") {  // lines of words and a note
    c.segment(cx - 7, cy - 5, cx + 1, cy - 5, 1.8F, col);
    c.segment(cx - 7, cy, cx + 3, cy, 1.8F, col);
    c.segment(cx - 7, cy + 5, cx - 1, cy + 5, 1.8F, col);
    c.circle(cx + 4.5F, cy + 5.5F, 2.2F, col);
    c.segment(cx + 6.2F, cy + 5.5F, cx + 6.2F, cy - 6, 1.4F, col, false);
    c.segment(cx + 6.2F, cy - 6, cx + 8.5F, cy - 4.5F, 1.4F, col);
  } else if (name == "text") {  // a capital T
    c.segment(cx - 6.5F, cy - 6, cx + 6.5F, cy - 6, 2.2F, col, false);
    c.segment(cx, cy - 6, cx, cy + 7, 2.2F, col, false);
    c.segment(cx - 2.5F, cy + 7, cx + 2.5F, cy + 7, 1.6F, col, false);
  } else if (name == "folder") {
    c.roundRect(cx - 7, cy - 4, 14, 10, 2, Color{0, 0, 0, 0}, 1.4F, col);
    c.roundRect(cx - 7, cy - 6.5F, 6, 4, 1.5F, col);
  } else if (name == "trash") {
    c.segment(cx - 6, cy - 4.5F, cx + 6, cy - 4.5F, 1.5F, col);
    c.segment(cx - 2, cy - 6.5F, cx + 2, cy - 6.5F, 1.5F, col);
    c.roundRect(cx - 4.5F, cy - 3.5F, 9, 10, 2, Color{0, 0, 0, 0}, 1.4F, col);
  }
}
}  // namespace

void App::drawUi(EditSurface& e) {
  layoutUi(e);
  const float W = static_cast<float>(e.w), H = static_cast<float>(e.h);
  const bool es = spanishUi();
  struct EditorPalette {
    Color plate, modalPlate, scrim, raised, inputBg, line;
    Color ink, dim, disabledInk, accent, onAccent, danger, dangerText, focusRing;
  };
  const Color basePlate = m_noctalia.state().color("surface", Color{0.075F, 0.075F, 0.090F, 1}).mix(Color{0.06F, 0.06F, 0.075F, 1}, 0.65F);
  const Color rawAccent = readableAccent(m_selected && m_selected->impl ? m_selected->impl->accent() : m_noctalia.state().color("primary"));
  const EditorPalette pal{
      .plate = {basePlate.r, basePlate.g, basePlate.b, 0.94F},
      .modalPlate = {basePlate.r, basePlate.g, basePlate.b, 0.975F},
      .scrim = {0.01F, 0.01F, 0.015F, 0.48F},
      .raised = {1, 1, 1, 0.085F},
      .inputBg = {0, 0, 0, 0.35F},
      .line = {1, 1, 1, 0.13F},
      .ink = {0.96F, 0.95F, 0.93F, 1},
      .dim = {0.96F, 0.95F, 0.93F, 0.68F},
      .disabledInk = {0.96F, 0.95F, 0.93F, 0.52F},
      .accent = rawAccent,
      .onAccent = {0.06F, 0.06F, 0.07F, 1},
      .danger = {0.9F, 0.25F, 0.2F, 1},
      .dangerText = {1, 0.66F, 0.61F, 1},
      .focusRing = rawAccent,
  };
  const Color plate = pal.plate, raised = pal.raised, line = pal.line;
  const Color ink = pal.ink, dim = pal.dim, accent = pal.accent, onAccent = pal.onAccent;
  Canvas& cv = m_editCanvas;
  cv.begin(W, H, e.scale, &m_text);
  cv.setTransform(1, 0, 0);
  const TextStyle label{.family = "Space Grotesk", .size = 13, .weight = 500};
  const TextStyle strong{.family = "Space Grotesk", .size = 13, .weight = 600};
  const TextStyle mono{.family = "JetBrains Mono", .size = 12, .weight = 600};
  const TextStyle head{.family = "Space Grotesk", .size = 15, .weight = 700};
  const TextStyle keyS{.family = "JetBrains Mono", .size = 11, .weight = 700};
  auto measure = [&](const std::string& t, const TextStyle& st) {
    float w = 0, h = 0, b = 0;
    TextRenderer::measure(t, st, w, h, b);
    return std::pair<float, float>{w, h};
  };
  // text in a fixed width: cut with "…" if it must be (labels are written to
  // fit; mixed text sizes look broken, so it never shrinks)
  auto fitted = [&](std::string t, TextStyle st, float maxW) {
    if (maxW <= 0) return std::pair<std::string, TextStyle>{std::string(), st};
    if (measure(t, st).first <= maxW) return std::pair<std::string, TextStyle>{t, st};
    while (!t.empty() && measure(t + "…", st).first > maxW) {
      t.pop_back();
      while (!t.empty() && (static_cast<unsigned char>(t.back()) & 0xC0) == 0x80) t.pop_back();  // whole UTF-8 chars
      if (!t.empty() && (static_cast<unsigned char>(t.back()) & 0xC0) == 0xC0) t.pop_back();
    }
    while (!t.empty() && t.back() == ' ') t.pop_back();
    return std::pair<std::string, TextStyle>{t + "…", st};
  };
  auto fitText = [&](const std::string& t, const TextStyle& st, float x, float y, float maxW, Color c) {
    auto [ft, fs] = fitted(t, st, maxW);
    cv.text(ft, fs, x, y + (st.size - fs.size) * 0.6F, c);
  };
  auto fitCentered = [&](const std::string& t, const TextStyle& st, float x, float cy, float maxW, Color c) {
    auto [ft, fs] = fitted(t, st, maxW);
    auto [tw, th] = measure(ft, fs);
    cv.text(ft, fs, x + (maxW - tw) / 2, cy - th / 2, c);
  };
  auto hovered = [&](const UiControl& c) {
    if (!m_pointerEdit || m_pointerEdit->output != e.output) return false;  // the pointer is on another monitor
    return m_uiHover >= 0 && m_uiHover < static_cast<int>(m_ui.size()) && &m_ui[static_cast<size_t>(m_uiHover)] == &c;
  };
  auto pressed = [&](const UiControl& c) {
    if (!m_pointerEdit || m_pointerEdit->output != e.output) return false;
    return m_uiPress >= 0 && m_uiPress < static_cast<int>(m_ui.size()) && &m_ui[static_cast<size_t>(m_uiPress)] == &c;
  };
  // Interruptible 160 ms ease-out entrance for editor popovers; skipped in Eco, zero idle redraws.
  const std::string activePanel = m_guideOpen ? "guide"
                                  : m_helpOpen ? "help"
                                  : m_galleryOpen ? "gallery"
                                  : m_savesOpen ? "saves"
                                  : m_paintMode ? "paint"
                                  : m_layersOpen ? "layers"
                                                 : "";
  if (activePanel != m_panelAnimKey) {
    m_panelAnimKey = activePanel;
    m_panelAnimStart = (!activePanel.empty() && m_perfLevel != PerfLevel::Eco) ? nowSeconds() : 0.0;
  }
  float panelT = 1.0F;
  if (m_panelAnimStart > 0.0) {
    constexpr double kAnimDur = 0.16;
    const double raw = (nowSeconds() - m_panelAnimStart) / kAnimDur;
    if (raw >= 1.0) {
      m_panelAnimStart = 0.0;
      panelT = 1.0F;
    } else {
      const float u = static_cast<float>(std::clamp(raw, 0.0, 1.0));
      panelT = 1.0F - (1.0F - u) * (1.0F - u) * (1.0F - u);
      markEditDirty();
    }
  }
  const float panelSlide = (1.0F - panelT) * 8.0F;
  const Color animScrim = withAlphaC(pal.scrim, pal.scrim.a * panelT);
  auto plateWith = [&](const Rect& r, float radius, Color fill) {
    cv.roundRect(r.x - 1, r.y + 5, r.w + 2, r.h + 1, radius + 1, Color{0, 0, 0, 0.24F});  // ambient drop shadow
    cv.roundRect(r.x, r.y + 2, r.w, r.h, radius, Color{0, 0, 0, 0.22F});                  // contact shadow
    cv.roundRect(r.x, r.y, r.w, r.h, radius, fill, 1.2F, line);
    if (r.w > radius * 2 + 8 && r.h > 18) {
      const float inset = std::max(radius * 0.75F, 6.0F);
      cv.segment(r.x + inset, r.y + 1.1F, r.x + r.w - inset, r.y + 1.1F, 1.0F, Color{1, 1, 1, 0.18F}, true);
    }
  };
  auto plateAt = [&](const Rect& r, float radius) { plateWith(r, radius, plate); };
  auto modalPlateAt = [&](const Rect& r, float radius) { plateWith(r, radius, pal.modalPlate); };

  if (m_wallPatchPicking) {
    if (!m_selected || !m_selected->output) {
      closeWallpaperPatch();
      return;
    }
    if (e.output != m_selected->output) return;
    const auto path = wallpaperPatchPath(e.output);
    const double now = nowSeconds();
    const WallPic* picture = path.empty() ? nullptr :
        wallpaperStore().get(path, wallpaperTextureSide(W, H, e.scale), now);
    m_wallPatchPath = path;
    m_wallPatchW = picture && picture->tex ? picture->imgW : 0;
    m_wallPatchH = picture && picture->tex ? picture->imgH : 0;
    if (!picture && !path.empty()) m_wallPatchRetryAt = now + 0.05;
    const int fit = m_noctalia.state().fillMode;
    if (m_wallPatchW > 0) {
      MaskParams map;
      map.surfaceW = map.outputW = W;
      map.surfaceH = map.outputH = H;
      map.imageW = m_wallPatchW;
      map.imageH = m_wallPatchH;
      map.fillMode = fit;
      m_maskPass.drawWallpaper(map, picture->tex);
      if (m_pointerEdit == &e) {
        const float px = m_px, py = m_py;
        const float sw = m_selected->cfg.width, sh = m_selected->cfg.height;
        double u, v;
        const bool onImage = wallpaperUv(px, py, W, H, map.imageW, map.imageH, fit, u, v);
        const Color edge = onImage ? ink : dim;
        cv.roundRect(px - sw / 2, py - sh / 2, sw, sh, 4, Color{0, 0, 0, 0}, 3, Color{0, 0, 0, 0.8F});
        cv.roundRect(px - sw / 2, py - sh / 2, sw, sh, 4, Color{0, 0, 0, 0}, 1, edge);
        cv.segment(px - 7, py, px + 7, py, 1.5F, edge);
        cv.segment(px, py - 7, px, py + 7, 1.5F, edge);
      }
    }
    const std::string instruction = m_wallPatchW > 0 ?
        (es ? "Haz clic en una zona limpia del fondo · Esc cancela" : "Click a clean area of the wallpaper · Esc cancels") :
        (picture || path.empty() ?
          (es ? "No hay un fondo fijo que se pueda leer · Esc cancela" : "No readable still wallpaper · Esc cancels") :
          (es ? "Cargando el fondo… · Esc cancela" : "Loading wallpaper… · Esc cancels"));
    const float width = std::min(W - 24, measure(instruction, strong).first + 28);
    const float x = (W - width) / 2;
    const float y = m_pointerEdit == &e && m_py < H / 3 ? H - 48 : 12;
    plateAt({x, y, width, 36}, 12);
    fitCentered(instruction, strong, x + 9, y + 18, width - 18, ink);
    return;
  }

  // ── widgets in perspective: their quad, corner grips and the rotation knob ──
  for (auto& wp : m_widgets) {
    Widget& ww = *wp;
    if (ww.output != e.output || !ww.impl || !ww.surface || ww.impl->fullscreen() || !warped(ww.cfg)) continue;
    const bool sel = isSelected(&ww), hot = &ww == m_pointerWidget;
    const Color wa = readableAccent(ww.impl->accent());
    double qx[4], qy[4];
    widgetCorners(ww.cfg, qx, qy);
    const float lw = sel ? 2.2F : (hot ? 1.8F : 1.2F);
    const Color lc = withAlphaC(wa, sel ? 1.0F : (hot ? 0.85F : 0.5F));
    if (ww.cfg.meshed) {
      // the bent outline, and the grid through its points while selected
      const int n = ww.cfg.meshN, steps = 24;
      auto curve = [&](bool across, double at, float width, Color col) {
        double px = 0, py = 0;
        for (int k = 0; k <= steps; ++k) {
          double x = 0, y = 0;
          const double f = static_cast<double>(k) / steps;
          meshEval(ww.cfg, across ? f : at, across ? at : f, x, y);
          if (k > 0) cv.segment(static_cast<float>(px), static_cast<float>(py), static_cast<float>(x), static_cast<float>(y), width, col);
          px = x, py = y;
        }
      };
      for (int g = 0; g < n; ++g) {
        const double at = static_cast<double>(g) / (n - 1);
        const bool border = g == 0 || g == n - 1;
        if (!border && !sel) continue;
        const float gw = border ? lw : 1.0F;
        const Color gc = border ? lc : withAlphaC(wa, 0.45F);
        curve(true, at, gw, gc);
        curve(false, at, gw, gc);
      }
      if (sel && !multiSelected())
        for (int i = 0; i < n * n; ++i) {
          const float x = static_cast<float>(ww.cfg.mesh[2 * i]), y = static_cast<float>(ww.cfg.mesh[2 * i + 1]);
          const bool act = i == m_pinCorner;
          cv.circle(x, y, 7, act ? withAlphaC(wa, 0.9F) : Color{0, 0, 0, 0.35F}, 1.8F, act ? ink : wa);
          cv.circle(x, y, 1.6F, ink);
        }
      continue;
    }
    for (int i = 0; i < 4; ++i) {
      const int j = (i + 1) % 4;
      cv.segment(static_cast<float>(qx[i]), static_cast<float>(qy[i]), static_cast<float>(qx[j]), static_cast<float>(qy[j]), lw, lc);
    }
    if (ww.cfg.pinned && sel && !multiSelected()) {
      // pins: rings you can grab; the one the arrows move is filled
      for (int i = 0; i < 4; ++i) {
        const bool act = i == m_pinCorner;
        cv.circle(static_cast<float>(qx[i]), static_cast<float>(qy[i]), 9, act ? withAlphaC(wa, 0.9F) : Color{0, 0, 0, 0.35F}, 2,
                  act ? ink : wa);
        cv.circle(static_cast<float>(qx[i]), static_cast<float>(qy[i]), 1.8F, ink);
      }
    } else if (sel || hot) {
      for (int i = 0; i < 4; ++i) cv.circle(static_cast<float>(qx[i]), static_cast<float>(qy[i]), 5, withAlphaC(wa, 0.95F), 1.5F, ink);
    }
    if (sel && !handPlaced(ww.cfg) && !multiSelected() && !ww.cfg.locked) {  // the rotation knob, where inRotateHandle looks for it
      double kx = 0, ky = 0, tx = 0, ty = 0;
      toOutput(ww.cfg, ww.cfg.width / 2.0, -OverlayPass::kHandleGap, kx, ky);
      toOutput(ww.cfg, ww.cfg.width / 2.0, 0, tx, ty);
      cv.segment(static_cast<float>(tx), static_cast<float>(ty), static_cast<float>(kx), static_cast<float>(ky), 1.4F, withAlphaC(wa, 0.8F));
      cv.circle(static_cast<float>(kx), static_cast<float>(ky), OverlayPass::kHandleR, Color{0, 0, 0, 0}, 1.8F, wa);
      cv.circle(static_cast<float>(kx), static_cast<float>(ky), OverlayPass::kHandleR - 3, wa);
    }
  }

  if (m_loupe.w > 0) {
    const Rect L = m_loupe;
    cv.roundRect(L.x, L.y, L.w, L.h, 6, Color{0, 0, 0, 0}, 2.5F, Color{0, 0, 0, 0.6F});
    cv.roundRect(L.x, L.y, L.w, L.h, 6, Color{0, 0, 0, 0}, 1.4F, ink);
    const float mx = L.x + L.w / 2, my = L.y + L.h / 2;
    for (const auto& [ax, ay, bx, by] : {std::array<float, 4>{mx - 18, my, mx - 5, my}, {mx + 5, my, mx + 18, my}, {mx, my - 18, mx, my - 5},
                                         {mx, my + 5, mx, my + 18}}) {
      cv.segment(ax, ay, bx, by, 3, Color{0, 0, 0, 0.6F});
      cv.segment(ax, ay, bx, by, 1.3F, ink);
    }
    cv.text(es ? "Shift: fino · flechas: 1 px" : "Shift: fine · arrows: 1 px", label, L.x + 8, L.y + L.h - 22, ink);
  }

  // ── several picked: one box round them, its corners scale them all, its knob turns them ──
  if (m_selected && m_selected->output == e.output && multiSelected() && !m_paintMode) {
    const Box b = selectionBox();
    const float x0 = static_cast<float>(b.x), y0 = static_cast<float>(b.y), x1 = x0 + b.w, y1 = y0 + b.h;
    auto dashed = [&](float ax, float ay, float bx, float by) {
      const float len = std::hypot(bx - ax, by - ay);
      for (float t = 0; t < len; t += 12) {
        const float t1 = std::min(len, t + 7);
        cv.segment(ax + (bx - ax) * t / len, ay + (by - ay) * t / len, ax + (bx - ax) * t1 / len, ay + (by - ay) * t1 / len, 1.4F,
                   withAlphaC(accent, 0.95F), false);
      }
    };
    dashed(x0, y0, x1, y0), dashed(x1, y0, x1, y1), dashed(x1, y1, x0, y1), dashed(x0, y1, x0, y0);
    for (int i = 0; i < 4; ++i) {
      const float gx = (i & 1) ? x1 : x0, gy = (i & 2) ? y1 : y0;
      cv.roundRect(gx - 5, gy - 5, 10, 10, 2.5F, ink, 1.6F, accent);
    }
    const float kx = (x0 + x1) / 2, ky = y0 - OverlayPass::kHandleGap;
    cv.segment(kx, y0, kx, ky + OverlayPass::kHandleR, 1.4F, withAlphaC(accent, 0.8F));
    cv.circle(kx, ky, OverlayPass::kHandleR, Color{0, 0, 0, 0}, 1.8F, accent);
    cv.circle(kx, ky, OverlayPass::kHandleR - 3, accent);
    std::string what = std::format("{} widgets", selection().size());
    if (!m_selected->cfg.group.empty()) {
      bool one = true;
      for (Widget* s2 : selection()) one = one && s2->cfg.group == m_selected->cfg.group;
      if (one) what = m_selected->cfg.group + "  ·  " + what;
    }
    auto [tw, th] = measure(what, strong);
    const float ty = y1 + 12 + th + 10 < H ? y1 + 12 : y0 - 50 - th;
    cv.roundRect(x0, ty, tw + 20, th + 10, 8, Color{0.04F, 0.04F, 0.05F, 0.8F});
    cv.text(what, strong, x0 + 10, ty + 5, ink);
  }
  // a hidden widget picked in the Layers panel: where it would be
  if (m_selected && m_selected->output == e.output && m_selected->cfg.hidden && m_selected->impl && !m_selected->impl->fullscreen()) {
    double qx[4], qy[4];
    widgetCorners(m_selected->cfg, qx, qy);
    for (int i = 0; i < 4; ++i) {
      const int j = (i + 1) % 4;
      const float len = static_cast<float>(std::hypot(qx[j] - qx[i], qy[j] - qy[i]));
      for (float t = 0; t < len; t += 10) {
        const float t1 = std::min(len, t + 5);
        cv.segment(static_cast<float>(qx[i] + (qx[j] - qx[i]) * t / len), static_cast<float>(qy[i] + (qy[j] - qy[i]) * t / len),
                   static_cast<float>(qx[i] + (qx[j] - qx[i]) * t1 / len), static_cast<float>(qy[i] + (qy[j] - qy[i]) * t1 / len),
                   1.3F, withAlphaC(ink, 0.6F), false);
      }
    }
  }

  // ── toolbar ──
  for (const UiControl& c : m_ui)
    if (c.type == UiControl::Panel && c.value == "toolbar") {
      const bool column = c.r.h > c.r.w;
      plateAt(c.r, std::min(c.r.w, c.r.h) / 2);
      // separators between groups (the grip is not one of them)
      float prev = -1;
      for (const UiControl& d : m_ui) {
        if (d.type == UiControl::Panel || d.type == UiControl::PanelGrab) continue;
        if (column ? (d.r.x < c.r.x || d.r.x > c.r.x + c.r.w || d.r.y < c.r.y || d.r.y > c.r.y + c.r.h)
                   : (d.r.y < c.r.y || d.r.y > c.r.y + c.r.h || d.r.x < c.r.x || d.r.x > c.r.x + c.r.w))
          continue;
        const float from = column ? d.r.y : d.r.x, to = column ? d.r.y + d.r.h : d.r.x + d.r.w;
        if (prev > 0 && from - prev > kGap + 4) {
          const float mid = (prev + from) / 2;
          if (column) cv.segment(c.r.x + 12, mid, c.r.x + c.r.w - 12, mid, 1, line, false);
          else cv.segment(mid, c.r.y + 12, mid, c.r.y + c.r.h - 12, 1, line, false);
        }
        prev = to;
      }
    }
  const UiControl* tipCtl = nullptr;
  for (const UiControl& c : m_ui) {
    const bool hot = hovered(c);
    const float cx = c.r.x + c.r.w / 2, cy = c.r.y + c.r.h / 2;
    switch (c.type) {
      case UiControl::Plus: {
        const bool down = pressed(c);
        cv.circle(cx, cy, c.r.w / 2, down ? accent.mix(Color{0, 0, 0, 1}, 0.14F) : (hot || m_galleryOpen ? accent : withAlphaC(accent, 0.85F)));
        icon(cv, "plus", cx, cy, onAccent);
        break;
      }
      case UiControl::Undo:
      case UiControl::Redo: {
        const bool can = c.type == UiControl::Undo ? !m_undo.empty() : !m_redo.empty();
        if (hot && can) cv.circle(cx, cy, c.r.w / 2, raised);
        icon(cv, c.type == UiControl::Undo ? "undo" : "redo", cx, cy, can ? ink : withAlphaC(ink, 0.3F));
        break;
      }
      case UiControl::Magnet:
      case UiControl::Grid:
      case UiControl::CleanView:
        if (c.value == "restore") {
          cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, c.r.h / 2, hot ? withAlphaC(accent, 0.35F) : plate, 1, withAlphaC(accent, 0.7F));
          icon(cv, "eye", c.r.x + 17, cy, accent);
          cv.text(es ? "Volver al editor" : "Back to editor", strong, c.r.x + 30, cy - 9, ink);
          break;
        }
        [[fallthrough]];
      case UiControl::Saves:
        if (c.type == UiControl::Saves && c.r.w > c.r.h) {
          cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, c.r.h / 2, m_savesOpen ? withAlphaC(accent, 0.22F) : (hot ? raised : Color{0, 0, 0, 0}));
          icon(cv, "scene", c.r.x + 18, cy, m_savesOpen ? accent : ink);
          cv.text(es ? "Escenas" : "Scenes", strong, c.r.x + 34, cy - 9, ink);
          break;
        }
        [[fallthrough]];
      case UiControl::Guide:
        if (c.value == "help-guide") break;  // drawn inside the shortcuts card
        [[fallthrough]];
      case UiControl::Help:
      case UiControl::Walls:
      case UiControl::Layers:
      case UiControl::Paint: {
        const bool on = c.type == UiControl::Walls ? m_wallsOpen
                        : c.type == UiControl::Magnet ? m_snapOn
                        : c.type == UiControl::Grid ? m_gridOn
                        : c.type == UiControl::CleanView ? m_cleanPreview
                        : c.type == UiControl::Guide ? m_guideOpen
                        : c.type == UiControl::Help ? m_helpOpen
                        : c.type == UiControl::Saves ? m_savesOpen
                        : c.type == UiControl::Layers ? m_layersOpen
                                                     : m_paintMode;
        if (on) cv.circle(cx, cy, c.r.w / 2, withAlphaC(accent, 0.22F));
        else if (hot) cv.circle(cx, cy, c.r.w / 2, raised);
        const bool off = c.type == UiControl::Paint && depthLocked();
        icon(cv,
             c.type == UiControl::Magnet ? "magnet"
             : c.type == UiControl::Grid ? "grid"
             : c.type == UiControl::CleanView ? "eye"
             : c.type == UiControl::Guide ? "info"
             : c.type == UiControl::Help ? "help"
             : c.type == UiControl::Saves ? "scene"
             : c.type == UiControl::Walls ? "image"
             : c.type == UiControl::Layers ? "layers"
                                          : "brush",
             cx, cy, off ? withAlphaC(ink, 0.3F) : on ? accent : ink);
        if (c.type == UiControl::Guide && !m_guideOpen && m_guideSeenVersion != US_VERSION) {
          cv.circle(cx + 8.5F, cy - 8.5F, 4.2F, Color{0.05F, 0.05F, 0.07F, 0.95F});
          cv.circle(cx + 8.5F, cy - 8.5F, 2.8F, accent);
        }
        break;
      }
      case UiControl::Done: {
        const bool down = pressed(c);
        cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, c.r.h / 2,
                     down ? withAlphaC(accent, 0.40F) : hot ? withAlphaC(accent, 0.32F) : withAlphaC(accent, 0.20F), 1,
                     withAlphaC(accent, 0.62F));
        if (c.r.w < 60) {  // in a column: the tick alone
          icon(cv, "check", cx, cy, ink);
          break;
        }
        icon(cv, "check", c.r.x + 17, cy, accent);
        cv.text(es ? "Listo" : "Done", strong, c.r.x + 30, cy - 9, ink);
        break;
      }
      case UiControl::Chip: {
        Widget* cw = nullptr;
        for (auto& ww : m_widgets)
          if (ww->cfg.id == c.value) cw = ww.get();
        const bool sel = cw && isSelected(cw);
        const Color ca = cw && cw->impl ? readableAccent(cw->impl->accent()) : accent;
        cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, c.r.h / 2, sel ? withAlphaC(ca, 0.25F) : (hot ? raised : Color{0, 0, 0, 0}),
                     1, sel ? withAlphaC(ca, 0.7F) : line);
        icon(cv, cw ? chipIcon(cw->cfg.type) : "bars", c.r.x + 17, cy, sel ? ca : dim);
        cv.text(cw ? displayLayerName(*cw) : c.value, strong, c.r.x + 30, cy - 9, sel ? ink : dim);
        break;
      }
      default: break;
    }
    if (hot && !tipFor(c.type, es).empty()) tipCtl = &c;
  }

  // ── rubber-band selection box ──
  if (m_drag == Drag::BoxSelect && m_pointerEdit == &e) {
    const float x0 = static_cast<float>(std::min(m_boxX0, m_boxX1)), y0 = static_cast<float>(std::min(m_boxY0, m_boxY1));
    const float bw = static_cast<float>(std::abs(m_boxX1 - m_boxX0)), bh = static_cast<float>(std::abs(m_boxY1 - m_boxY0));
    if (bw >= 2 || bh >= 2) {
      // live preview highlight on widgets that intersect the marquee box
      for (const auto& ww : m_widgets) {
        if (ww->output != e.output || !ww->impl || ww->impl->fullscreen() || ww->cfg.hidden || ww->cfg.locked) continue;
        const Box vb = visualBox(ww->cfg);
        if (vb.x + vb.w >= x0 && vb.x <= x0 + bw && vb.y + vb.h >= y0 && vb.y <= y0 + bh)
          cv.roundRect(static_cast<float>(vb.x), static_cast<float>(vb.y), static_cast<float>(vb.w), static_cast<float>(vb.h), 8,
                       withAlphaC(accent, 0.08F), 1.8F, withAlphaC(accent, 0.75F));
      }
      cv.roundRect(x0, y0, bw, bh, 4, withAlphaC(accent, 0.14F), 1.5F, withAlphaC(accent, 0.85F));
    }
  }

  // ── floating alignment bar (multi-selection) ──
  for (const UiControl& c : m_ui)
    if (c.type == UiControl::Panel && c.value == "alignbar") plateAt(c.r, 12);
  auto alignLabel = [&](const std::string& mode) -> std::string {
    if (mode == "left") return es ? "Izq" : "Left";
    if (mode == "hcenter" || mode == "center_h") return es ? "C.H" : "MidH";
    if (mode == "right") return es ? "Der" : "Rgt";
    if (mode == "top") return es ? "Arr" : "Top";
    if (mode == "vcenter" || mode == "center_v") return es ? "C.V" : "MidV";
    if (mode == "bottom") return es ? "Aba" : "Bot";
    if (mode == "same_w") return es ? "=An" : "=W";
    if (mode == "same_h") return es ? "=Al" : "=H";
    return mode;
  };
  for (const UiControl& c : m_ui)
    if (c.type == UiControl::AlignBtn && c.prop < 0) {
      const bool hot = hovered(c);
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 7, hot ? withAlphaC(accent, 0.28F) : raised, 1, hot ? accent : line);
      fitCentered(alignLabel(c.value), mono, c.r.x + 2, c.r.y + c.r.h / 2, c.r.w - 4, hot ? ink : dim);
    }

  // ── inspector ──
  Widget* w = m_selected;
  const UiControl* panel = nullptr;
  for (const UiControl& c : m_ui)
    if (c.type == UiControl::Panel && c.value == "inspector") panel = &c;
  if (w && w->impl && panel) {
    const Rect P = panel->r;
    plateAt(P, 16);
    cv.roundRect(P.x + 14, P.y + 16, 22, 22, 7, withAlphaC(accent, 0.22F));
    icon(cv, chipIcon(w->cfg.type), P.x + 25, P.y + 27, accent);
    cv.text(typeName(w->cfg.type, es), head, P.x + 44, P.y + 13, ink);
    cv.text(w->cfg.id, mono, P.x + 44, P.y + 32, dim);
    if (!m_collapsed.count("inspector")) {
      cv.segment(P.x + 14, P.y + kHeadH + 4, P.x + P.w - 14, P.y + kHeadH + 4, 1, line, false);

      const auto& schema = m_inspSchema;
      float y = P.y + kHeadH - m_inspScroll + 6;
      const float cx = P.x + kLabelW + 14, cw = P.w - kLabelW - 28;
      const float top = P.y + kHeadH, bottom = P.y + P.h - kFootH + 2;
      cv.clip(P.x, top + 2, P.w, bottom - top - 4);
      bool secFolded = false;
      for (const auto& p : schema) {
        if (p.kind == PropSpec::Header) {
          const std::string secKey = w->cfg.type + ":" + p.labelEn;
          secFolded = m_foldedSections.contains(secKey);
          if (y + kRowH >= top && y <= bottom) {
            const bool hdrFocused = m_focusRegion == UiFocusRegion::Inspector &&
                                    static_cast<int>(&p - &schema[0]) == m_inspFocusRow;
            if (hdrFocused)
              cv.roundRect(P.x + 8, y + 1, P.w - 20, kRowH - 2, 8, withAlphaC(accent, 0.09F), 1.8F, pal.focusRing);
            bool secHot = false;
            for (const UiControl& c : m_ui)
              if (c.type == UiControl::SectionToggle && c.value == secKey && hovered(c)) secHot = true;
            cv.segment(P.x + 14, y + 4, P.x + P.w - 14, y + 4, 1, line, false);
            if (secHot) cv.roundRect(P.x + 12, y + 6, P.w - 24, kRowH - 6, 7, withAlphaC(ink, 0.07F));
            const float ax = P.x + 20, ay = y + 17;
            if (!secFolded) cv.triangle(ax - 4, ay - 2, ax + 4, ay - 2, ax, ay + 3, secHot ? ink : dim);
            else cv.triangle(ax - 2, ay - 4, ax - 2, ay + 4, ax + 3, ay, accent);
            cv.text(es ? p.labelEs : p.labelEn, strong, P.x + 30, y + 10, withAlphaC(ink, secHot ? 1.0F : 0.9F));
          }
          y += kRowH;
          continue;
        }
        if (secFolded) continue;
        const float rowH = p.kind == PropSpec::Color ? kColorRowH : kRowH;
        if (y + rowH >= top && y <= bottom) {
          const bool rowFocused = m_focusRegion == UiFocusRegion::Inspector &&
                                  static_cast<int>(&p - &schema[0]) == m_inspFocusRow;
          if (rowFocused)
            cv.roundRect(P.x + 8, y + 1, P.w - 20, rowH - 2, 8, withAlphaC(accent, 0.09F), 1.8F, pal.focusRing);
          const bool locked = depthLocked() && (std::string_view(p.key) == "depth" || std::string_view(p.key) == "depth_level");
          const bool plainLabel =
              p.kind != PropSpec::Header && p.kind != PropSpec::Element && p.kind != PropSpec::Action && p.kind != PropSpec::File;
          if (plainLabel) {
            const float lx = P.x + 16 + (p.indent ? 16 : 0);
            fitText(es ? p.labelEs : p.labelEn, label, lx, y + 6, cx - lx - 8,
                    locked ? withAlphaC(dim, 0.5F) : (p.indent ? withAlphaC(dim, 0.85F) : dim));
          }
          const std::string v = plainLabel ? valueText(w->cfg.options, p) : std::string();
          if (p.kind == PropSpec::Element) {
            // ▸ name ............ ↑ ↓ [on]
            const bool open = m_elExpanded == p.key;
            bool shown = true;
            if (const ClockStructure* cs = clockStructure(p.face))
              for (const auto& el : clockElements(w->cfg.options, *cs))
                if (p.key == el.spec->id) shown = el.show;
            const float ax = P.x + 20, ay = y + 15;
            if (open) cv.triangle(ax - 4, ay - 2, ax + 4, ay - 2, ax, ay + 3, accent);
            else cv.triangle(ax - 2, ay - 4, ax - 2, ay + 4, ax + 3, ay, dim);
            cv.text(es ? p.labelEs : p.labelEn, open ? strong : label, P.x + 32, y + 6,
                    !shown ? withAlphaC(ink, 0.35F) : (open ? ink : withAlphaC(ink, 0.8F)));
            const float ux = cx + cw - 38 - 58 + 12, dx = cx + cw - 38 - 32 + 12;
            if (p.options.empty()) {
              cv.triangle(ux - 4, y + 18, ux + 4, y + 18, ux, y + 12, dim);
              cv.triangle(dx - 4, y + 12, dx + 4, y + 12, dx, y + 18, dim);
            }
            const float tx = cx + cw - 38;
            cv.roundRect(tx, y + 5, 38, 20, 10, shown ? accent : withAlphaC(ink, 0.14F));
            cv.circle(shown ? tx + 28 : tx + 10, y + 15, 7.5F, shown ? onAccent : ink);
          } else if (p.kind == PropSpec::Text) {
            // what is typed, its end in view; line breaks shown as ↵
            const bool typing = m_fieldKey == p.key && m_fieldFor == w->cfg.id;
            cv.roundRect(cx, y + 3, cw, 24, 8, typing ? Color{0, 0, 0, 0.35F} : raised, typing ? 1.4F : 1, typing ? accent : line);
            std::string shown;
            for (char ch : typing ? m_fieldText : v) shown += ch == '\n' ? std::string(" \u21b5 ") : std::string(1, ch);
            const bool isPlaceholder = !typing && shown.empty();
            if (isPlaceholder) {
              if (p.key == "location") shown = es ? "Ej. Bogotá" : "e.g. London";
              else if (p.key == "data_key") shown = es ? "Ej. estado" : "e.g. status";
              else if (p.key == "command" || p.key == "cmd") shown = es ? "Ej. uname -r" : "e.g. uname -r";
              else if (p.key == "url") shown = "https://…";
              else shown = es ? "Escribe aquí…" : "Type here…";
            }
            cv.clip(cx + 6, y + 3, cw - 12, 24);
            auto [fw, fh] = measure(shown, label);
            const float off = typing ? std::max(0.0F, fw - (cw - 20)) : 0.0F;
            cv.text(shown, label, cx + 8 - off, y + 15 - fh / 2, isPlaceholder ? dim : ink);
            if (typing) cv.segment(cx + 9 + fw - off, y + 8, cx + 9 + fw - off, y + 22, 1.5F, accent, false);
            cv.clip(P.x, top + 2, P.w, bottom - top - 4);  // back to the inspector's own clip
          } else if (p.kind == PropSpec::Font) {
            const bool picking = m_fontPickFor == p.key;
            cv.roundRect(cx, y + 3, cw, 24, 8, picking ? withAlphaC(accent, 0.2F) : raised, 1, picking ? accent : line);
            fitText(v, label, cx + 8, y + 7, cw - 26, ink);
            cv.triangle(cx + cw - 14, y + 13, cx + cw - 6, y + 13, cx + cw - 10, y + 18, dim);
          } else if (locked) {
            // a moving wallpaper has no depth to pass behind
            const std::string note = es ? "fondo animado" : "moving wallpaper";
            auto [nw, nh] = measure(note, label);
            cv.roundRect(cx + cw - nw - 16, y + 5, nw + 16, 20, 10, withAlphaC(ink, 0.08F));
            cv.text(note, label, cx + cw - nw - 8, y + 15 - nh / 2, withAlphaC(ink, 0.5F));
          } else if (p.kind == PropSpec::Enum) {
            cv.roundRect(cx, y + 3, cw, 24, 12, raised, 1, line);
            cv.triangle(cx + 12, y + 15, cx + 17, y + 11, cx + 17, y + 19, dim);
            cv.triangle(cx + cw - 12, y + 15, cx + cw - 17, y + 11, cx + cw - 17, y + 19, dim);
            std::string shown = optionLabel(v, es);
            for (size_t k = 0; k < p.optionNames.size() && k < p.options.size(); ++k)
              if (p.options[k] == v) shown = es ? p.optionNames[k].second : p.optionNames[k].first;
            fitCentered(shown, label, cx + 22, y + 15, cw - 44, ink);
          } else if (p.kind == PropSpec::Bool) {
            const bool on = v == "true";
            const float tx = cx + cw - 38;
            cv.roundRect(tx, y + 5, 38, 20, 10, on ? accent : withAlphaC(ink, 0.14F));
            cv.circle(on ? tx + 28 : tx + 10, y + 15, 7.5F, on ? onAccent : ink);
          } else if (p.kind == PropSpec::Number) {
            const float sw = cw - 46;
            const double t = std::clamp((numberOf(w->cfg.options, p) - p.min) / (p.max - p.min), 0.0, 1.0);
            cv.roundRect(cx, y + 13, sw, 4, 2, withAlphaC(ink, 0.14F));
            cv.roundRect(cx, y + 13, static_cast<float>(sw * t), 4, 2, accent);
            cv.circle(cx + static_cast<float>(sw * t), y + 15, 7, ink, 2, accent);
            // a depth plane of 0 means "[general] depth_threshold"
            const bool typing = m_numEditFor == w->cfg.id && m_numEditKey == p.key;
            const bool autoPlane = !typing && std::string_view(p.key) == "depth_level" && numberOf(w->cfg.options, p) == 0;
            const std::string shown = typing ? m_numEditText + "|" : (autoPlane ? std::string("auto") : v);
            if (typing) cv.roundRect(cx + sw + 4, y + 3, 44, 24, 6, Color{0, 0, 0, 0.35F}, 1.3F, accent);
            fitText(shown, mono, cx + sw + 8, y + 7, 38, typing ? ink : (autoPlane ? dim : ink));
          } else if (p.kind == PropSpec::Action && p.key == "_geom_xywh") {
            const float bw = (P.w - 32 - 18) / 4;
            const char* keys[4] = {"_x", "_y", "_w", "_h"};
            const char* lbls[4] = {"X", "Y", "W", "H"};
            const int vals[4] = {w->cfg.x, w->cfg.y, w->cfg.width, w->cfg.height};
            for (int k = 0; k < 4; ++k) {
              const float bx = P.x + 16 + k * (bw + 6);
              const bool typing = m_numEditFor == w->cfg.id && m_numEditKey == keys[k];
              cv.roundRect(bx, y + 3, bw, 24, 7, typing ? Color{0, 0, 0, 0.35F} : raised, typing ? 1.3F : 1, typing ? accent : line);
              const std::string txt = typing ? m_numEditText + "|" : std::format("{}:{}", lbls[k], vals[k]);
              fitCentered(txt, mono, bx + 2, y + 15, bw - 4, typing ? ink : dim);
            }
          } else if (p.kind == PropSpec::Action && p.key == "_geom_align") {
            const float bw = (P.w - 32 - 25) / 6;
            const char* modes[6] = {"left", "center_h", "right", "top", "center_v", "bottom"};
            for (int k = 0; k < 6; ++k) {
              const float bx = P.x + 16 + k * (bw + 5);
              bool hot = false;
              for (const UiControl& c : m_ui)
                if (c.type == UiControl::AlignBtn && c.value == modes[k] && c.prop >= 0) hot = hovered(c);
              cv.roundRect(bx, y + 3, bw, 24, 7, hot ? withAlphaC(accent, 0.25F) : raised, 1, hot ? accent : line);
              fitCentered(alignLabel(modes[k]), mono, bx + 2, y + 15, bw - 4, hot ? ink : dim);
            }
          } else if (p.kind == PropSpec::Action && p.key.starts_with("_remove:")) {
            // an effect (or particles) that is on: its name, and a button that takes it away
            const int idx = static_cast<int>(&p - &schema[0]);
            bool hot = false;
            for (const UiControl& c : m_ui)
              if (c.type == UiControl::Action && c.prop == idx) hot = hovered(c);
            const float bx = P.x + P.w - 16 - 76;
            fitText(es ? p.labelEs : p.labelEn, strong, P.x + 16, y + 6, bx - P.x - 24, ink);
            cv.roundRect(bx, y + 3, 76, 24, 8, hot ? Color{0.9F, 0.25F, 0.2F, 0.3F} : raised, 1, line);
            const std::string t = es ? "Quitar" : "Remove";
            auto [tw, th] = measure(t, label);
            cv.text(t, label, bx + (76 - tw) / 2, y + 15 - th / 2, hot ? Color{1, 0.62F, 0.57F, 1} : dim);
          } else if (p.kind == PropSpec::Action) {
            // a button across the row, or two side by side
            const int idx = static_cast<int>(&p - &schema[0]);
            const bool fetch = p.key == "_depth_model";
            const bool vdepth = p.key == "_depth_video";
            const bool waiting = ((p.key == "tv_files" || p.key == "file" || p.key == "photo_folder" || p.key == "cover_file" || p.key == "data_file") && m_picker.busy()) ||  // the chooser is open
                                 (fetch && (m_depthGen.downloading() || m_depthGen.computing())) ||
                                 (vdepth && m_depthGen.videoComputing());
            const size_t n = p.options.size() == 2 ? 2 : 1;
            const float bw = n == 2 ? (P.w - 40) / 2 : P.w - 32;
            for (size_t k = 0; k < n; ++k) {
              const float bx = P.x + 16 + k * (bw + 8);
              const std::string value = n == 2 ? p.options[k] : std::string();
              bool hot = false;
              for (const UiControl& c : m_ui)
                if (c.type == UiControl::Action && c.prop == idx && c.value == value) hot = hovered(c);
              cv.roundRect(bx, y + 3, bw, 24, 8, hot && !waiting ? withAlphaC(ink, 0.14F) : raised, 1, line);
              std::string t = es ? p.labelEs : p.labelEn;
              if (value == "folder") t = es ? "+ Carpeta" : "+ Folder";
              if (p.key == "_note")
                t = value == "open"           ? (es ? "Abrir el .md" : "Open the .md")
                    : m_noteFor == w->cfg.id ? (es ? "Listo (Esc)" : "Done (Esc)")
                                             : (es ? "Escribir" : "Write");
              const bool noWallpaper = p.key == "_wallpaper_sample" && wallpaperPatchPath(w->output).empty();
              if (noWallpaper) t = es ? "Necesitas un fondo de imagen fijo" : "A still wallpaper is required";
              if (waiting) t = k == 0 ? (es ? "Eligiendo…" : "Choosing…") : std::string();
              if (fetch)
                t = m_depthGen.downloading() ? std::format("{} {:.0f} %", es ? "Descargando el modelo…" : "Downloading the model…",
                                                           m_depthGen.progress() * 100)
                    : m_depthGen.computing() ? (es ? "Calculando la profundidad…" : "Computing the depth…")
                    : !m_depthGen.error().empty() ? (es ? "Reintentar la descarga (95 MB)" : "Retry the download (95 MB)")
                                                  : (es ? "Descargar modelo de profundidad (95 MB)" : "Download the depth model (95 MB)");
              if (vdepth) {
                if (m_depthGen.videoComputing()) {
                  if (value == "cancel") {
                    t = es ? "Cancelar" : "Cancel";
                  } else {
                    t = std::format("{:.0f} % ({}/{})", m_depthGen.videoProgress() * 100, m_depthGen.videoDone(), m_depthGen.videoTotal());
                  }
                } else if (value == "rebuild") {
                  t = es ? "Recalcular dinámica" : "Rebuild dynamic";
                } else if (value == "clear") {
                  t = es ? "Usar fija" : "Use static";
                } else if (!m_depthGen.videoError().empty()) {
                  t = es ? "Reintentar dinámica (error)" : "Retry dynamic (failed)";
                } else {
                  t = es ? "Calcular profundidad dinámica" : "Compute dynamic depth";
                }
              }
              auto [tw, th] = measure(t, label);
              const bool dimBtn = (waiting && !(vdepth && value == "cancel")) || noWallpaper;
              cv.text(t, label, bx + (bw - tw) / 2, y + 15 - th / 2, dimBtn ? dim : ink);
            }
          } else if (p.kind == PropSpec::File) {
            // a file (or folder) of the list, with × to drop it; a hint when there are none
            const bool entry = p.def >= 0;
            const float lx = P.x + 22;
            if (entry) cv.circle(P.x + 18, y + 15, 2, withAlphaC(accent, 0.8F));
            fitText(es ? p.labelEs : p.labelEn, label, entry ? lx + 4 : P.x + 16, y + 6, P.w - (entry ? 70 : 32),
                    entry ? withAlphaC(ink, 0.85F) : withAlphaC(dim, 0.8F));
            if (entry)
              for (const UiControl& c : m_ui)
                if (c.type == UiControl::FileRemove && c.prop == static_cast<int>(&p - &schema[0])) {
                  const float mx = c.r.x + 12, my = c.r.y + 12;
                  if (hovered(c)) cv.circle(mx, my, 11, withAlphaC(ink, 0.12F));
                  cv.segment(mx - 4, my - 4, mx + 4, my + 4, 1.6F, dim);
                  cv.segment(mx + 4, my - 4, mx - 4, my + 4, 1.6F, dim);
                }
          } else {
            const auto& sws = p.options.empty() ? colorSwatches() : p.options;
            const size_t slots = sws.size() + 1;
            const float size = 20, gap = (P.w - 28 - slots * size) / (slots - 1);
            bool listed = false;
            for (size_t k = 0; k < sws.size(); ++k) {
              const float sx = P.x + 14 + k * (size + gap), sy = y + 26;
              listed = listed || sws[k] == v;
              if (sws[k] == v) cv.circle(sx + size / 2, sy + size / 2, size / 2 + 3, Color{0, 0, 0, 0}, 1.8F, ink);
              // a clock's own inks by name, else the widget's active palette (theme or cover)
              const NoctaliaState& pal = paletteFor(*w);
              const Color sc = sws[k] == "card"   ? Color{0.02F, 0.02F, 0.025F, 1}
                               : (sws[k] == "accent" || sws[k] == "auto") ? w->impl->accent()
                               : sws[k] == "ink"  ? pal.color(w->cfg.options["ink"].value_or(std::string("on_surface")))
                                                  : pal.color(sws[k]);
              cv.circle(sx + size / 2, sy + size / 2, size / 2, sc, 1, line);
            }
            // the picker: your own colour when it is one, else a "+"
            {
              const float mx = P.x + 14 + sws.size() * (size + gap) + size / 2, my = y + 26 + size / 2;
              const bool own = !listed && !v.empty() && v[0] == '#';
              if (m_colorPickFor == p.key) cv.circle(mx, my, size / 2 + 3, Color{0, 0, 0, 0}, 1.8F, accent);
              else if (own) cv.circle(mx, my, size / 2 + 3, Color{0, 0, 0, 0}, 1.8F, ink);
              if (own) {
                cv.circle(mx, my, size / 2, m_noctalia.state().color(v), 1, line);
              } else {
                cv.circle(mx, my, size / 2, Color{0, 0, 0, 0}, 1.4F, dim);
                cv.segment(mx - 5, my, mx + 5, my, 1.6F, ink);
                cv.segment(mx, my - 5, mx, my + 5, 1.6F, ink);
              }
            }
            if (!listed) cv.text(v, mono, cx + cw - 70, y + 6, ink);
          }
        }
        y += rowH;
      }
      if (y > bottom + 2) {
        // Soft 3-band dissolve at the bottom of the inspector viewport when more rows lie below
        cv.roundRect(P.x + 2, bottom - 22, P.w - 14, 8, 0, withAlphaC(plate, 0.35F));
        cv.roundRect(P.x + 2, bottom - 14, P.w - 14, 7, 0, withAlphaC(plate, 0.68F));
        cv.roundRect(P.x + 2, bottom - 7, P.w - 14, 7, 0, withAlphaC(plate, 0.92F));
      }
      cv.clip();
      // scroll hint when the list continues
      if (m_inspScroll > 1) cv.roundRect(P.x + P.w / 2 - 16, top + 3, 32, 3, 1.5F, withAlphaC(ink, 0.25F));
      cv.segment(P.x + 14, P.y + P.h - kFootH + 2, P.x + P.w - 14, P.y + P.h - kFootH + 2, 1, line, false);
      for (const UiControl& c : m_ui) {
        if (c.type != UiControl::Duplicate && c.type != UiControl::Delete) continue;
        const bool del = c.type == UiControl::Delete, hot = hovered(c), down = pressed(c);
        const bool kbdFocus = m_focusRegion == UiFocusRegion::Inspector && m_inspFocusRow == (del ? -3 : -2);
        const Color bg = del ? withAlphaC(pal.danger, down ? 0.42F : hot ? 0.32F : 0.18F)
                             : (down ? withAlphaC(ink, 0.20F) : hot ? withAlphaC(ink, 0.14F) : raised);
        cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 10, bg, kbdFocus ? 1.8F : 0.0F, pal.focusRing);
        const Color fg = del ? pal.dangerText : ink;
        const std::string s = del ? (es ? "Eliminar" : "Delete") : (es ? "Duplicar" : "Duplicate");
        auto [tw, th] = measure(s, strong);
        const float gx = c.r.x + (c.r.w - tw - 22) / 2;
        icon(cv, del ? "trash" : "copy", gx + 7, c.r.y + c.r.h / 2, fg);
        cv.text(s, strong, gx + 22, c.r.y + (c.r.h - th) / 2, fg);
    }
    }
  }

  // ── gallery ──
  if (activePanel == "gallery" && panelSlide > 0.01F) cv.setTransform(1, 0, panelSlide);
  for (const UiControl& c : m_ui)
    if (c.type == UiControl::Panel && c.value == "gallery") modalPlateAt(c.r, 16);
  for (const UiControl& c : m_ui)
    if (c.type == UiControl::Panel && c.value == "gallery-head" && c.prop >= 0) {
      const GalleryGroup& g = galleryGroups()[static_cast<size_t>(c.prop)];
      cv.text(es ? g.es : g.en, keyS, c.r.x + 6, c.r.y + 8, withAlphaC(dim, 0.9F));
    }
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::GalleryItem) continue;
    const bool hot = hovered(c), down = pressed(c);
    const bool kbdFocus = m_galleryOpen && m_panelFocus >= 0 &&
                          static_cast<size_t>(m_panelFocus) < m_ui.size() && &c == &m_ui[static_cast<size_t>(m_panelFocus)];
    cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 12,
                 down ? withAlphaC(accent, 0.26F) : (hot || kbdFocus) ? withAlphaC(accent, 0.16F) : raised,
                 kbdFocus ? 1.8F : 0.0F, pal.focusRing);
    cv.roundRect(c.r.x + 12, c.r.y + 15, 32, 32, 10, withAlphaC(accent, 0.22F));
    icon(cv, chipIcon(c.value), c.r.x + 28, c.r.y + 31, accent);
    const char* desc = c.value == "visualizer" ? (es ? "Espectro de audio · 34 estilos" : "Audio spectrum · 34 looks")
                       : c.value == "clock"   ? (es ? "12 caras · fecha · clima" : "12 faces · date · weather")
                       : c.value == "shape"   ? (es ? "Salpicaduras · geometría · clonar" : "Paint splashes · geometry · clone")
                       : c.value == "image"   ? (es ? "Fotos · stickers · GIFs · videos" : "Photos · stickers · GIFs · videos")
                       : c.value == "text"    ? (es ? "10 estilos · efectos" : "10 styles · effects")
                       : c.value == "lyrics"  ? (es ? "Línea a línea · karaoke" : "Line by line · karaoke")
                       : c.value == "calendar" ? (es ? "Mes · semana · día · agenda" : "Month · week · day · agenda")
                       : c.value == "notes"   ? (es ? "Markdown · tareas" : "Markdown · tasks")
                       : c.value == "weather" ? (es ? "Ahora · horas · semana" : "Now · hours · week")
                       : c.value == "system"  ? (es ? "CPU · memoria · GPU · red" : "CPU · memory · GPU · network")
                       : c.value == "activity" ? (es ? "Tus commits por día · git local" : "Your commits by day · local git")
                       : c.value == "pet"     ? (es ? "Camina, salta a ventanas, baila" : "Walks, climbs windows, dances")
                       : c.value == "filter"  ? (es ? "Estilos · duotono · viñeta" : "Looks · two-tone · vignette")
                       : c.value == "filter:fx" ? (es ? "Agua · luz · movimiento · retro" : "Water · light · motion · retro")
                       : c.value == "filter:pt" ? (es ? "Nieve · lluvia · pétalos · chispas" : "Snow · rain · petals · sparks")
                       : c.value == "diorama" ? (es ? "Acuario · terrario · lluvia" : "Aquarium · terrarium · rain")
                       : c.value == "instrument" ? (es ? "Señal estéreo · nivel · historial" : "Stereo signal · level · history")
                       : c.value == "scene"   ? (es ? "Escenas y videos de Steam" : "Steam scenes and videos")
                                              : (es ? "Portada · letra · controles" : "Cover · lyrics · controls");
    const std::string title = c.value == "filter"      ? (es ? "Filtro de color" : "Colour filter")
                              : c.value == "filter:fx" ? (es ? "Efectos animados" : "Animated effects")
                              : c.value == "filter:pt" ? (es ? "Partículas" : "Particles")
                                                       : typeName(c.value, es);
    fitText(title, head, c.r.x + 56, c.r.y + 11, c.r.w - 64, ink);
    fitText(desc, label, c.r.x + 56, c.r.y + 34, c.r.w - 64, dim);  // a long translation ends in "…"
  }
  cv.setTransform(1, 0, 0);

  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Panel || c.value != "shape-picker") continue;
    plateAt(c.r, 16);
    cv.text(es ? "Formas" : "Shapes", head, c.r.x + 14, c.r.y + 12, ink);
    const auto footer = es ? "Rueda para ver más · Esc cierra" : "Scroll for more · Esc closes";
    fitText(footer, label, c.r.x + 14, c.r.y + c.r.h - 24, c.r.w - 28, dim);
  }

  // ── the effect / particle picker ──
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Panel || c.value != "addpicker") continue;
    plateAt(c.r, 16);
    const bool fx = m_addPicker == "fx";
    cv.text(fx ? (es ? "Añadir efecto" : "Add an effect") : (es ? "Añadir partículas" : "Add particles"), head, c.r.x + 16, c.r.y + 15, ink);
    const bool none = std::ranges::none_of(m_ui, [](const UiControl& u) { return u.type == UiControl::AddPick; });
    if (none)
      fitText(fx ? (es ? "Ya están todos puestos." : "They are all on already.") : (es ? "Ya están todas puestas." : "They are all on already."),
              label, c.r.x + 16, c.r.y + 52, c.r.w - 32, dim);
  }
  for (const UiControl& c : m_ui) {
    if (c.type == UiControl::Panel && c.value == "addpicker-head" && c.prop >= 0) {
      const auto& g = m_addPicker == "fx" ? kEffectGroups[c.prop] : kParticleGroups[c.prop];
      cv.text(es ? g.es : g.en, keyS, c.r.x + 4, c.r.y + 8, withAlphaC(dim, 0.9F));
      continue;
    }
    if (c.type != UiControl::AddPick) continue;
    std::string name = c.value;
    if (m_addPicker == "shape") {
      name = c.value == "splatter" ? (es ? "Salpicadura" : "Paint splatter") : optionLabel(c.value, es);
      const bool selected = m_selected && m_selected->cfg.options["shape"].value_or(std::string("rect")) == c.value;
      const bool focused = c.prop == m_shapePickerFocus;
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 8, selected || hovered(c) ? withAlphaC(accent, 0.22F) : raised, 1,
                   focused || selected ? withAlphaC(accent, 0.85F) : line);
      fitText(name, label, c.r.x + 9, c.r.y + 6, c.r.w - 18, ink);
      continue;
    }
    if (m_addPicker == "fx") {
      for (const EffectSpec& e : effectLibrary().all())
        if (effectKey(e.id) == c.value) name = es ? e.nameEs : e.nameEn;
    } else {
      for (const ParticleDef& d : particleLibrary().all())
        if (particleKey(d.id) == c.value) name = es ? d.nameEs : d.nameEn;
    }
    const bool hot = hovered(c);
    cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 9, hot ? withAlphaC(accent, 0.2F) : raised, 1, hot ? withAlphaC(accent, 0.6F) : line);
    fitCentered(name, label, c.r.x + 8, c.r.y + c.r.h / 2, c.r.w - 16, hot ? ink : withAlphaC(ink, 0.88F));
  }

  // ── depth brush ──
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Panel || c.value != "paint") continue;
    const Rect P = c.r;
    plateAt(P, 16);
    cv.roundRect(P.x + 16, P.y + 16, 24, 24, 8, withAlphaC(accent, 0.22F));
    icon(cv, "brush", P.x + 28, P.y + 28, accent);
    const bool masks = m_paintTarget > 0;
    cv.text(masks ? (es ? "Pincel de máscaras" : "Mask brush") : (es ? "Pincel de profundidad" : "Depth brush"), head, P.x + 50,
            P.y + 12, ink);
    cv.text(masks ? (es ? "Dónde actúan los efectos" : "Where effects apply") : (es ? "Corrige qué queda delante" : "Fix what stands in front"),
            label, P.x + 50, P.y + 32, dim);
    if (m_collapsed.count("paint")) continue;  // folded to its title
    cv.text(es ? "Pinta en" : "Paints on", label, P.x + 14, P.y + 62, dim);
    cv.text(es ? "Herramienta" : "Tool", label, P.x + 14, P.y + 114, dim);
    cv.text(es ? "Acción" : "Action", label, P.x + 14, P.y + 194, dim);
    if (m_selectTool <= 1)
      cv.text(m_selectTool == 1 ? (es ? "Tolerancia" : "Tolerance") : (es ? "Tamaño" : "Size"), label, P.x + 14, P.y + 302, dim);
    if (m_selectTool == 0 || m_selectTool == 2)
      cv.text(es ? "Ajustar a bordes" : "Keep to edges", label, P.x + 14, P.y + 358, dim);
    const std::string zoomText = std::format("{:.0f} %", m_zoom * 100);
    auto [zw, zh] = measure(zoomText, mono);
    cv.text(zoomText, mono, P.x + 14 + 34 + 35 - zw / 2, P.y + 400, ink);
    const DepthMask* dm = m_uiOutput ? m_depth.paintable(m_uiOutput->name) : nullptr;
    const std::string who = m_selected ? m_selected->cfg.id : (es ? "los widgets" : "the widgets");
    const int plane = static_cast<int>(std::lround(previewPlane() * 100));
    static const char* hintsEs[4] = {"Arrastra para pintar · Shift+rueda: tamaño", "Clic en un objeto: lo toma entero",
                                     "Clics alrededor · 1.er punto o Enter: cerrar", "Arrastra para mover la vista"};
    static const char* hintsEn[4] = {"Drag to paint · Shift+wheel: size", "Click an object: takes all of it",
                                     "Click around · first point or Enter: close", "Drag to move the view"};
    if (dm) {
      fitText(es ? hintsEs[m_selectTool] : hintsEn[m_selectTool], label, P.x + 14, P.y + 478, kPaintW - 28, ink);
      if (masks)
        fitText(std::format("{} {} · {}", es ? "Teñido: máscara" : "Tint: mask", m_paintTarget, es ? "rueda: zoom" : "wheel: zoom"), label,
                P.x + 14, P.y + 498, kPaintW - 28, dim);
      else
        fitText(std::format("{} {} · {} {} · {}", es ? "Teñido: tapa a" : "Tint: covers", who, es ? "plano" : "plane", plane,
                            es ? "rueda: zoom" : "wheel: zoom"),
                label, P.x + 14, P.y + 498, kPaintW - 28, dim);
    } else {
      fitText(es ? "Sin mapa de profundidad en este fondo." : "No depth map for this wallpaper yet.", label, P.x + 14,
              P.y + 478, kPaintW - 28, pal.dangerText);
      const bool own = !DepthGen::helperPath().empty();
      const char* how = !own                      ? (es ? "Esta versión no trae ONNX Runtime." : "This build has no ONNX Runtime.")
                        : m_depthGen.needsModel() ? (es ? "Descarga el modelo en el inspector." : "Download the model in the inspector.")
                        : m_depthGen.computing()  ? (es ? "Calculándolo…" : "Computing it…")
                                                  : (es ? "No se pudo calcular." : "It could not be computed.");
      fitText(how, label, P.x + 14, P.y + 498, kPaintW - 28, dim);
    }
  }
  for (const UiControl& c : m_ui) {
    const bool hot = hovered(c);
    if (c.type == UiControl::PaintSelect || c.type == UiControl::PaintTool) {
      const bool sel = c.type == UiControl::PaintSelect;
      const int t = std::clamp(std::atoi(c.value.c_str()), 0, sel ? 3 : 4);
      const bool on = t == (sel ? m_selectTool : m_paintTarget > 0 ? m_maskTool : m_paintTool);
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 10, on ? withAlphaC(accent, 0.28F) : (hot ? withAlphaC(ink, 0.12F) : raised), 1,
                   on ? withAlphaC(accent, 0.75F) : line);
      static const char* kMaskKeys[2][3] = {{"plus", "Añadir", "Add"}, {"erase", "Quitar", "Take out"}};
      const char* const* k = sel ? kSelectKeys[t] : m_paintTarget > 0 ? kMaskKeys[std::min(t, 1)] : kToolKeys[t];
      const std::string name = es ? k[1] : k[2];
      auto [tw, th] = measure(name, label);
      if (sel) {  // icon above the name
        icon(cv, k[0], c.r.x + c.r.w / 2, c.r.y + 16, on ? accent : ink);
        cv.text(name, label, c.r.x + (c.r.w - tw) / 2, c.r.y + 28, on ? ink : dim);
      } else {
        icon(cv, k[0], c.r.x + 15, c.r.y + c.r.h / 2, on ? accent : ink);
        cv.text(name, label, c.r.x + 28, c.r.y + (c.r.h - th) / 2, on ? ink : dim);
      }
    } else if (c.type == UiControl::PaintTarget) {
      const int t = std::clamp(std::atoi(c.value.c_str()), 0, 4);
      const bool on = t == m_paintTarget;
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 10, on ? withAlphaC(accent, 0.28F) : (hot ? withAlphaC(ink, 0.12F) : raised), 1,
                   on ? withAlphaC(accent, 0.75F) : line);
      const std::string name = t == 0 ? (es ? "Profundidad" : "Depth") : std::to_string(t);
      auto [tw, th] = measure(name, label);
      cv.text(name, label, c.r.x + (c.r.w - tw) / 2, c.r.y + (c.r.h - th) / 2, on ? ink : dim);
      if (hot) tipCtl = &c;
    } else if (c.type == UiControl::PaintSize) {
      const bool tol = m_selectTool == 1;
      const double t = tol ? m_wandTolerance : std::sqrt(std::clamp((m_brush - 6) / (320 - 6), 0.0, 1.0));
      cv.roundRect(c.r.x, c.r.y + 8, c.r.w, 4, 2, withAlphaC(ink, 0.14F));
      cv.roundRect(c.r.x, c.r.y + 8, static_cast<float>(c.r.w * t), 4, 2, accent);
      cv.circle(c.r.x + static_cast<float>(c.r.w * t), c.r.y + 10, 7, ink, 2, accent);
      cv.text(tol ? std::format("{:.0f} %", m_wandTolerance * 100) : std::format("{:.0f} px", m_brush), mono, c.r.x + c.r.w + 10,
              c.r.y + 2, ink);
    } else if (c.type == UiControl::PaintSmart) {
      cv.roundRect(c.r.x, c.r.y, 38, 20, 10, m_smartBrush ? accent : withAlphaC(ink, 0.14F));
      cv.circle(m_smartBrush ? c.r.x + 28 : c.r.x + 10, c.r.y + 10, 7.5F, m_smartBrush ? onAccent : ink);
    } else if (c.type == UiControl::PaintZoomIn || c.type == UiControl::PaintZoomOut || c.type == UiControl::PaintZoomReset) {
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 9, hot ? withAlphaC(ink, 0.14F) : raised, 1, line);
      if (c.type == UiControl::PaintZoomReset) {
        auto [tw, th] = measure("1:1", mono);
        cv.text("1:1", mono, c.r.x + (c.r.w - tw) / 2, c.r.y + (c.r.h - th) / 2, ink);
      } else {
        icon(cv, c.type == UiControl::PaintZoomIn ? "plus" : "minus", c.r.x + c.r.w / 2, c.r.y + c.r.h / 2, ink);
      }
      if (hot) tipCtl = &c;
    } else if (c.type == UiControl::PaintUndo || c.type == UiControl::PaintClear) {
      const bool clr = c.type == UiControl::PaintClear;
      const bool armed = clr && m_confirmClear;
      const bool can = clr ? true : m_paintTarget > 0 ? !m_maskUndo.empty() : !m_editsUndo.empty();
      const Color red = pal.danger;
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 10, armed ? red : clr ? withAlphaC(red, hot ? 0.32F : 0.18F) : (hot && can ? withAlphaC(ink, 0.14F) : raised));
      const std::string t = clr ? (armed ? (es ? "¿Seguro?" : "Sure?") : (es ? "Borrar todo" : "Clear all")) : (es ? "Deshacer" : "Undo");
      auto [tw, th] = measure(t, strong);
      cv.text(t, strong, c.r.x + (c.r.w - tw) / 2, c.r.y + (c.r.h - th) / 2,
              armed ? ink : clr ? pal.dangerText : (can ? ink : pal.disabledInk));
    }
  }
  const bool paintableDepth = m_paintMode && m_uiOutput && m_depth.paintable(m_uiOutput->name) != nullptr;
  if (paintableDepth && m_pointerEdit && m_pointerEdit->output == e.output && (m_px > 0 || m_py > 0)) {
    const float px = static_cast<float>(m_px), py = static_cast<float>(m_py);
    // the lasso so far, and a band to the pointer
    if (!m_lasso.empty()) {
      std::vector<std::pair<float, float>> pts;
      for (const auto& [wx, wy] : m_lasso) {
        double sx = 0, sy = 0;
        paintScreen(e.output, wx, wy, sx, sy);
        pts.emplace_back(static_cast<float>(sx), static_cast<float>(sy));
      }
      for (size_t k = 0; k + 1 < pts.size(); ++k) {
        cv.segment(pts[k].first, pts[k].second, pts[k + 1].first, pts[k + 1].second, 4, Color{0, 0, 0, 0.5F});
        cv.segment(pts[k].first, pts[k].second, pts[k + 1].first, pts[k + 1].second, 2, accent);
      }
      if (m_uiHover < 0) cv.segment(pts.back().first, pts.back().second, px, py, 1.5F, withAlphaC(ink, 0.7F));
      const bool closing = pts.size() >= 3 && std::hypot(px - pts.front().first, py - pts.front().second) < 14;
      for (size_t k = 0; k < pts.size(); ++k)
        cv.circle(pts[k].first, pts[k].second, k == 0 ? (closing ? 7.0F : 5.0F) : 3.5F, k == 0 && closing ? accent : ink, 1.5F,
                  Color{0, 0, 0, 0.6F});
    }
    if (m_uiHover < 0) {
      if (m_selectTool == 0) {  // the brush outline under the pointer
        cv.circle(px, py, static_cast<float>(m_brush), Color{0, 0, 0, 0}, 2.5F, Color{0, 0, 0, 0.45F});
        cv.circle(px, py, static_cast<float>(m_brush), Color{0, 0, 0, 0}, 1.3F, ink);
        cv.circle(px, py, 1.6F, ink);
      } else if (m_selectTool == 1) {
        icon(cv, "wand", px + 12, py - 12, ink);
      }
    }
  }

  // ── the wallpaper gallery ──
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Panel || c.value != "walls") continue;
    const Rect P = c.r;
    plateAt(P, 16);
    cv.roundRect(P.x + 16, P.y + 16, 24, 24, 8, withAlphaC(accent, 0.22F));
    icon(cv, "image", P.x + 28, P.y + 28, accent);
    cv.text(es ? "Fondos de pantalla" : "Wallpapers", head, P.x + 50, P.y + 18, ink);
    const std::string sub = m_wallsTab == 0
                                ? (es ? "Se pone con " : "Set through ") + wallpaperSetter() + (es ? " en esta pantalla" : " on this screen")
                                : (es ? "Se reproduce en un widget de escena en esta pantalla" : "Played by a scene widget on this screen");
    fitText(sub, label, P.x + 220, P.y + 22, P.w - 236, dim);
    const auto& items = m_wallsTab == 0 ? m_wallPics : m_wallWork;
    if (items.empty())
      fitText(m_wallsTab == 0 ? (es ? "No hay imágenes en las carpetas de fondos ([general] wallpaper_dirs)." : "No pictures in the wallpaper folders ([general] wallpaper_dirs).")
                              : (es ? "No hay escenas ni videos del Workshop de Wallpaper Engine." : "No Wallpaper Engine scenes or videos from the Workshop."),
              label, P.x + 18, P.y + 118, P.w - 36, dim);
    const std::string note = !m_wallsNote.empty() ? m_wallsNote
                                                   : std::format("{} {}", items.size(), es ? (m_wallsTab == 0 ? "imágenes · rueda para ver más" : "fondos · rueda para ver más")
                                                                                               : (m_wallsTab == 0 ? "pictures · scroll for more" : "wallpapers · scroll for more"));
    fitText(note, label, P.x + 18, P.y + P.h - 26, P.w - 36, m_wallsNote.rfind("error", 0) == 0 ? Color{1, 0.62F, 0.57F, 1} : dim);
  }
  bool thumbsPending = false;
  const std::string currentWall = m_uiOutput ? m_noctalia.state().wallpaperFor(m_uiOutput->name) : std::string();
  std::string currentScene;
  for (auto& w : m_widgets)
    if (w->cfg.type == "scene" && w->output == m_uiOutput && !w->cfg.hidden) currentScene = w->cfg.options["scene"].value_or(std::string());
  for (const UiControl& c : m_ui) {
    const bool hot = hovered(c);
    if (c.type == UiControl::WallTab) {
      const int t = std::atoi(c.value.c_str());
      const bool on = t == m_wallsTab;
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 12, on ? withAlphaC(accent, 0.28F) : (hot ? withAlphaC(ink, 0.12F) : raised), 1,
                   on ? withAlphaC(accent, 0.75F) : line);
      const std::string name = t == 0 ? (es ? "Tus imágenes" : "Your pictures") : "Workshop";
      auto [tw, th] = measure(name, label);
      cv.text(name, label, c.r.x + (c.r.w - tw) / 2, c.r.y + (c.r.h - th) / 2, on ? ink : dim);
    } else if (c.type == UiControl::WallItem) {
      const auto& items = m_wallsTab == 0 ? m_wallPics : m_wallWork;
      const size_t i = static_cast<size_t>(std::atoi(c.value.c_str()));
      if (i >= items.size() || !m_thumbs) continue;
      const GalleryItem& it = items[i];
      int size[2] = {0, 0};
      const GLuint tex = m_thumbs->get(it.path, size);
      const float ih = c.r.h - 22;
      if (tex) cv.image(tex, size[0], size[1], c.r.x, c.r.y, c.r.w, ih, 8);
      else {
        cv.roundRect(c.r.x, c.r.y, c.r.w, ih, 8, withAlphaC(ink, 0.08F));
        thumbsPending = true;
      }
      const bool current = m_wallsTab == 0 ? it.path == currentWall : it.workshop == currentScene;
      if (current || hot) cv.roundRect(c.r.x, c.r.y, c.r.w, ih, 8, Color{0, 0, 0, 0}, current ? 2.5F : 1.5F, current ? accent : withAlphaC(ink, 0.6F));
      std::string name = it.label;
      if (m_wallsTab == 1 && it.kind == "video") name = "video · " + name;
      fitText(name, label, c.r.x + 2, c.r.y + ih + 3, c.r.w - 4, current ? ink : dim);
    }
  }
  if (m_thumbs && (m_thumbs->upload(6) || thumbsPending)) markEditDirty();  // more thumbnails on the way

  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Panel || c.value != "scene-panel") continue;
    const Rect p = c.r;
    modalPlateAt(p, 16);
    icon(cv, "scene", p.x + 28, p.y + 24, accent);
    const bool editingRule = m_sceneTab == 1 && m_sceneDraft;
    const auto title = m_scenePickingProfile ? (es ? "Elegir perfil" : "Choose profile") :
        editingRule ? (es ? "Editar regla" : "Edit rule") : (es ? "Escenas" : "Scenes");
    cv.text(title, head, p.x + 47, p.y + 13, ink);
    if (m_scenePickingProfile) continue;
    if (editingRule) {
      const auto hint = m_sceneNotice.empty() ? (p.h < 406 ?
          (es ? "Desplázate para ver todas las condiciones." : "Scroll for all conditions.") :
          (es ? "Define qué aplicar y en qué condiciones." : "Choose what to apply and when.")) : m_sceneNotice;
      fitText(hint, label, p.x + 14, p.y + p.h - 66, p.w - 28, m_sceneNotice.empty() ? dim : accent);
    } else if (m_sceneTab == 0) {
      std::string status = es ? "Elige una capa para ajustar su movimiento en la escena." : "Choose a layer to adjust its motion in the scene.";
      if (!m_sceneBundleStatus.empty()) {
        status = m_sceneBundleStatus;
        if (es && status.starts_with("error:")) status = "No se pudo completar la operación de escena.";
        else if (es && status.starts_with("Imported scene: ")) status.replace(0, 15, "Escena importada:");
        else if (es && status.starts_with("Exported scene: ")) status.replace(0, 15, "Escena exportada:");
        else if (es && status == "Importing scene…") status = "Importando escena…";
        else if (es && status == "Exporting scene…") status = "Exportando escena…";
      }
      const bool hasLayer = std::ranges::any_of(m_ui, [](const UiControl& item) { return item.type == UiControl::SceneAction && item.value == "layer"; });
      if (!hasLayer && m_sceneBundleStatus.empty())
        status = es ? "Añade una capa para empezar a componer." : "Add a layer to start composing.";
      fitText(status, label, p.x + 14, p.y + p.h - 26, p.w - 28, dim);
    } else {
      const auto hint = m_config.sceneRules.empty()
          ? (es ? "Añade una regla para cambiar de perfil o fondo automáticamente." : "Add a rule to switch profiles or wallpapers automatically.")
          : (es ? "Se aplica la primera regla que coincida." : "The first matching rule applies.");
      fitText(hint, label, p.x + 14, p.y + p.h - 26, p.w - 28, dim);
    }
  }

  // ── saved profiles ──
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Panel || c.value != "saves") continue;
    const Rect P = c.r;
    modalPlateAt(P, 16);
    cv.roundRect(P.x + 16, P.y + 16, 24, 24, 8, withAlphaC(accent, 0.22F));
    icon(cv, "save", P.x + 28, P.y + 28, accent);
    cv.text(es ? "Perfiles guardados" : "Saved profiles", head, P.x + 50, P.y + 18, ink);
    const int n = static_cast<int>(m_saves.size());
    if (n == 0) {
      TextStyle emptyS = label;
      emptyS.maxWidth = P.w - 36;
      cv.text(es ? "Aún no hay perfiles. Usa «Guardar lo que hay en pantalla» para crear el primero."
                 : "No profiles yet. Use \u201cSave what is on screen\u201d to create the first one.",
              emptyS, P.x + 18, P.y + kSavesHead + 96, dim);
    }
    if (!m_sceneBundleStatus.empty()) {
      const auto text = es ? (m_sceneBundleStatus.starts_with("error:") ? "No se pudo completar la operación." :
          m_sceneBundleBusy ? "Preparando la escena…" : "Operación de escena completada.") : m_sceneBundleStatus;
      fitText(text, label, P.x + 18, P.y + kSavesHead + 78, P.w - 36, dim);
    }
    if (n > m_saveRows) {
      const std::string more = std::format("{}–{} / {}  ·  {}", m_saveScroll + 1, m_saveScroll + std::min(m_saveRows, n - m_saveScroll), n,
                                           es ? "rueda para ver más" : "scroll for more");
      auto [mw, mh] = measure(more, label);
      cv.text(more, label, P.x + (P.w - mw) / 2, P.y + P.h - 24, dim);
    }
  }
  for (const UiControl& c : m_ui) {
    const bool hot = hovered(c);
    if (c.type == UiControl::SceneAction) {
      const bool selected = (c.value == "composition" && m_sceneTab == 0) ||
                            (c.value == "automation" && m_sceneTab == 1) ||
                            (c.value == "profiles" && m_sceneTab == 2);
      const bool primary = c.value == "new" || c.value == "apply" || c.value == "add-layer";
      const bool disabled = m_sceneDraft && ((c.value == "clear-wallpaper" && m_sceneDraft->wallpaper.empty()) ||
                            (c.value == "earlier" && m_sceneRule <= 0) ||
                            (c.value == "later" && m_sceneRule + 1 >= static_cast<int>(m_sceneOriginal.size())));
      const bool focused = c.value == m_sceneField ||
                           (m_sceneKeyboard >= 0 && static_cast<size_t>(m_sceneKeyboard) < m_ui.size() && &c == &m_ui[m_sceneKeyboard]);
      const Color fill = primary ? (hot ? accent.mix(Color{1, 1, 1, 1}, 0.12F) : accent)
                                 : selected ? withAlphaC(ink, 0.13F)
                                            : (hot && !disabled ? withAlphaC(ink, 0.14F) : raised);
      const Color border = focused ? accent : primary ? accent : selected ? withAlphaC(ink, 0.24F) : line;
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 9, fill, 1, border);
      if (selected) cv.roundRect(c.r.x + 10, c.r.y + c.r.h - 3.5F, c.r.w - 20, 2.5F, 1.25F, accent);
      const Color fg = primary ? onAccent : (disabled ? pal.disabledInk : ink);
      fitText(sceneControlText(c), strong, c.r.x + 11, c.r.y + 8, c.r.w - 22, fg);
    } else if (c.type == UiControl::SaveNew) {
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 12, hot ? withAlphaC(accent, 0.32F) : withAlphaC(accent, 0.2F), 1,
                   withAlphaC(accent, 0.5F));
      const std::string t = es ? "Guardar lo que hay en pantalla" : "Save what is on screen";
      auto [tw, th] = measure(t, strong);
      const float gx = c.r.x + (c.r.w - tw - 24) / 2;
      icon(cv, "plus", gx + 7, c.r.y + c.r.h / 2, accent);
      cv.text(t, strong, gx + 24, c.r.y + (c.r.h - th) / 2, ink);
    } else if (c.type == UiControl::SceneBundle) {
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 9, hot && !m_sceneBundleBusy ? withAlphaC(ink, 0.14F) : raised, 1, line);
      const bool importing = c.value == "import";
      const std::string title = importing ? (es ? "Importar escena…" : "Import scene…")
                                          : (es ? "Exportar escena…" : "Export scene…");
      fitText(title, strong, c.r.x + 11, c.r.y + 8, c.r.w - 22, m_sceneBundleBusy ? pal.disabledInk : ink);
    } else if (c.type == UiControl::SaveRow) {
      const SavedLayout* sv = nullptr;
      for (const auto& s2 : m_saves)
        if (s2.id == c.value) sv = &s2;
      if (!sv) continue;
      const bool cur = sv->id == m_saveCurrent;
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 12, hot ? withAlphaC(ink, 0.09F) : raised, 1,
                   cur ? withAlphaC(accent, 0.6F) : line);
      // a thumbnail of the layout on a little screen
      const float tw = 96, th = 54, tx = c.r.x + 8, ty = c.r.y + (c.r.h - th) / 2;
      cv.roundRect(tx, ty, tw, th, 6, Color{0, 0, 0, 0.45F}, 1, line);
      const float sc = std::min(tw / W, th / H);
      cv.clip(tx, ty, tw, th);
      for (const auto& wc : sv->widgets) {
        const Box b = visualBox(wc);
        const Color col = wc.type == "clock" ? withAlphaC(ink, 0.8F) : wc.type == "now_playing" ? withAlphaC(accent, 0.55F) : accent;
        cv.roundRect(tx + b.x * sc, ty + b.y * sc, std::max(2.0F, b.w * sc), std::max(2.0F, b.h * sc), 1.5F, withAlphaC(col, 0.85F));
      }
      cv.clip();
      const float textX = tx + tw + 12, textW = c.r.x + c.r.w - 10 - 28 - 32 - 32 - 74 - 8 - textX;
      if (sv->id == m_renaming) {
        cv.roundRect(textX - 4, c.r.y + 9, textW + 4, 26, 7, Color{0, 0, 0, 0.35F}, 1.4F, accent);
        cv.clip(textX, c.r.y + 9, textW - 4, 26);
        const bool empty = m_renameText.empty();
        const std::string shown = empty ? sv->name : m_renameText;
        auto [nw, nh] = measure(shown, strong);
        const float off = std::max(0.0F, nw - (textW - 14));
        cv.text(shown, strong, textX + 4 - off, c.r.y + 22 - nh / 2, empty ? dim : ink);
        cv.segment(textX + 5 + (empty ? 0 : nw - off), c.r.y + 14, textX + 5 + (empty ? 0 : nw - off), c.r.y + 30, 1.6F, accent, false);
        cv.clip();
      } else {
        cv.clip(textX, c.r.y, textW, c.r.h);
        cv.text(sv->name, strong, textX, c.r.y + 12, ink);
        cv.clip();
      }
      std::string meta = std::format("{}  ·  {}  ·  {} widget{}", sv->created.size() > 5 ? sv->created.substr(5) : sv->created,
                                     sv->wallpaper.empty() ? "-" : sv->wallpaper, sv->widgets.size(), sv->widgets.size() == 1 ? "" : "s");
      if (cur) meta = (es ? "en pantalla  ·  " : "on screen  ·  ") + meta;
      cv.clip(textX, c.r.y, textW, c.r.h);
      cv.text(meta, label, textX, c.r.y + 40, cur ? withAlphaC(accent, 0.9F) : dim);
      cv.clip();
    } else if (c.type == UiControl::SaveLoad) {
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 9, hot ? accent : withAlphaC(accent, 0.85F));
      const std::string t = es ? "Cargar" : "Load";
      auto [tw, th] = measure(t, strong);
      cv.text(t, strong, c.r.x + (c.r.w - tw) / 2, c.r.y + (c.r.h - th) / 2, onAccent);
    } else if (c.type == UiControl::SaveOverwrite || c.type == UiControl::SaveRename || c.type == UiControl::SaveDelete) {
      const bool armed = c.type == UiControl::SaveDelete && c.value == m_confirmDelete;
      const Color red{0.9F, 0.25F, 0.2F, 1};
      if (armed) cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 9, red);
      else if (hot) cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 9, c.type == UiControl::SaveDelete ? withAlphaC(red, 0.3F) : withAlphaC(ink, 0.14F));
      const Color fg = armed ? ink : c.type == UiControl::SaveDelete ? Color{1, 0.62F, 0.57F, 1} : ink;
      icon(cv, c.type == UiControl::SaveOverwrite ? "save" : c.type == UiControl::SaveRename ? "pencil" : "trash",
           c.r.x + c.r.w / 2, c.r.y + c.r.h / 2, fg);
    }
    if (m_sceneTab == 2 && m_sceneKeyboard >= 0 && static_cast<size_t>(m_sceneKeyboard) < m_ui.size() &&
        &c == &m_ui[m_sceneKeyboard] && isSaveControl(c.type))
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 9, Color{0, 0, 0, 0}, 1, accent);
    if (hot && !tipFor(c.type, es).empty() && isSaveControl(c.type)) tipCtl = &c;
  }

  // ── layers panel ──
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Panel || c.value != "layers") continue;
    const Rect P = c.r;
    plateAt(P, 16);
    cv.roundRect(P.x + 14, P.y + 14, 22, 22, 7, withAlphaC(accent, 0.22F));
    icon(cv, "layers", P.x + 25, P.y + 25, accent);
    cv.text(es ? "Capas" : "Layers", head, P.x + 44, P.y + 15, ink);
    if (m_collapsed.count("layers")) continue;
    cv.segment(P.x + 14, P.y + kLayersHead - 2, P.x + P.w - 14, P.y + kLayersHead - 2, 1, line, false);
    const auto rows = layerItems(e.output);
    if (rows.empty())
      cv.text(es ? "Sin widgets en esta pantalla" : "No widgets on this screen", label, P.x + 18, P.y + kLayersHead + 8, dim);
    // more rows above or below: the wheel scrolls them
    const int shownRows = static_cast<int>(std::count_if(m_ui.begin(), m_ui.end(), [](const UiControl& u) { return u.type == UiControl::LayerRow; }));
    if (m_layersScroll > 0) cv.text("…", strong, P.x + P.w / 2 - 4, P.y + kLayersHead - 18, dim);
    if (m_layersScroll + shownRows < static_cast<int>(rows.size())) {
      const int left = static_cast<int>(rows.size()) - m_layersScroll - shownRows;
      const std::string more = es ? std::format("{} más ↓", left) : std::format("{} more ↓", left);
      auto [mw, mh] = measure(more, label);
      cv.text(more, label, P.x + P.w - 18 - mw, P.y + P.h - kLayersFoot - mh - 2, dim);
    }
    cv.segment(P.x + 14, P.y + P.h - kLayersFoot, P.x + P.w - 14, P.y + P.h - kLayersFoot, 1, line, false);
  }
  {
    const auto rows = m_layersOpen ? layerItems(e.output) : std::vector<LayerItem>();
    for (const UiControl& c : m_ui) {
      const bool hot = hovered(c);
      if (c.type == UiControl::LayerRow) {
        if (c.prop < 0 || c.prop >= static_cast<int>(rows.size())) continue;
        const LayerItem& it = rows[static_cast<size_t>(c.prop)];
        std::vector<Widget*> members = it.w ? std::vector<Widget*>{it.w} : groupMembers(e.output, it.group);
        const bool allHidden = std::all_of(members.begin(), members.end(), [](Widget* m) { return m->cfg.hidden; });
        const bool sel = std::any_of(members.begin(), members.end(), [&](Widget* m) { return isSelected(m); });
        const bool dragged = m_drag == Drag::Layer && m_layerMoved && m_layerPress == c.value;
        const Color ra = it.w && it.w->impl ? readableAccent(it.w->impl->accent()) : accent;
        const bool kbdFocus = m_focusRegion == UiFocusRegion::Layers && m_panelFocus >= 0 &&
                              static_cast<size_t>(m_panelFocus) < m_ui.size() && &c == &m_ui[static_cast<size_t>(m_panelFocus)];
        cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 9,
                     dragged ? withAlphaC(ra, 0.35F) : sel ? withAlphaC(ra, 0.2F) : (hot || kbdFocus ? withAlphaC(ink, 0.09F) : Color{0, 0, 0, 0}),
                     kbdFocus ? 1.8F : 1.0F,
                     kbdFocus ? pal.focusRing : sel ? withAlphaC(ra, 0.55F) : Color{0, 0, 0, 0});
        const float indent = it.child ? 22.0F : 0.0F;
        const float mid = c.r.y + c.r.h / 2;
        float tx = c.r.x + 34 + indent;
        if (!it.w) {  // a group: open/closed, a folder, its name and how many
          const bool open = !m_foldedGroups.count(it.group);
          const float ax = c.r.x + 14;
          if (open) cv.triangle(ax - 4.5F, mid - 2.5F, ax + 4.5F, mid - 2.5F, ax, mid + 3, dim);
          else cv.triangle(ax - 2.5F, mid - 4.5F, ax - 2.5F, mid + 4.5F, ax + 3, mid, dim);
          icon(cv, "folder", c.r.x + 36, mid, allHidden ? withAlphaC(ink, 0.35F) : ink);
          tx = c.r.x + 52;
        } else {
          icon(cv, chipIcon(it.w->cfg.type), c.r.x + 18 + indent, mid, allHidden ? withAlphaC(ink, 0.35F) : (sel ? ra : dim));
        }
        const float textW = c.r.x + c.r.w - 62 - tx;
        const std::string name = it.w ? displayLayerName(*it.w) : it.group;
        if (m_layerRenaming == c.value) {
          cv.roundRect(tx - 4, c.r.y + 4, textW + 4, c.r.h - 8, 6, Color{0, 0, 0, 0.35F}, 1.4F, accent);
          cv.clip(tx, c.r.y + 4, textW - 4, c.r.h - 8);
          const bool empty = m_layerRenameText.empty();
          const std::string shown = empty ? name : m_layerRenameText;
          auto [nw, nh] = measure(shown, strong);
          const float off = std::max(0.0F, nw - (textW - 12));
          cv.text(shown, strong, tx + 2 - off, mid - nh / 2, empty ? dim : ink);
          cv.segment(tx + 3 + (empty ? 0 : nw - off), mid - 8, tx + 3 + (empty ? 0 : nw - off), mid + 8, 1.6F, accent, false);
          cv.clip();
        } else {
          std::string extra;
          if (!it.w) extra = std::format("  {}", members.size());
          else if (!it.w->cfg.name.empty()) extra.clear();
          auto [nw, nh] = measure(name, strong);
          fitText(name, strong, tx, mid - nh / 2, textW, allHidden ? withAlphaC(ink, 0.4F) : ink);
          if (!extra.empty() && nw + 8 < textW) cv.text(extra, mono, tx + nw + 2, mid - 8, dim);
        }
      } else if (c.type == UiControl::LayerEye || c.type == UiControl::LayerLock) {
        if (c.prop < 0 || c.prop >= static_cast<int>(rows.size())) continue;
        const LayerItem& it = rows[static_cast<size_t>(c.prop)];
        std::vector<Widget*> members = it.w ? std::vector<Widget*>{it.w} : groupMembers(e.output, it.group);
        const bool eye = c.type == UiControl::LayerEye;
        const bool on = eye ? std::all_of(members.begin(), members.end(), [](Widget* m) { return m->cfg.hidden; })
                            : std::all_of(members.begin(), members.end(), [](Widget* m) { return m->cfg.locked; });
        if (hot) cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 7, withAlphaC(ink, 0.12F));
        // shown and free stay faint until hovered, so what is hidden or locked stands out
        const Color fg = on ? (eye ? withAlphaC(ink, 0.6F) : accent) : withAlphaC(ink, hot ? 0.95F : 0.5F);
        icon(cv, eye ? (on ? "eyeoff" : "eye") : (on ? "lock" : "unlock"), std::round(c.r.x + c.r.w / 2), std::round(c.r.y + c.r.h / 2), fg);
      } else if (c.type == UiControl::LayerGroup || c.type == UiControl::LayerUngroup || c.type == UiControl::LayerUp ||
                 c.type == UiControl::LayerDown) {
        auto sel = selection();
        bool can = !sel.empty();
        if (c.type == UiControl::LayerGroup) can = sel.size() >= 2;
        if (c.type == UiControl::LayerUngroup) can = std::any_of(sel.begin(), sel.end(), [](Widget* s2) { return !s2->cfg.group.empty(); });
        const bool kbdFocus = m_focusRegion == UiFocusRegion::Layers && m_panelFocus >= 0 &&
                              static_cast<size_t>(m_panelFocus) < m_ui.size() && &c == &m_ui[static_cast<size_t>(m_panelFocus)];
        cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 9, hot && can ? withAlphaC(ink, 0.14F) : raised,
                     kbdFocus ? 1.8F : 1.0F, kbdFocus ? pal.focusRing : line);
        icon(cv,
             c.type == UiControl::LayerGroup     ? "group"
             : c.type == UiControl::LayerUngroup ? "ungroup"
             : c.type == UiControl::LayerUp      ? "up"
                                                 : "down",
             std::round(c.r.x + c.r.w / 2), std::round(c.r.y + c.r.h / 2), can ? ink : pal.disabledInk);
      }
      if (hot && (c.type == UiControl::LayerEye || c.type == UiControl::LayerLock || c.type == UiControl::LayerGroup ||
                  c.type == UiControl::LayerUngroup || c.type == UiControl::LayerUp || c.type == UiControl::LayerDown))
        tipCtl = &c;
    }
    // where a dragged row would go
    if (m_drag == Drag::Layer && m_layerMoved && m_layerDrop >= 0) {
      float ly = -1, lx = 0, lw = 0;
      for (const UiControl& c : m_ui)
        if (c.type == UiControl::LayerRow) {
          if (c.prop == m_layerDrop) ly = c.r.y - 1;
          else if (c.prop + 1 == m_layerDrop) ly = c.r.y + c.r.h + 1;
          lx = c.r.x, lw = c.r.w;
        }
      if (ly >= 0) {
        cv.segment(lx + 4, ly, lx + lw - 4, ly, 2.4F, accent);
        cv.circle(lx + 4, ly, 3.5F, accent);
      }
    }
  }

  // ── font picker ──
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Panel || c.value != "fonts") continue;
    const Rect P = c.r;
    plateAt(P, 16);
    cv.text(es ? "Fuente" : "Font", head, P.x + 16, P.y + 14, ink);
    // the search field: typing goes straight into it
    cv.roundRect(P.x + 12, P.y + 46, P.w - 24, 34, 10, Color{0, 0, 0, 0.3F}, 1.4F, withAlphaC(accent, 0.8F));
    const bool empty = m_fontFilter.empty();
    const std::string shown = empty ? (es ? "Escribe para buscar…" : "Type to search…") : m_fontFilter;
    auto [sw2, sh2] = measure(shown, label);
    cv.text(shown, label, P.x + 24, P.y + 63 - sh2 / 2, empty ? dim : ink);
    if (!empty) cv.segment(P.x + 26 + sw2, P.y + 54, P.x + 26 + sw2, P.y + 72, 1.5F, accent, false);
    cv.text(es ? "Tus fuentes: ~/.local/share/fonts" : "Your fonts: ~/.local/share/fonts", label, P.x + 16, P.y + P.h - 26,
            withAlphaC(dim, 0.8F));
    const std::string count = std::format("{}", filteredFonts().size());
    auto [cw2, ch2] = measure(count, mono);
    cv.text(count, mono, P.x + P.w - 24 - cw2, P.y + 63 - ch2 / 2, dim);
  }
  {
    std::string current;
    if (m_selected && !m_fontPickFor.empty())
      for (const auto& p : m_inspSchema)
        if (p.key == m_fontPickFor) current = valueText(m_selected->cfg.options, p);
    for (const UiControl& c : m_ui) {
      const bool hot = hovered(c);
      if (c.type == UiControl::FontClose) {
        if (hot) cv.circle(c.r.x + 14, c.r.y + 14, 14, withAlphaC(ink, 0.12F));
        cv.segment(c.r.x + 9, c.r.y + 9, c.r.x + 19, c.r.y + 19, 1.8F, ink);
        cv.segment(c.r.x + 19, c.r.y + 9, c.r.x + 9, c.r.y + 19, 1.8F, ink);
      } else if (c.type == UiControl::FontItem) {
        std::string design;
        for (const auto& p : m_inspSchema)
          if (p.key == m_fontPickFor) design = p.defText;
        const bool isDefault = c.value.empty();
        const bool on = isDefault ? current == design : current == c.value;
        cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 8, on ? withAlphaC(accent, 0.25F) : (hot ? withAlphaC(ink, 0.1F) : Color{0, 0, 0, 0}));
        // each family shown in itself
        const std::string fam = isDefault ? design : c.value;
        const TextStyle fs{.family = fam, .size = 17, .weight = 500};
        cv.clip(c.r.x + 8, c.r.y, c.r.w - 16, c.r.h);
        const std::string text = isDefault ? (es ? "Del diseño · " : "Design · ") + design : c.value;
        auto [tw, th] = measure(text, fs);
        cv.text(text, fs, c.r.x + 10, c.r.y + (c.r.h - th) / 2, on ? ink : withAlphaC(ink, 0.88F));
        cv.clip();
      }
    }
  }

  // ── colour picker ──
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Panel || c.value != "colors") continue;
    const Rect P = c.r;
    plateAt(P, 16);
    cv.text(es ? "Color" : "Colour", head, P.x + 16, P.y + 14, ink);
    cv.text(es ? "Del fondo" : "Wallpaper", label, P.x + 16, P.y + 268, dim);
    cv.text(es ? "Recientes" : "Recent", label, P.x + 16, P.y + 302, dim);
    const Color faint = withAlphaC(dim, 0.8F);
    if (!m_wallSample)
      cv.text(m_wallSampleBusy ? (es ? "Leyendo el fondo…" : "Reading the wallpaper…") : (es ? "Sin imagen de fondo" : "No wallpaper picture"),
              label, P.x + 100, P.y + 268, faint);
    if (m_recentColors.empty()) cv.text(es ? "Aún ninguno" : "None yet", label, P.x + 100, P.y + 302, faint);
  }
  for (const UiControl& c : m_ui) {
    const bool hot = hovered(c);
    const Color cur = fromHsv(m_cp);
    switch (c.type) {
      case UiControl::ColorClose:
        if (hot) cv.circle(c.r.x + 14, c.r.y + 14, 14, withAlphaC(ink, 0.12F));
        cv.segment(c.r.x + 9, c.r.y + 9, c.r.x + 19, c.r.y + 19, 1.8F, ink);
        cv.segment(c.r.x + 19, c.r.y + 9, c.r.x + 9, c.r.y + 19, 1.8F, ink);
        break;
      case UiControl::ColorSV: {
        // saturation across, brightness down, for the current hue
        constexpr int tw = 74, th = 50;
        if (!m_svTex || std::abs(m_svTexHue - m_cp.h) > 0.01) {
          std::vector<std::uint8_t> px(tw * th * 4);
          for (int yy = 0; yy < th; ++yy)
            for (int xx = 0; xx < tw; ++xx) {
              const Color k = fromHsv({m_cp.h, xx / (tw - 1.0), 1 - yy / (th - 1.0)});
              std::uint8_t* o = &px[(static_cast<size_t>(yy) * tw + xx) * 4];
              o[0] = static_cast<std::uint8_t>(std::lround(k.r * 255));
              o[1] = static_cast<std::uint8_t>(std::lround(k.g * 255));
              o[2] = static_cast<std::uint8_t>(std::lround(k.b * 255));
              o[3] = 255;
            }
          if (!m_svTex) {
            glGenTextures(1, &m_svTex);
            glBindTexture(GL_TEXTURE_2D, m_svTex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
          }
          glBindTexture(GL_TEXTURE_2D, m_svTex);
          glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
          glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
          m_svTexHue = m_cp.h;
        }
        cv.image(m_svTex, tw, th, c.r.x, c.r.y, c.r.w, c.r.h, 8);
        const float mx = c.r.x + static_cast<float>(m_cp.s) * c.r.w, my = c.r.y + static_cast<float>(1 - m_cp.v) * c.r.h;
        cv.circle(mx, my, 7, cur, 2.2F, m_cp.v > 0.6 && m_cp.s < 0.5 ? Color{0, 0, 0, 0.85F} : Color{1, 1, 1, 0.95F});
        break;
      }
      case UiControl::ColorHue: {
        constexpr int tw = 11, th = 75;  // the bar's own proportions (the image is drawn cover-fitted)
        if (!m_hueTex) {
          std::vector<std::uint8_t> px(tw * th * 4);
          for (int yy = 0; yy < th; ++yy) {
            const Color k = fromHsv({yy * 360.0 / (th - 1), 1, 1});
            for (int xx = 0; xx < tw; ++xx) {
              std::uint8_t* o = &px[(static_cast<size_t>(yy) * tw + xx) * 4];
              o[0] = static_cast<std::uint8_t>(std::lround(k.r * 255));
              o[1] = static_cast<std::uint8_t>(std::lround(k.g * 255));
              o[2] = static_cast<std::uint8_t>(std::lround(k.b * 255));
              o[3] = 255;
            }
          }
          glGenTextures(1, &m_hueTex);
          glBindTexture(GL_TEXTURE_2D, m_hueTex);
          glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
          glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
          glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
          glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
          glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
          glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        }
        const float bx = c.r.x + 9, bw = 22;
        cv.image(m_hueTex, tw, th, bx, c.r.y, bw, c.r.h, 8);
        const float my = c.r.y + static_cast<float>(m_cp.h / 360) * c.r.h;
        cv.roundRect(bx - 3, my - 4, bw + 6, 8, 4, fromHsv({m_cp.h, 1, 1}), 2, ink);
        break;
      }
      case UiControl::ColorHex: {
        cv.circle(c.r.x - 24, c.r.y + c.r.h / 2, 14, cur, 1.5F, line);
        cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 9, Color{0, 0, 0, 0.3F}, 1.4F, m_cpTyping ? accent : (hot ? withAlphaC(ink, 0.3F) : line));
        const std::string t = m_cpTyping ? "#" + m_cpHex : toHex(cur);
        auto [tw2, th2] = measure(t, mono);
        cv.text(t, mono, c.r.x + 12, c.r.y + (c.r.h - th2) / 2, ink);
        if (m_cpTyping) cv.segment(c.r.x + 14 + tw2, c.r.y + 8, c.r.x + 14 + tw2, c.r.y + c.r.h - 8, 1.5F, accent, false);
        break;
      }
      case UiControl::ColorDrop: {
        cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 9, m_eyedrop ? withAlphaC(accent, 0.35F) : (hot ? withAlphaC(ink, 0.12F) : raised), 1,
                     m_eyedrop ? accent : line);
        // a crosshair, then the word
        const float ix = c.r.x + 18, iy = c.r.y + c.r.h / 2;
        cv.circle(ix, iy, 5.5F, Color{0, 0, 0, 0}, 1.5F, ink);
        cv.segment(ix - 9, iy, ix - 6, iy, 1.5F, ink);
        cv.segment(ix + 6, iy, ix + 9, iy, 1.5F, ink);
        cv.segment(ix, iy - 9, ix, iy - 6, 1.5F, ink);
        cv.segment(ix, iy + 6, ix, iy + 9, 1.5F, ink);
        fitText(es ? "Cuentagotas" : "Eyedropper", label, c.r.x + 32, c.r.y + 7, c.r.w - 38, ink);
        break;
      }
      case UiControl::ColorPreset: {
        const float mx = c.r.x + c.r.w / 2, my = c.r.y + c.r.h / 2;
        if (c.value == toHex(cur)) cv.circle(mx, my, c.r.w / 2 + 3, Color{0, 0, 0, 0}, 1.8F, ink);
        else if (hot) cv.circle(mx, my, c.r.w / 2 + 3, withAlphaC(ink, 0.15F));
        cv.circle(mx, my, c.r.w / 2, Color::fromHex(c.value), 1, line);
        break;
      }
      default: break;
    }
  }

  // ── graphical guide panel (drawn before scrollbars so its thumb sits on top) ──
  if (m_guideOpen) {
    cv.roundRect(0, 0, W, H, 0, animScrim);
    if (activePanel == "guide" && panelSlide > 0.01F) cv.setTransform(1, 0, panelSlide);
  }
  drawGuide(cv, e, pal.modalPlate, raised, line, ink, dim, accent, onAccent, es);
  cv.setTransform(1, 0, 0);

  // ── scroll bars: a faint track, the thumb brighter and wider under the pointer ──
  const bool modalPopover = m_galleryOpen || m_helpOpen;
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::ScrollBar) continue;
    if (m_guideOpen && c.value != "guide") continue;
    if (modalPopover && c.value != "guide") continue;
    auto it = m_scrollInfo.find(c.value);
    if (it == m_scrollInfo.end()) continue;
    const ScrollInfo& s = it->second;
    const bool active = (m_drag == Drag::Scroll && m_scrollDrag == c.value) || hovered(c);
    const float th = thumbLength(s.track.h, s.visible, s.total);
    const float ty = s.track.y + (s.track.h - th) * std::clamp(s.pos / std::max(1.0F, s.total - s.visible), 0.0F, 1.0F);
    const float bw = active ? 6 : 4, bx = s.track.x + s.track.w / 2 - bw / 2;
    cv.roundRect(bx, s.track.y, bw, s.track.h, bw / 2, withAlphaC(ink, active ? 0.10F : 0.05F));
    cv.roundRect(bx, ty, bw, th, bw / 2, active ? withAlphaC(accent, 0.9F) : withAlphaC(ink, 0.32F));
  }
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::PanelResize) continue;
    if (m_guideOpen || modalPopover) continue;
    const bool hot = hovered(c) || (m_drag == Drag::PanelResize && m_panelResizeName == c.value && m_panelResizeEdge == c.prop);
    if (c.prop == 1 && hot) {
      cv.roundRect(c.r.x + c.r.w - 4, c.r.y + 4, 2.5F, std::max(0.0F, c.r.h - 8), 1.25F, withAlphaC(accent, 0.75F));
      continue;
    }
    if (c.prop == 2 && hot) {
      cv.roundRect(c.r.x + 4, c.r.y + c.r.h - 4, std::max(0.0F, c.r.w - 8), 2.5F, 1.25F, withAlphaC(accent, 0.75F));
      continue;
    }
    if (c.prop != 3) continue;
    const Color gc = hot ? accent : withAlphaC(ink, 0.32F);
    const float x1 = c.r.x + c.r.w - 5, y1 = c.r.y + c.r.h - 5;
    cv.segment(x1 - 8, y1, x1, y1 - 8, 1.4F, gc);
    cv.segment(x1 - 4, y1, x1, y1 - 4, 1.4F, gc);
  }

  // ── fold buttons: a chevron up folds the panel to its title, down unfolds it ──
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Collapse) continue;
    if (m_guideOpen || modalPopover) continue;
    const bool folded = m_collapsed.count(c.value) > 0, hot = hovered(c);
    cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 8, hot ? withAlphaC(ink, 0.14F) : (folded ? withAlphaC(accent, 0.18F) : raised));
    const float mx = c.r.x + c.r.w / 2, my = c.r.y + c.r.h / 2;
    const Color cc = folded ? accent : (hot ? ink : withAlphaC(ink, 0.7F));
    if (folded) cv.triangle(mx - 5, my - 2.5F, mx + 5, my - 2.5F, mx, my + 3.5F, cc);
    else cv.triangle(mx - 5, my + 2.5F, mx + 5, my + 2.5F, mx, my - 3.5F, cc);
  }

  // ── grip dots on movable panels ──
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::PanelGrab) continue;
    if ((m_guideOpen || modalPopover) && c.value != "toolbar") continue;
    const bool hot = hovered(c) || (m_drag == Drag::Panel && m_panelDrag == c.value);
    if (c.value == "toolbar") {  // the bar's own grip: dots along its start
      const bool column = c.r.w > c.r.h;
      const float gx = c.r.x + c.r.w / 2, gy = c.r.y + c.r.h / 2;
      for (int i = -1; i <= 1; ++i)
        for (int j = 0; j < 2; ++j) {
          const float a = i * 6.0F, b = (j - 0.5F) * 6.0F;
          cv.circle(column ? gx + a : gx + b + 2, column ? gy + b + 2 : gy + a, 1.5F, withAlphaC(ink, hot ? 0.85F : 0.35F));
        }
      if (hot && m_drag != Drag::Panel) tipCtl = &c;
      continue;
    }
    const float gx = c.r.x + c.r.w - 26, gy = c.r.y + 18;
    for (int i = 0; i < 2; ++i)
      for (int j = 0; j < 3; ++j) cv.circle(gx + i * 6, gy + j * 6, 1.4F, withAlphaC(ink, hot ? 0.8F : 0.3F));
  }

  // ── shortcuts card ──
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Panel || c.value != "help") continue;
    cv.roundRect(0, 0, W, H, 0, animScrim);
    if (activePanel == "help" && panelSlide > 0.01F) cv.setTransform(1, 0, panelSlide);
    modalPlateAt(c.r, 16);
    cv.text(es ? "Atajos del editor" : "Editor shortcuts", head, c.r.x + 20, c.r.y + 16, ink);
    struct K {
      const char *keysEn, *keysEs, *en, *es;
    };
    static const K rows[] = {
        {"Drag", "Arrastrar", "move", "mover"},
        {"Corner", "Esquina", "resize", "cambiar tamaño"},
        {"Top handle", "Asa superior", "rotate (Shift: fine)", "girar (Shift: fino)"},
        {"Wheel", "Rueda", "next look / value", "estilo o valor siguiente"},
        {"Shift", "Shift", "hold: no magnet", "mantener: sin imán"},
        {"← → ↑ ↓ / IJKL", "← → ↑ ↓ / IJKL", "nudge 1 px", "ajustar 1 px"},
        {"Shift+←", "Shift+←", "nudge by grid", "ajustar por rejilla"},
        {"Alt+←", "Alt+←", "resize", "tamaño"},
        {"Ctrl+← →", "Ctrl+← →", "rotate 0.1° (Shift 1°)", "girar 0.1° (Shift 1°)"},
        {"Tab", "Tab", "next widget", "siguiente widget"},
        {"Space (hold)", "Espacio (mant.)", "clean preview", "vista limpia"},
        {"Ctrl+Z", "Ctrl+Z", "undo", "deshacer"},
        {"Ctrl+Shift+Z", "Ctrl+Shift+Z", "redo", "rehacer"},
        {"Ctrl+D", "Ctrl+D", "duplicate", "duplicar"},
        {"Del", "Supr", "delete", "eliminar"},
        {"Shift+click", "Shift+clic", "pick several", "elegir varios"},
        {"Double click", "Doble clic", "one of a group", "uno del grupo"},
        {"Ctrl+G", "Ctrl+G", "group", "agrupar"},
        {"Ctrl+Shift+G", "Ctrl+Shift+G", "ungroup", "desagrupar"},
        {"PgUp PgDn", "RePág AvPág", "layer up / down", "subir / bajar capa"},
        {"Shift+PgUp", "Shift+RePág", "to the front", "al frente"},
        {"Esc", "Esc", "done", "terminar"},
        {"Right click", "Clic der.", "done", "terminar"},
    };
    const int n = static_cast<int>(std::size(rows)), half = (n + 1) / 2;
    for (int i = 0; i < n; ++i) {
      const float colX = c.r.x + 20 + (i >= half ? c.r.w / 2 : 0), rowY = c.r.y + 54 + (i % half) * 30;
      const std::string k = es ? rows[i].keysEs : rows[i].keysEn;
      auto [kw, kh] = measure(k, keyS);
      cv.roundRect(colX, rowY, kw + 14, 22, 6, raised, 1, line);
      cv.text(k, keyS, colX + 7, rowY + 11 - kh / 2, ink);
      fitText(es ? rows[i].es : rows[i].en, label, colX + kw + 24, rowY + 3, c.r.w / 2 - kw - 48, dim);
    }
    // performance, then language
    const float py = c.r.y + c.r.h - 88;
    cv.segment(c.r.x + 20, py - 10, c.r.x + c.r.w - 20, py - 10, 1, line, false);
    cv.text(es ? "Rendimiento" : "Performance", strong, c.r.x + 20, py - 1, ink);
    static const char* kNowEs[] = {"eco", "equilibrado", "alto", "ultra"};
    const std::string now = es ? std::string("ahora: ") + kNowEs[static_cast<int>(m_perfLevel)] : std::string("now: ") + perfLevelName(m_perfLevel);
    fitText(now + (m_onBattery && m_config.onBattery != "keep" ? (es ? " · batería" : " · battery") : ""), label, c.r.x + 20, py + 17, 140, dim);
    const float ly = c.r.y + c.r.h - 44;
    cv.text(es ? "Idioma" : "Language", strong, c.r.x + 20, ly + 6, ink);
  }
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Guide || c.value != "help-guide") continue;
    const bool hot = hovered(c);
    cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 13, hot ? withAlphaC(accent, 0.26F) : withAlphaC(accent, 0.14F), 1, withAlphaC(accent, 0.45F));
    icon(cv, "info", c.r.x + 16, c.r.y + c.r.h / 2, accent);
    const std::string gt = es ? "Abrir guía" : "Open guide";
    auto [tw, th] = measure(gt, label);
    cv.text(gt, label, c.r.x + 28 + (c.r.w - 34 - tw) / 2, c.r.y + c.r.h / 2 - th / 2, ink);
  }
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Perf) continue;
    const bool on = c.value == m_config.performance;
    static const std::map<std::string, std::pair<const char*, const char*>> kNames = {
        {"auto", {"Auto", "Auto"}}, {"eco", {"Eco", "Eco"}}, {"balanced", {"Balanced", "Equilibrado"}}, {"high", {"High", "Alto"}}, {"ultra", {"Ultra", "Ultra"}}};
    const auto& n = kNames.at(c.value);
    const std::string t = es ? n.second : n.first;
    cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 14, on ? accent : (hovered(c) ? withAlphaC(ink, 0.12F) : raised), 1, on ? accent : line);
    const TextStyle& st = on ? strong : label;
    auto [tw, th] = measure(t, st);
    cv.text(t, st, c.r.x + (c.r.w - tw) / 2, c.r.y + c.r.h / 2 - th / 2, on ? onAccent : ink);
  }
  for (const UiControl& c : m_ui) {
    if (c.type != UiControl::Language) continue;
    const bool on = c.value == uiLanguage();
    const std::string t = c.value == "system" ? (es ? "Sistema" : "System") : c.value == "en" ? "English" : "Español";
    cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 14, on ? accent : (pressed(c) ? withAlphaC(ink, 0.20F) : hovered(c) ? withAlphaC(ink, 0.12F) : raised), 1,
                 on ? accent : line);
    const TextStyle& st = on ? strong : label;
    auto [tw, th] = measure(t, st);
    cv.text(t, st, c.r.x + (c.r.w - tw) / 2, c.r.y + c.r.h / 2 - th / 2, on ? onAccent : ink);
  }
  cv.setTransform(1, 0, 0);

  // ── tooltip under the hovered toolbar button ──
  if (tipCtl) {
    const bool grip = tipCtl->type == UiControl::PanelGrab;
    const std::string t = grip ? (es ? "Arrastra para mover · a un lado: vertical · doble clic: automática"
                                     : "Drag to move · to a side: upright · double-click: automatic")
                               : (tipCtl->type == UiControl::Guide && m_guideSeenVersion != US_VERSION
                                      ? (es ? "Guía · novedades sin leer" : "Guide · new features")
                                      : tipFor(tipCtl->type, es));
    auto [tw, th] = measure(t, label);
    float tx = std::clamp(tipCtl->r.x + tipCtl->r.w / 2 - tw / 2 - 10, 8.0F, std::max(8.0F, W - tw - 28));
    const bool inPanel = isSaveControl(tipCtl->type) || isLayerControl(tipCtl->type) || tipCtl->type == UiControl::Collapse || tipCtl->type == UiControl::PaintZoomIn ||
                         tipCtl->type == UiControl::PaintZoomOut || tipCtl->type == UiControl::PaintZoomReset;
    const bool cleanPill = tipCtl->type == UiControl::CleanView && cleanPreview();
    float ty = cleanPill ? std::max(8.0F, tipCtl->r.y - th - 20)
                         : (inPanel ? tipCtl->r.y + tipCtl->r.h + 6 : m_barBelow ? m_barY - th - 20 : m_barY + kBarH + 8);
    if (!inPanel && !cleanPill && m_barSide != 0) {  // beside the column, level with the button
      tx = m_barSide < 0 ? m_barRect.x + m_barRect.w + 10 : m_barRect.x - tw - 30;
      ty = tipCtl->r.y + tipCtl->r.h / 2 - th / 2 - 6;
    }
    if (inPanel || (!m_galleryOpen && !m_helpOpen && !m_guideOpen && !m_savesOpen)) {
      cv.roundRect(tx, ty, tw + 20, th + 12, 8, Color{0.02F, 0.02F, 0.025F, 0.94F});
      cv.text(t, label, tx + 10, ty + 6, ink);
    }
  }
  // ── brief editor feedback toast ──
  if (!m_toastText.empty() && nowSeconds() < m_toastUntil) {
    auto [tw, th] = measure(m_toastText, strong);
    const float pw = tw + 28, ph = th + 16;
    const float tx = (W - pw) / 2, ty = H - ph - (m_barBelow ? kBarH + 26 : 24);
    cv.roundRect(tx, ty, pw, ph, ph / 2, Color{0.02F, 0.02F, 0.025F, 0.92F}, 1.2F, withAlphaC(accent, 0.7F));
    cv.text(m_toastText, strong, tx + 14, ty + 8, ink);
  }
  // ── the eyedropper's loupe: the wallpaper's pixels around the pointer ──
  if (m_eyedrop && m_pointerEdit == &e && uiHit(m_px, m_py) < 0) {
    Color under;
    double u = 0, v = 0;
    if (eyedropAt(e.output, m_px, m_py, under, &u, &v)) {
      constexpr int n = 9;
      const WallpaperSample& s = *m_wallSample;
      const int cx0 = std::clamp(static_cast<int>(u * s.w), 0, s.w - 1), cy0 = std::clamp(static_cast<int>(v * s.h), 0, s.h - 1);
      std::vector<std::uint8_t> patch(n * n * 4);
      for (int dy = 0; dy < n; ++dy)
        for (int dx = 0; dx < n; ++dx) {
          const int sx = std::clamp(cx0 + dx - n / 2, 0, s.w - 1), sy = std::clamp(cy0 + dy - n / 2, 0, s.h - 1);
          std::copy_n(&s.rgba[(static_cast<size_t>(sy) * s.w + sx) * 4], 4, &patch[(static_cast<size_t>(dy) * n + dx) * 4]);
          patch[(static_cast<size_t>(dy) * n + dx) * 4 + 3] = 255;
        }
      if (!m_loupeTex) {
        glGenTextures(1, &m_loupeTex);
        glBindTexture(GL_TEXTURE_2D, m_loupeTex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      }
      glBindTexture(GL_TEXTURE_2D, m_loupeTex);
      glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, n, n, 0, GL_RGBA, GL_UNSIGNED_BYTE, patch.data());
      const float L = 108, cell = L / n;
      float lx = static_cast<float>(m_px) + 24, ly = static_cast<float>(m_py) + 24;
      if (lx + L > W - 8) lx = static_cast<float>(m_px) - 24 - L;
      if (ly + L + 34 > H - 8) ly = static_cast<float>(m_py) - 24 - L - 34;
      cv.image(m_loupeTex, n, n, lx, ly, L, L, 14);
      cv.roundRect(lx, ly, L, L, 14, Color{0, 0, 0, 0}, 2, ink);
      const Hsv hu = toHsv(under);
      cv.roundRect(lx + cell * (n / 2), ly + cell * (n / 2), cell, cell, 2, Color{0, 0, 0, 0}, 1.6F,
                   hu.v > 0.6 && hu.s < 0.5 ? Color{0, 0, 0, 0.9F} : Color{1, 1, 1, 0.95F});
      const std::string hex = toHex(under);
      auto [hw, hh] = measure(hex, mono);
      cv.roundRect(lx, ly + L + 6, L, 26, 9, plate);
      cv.circle(lx + 15, ly + L + 19, 7, under, 1, line);
      cv.text(hex, mono, lx + 28 + (L - 34 - hw) / 2, ly + L + 19 - hh / 2, ink);
    }
  }
  (void)H;
}

void App::cycleFocusRegion(bool backwards) {
  std::vector<UiFocusRegion> regions = {UiFocusRegion::Canvas};
  if (m_selected && !m_collapsed.contains("inspector") && !m_paintMode) regions.push_back(UiFocusRegion::Inspector);
  if (m_layersOpen && !m_collapsed.contains("layers")) regions.push_back(UiFocusRegion::Layers);
  if (regions.size() <= 1) {
    m_focusRegion = UiFocusRegion::Canvas;
    m_panelFocus = -1;
    m_inspFocusRow = -1;
    markEditDirty();
    return;
  }
  auto it = std::ranges::find(regions, m_focusRegion);
  const int cur = it == regions.end() ? 0 : static_cast<int>(it - regions.begin());
  const int n = static_cast<int>(regions.size());
  m_focusRegion = regions[static_cast<size_t>((cur + n + (backwards ? -1 : 1)) % n)];
  m_panelFocus = -1;
  if (m_focusRegion == UiFocusRegion::Inspector) {
    if (m_inspFocusRow < 0) m_inspFocusRow = m_inspSchema.size() > 1 && m_inspSchema[0].kind == PropSpec::Header ? 1 : 0;
  } else {
    m_inspFocusRow = -1;
  }
  markEditDirty();
}

bool App::panelNavigate(uint32_t key, bool shift, bool ctrl) {
  (void)ctrl;
  const int dx = (key == KEY_RIGHT || key == KEY_L) - (key == KEY_LEFT || key == KEY_J);
  const int dy = (key == KEY_DOWN || key == KEY_K) - (key == KEY_UP || key == KEY_I);
  const bool activate = key == KEY_ENTER || key == KEY_KPENTER || key == KEY_SPACE;

  auto spatialStep = [&](const std::vector<int>& choices, int& focus) {
    if (choices.empty()) return;
    const auto it = std::ranges::find(choices, focus);
    if (it == choices.end()) {
      focus = shift ? choices.back() : choices.front();
      return;
    }
    if (key == KEY_TAB) {
      const int idx = static_cast<int>(it - choices.begin());
      const int n = static_cast<int>(choices.size());
      focus = choices[static_cast<size_t>((idx + n + (shift ? -1 : 1)) % n)];
      return;
    }
    const Rect from = m_ui[static_cast<size_t>(*it)].r;
    float best = 1e9F;
    for (int cand : choices) {
      const Rect to = m_ui[static_cast<size_t>(cand)].r;
      const float rx = to.x + 0.5F * to.w - from.x - 0.5F * from.w;
      const float ry = to.y + 0.5F * to.h - from.y - 0.5F * from.h;
      const float along = rx * dx + ry * dy;
      if (along < 4.0F) continue;
      const float across = std::abs(rx * dy + ry * dx);
      const float score = along + across * 3.0F;
      if (score < best) {
        best = score;
        focus = cand;
      }
    }
  };

  // 1. Add-widget gallery (2D grid with arrows / IJKL / Tab / Enter)
  if (m_galleryOpen) {
    std::vector<int> choices;
    for (size_t i = 0; i < m_ui.size(); ++i)
      if (m_ui[i].type == UiControl::GalleryItem) choices.push_back(static_cast<int>(i));
    if (dx || dy || key == KEY_TAB) {
      spatialStep(choices, m_panelFocus);
      markEditDirty();
      return true;
    }
    if (activate && m_panelFocus >= 0 && static_cast<size_t>(m_panelFocus) < m_ui.size() &&
        m_ui[static_cast<size_t>(m_panelFocus)].type == UiControl::GalleryItem) {
      const int idx = m_panelFocus;
      uiPress(idx, m_ui[static_cast<size_t>(idx)].r.x);
      return true;
    }
    return false;
  }

  // 2. Layers panel (rows + footer buttons with arrows / IJKL / Tab / Enter)
  if (m_focusRegion == UiFocusRegion::Layers && m_layersOpen && !m_collapsed.contains("layers")) {
    if (key == KEY_ESC) {
      m_focusRegion = UiFocusRegion::Canvas;
      m_panelFocus = -1;
      markEditDirty();
      return true;
    }
    auto isLayerFocus = [](UiControl::Type t) {
      return t == UiControl::LayerRow || t == UiControl::LayerGroup || t == UiControl::LayerUngroup ||
             t == UiControl::LayerUp || t == UiControl::LayerDown;
    };
    std::vector<int> choices;
    for (size_t i = 0; i < m_ui.size(); ++i)
      if (isLayerFocus(m_ui[i].type)) choices.push_back(static_cast<int>(i));
    if (dx || dy || key == KEY_TAB) {
      const int before = m_panelFocus;
      spatialStep(choices, m_panelFocus);
      if (m_panelFocus == before && dy != 0) {
        m_layersScroll = std::max(0, m_layersScroll + dy);
      }
      markEditDirty();
      return true;
    }
    if (activate && m_panelFocus >= 0 && static_cast<size_t>(m_panelFocus) < m_ui.size() &&
        isLayerFocus(m_ui[static_cast<size_t>(m_panelFocus)].type)) {
      const int idx = m_panelFocus;
      uiPress(idx, m_ui[static_cast<size_t>(idx)].r.x);
      return true;
    }
    return false;
  }

  // 3. Inspector panel (schema rows + Duplicate / Delete footer with auto-scroll)
  if (m_focusRegion == UiFocusRegion::Inspector && m_selected && !m_collapsed.contains("inspector")) {
    if (key == KEY_ESC) {
      m_focusRegion = UiFocusRegion::Canvas;
      m_inspFocusRow = -1;
      markEditDirty();
      return true;
    }
    Widget* w = m_selected;
    std::vector<int> rows;
    bool rowFolded = false;
    for (size_t i = 0; i < m_inspSchema.size(); ++i) {
      const auto& p = m_inspSchema[i];
      if (p.kind == PropSpec::Header) {
        rowFolded = m_foldedSections.contains(w->cfg.type + ":" + p.labelEn);
        rows.push_back(static_cast<int>(i));
        continue;
      }
      if (!rowFolded) rows.push_back(static_cast<int>(i));
    }
    rows.push_back(-2);  // Duplicate
    rows.push_back(-3);  // Delete

    auto scrollToRow = [&](int targetRow) {
      if (targetRow < 0) return;
      float rowY = 6.0F;
      bool folded = false;
      float targetH = kRowH;
      for (size_t i = 0; i < m_inspSchema.size(); ++i) {
        const auto& p = m_inspSchema[i];
        const float rh = p.kind == PropSpec::Color ? kColorRowH : kRowH;
        if (static_cast<int>(i) == targetRow) {
          targetH = rh;
          break;
        }
        if (p.kind == PropSpec::Header) {
          folded = m_foldedSections.contains(w->cfg.type + ":" + p.labelEn);
          rowY += kRowH;
          continue;
        }
        if (!folded) rowY += rh;
      }
      if (auto it = m_scrollInfo.find("inspector"); it != m_scrollInfo.end()) {
        const float vis = it->second.visible;
        const float maxS = std::max(0.0F, it->second.total - vis);
        if (rowY < m_inspScroll + 8.0F) m_inspScroll = std::max(0.0F, rowY - 8.0F);
        else if (rowY + targetH > m_inspScroll + vis - 8.0F)
          m_inspScroll = std::min(maxS, rowY + targetH - vis + 8.0F);
      }
    };

    if (dy != 0 || key == KEY_TAB) {
      const int step = (key == KEY_TAB ? (shift ? -1 : 1) : dy);
      const auto it = std::ranges::find(rows, m_inspFocusRow);
      const int idx = it == rows.end() ? (step < 0 ? static_cast<int>(rows.size()) - 1 : 0)
                                       : (static_cast<int>(it - rows.begin()) + static_cast<int>(rows.size()) + step) %
                                             static_cast<int>(rows.size());
      m_inspFocusRow = rows[static_cast<size_t>(idx)];
      scrollToRow(m_inspFocusRow);
      markEditDirty();
      return true;
    }

    auto triggerControl = [&](UiControl::Type t, int prop = -99) -> bool {
      for (size_t i = 0; i < m_ui.size(); ++i) {
        if (m_ui[i].type == t && (prop == -99 || m_ui[i].prop == prop)) {
          uiPress(static_cast<int>(i), m_ui[i].r.x);
          return true;
        }
      }
      return false;
    };

    if (dx != 0) {
      if (m_inspFocusRow == -2 || m_inspFocusRow == -3) {
        m_inspFocusRow = dx < 0 ? -2 : -3;
        markEditDirty();
        return true;
      }
      if (m_inspFocusRow >= 0 && static_cast<size_t>(m_inspFocusRow) < m_inspSchema.size()) {
        const PropSpec& p = m_inspSchema[static_cast<size_t>(m_inspFocusRow)];
        if (p.kind == PropSpec::Enum) {
          triggerControl(dx < 0 ? UiControl::Prev : UiControl::Next, m_inspFocusRow);
          return true;
        }
        if (p.kind == PropSpec::Bool) {
          setProp(*w, p.key, dx > 0 ? "true" : "false");
          markEditDirty();
          return true;
        }
        if (p.kind == PropSpec::Number) {
          const double cur = numberOf(w->cfg.options, p);
          const double inc = (shift ? 5.0 : 1.0) * p.step * dx;
          const double nv = std::clamp(cur + inc, p.min, p.max);
          setProp(*w, p.key, formatNumber(p, nv));
          markEditDirty();
          return true;
        }
        if (p.kind == PropSpec::Color) {
          const auto& sw = p.options.empty() ? colorSwatches() : p.options;
          if (!sw.empty()) {
            const std::string cur = valueText(w->cfg.options, p);
            const auto it = std::ranges::find(sw, cur);
            const int n = static_cast<int>(sw.size());
            const int nextIdx = it == sw.end() ? 0 : (static_cast<int>(it - sw.begin()) + n + dx) % n;
            setProp(*w, p.key, "\"" + sw[static_cast<size_t>(nextIdx)] + "\"");
            markEditDirty();
          }
          return true;
        }
      }
      return true;
    }

    if (activate) {
      if (m_inspFocusRow == -2) {
        triggerControl(UiControl::Duplicate);
        return true;
      }
      if (m_inspFocusRow == -3) {
        triggerControl(UiControl::Delete);
        return true;
      }
      if (m_inspFocusRow >= 0 && static_cast<size_t>(m_inspFocusRow) < m_inspSchema.size()) {
        const PropSpec& p = m_inspSchema[static_cast<size_t>(m_inspFocusRow)];
        if (p.kind == PropSpec::Header) triggerControl(UiControl::SectionToggle, m_inspFocusRow);
        else if (p.kind == PropSpec::Bool) triggerControl(UiControl::Toggle, m_inspFocusRow);
        else if (p.kind == PropSpec::Enum) triggerControl(UiControl::Next, m_inspFocusRow);
        else if (p.kind == PropSpec::Text) triggerControl(UiControl::TextField, m_inspFocusRow);
        else if (p.kind == PropSpec::Font) triggerControl(UiControl::FontPick, m_inspFocusRow);
        else if (p.kind == PropSpec::Number) triggerControl(UiControl::NumberEdit, m_inspFocusRow);
        else if (p.kind == PropSpec::Color) openColorPick(*w, p);
        else if (p.kind == PropSpec::Action) triggerControl(UiControl::Action, m_inspFocusRow);
        else if (p.kind == PropSpec::Element) triggerControl(UiControl::ElemShow, m_inspFocusRow);
        else if (p.kind == PropSpec::File) triggerControl(UiControl::FileRemove, m_inspFocusRow);
        markEditDirty();
        return true;
      }
    }
  }
  return false;
}

}  // namespace undershell

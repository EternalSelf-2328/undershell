// SPDX-License-Identifier: GPL-3.0-or-later
// The editable options of every widget type: one table that drives the
// editor's inspector (and can document the config). Keys and defaults mirror
// what each widget's fromTable() reads.
#pragma once

#include "petart.hpp"
#include "shape.hpp"

#include <string>
#include <utility>
#include <vector>

namespace undershell {

struct WidgetConfig;

struct PropSpec {
  // Header, Element and Font rows only appear in the inspector's generated
  // list (clock structures); the config documents the four value kinds
  // Action: a button row (two half buttons when it has options); File: one
  // entry of a list of paths (def = its index), with a button to drop it;
  // Text: words typed in the row (Shift+Enter for a new line)
  enum Kind { Enum, Bool, Number, Color, Header, Element, Font, Action, File, Text } kind = Enum;
  std::string key{};
  std::string labelEn{};
  std::string labelEs{};
  std::vector<std::string> options{};  // Enum; Color: its swatches (empty = the standard ones)
  double min = 0, max = 1, step = 0.05, def = 0;  // Number (def also for Bool: 0/1)
  std::string defText{};                             // Enum / Color / Font default
  bool integer = false;
  bool indent = false;  // an element's own option, under its row
  std::string face{};     // Element: the structure it belongs to
  // Enum: each option's name (en, es) when the shared optionLabel() does not
  // know it (an effect's own choices)
  std::vector<std::pair<std::string, std::string>> optionNames{};
};

// Whether an option does anything for a widget as it is configured now (its
// look, face, layout, colour mode…); the inspector shows only those.
bool optionApplies(const WidgetConfig& c, const std::string& key);

inline PropSpec petSpeciesProperty() {
  PropSpec p{PropSpec::Enum, "species", "Companion", "Compañero", petSpeciesIds(), 0, 0, 0, 0, "sprout"};
  for (const auto& s : kPetSpecies) p.optionNames.emplace_back(s.en, s.es);
  return p;
}

// Only offer directions that change this look. Split is symmetric about
// its root; curtain hangs from an edge and has no centred variant.
inline PropSpec visualizerGrowProperty(const std::string& look) {
  using K = PropSpec::Kind;
  PropSpec p{K::Enum, "grow", "Grow", "Crecer", {"up", "down", "center", "left", "right"}, 0, 0, 0, 0, "up"};
  if (look == "split") {
    p.labelEn = "Orientation";
    p.labelEs = "Orientación";
    p.options = {"center", "left"};
    p.optionNames = {{"Horizontal", "Horizontal"}, {"Vertical", "Vertical"}};
    p.defText = "center";
  } else if (look == "curtain") p.options = {"up", "down", "left", "right"};
  return p;
}

// Display legacy saved directions as their equivalent supported choice,
// without rewriting a layout just because the inspector was opened.
inline std::string visualizerGrowValue(const std::string& look, std::string value) {
  if (look == "split") return value == "left" || value == "right" ? "left" : "center";
  if (look == "curtain" && value == "center") return "up";
  return value;
}

inline const std::vector<PropSpec>& layerMotionProperties() {
  using K = PropSpec::Kind;
  static const std::vector<PropSpec> properties = {
      {K::Enum, "scene_motion", "Animate layer", "Animar capa", {"none", "loop", "night"}, 0, 0, 0, 0, "none"},
      {K::Number, "scene_period", "Loop (s)", "Ciclo (s)", {}, 1, 3600, 1, 12},
      {K::Number, "scene_from", "Start hour", "Hora de inicio", {}, 0, 23.75, 0.25, 18},
      {K::Number, "scene_until", "End hour", "Hora de fin", {}, 0, 23.75, 0.25, 6},
      {K::Number, "scene_fade", "Fade (min)", "Fundido (min)", {}, 0, 180, 1, 12},
      {K::Number, "scene_x", "Move X (%)", "Mover X (%)", {}, -80, 80, 1, 0},
      {K::Number, "scene_y", "Move Y (%)", "Mover Y (%)", {}, -80, 80, 1, 0},
      {K::Number, "scene_brightness", "Target brightness", "Brillo final", {}, 0, 2, 0.05, 1},
      {K::Number, "scene_start_opacity", "Start opacity", "Opacidad inicial", {}, 0, 1, 0.05, 1},
      {K::Number, "scene_opacity", "Target opacity", "Opacidad final", {}, 0, 1, 0.05, 1},
      {K::Number, "scene_preview", "Preview (%)", "Vista previa (%)", {}, -1, 100, 1, -1, "", true},
  };
  return properties;
}

inline const std::vector<PropSpec>& schemaFor(const std::string& type) {
  using K = PropSpec::Kind;
  static const std::vector<PropSpec> visualizer = {
      {K::Enum, "style", "Look", "Estilo",
       {"bars", "split", "dots", "segments", "wave", "ribbon", "curtain", "line", "frame", "radial", "orb", "spiral", "halo",
        "vortex", "fire", "muzzle", "electric", "sfx", "speedlines", "rain", "ripples", "neon", "fireworks", "terminal", "tv", "pond", "aura",
        "stars", "pixels", "life", "lava", "globe", "lasers", "bubbles"}, 0, 0, 0,
       0, "bars"},
      {K::Enum, "color_mode", "Colour", "Color", {"theme", "gradient", "custom"}, 0, 0, 0, 0, "theme"},
      {K::Color, "color", "Colour 1", "Color 1", {}, 0, 0, 0, 0, "primary"},
      {K::Color, "color2", "Colour 2", "Color 2", {}, 0, 0, 0, 0, "tertiary"},
      {K::Number, "bars", "Bands", "Bandas", {}, 16, 128, 8, 64, "", true},
      {K::Number, "thickness", "Thickness", "Grosor", {}, 0.1, 1, 0.02, 0.58},
      {K::Number, "glow", "Glow", "Brillo", {}, 0, 1, 0.05, 0.6},
      {K::Number, "reflection", "Reflection", "Reflejo", {}, 0, 0.5, 0.05, 0.1},
      {K::Number, "gain", "Gain", "Ganancia", {}, 0.2, 3, 0.1, 1},
      {K::Number, "smoothing", "Smoothing", "Suavizado", {}, 0, 1, 0.05, 0.5},
      {K::Enum, "grow", "Grow", "Crecer", {"up", "down", "center", "left", "right"}, 0, 0, 0, 0, "up"},
      {K::Enum, "shape", "Shape", "Forma", {"rounded", "square"}, 0, 0, 0, 0, "rounded"},
      {K::Number, "segments", "Segments", "Segmentos", {}, 3, 24, 1, 10, "", true},
      {K::Bool, "peaks", "Peak caps", "Picos", {}, 0, 1, 1, 0},
      {K::Bool, "mirror", "Mirror", "Espejo", {}, 0, 1, 1, 0},
      {K::Bool, "idle_wave", "Idle wave", "Onda en reposo", {}, 0, 1, 1, 0},
      {K::Number, "spin", "Spin °/s", "Giro °/s", {}, 0, 120, 5, 0},
      {K::Enum, "colors_from", "Colours from", "Colores de", {"theme", "cover"}, 0, 0, 0, 0, "theme"},
      {K::Text, "theme", "Theme", "Tema", {}, 0, 0, 0, 0, ""},
      {K::Number, "opacity", "Opacity", "Opacidad", {}, 0.1, 1, 0.05, 1},
      {K::Number, "fps", "FPS", "FPS", {}, 15, 144, 15, 60, "", true},
      {K::Number, "rotation", "Rotation °", "Rotación °", {}, -180, 180, 0.1, 0},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  static const std::vector<PropSpec> clock = {
      {K::Enum, "face", "Face", "Estilo",
       {"digital", "minimal", "analog", "flip", "rings", "bighour", "metal", "goodnight", "grand", "column", "outline", "banner",
        "stacked", "chinese", "japanese", "korean", "medieval", "islamic", "egyptian", "greek", "roman", "orbit", "neon"},
       0, 0, 0, 0, "digital"},
      {K::Enum, "align", "Align", "Alineación", {"auto", "left", "center", "right"}, 0, 0, 0, 0, "auto"},
      {K::Enum, "valign", "Vertical", "Vertical", {"center", "top", "bottom"}, 0, 0, 0, 0, "center"},
      {K::Font, "font", "Font", "Fuente", {}, 0, 0, 0, 0, "auto"},
      {K::Enum, "font_weight", "Weight", "Peso",
       {"auto", "thin", "extralight", "light", "regular", "medium", "semibold", "bold", "extrabold", "black"},
       0, 0, 0, 0, "auto"},
      {K::Bool, "italic", "Italic", "Cursiva", {}, 0, 1, 1, 0},
      {K::Number, "letter_spacing", "Letter spacing", "Espacio letras", {}, -10, 40, 0.5, 0},
      {K::Enum, "colon_style", "Time separator", "Sep. de hora", {"colon", "dot", "space", "none"}, 0, 0, 0, 0, "colon"},
      {K::Bool, "leading_zero", "Leading zero", "Cero inicial", {}, 0, 1, 1, 1},
      {K::Number, "shadow", "Shadow", "Sombra", {}, 0, 1, 0.05, 0},
      {K::Color, "shadow_color", "Shadow colour", "Color de sombra", {}, 0, 0, 0, 0, "#000000"},
      {K::Enum, "plate", "Background", "Fondo", {"none", "glass", "solid", "outline"}, 0, 0, 0, 0, "none"},
      {K::Text, "theme", "Theme", "Tema", {}, 0, 0, 0, 0, ""},
      {K::Color, "plate_color", "Bg colour", "Color de fondo", {}, 0, 0, 0, 0, "surface"},
      {K::Number, "plate_opacity", "Bg opacity", "Opacidad fondo", {}, 0.1, 1, 0.05, 0.85},
      {K::Number, "plate_radius", "Bg corners", "Esquinas fondo", {}, 0, 64, 2, 18, "", true},
      {K::Enum, "ornament", "Ornament", "Adorno",
       {"none", "chinese", "japanese", "korean", "medieval", "islamic", "egyptian", "greek", "roman"},
       0, 0, 0, 0, "none"},
      {K::Enum, "ornament_layout", "Ornament layout", "Ubicación de adorno",
       {"frame", "corners", "top_bottom", "top", "bottom"},
       0, 0, 0, 0, "frame"},
      {K::Enum, "ornament_detail", "Ornament detail", "Detalle de adorno", {"minimal", "balanced", "ornate"}, 0, 0, 0, 0, "balanced"},
      {K::Number, "ornament_scale", "Ornament size ×", "Tamaño de adorno ×", {}, 0.5, 2.5, 0.05, 1.0},
      {K::Number, "ornament_thickness", "Ornament thickness ×", "Grosor de adorno ×", {}, 0.5, 2.5, 0.05, 1.0},
      {K::Color, "ornament_color", "Ornament colour", "Color de adorno",
       {"auto", "accent", "ink", "primary", "secondary", "tertiary", "on_surface", "#e2342a", "#f5c96b", "#ffffff"},
       0, 0, 0, 0, "auto"},
      {K::Enum, "date", "Date", "Fecha", {"none", "inline", "badge", "stacked"}, 0, 0, 0, 0, "inline"},
      {K::Enum, "date_position", "Date position", "Posición fecha", {"bottom", "top"}, 0, 0, 0, 0, "bottom"},
      {K::Bool, "clock_24h", "24-hour", "24 horas", {}, 0, 1, 1, 1},
      {K::Bool, "seconds", "Seconds", "Segundos", {}, 0, 1, 1, 0},
      {K::Enum, "accent", "Accent", "Acento", {"auto", "primary", "secondary", "tertiary", "brand", "mono", "custom"}, 0, 0, 0, 0, "primary"},
      {K::Color, "accent_color", "Custom accent", "Acento propio", {}, 0, 0, 0, 0, "#e2342a"},
      {K::Color, "ink", "Ink", "Tinta", {}, 0, 0, 0, 0, "on_surface"},
      {K::Enum, "language", "Language", "Idioma", {"system", "en", "es"}, 0, 0, 0, 0, "system"},
      {K::Bool, "weather", "Weather (metal)", "Clima (metal)", {}, 0, 1, 1, 1},
      {K::Bool, "fahrenheit", "Fahrenheit", "Fahrenheit", {}, 0, 1, 1, 0},
      {K::Enum, "colors_from", "Colours from", "Colores de", {"theme", "cover"}, 0, 0, 0, 0, "theme"},
      {K::Number, "line_spacing", "Line spacing ×", "Espaciado ×", {}, 0.3, 3.0, 0.05, 1.0},
      {K::Number, "opacity", "Opacity", "Opacidad", {}, 0.1, 1, 0.05, 1},
      {K::Number, "rotation", "Rotation °", "Rotación °", {}, -180, 180, 0.1, 0},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  static const std::vector<PropSpec> nowPlaying = {
      {K::Enum, "layout", "Layout", "Disposición", {"sheet", "vinyl", "cassette", "pill", "tile", "poster", "strip", "portrait", "cyber", "text"}, 0, 0, 0, 0, "sheet"},
      {K::Enum, "text_form", "Text form", "Forma del texto", {"stacked", "line"}, 0, 0, 0, 0, "stacked"},
      {K::Enum, "text_align", "Align", "Alinear", {"left", "center", "right"}, 0, 0, 0, 0, "left"},
      {K::Enum, "text_valign", "Vertical", "Vertical", {"top", "center", "bottom"}, 0, 0, 0, 0, "center"},
      {K::Enum, "text_overflow", "Overflow", "Desborde", {"fit", "clip", "marquee", "bounce", "slide", "wave"}, 0, 0, 0, 0, "fit"},
      {K::Number, "text_scroll_speed", "Scroll speed", "Vel. recorrido", {}, 0.2, 3.0, 0.1, 1.0, ""},
      {K::Enum, "plate", "Plate", "Fondo", {"cover", "glass", "none"}, 0, 0, 0, 0, "cover"},
      {K::Text, "theme", "Theme", "Tema", {}, 0, 0, 0, 0, ""},
      {K::Enum, "cover_shape", "Cover shape", "Forma de portada",
       {"rounded", "cycle", "circle", "cookie12Sided", "cookie9Sided", "cookie7Sided", "cookie6Sided", "cookie4Sided", "flower",
        "clover8Leaf", "clover4Leaf", "softBurst", "burst", "sunny", "verySunny", "puffyDiamond", "pentagon", "pill", "square", "oval"},
       0, 0, 0, 0, "rounded"},
      {K::Bool, "show_lyrics", "Lyrics", "Letra", {}, 0, 1, 1, 1},
      {K::Enum, "lyrics_style", "Lyrics style", "Estilo de letra", {"plain", "focus"}, 0, 0, 0, 0, "plain"},
      {K::Bool, "show_viz", "Spectrum", "Espectro", {}, 0, 1, 1, 1},
      {K::Enum, "viz", "Spectrum look", "Estilo de espectro", {"bars", "wave"}, 0, 0, 0, 0, "bars"},
      {K::Bool, "show_cover", "Sleeve", "Portada", {}, 0, 1, 1, 1},
      {K::Enum, "cover_file_use", "Own cover", "Portada propia", {"always", "missing"}, 0, 0, 0, 0, "always", false, true, "",
       {{"Always", "Siempre"}, {"If the song has none", "Si la canción no trae"}}},
      {K::Enum, "cover_file_motion", "It moves", "Se mueve", {"playing", "always"}, 0, 0, 0, 0, "playing", false, true, "",
       {{"While it plays", "Mientras suena"}, {"Always", "Siempre"}}},
      {K::Bool, "show_artist", "Artist", "Artista", {}, 0, 1, 1, 1},
      {K::Number, "title_size", "Title size ×", "Tamaño de título ×", {}, 0.4, 2.5, 0.05, 1},
      {K::Font, "title_font", "Title font", "Fuente del título", {}, 0, 0, 0, 0, "Fraunces 144pt"},
      {K::Number, "artist_size", "Artist size ×", "Tamaño artista ×", {}, 0.4, 2.5, 0.05, 1},
      {K::Font, "artist_font", "Artist font", "Fuente del artista", {}, 0, 0, 0, 0, "Space Grotesk"},
      {K::Number, "time_size", "Clock size ×", "Tamaño del reloj ×", {}, 0.4, 2.5, 0.05, 1},
      {K::Font, "time_font", "Clock font", "Fuente del reloj", {}, 0, 0, 0, 0, "JetBrains Mono"},
      {K::Bool, "show_time", "Clock", "Reloj", {}, 0, 1, 1, 1},
      {K::Bool, "show_rail", "Seek rail", "Barra de avance", {}, 0, 1, 1, 1},
      {K::Enum, "rail_style", "Rail look", "Estilo de barra", {"wave", "line", "dots", "bars", "ring"}, 0, 0, 0, 0, "wave"},
      {K::Bool, "show_transport", "Transport", "Controles", {}, 0, 1, 1, 1},
      {K::Bool, "show_open", "Open button", "Botón de abrir", {}, 0, 1, 1, 1},
      {K::Bool, "show_pulse", "Playing pulse", "Pulso al sonar", {}, 0, 1, 1, 1},
      {K::Enum, "accent_source", "Accent", "Acento", {"album", "theme"}, 0, 0, 0, 0, "album"},
      {K::Color, "ink", "Ink", "Tinta", {}, 0, 0, 0, 0, "on_surface"},
      {K::Number, "opacity", "Opacity", "Opacidad", {}, 0.1, 1, 0.05, 1},
      {K::Number, "fps", "FPS", "FPS", {}, 15, 60, 15, 30, "", true},
      {K::Number, "rotation", "Rotation °", "Rotación °", {}, -180, 180, 0.1, 0},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  static const std::vector<PropSpec> shape = {
      {K::Enum, "shape", "Shape", "Forma",
       ShapeWidget::shapes(), 0, 0, 0, 0, "rect"},
      {K::Number, "sides", "Sides / points", "Lados / puntas", {}, 3, 16, 1, 5, "", true},
      {K::Number, "sharpness", "Sharpness", "Agudeza", {}, 0, 1, 0.05, 0.5},
      {K::Number, "corner", "Rounding", "Redondeo", {}, 0, 1, 0.05, 0.15},
      {K::Number, "thickness", "Thickness", "Grosor", {}, 0.02, 1, 0.02, 0.25},
      {K::Number, "arc", "Arc °", "Arco °", {}, 10, 360, 5, 360, "", true},
      {K::Enum, "fill", "Fill", "Relleno", {"solid", "gradient", "radial", "wallpaper_clone", "none"}, 0, 0, 0, 0, "solid"},
      {K::Number, "wallpaper_feather", "Soft edge (px)", "Borde suave (px)", {}, 0, 64, 1, 12, "", true},
      {K::Color, "color", "Colour 1", "Color 1", {}, 0, 0, 0, 0, "primary"},
      {K::Color, "color2", "Colour 2", "Color 2", {}, 0, 0, 0, 0, "tertiary"},
      {K::Number, "angle", "Gradient angle", "Ángulo", {}, 0, 360, 15, 90, "", true},
      {K::Number, "stroke", "Outline px", "Borde px", {}, 0, 48, 1, 0, "", true},
      {K::Color, "stroke_color", "Outline colour", "Color del borde", {}, 0, 0, 0, 0, "on_surface"},
      {K::Number, "glow", "Glow", "Brillo", {}, 0, 1, 0.05, 0},
      {K::Number, "shadow", "Shadow", "Sombra", {}, 0, 1, 0.05, 0},
      {K::Enum, "react", "With the music", "Con la música", {"none", "pulse", "glow"}, 0, 0, 0, 0, "none"},
      {K::Number, "spin", "Spin °/s", "Giro °/s", {}, -120, 120, 5, 0},
      {K::Enum, "colors_from", "Colours from", "Colores de", {"theme", "cover"}, 0, 0, 0, 0, "theme"},
      {K::Number, "opacity", "Opacity", "Opacidad", {}, 0.05, 1, 0.05, 1},
      {K::Number, "rotation", "Rotation °", "Rotación °", {}, -180, 180, 0.1, 0},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  // the defaults are the "plain" style's; another style brings its own (TextWidget::preset)
  static const std::vector<PropSpec> text = {
      {K::Text, "text", "Text", "Texto", {}, 0, 0, 0, 0, "undershell"},
      {K::Text, "data_key", "JSON field", "Campo JSON"},
      {K::Enum, "style", "Style", "Estilo",
       {"plain", "neon", "retro", "comic", "outline", "sticker", "chrome", "glitch", "rainbow", "typewriter"}, 0, 0, 0, 0, "plain"},
      {K::Font, "font", "Font", "Fuente", {}, 0, 0, 0, 0, "Inter Display"},
      {K::Number, "weight", "Weight", "Grosor", {}, 100, 900, 100, 800, "", true},
      {K::Bool, "italic", "Italic", "Cursiva", {}, 0, 1, 1, 0},
      {K::Number, "spacing", "Letter spacing", "Espaciado", {}, -0.1, 0.6, 0.01, 0},
      {K::Enum, "align", "Align", "Alineación", {"left", "center", "right"}, 0, 0, 0, 0, "center"},
      {K::Enum, "fill", "Fill", "Relleno", {"solid", "gradient", "rainbow", "none"}, 0, 0, 0, 0, "solid"},
      {K::Color, "color", "Colour 1", "Color 1", {}, 0, 0, 0, 0, "on_surface"},
      {K::Color, "color2", "Colour 2", "Color 2", {}, 0, 0, 0, 0, "primary"},
      {K::Number, "angle", "Gradient angle", "Ángulo", {}, 0, 360, 15, 90, "", true},
      {K::Number, "outline", "Outline", "Borde", {}, 0, 1, 0.05, 0},
      {K::Color, "outline_color", "Outline colour", "Color del borde", {}, 0, 0, 0, 0, "#111111"},
      {K::Number, "shadow", "Shadow", "Sombra", {}, 0, 1, 0.05, 0.3},
      {K::Color, "shadow_color", "Shadow colour", "Color de sombra", {}, 0, 0, 0, 0, "#000000"},
      {K::Number, "glow", "Glow", "Brillo", {}, 0, 1, 0.05, 0},
      {K::Color, "glow_color", "Glow colour", "Color del brillo", {}, 0, 0, 0, 0, "primary"},
      {K::Number, "extrude", "3D depth", "Relieve 3D", {}, 0, 1, 0.05, 0},
      {K::Color, "extrude_color", "3D colour", "Color del 3D", {}, 0, 0, 0, 0, "#1a1020"},
      {K::Number, "extrude_angle", "3D direction °", "Dirección 3D °", {}, 0, 360, 15, 135, "", true},
      {K::Enum, "animation", "Animation", "Animación", {"none", "wave", "bounce", "typewriter", "glitch", "flicker", "shake"}, 0, 0, 0, 0,
       "none"},
      {K::Number, "speed", "Speed", "Velocidad", {}, 0.1, 4, 0.1, 1},
      {K::Enum, "react", "With the music", "Con la música", {"none", "pulse", "letters", "glow"}, 0, 0, 0, 0, "none"},
      {K::Enum, "colors_from", "Colours from", "Colores de", {"theme", "cover"}, 0, 0, 0, 0, "theme"},
      {K::Number, "opacity", "Opacity", "Opacidad", {}, 0.05, 1, 0.05, 1},
      {K::Number, "rotation", "Rotation °", "Rotación °", {}, -180, 180, 0.1, 0},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  // the text widget's look, after how the lines come and go
  static const std::vector<PropSpec> lyrics = [] {
    std::vector<PropSpec> v = {
        {K::Enum, "layout", "Layout", "Disposición", {"lines", "line", "karaoke"}, 0, 0, 0, 0, "lines"},
        {K::Enum, "transition", "Change", "Cambio", {"slide", "fade", "pop", "typewriter"}, 0, 0, 0, 0, "slide"},
        {K::Enum, "fallback", "Without lyrics", "Sin letra", {"title", "note", "hide"}, 0, 0, 0, 0, "title"},
        {K::Number, "offset", "Delay s", "Retraso s", {}, -5, 5, 0.1, 0},
    };
    for (const auto& p : text)
      if (p.key != "text" && p.key != "data_file" && p.key != "data_key") v.push_back(p);
    return v;
  }();
  static const std::vector<PropSpec> calendar = {
      {K::Enum, "layout", "Layout", "Disposición", {"month", "week", "day", "agenda"}, 0, 0, 0, 0, "month"},
      {K::Text, "ics", ".ics files", "Archivos .ics", {}, 0, 0, 0, 0, ""},
      {K::Bool, "khal", "khal calendars", "Calendarios khal", {}, 0, 1, 1, 0},
      {K::Bool, "evolution", "Evolution / GNOME", "Evolution / GNOME", {}, 0, 1, 1, 0},
      {K::Number, "agenda_days", "Days ahead", "Días a mostrar", {}, 1, 60, 1, 7, "", true},
      {K::Enum, "plate", "Plate", "Fondo", {"glass", "solid", "none"}, 0, 0, 0, 0, "glass"},
      {K::Text, "theme", "Theme", "Tema", {}, 0, 0, 0, 0, ""},
      {K::Font, "font", "Font", "Fuente", {}, 0, 0, 0, 0, "Space Grotesk"},
      {K::Color, "accent", "Accent", "Acento", {}, 0, 0, 0, 0, "primary"},
      {K::Color, "ink", "Ink", "Tinta", {}, 0, 0, 0, 0, "on_surface"},
      {K::Enum, "first_day", "Week starts", "Semana empieza", {"monday", "sunday"}, 0, 0, 0, 0, "monday"},
      {K::Bool, "weekends", "Tint weekends", "Resaltar finde", {}, 0, 1, 1, 1},
      {K::Bool, "week_numbers", "Week numbers", "Nº de semana", {}, 0, 1, 1, 0},
      {K::Enum, "language", "Language", "Idioma", {"system", "en", "es"}, 0, 0, 0, 0, "system"},
      {K::Enum, "colors_from", "Colours from", "Colores de", {"theme", "cover"}, 0, 0, 0, 0, "theme"},
      {K::Number, "opacity", "Opacity", "Opacidad", {}, 0.05, 1, 0.05, 1},
      {K::Number, "rotation", "Rotation °", "Rotación °", {}, -180, 180, 0.1, 0},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  static const std::vector<PropSpec> notes = {
      {K::Enum, "plate", "Plate", "Fondo", {"paper", "glass", "none"}, 0, 0, 0, 0, "paper"},
      {K::Text, "theme", "Theme", "Tema", {}, 0, 0, 0, 0, ""},
      {K::Color, "paper", "Paper", "Papel", {"#ffe58a", "#ffb3c7", "#b8f0c8", "#a8d8ff", "#e0c8ff", "#ffffff", "#2b2b30"}, 0, 0, 0, 0,
       "#ffe58a"},
      {K::Color, "ink", "Ink", "Tinta", {}, 0, 0, 0, 0, "auto"},
      {K::Color, "accent", "Accent", "Acento", {}, 0, 0, 0, 0, "primary"},
      {K::Font, "font", "Font", "Fuente", {}, 0, 0, 0, 0, "Space Grotesk"},
      {K::Number, "size", "Text size", "Tamaño", {}, 8, 72, 1, 18, "", true},
      {K::Enum, "colors_from", "Colours from", "Colores de", {"theme", "cover"}, 0, 0, 0, 0, "theme"},
      {K::Number, "opacity", "Opacity", "Opacidad", {}, 0.05, 1, 0.05, 1},
      {K::Number, "rotation", "Rotation °", "Rotación °", {}, -180, 180, 0.1, 0},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  static const std::vector<PropSpec> weather = {
      {K::Text, "location", "Location", "Ubicación", {}, 0, 0, 0, 0, ""},
      {K::Enum, "layout", "Layout", "Disposición", {"now", "card", "week", "hours"}, 0, 0, 0, 0, "now"},
      {K::Enum, "units", "Units", "Unidades", {"metric", "imperial"}, 0, 0, 0, 0, "metric"},
      {K::Bool, "place", "Show the place", "Mostrar el lugar", {}, 0, 1, 1, 1},
      {K::Enum, "plate", "Plate", "Fondo", {"glass", "solid", "none"}, 0, 0, 0, 0, "glass"},
      {K::Text, "theme", "Theme", "Tema", {}, 0, 0, 0, 0, ""},
      {K::Enum, "icons", "Icons", "Iconos", {"color", "mono"}, 0, 0, 0, 0, "color"},
      {K::Font, "font", "Font", "Fuente", {}, 0, 0, 0, 0, "Space Grotesk"},
      {K::Color, "accent", "Accent", "Acento", {}, 0, 0, 0, 0, "primary"},
      {K::Color, "ink", "Ink", "Tinta", {}, 0, 0, 0, 0, "on_surface"},
      {K::Enum, "language", "Language", "Idioma", {"system", "en", "es"}, 0, 0, 0, 0, "system"},
      {K::Enum, "colors_from", "Colours from", "Colores de", {"theme", "cover"}, 0, 0, 0, 0, "theme"},
      {K::Number, "opacity", "Opacity", "Opacidad", {}, 0.05, 1, 0.05, 1},
      {K::Number, "rotation", "Rotation °", "Rotación °", {}, -180, 180, 0.1, 0},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  // the defaults are the "custom" style's (nothing changed); a style brings its own (FilterWidget::preset)
  static const std::vector<PropSpec> system = {
      {K::Enum, "layout", "Layout", "Disposición", {"rings", "gauges", "bars", "graph", "text"}, 0, 0, 0, 0, "rings"},
      {K::Bool, "show_cpu", "CPU", "CPU", {}, 0, 1, 1, 1},
      {K::Bool, "show_ram", "Memory", "Memoria", {}, 0, 1, 1, 1},
      {K::Bool, "show_gpu", "GPU", "GPU", {}, 0, 1, 1, 1},
      {K::Bool, "show_temp", "Temperature", "Temperatura", {}, 0, 1, 1, 1},
      {K::Bool, "show_net", "Network", "Red", {}, 0, 1, 1, 1},
      {K::Bool, "show_disk", "Disk", "Disco", {}, 0, 1, 1, 0},
      {K::Bool, "show_battery", "Battery", "Batería", {}, 0, 1, 1, 1},
      {K::Text, "disk_path", "Disk at", "Disco en", {}, 0, 0, 0, 0, "/"},
      {K::Number, "interval", "Every s", "Cada s", {}, 0.5, 10, 0.5, 1},
      {K::Bool, "fahrenheit", "Fahrenheit", "Fahrenheit", {}, 0, 1, 1, 0},
      {K::Enum, "plate", "Plate", "Fondo", {"glass", "solid", "none"}, 0, 0, 0, 0, "glass"},
      {K::Text, "theme", "Theme", "Tema", {}, 0, 0, 0, 0, ""},
      {K::Font, "font", "Font", "Fuente", {}, 0, 0, 0, 0, "Space Grotesk"},
      {K::Color, "accent", "Accent", "Acento", {}, 0, 0, 0, 0, "primary"},
      {K::Color, "ink", "Ink", "Tinta", {}, 0, 0, 0, 0, "on_surface"},
      {K::Color, "alert", "Alert", "Alerta", {}, 0, 0, 0, 0, "error"},
      {K::Enum, "language", "Language", "Idioma", {"system", "en", "es"}, 0, 0, 0, 0, "system"},
      {K::Enum, "colors_from", "Colours from", "Colores de", {"theme", "cover"}, 0, 0, 0, 0, "theme"},
      {K::Number, "opacity", "Opacity", "Opacidad", {}, 0.05, 1, 0.05, 1},
      {K::Number, "rotation", "Rotation °", "Rotación °", {}, -180, 180, 0.1, 0},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  static const std::vector<PropSpec> activity = {
      {K::Enum, "layout", "Layout", "Disposición", {"grid", "weeks"}, 0, 0, 0, 0, "grid"},
      {K::Number, "weeks", "Weeks", "Semanas", {}, 4, 53, 1, 53, "", true},
      {K::Text, "folders", "Folders", "Carpetas", {}, 0, 0, 0, 0, "~"},
      {K::Text, "author", "Author", "Autor", {}, 0, 0, 0, 0, ""},
      {K::Bool, "show_total", "Count", "Conteo", {}, 0, 1, 1, 1},
      {K::Number, "react", "With the music", "Con la música", {}, 0, 1, 0.05, 0},
      {K::Enum, "plate", "Plate", "Fondo", {"glass", "solid", "none"}, 0, 0, 0, 0, "glass"},
      {K::Text, "theme", "Theme", "Tema", {}, 0, 0, 0, 0, ""},
      {K::Font, "font", "Font", "Fuente", {}, 0, 0, 0, 0, "Space Grotesk"},
      {K::Color, "accent", "Accent", "Acento", {}, 0, 0, 0, 0, "primary"},
      {K::Color, "ink", "Ink", "Tinta", {}, 0, 0, 0, 0, "on_surface"},
      {K::Enum, "language", "Language", "Idioma", {"system", "en", "es"}, 0, 0, 0, 0, "system"},
      {K::Enum, "colors_from", "Colours from", "Colores de", {"theme", "cover"}, 0, 0, 0, 0, "theme"},
      {K::Number, "opacity", "Opacity", "Opacidad", {}, 0.05, 1, 0.05, 1},
      {K::Number, "rotation", "Rotation °", "Rotación °", {}, -180, 180, 0.1, 0},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  static const std::vector<PropSpec> pet = {
      petSpeciesProperty(),
      {K::Text, "theme", "Theme", "Tema", {}, 0, 0, 0, 0, ""},
      {K::Bool, "theme_speech", "Theme speech", "Frases del tema", {}, 0, 1, 1, 1},
      // how it is drawn when it has painted frames: chibi or side-view pixel art
      {K::Enum, "art", "Art", "Dibujo", {"chibi", "pixel"}, 0, 0, 0, 0, "chibi", false, false, "",
       {{"Chibi", "Chibi"}, {"Pixel art, side view", "Pixel art de perfil"}}},
      // its colours: one of its kind's variants (the inspector lists the species' own), the
      // theme's, the wallpaper's or your own, part by part
      {K::Enum, "variant", "Variant", "Variante", {}, 0, 0, 0, 0, ""},
      {K::Enum, "paint", "Colours from", "Colores de", {"variant", "theme", "wallpaper", "custom"}, 0, 0, 0, 0, "variant", false, false, "",
       {{"Its variant", "Su variante"}, {"The theme", "El tema"}, {"The wallpaper", "El fondo"}, {"My own", "Los míos"}}},
      {K::Color, "body_color", "Body", "Cuerpo", {}, 0, 0, 0, 0, ""},
      {K::Color, "belly_color", "Belly, face", "Panza, cara", {}, 0, 0, 0, 0, ""},
      {K::Color, "mark_color", "Markings, hair", "Marcas, pelo", {}, 0, 0, 0, 0, ""},
      {K::Color, "eye_color", "Eyes, glow", "Ojos, brillo", {}, 0, 0, 0, 0, ""},
      {K::Color, "detail_color", "Horns, metal", "Cuernos, metal", {}, 0, 0, 0, 0, ""},
      {K::Color, "color", "Colour", "Color", {}, 0, 0, 0, 0, "primary"},
      {K::Color, "sprout", "Sprout", "Brote", {}, 0, 0, 0, 0, "#7ed957"},
      {K::Number, "speed", "Speed", "Velocidad", {}, 0.2, 3, 0.1, 1},
      {K::Number, "lively", "Liveliness", "Vivacidad", {}, 0.2, 3, 0.1, 1},
      {K::Bool, "climb", "Climbs windows", "Sube a ventanas", {}, 0, 1, 1, 1},
      {K::Bool, "dance", "Dances", "Baila", {}, 0, 1, 1, 1},
      {K::Bool, "sleep", "Sleeps", "Duerme", {}, 0, 1, 1, 1},
      {K::Bool, "interact", "Pat and carry", "Acariciar y cargar", {}, 0, 1, 1, 1},
      {K::Enum, "notify", "Notifications", "Notificaciones", {"off", "react", "app", "title", "full"}, 0, 0, 0, 0, "title", false, false, "",
       {{"Ignore them", "No avisar"}, {"Just react", "Solo reaccionar"}, {"The app", "La app"}, {"App and title", "App y título"},
        {"Everything", "Todo"}}},
      {K::Text, "rain_shelter", "Rain shelter ID", "ID del refugio"},
      {K::Text, "notify_ignore", "Ignore apps", "Ignorar apps", {}, 0, 0, 0, 0, ""},
      {K::Number, "bubble_seconds", "Bubble, s", "Globo, s", {}, 2, 20, 0.5, 5},
      {K::Bool, "greet", "Greets you back", "Saluda al volver", {}, 0, 1, 1, 1},
      {K::Bool, "battery", "Low battery", "Batería baja", {}, 0, 1, 1, 1},
      {K::Bool, "hourly", "On the hour", "Hora en punto", {}, 0, 1, 1, 0},
      {K::Number, "breaks", "Break every, min", "Pausa cada, min", {}, 0, 180, 5, 0, "", true},
      {K::Enum, "colors_from", "Colours from", "Colores de", {"theme", "cover"}, 0, 0, 0, 0, "theme"},
      {K::Number, "opacity", "Opacity", "Opacidad", {}, 0.05, 1, 0.05, 1},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  static const std::vector<PropSpec> filter = {
      {K::Enum, "style", "Style", "Estilo", {"warm", "cool", "noir", "vintage", "dream", "night", "vivid", "faded", "duotone", "custom"}, 0, 0,
       0, 0, "warm"},
      {K::Number, "brightness", "Brightness", "Brillo", {}, -1, 1, 0.02, 0},
      {K::Number, "contrast", "Contrast", "Contraste", {}, 0, 2, 0.05, 1},
      {K::Number, "saturation", "Saturation", "Saturación", {}, 0, 2, 0.05, 1},
      {K::Number, "hue", "Hue °", "Tono °", {}, -180, 180, 5, 0, "", true},
      {K::Number, "temperature", "Warmth", "Calidez", {}, -1, 1, 0.05, 0},
      {K::Number, "tint_amount", "Tint", "Teñido", {}, 0, 1, 0.05, 0},
      {K::Color, "tint", "Tint colour", "Color del teñido", {}, 0, 0, 0, 0, "primary"},
      {K::Bool, "duotone", "Two-tone", "Duotono", {}, 0, 1, 1, 0},
      {K::Color, "dark", "Shadows", "Sombras", {}, 0, 0, 0, 0, "#1b1530"},
      {K::Color, "light", "Lights", "Luces", {}, 0, 0, 0, 0, "#ffd9a8"},
      {K::Number, "vignette", "Vignette", "Viñeta", {}, 0, 1, 0.05, 0},
      {K::Number, "blur", "Blur", "Desenfoque", {}, 0, 20, 0.5, 0},
      {K::Number, "grain", "Grain", "Grano", {}, 0, 1, 0.05, 0},
      {K::Number, "posterize", "Posterize", "Posterizar", {}, 0, 16, 1, 0, "", true},
      {K::Number, "pixelate", "Pixelate", "Pixelar", {}, 0, 40, 1, 0, "", true},
      {K::Number, "opacity", "Strength", "Intensidad", {}, 0.05, 1, 0.05, 1},
      {K::Bool, "weather_fx", "Real weather", "Clima real", {}, 0, 1, 1, 0},
      {K::Text, "weather_location", "Weather at", "Clima de", {}, 0, 0, 0, 0, ""},
      {K::Bool, "depth", "Background only", "Solo el fondo", {}, 0, 1, 1, 0},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  static const std::vector<PropSpec> scene = {
      {K::Text, "scene", "Workshop id or folder", "Id del Workshop o carpeta", {}, 0, 0, 0, 0, ""},
      {K::Number, "speed", "Video speed", "Velocidad del video", {}, 0.25, 2, 0.05, 1},
      {K::Bool, "camera", "Camera moves", "Cámara en movimiento", {}, 0, 1, 1, 1},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 0},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, -999, "", true},
  };
  static const std::vector<PropSpec> diorama = {
      {K::Enum, "style", "Scene", "Escena", {"aquarium", "terrarium", "rainy_room"}, 0, 0, 0, 0, "aquarium"},
      {K::Color, "color", "Accent colour", "Color de acento", {}, 0, 0, 0, 0, "primary"},
      {K::Bool, "motion", "Animate", "Animar", {}, 0, 1, 1, 1},
      {K::Text, "weather_location", "Weather at", "Clima en"},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  static const std::vector<PropSpec> instrument = {
      {K::Enum, "style", "Instrument", "Instrumento", {"scope", "meters", "spectrogram"}, 0, 0, 0, 0, "scope"},
      {K::Color, "color", "First colour", "Primer color", {}, 0, 0, 0, 0, "primary"},
      {K::Color, "color2", "Second colour", "Segundo color", {}, 0, 0, 0, 0, "tertiary"},
      {K::Number, "gain", "Gain", "Ganancia", {}, 0.2, 4, 0.1, 1},
      {K::Bool, "plate", "Dark backing", "Fondo oscuro", {}, 0, 1, 1, 1},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  static const std::vector<PropSpec> image = {
      {K::Number, "photo_interval", "Seconds per photo", "Segundos por foto", {}, 2, 3600, 1, 30, "", true},
      {K::Enum, "fit", "Fit", "Ajuste", {"fit", "fill", "stretch"}, 0, 0, 0, 0, "fit"},
      {K::Enum, "cut", "Cut to", "Recorte", {"none", "circle", "cookie12Sided", "cookie9Sided", "cookie7Sided", "cookie6Sided",
       "cookie4Sided", "flower", "clover8Leaf", "clover4Leaf", "softBurst", "burst", "sunny", "verySunny", "puffyDiamond", "pentagon",
       "pill", "oval"}, 0, 0, 0, 0, "none"},
      {K::Number, "corner", "Rounding", "Redondeo", {}, 0, 1, 0.05, 0},
      {K::Number, "outline", "Sticker outline px", "Borde de sticker px", {}, 0, 40, 1, 0, "", true},
      {K::Color, "outline_color", "Outline colour", "Color del borde", {}, 0, 0, 0, 0, "#ffffff"},
      {K::Number, "shadow", "Shadow", "Sombra", {}, 0, 1, 0.05, 0},
      {K::Bool, "mirror", "Mirror", "Espejo", {}, 0, 1, 1, 0},
      {K::Number, "speed", "Speed", "Velocidad", {}, 0, 4, 0.05, 1},
      {K::Enum, "react", "With the music", "Con la música", {"none", "bounce", "pulse"}, 0, 0, 0, 0, "none"},
      {K::Number, "opacity", "Opacity", "Opacidad", {}, 0.05, 1, 0.05, 1},
      {K::Number, "rotation", "Rotation °", "Rotación °", {}, -180, 180, 0.1, 0},
      {K::Bool, "depth", "Depth", "Profundidad", {}, 0, 1, 1, 1},
      {K::Number, "depth_level", "Depth plane", "Plano de prof.", {}, 0, 100, 1, 0, "", true},
      {K::Number, "layer", "Layer", "Capa", {}, -999, 999, 1, 0, "", true},
  };
  static const std::vector<PropSpec> none;
  if (type == "shape") return shape;
  if (type == "diorama") return diorama;
  if (type == "instrument") return instrument;
  if (type == "image") return image;
  if (type == "scene") return scene;
  if (type == "text") return text;
  if (type == "lyrics") return lyrics;
  if (type == "calendar") return calendar;
  if (type == "notes") return notes;
  if (type == "weather") return weather;
  if (type == "system") return system;
  if (type == "activity") return activity;
  if (type == "pet") return pet;
  if (type == "filter") return filter;
  if (type == "visualizer") return visualizer;
  if (type == "clock") return clock;
  if (type == "now_playing") return nowPlaying;
  return none;
}

// swatches offered for colour options: palette roles, then a few fixed hues
inline const std::vector<std::string>& colorSwatches() {
  static const std::vector<std::string> s = {"primary", "secondary", "tertiary", "on_surface", "error",
                                             "#e2342a", "#f5c96b", "#7fc8ff", "#b58cff", "#ffffff"};
  return s;
}

}  // namespace undershell

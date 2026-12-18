// SPDX-License-Identifier: GPL-3.0-or-later
// Faces translated from ryoku/shell/quickshell/shell/modules/desktop/clock/*.qml
// (GPL-3.0): sizes, weights, spacing and colours are Ryoku's at clockScale 1.
#include "clock.hpp"
#include "clockornaments.hpp"
#include "i18n.hpp"
#include "media.hpp"

#include "clockparts.hpp"

#include <array>
#include <cmath>
#include <glib.h>
#include <numbers>
#include <regex>

namespace undershell {

namespace {

constexpr float PI = std::numbers::pi_v<float>;
const char* FONT = "Space Grotesk";
const char* MONO = "JetBrains Mono";
const char* DISPLAY = "Fraunces 144pt";
const char* INTER = "Inter Display";

Color withAlpha(Color c, float a) {
  c.a *= a;
  return c;
}

std::string upper(const std::string& s) {
  gchar* u = g_utf8_strup(s.c_str(), -1);
  std::string out(u);
  g_free(u);
  return out;
}

std::string capitalize(const std::string& s) {
  if (s.empty()) return s;
  const gchar* next = g_utf8_next_char(s.c_str());
  gchar* first = g_utf8_strup(s.c_str(), next - s.c_str());
  std::string out = std::string(first) + std::string(next);
  g_free(first);
  return out;
}

std::string stripAccents(const std::string& s) {
  gchar* norm = g_utf8_normalize(s.c_str(), -1, G_NORMALIZE_NFD);
  std::string out;
  for (const gchar* p = norm; *p; p = g_utf8_next_char(p)) {
    gunichar c = g_utf8_get_char(p);
    if (g_unichar_combining_class(c) == 0 && c < 128) out += static_cast<char>(c);
  }
  g_free(norm);
  return out;
}

std::string pad2(int v) { return std::format("{:02d}", v); }

// Ryoku's Clk.parts / Clk.dateParts
struct Parts {
  int hours = 0, minutes = 0, seconds = 0, h12 = 12, wday = 0, mday = 1, mon = 0, year = 2026;
  std::string hh, mm, ss, ampm;
  float hourAngle = 0, minuteAngle = 0, secondAngle = 0;
  std::string weekday, weekdayShort, month, monthShort;
};

const char* kEnDays[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
const char* kEnDaysShort[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
const char* kEnMonths[] = {"January", "February", "March",     "April",   "May",      "June",
                           "July",    "August",   "September", "October", "November", "December"};
const char* kEsDays[] = {"domingo", "lunes", "martes", "miércoles", "jueves", "viernes", "sábado"};
const char* kEsDaysShort[] = {"dom", "lun", "mar", "mié", "jue", "vie", "sáb"};
const char* kEsMonths[] = {"enero", "febrero", "marzo",      "abril",   "mayo",      "junio",
                           "julio", "agosto",  "septiembre", "octubre", "noviembre", "diciembre"};

std::string strftimeLocal(const char* fmt, const std::tm& tm) {
  char buf[128];
  size_t n = std::strftime(buf, sizeof(buf), fmt, &tm);
  std::string s(buf, n);
  if (!s.empty() && s.back() == '.') s.pop_back();  // "sep." -> "sep"
  return s;
}

Parts partsOf(std::time_t t, bool clock24, const std::string& lang, bool leadingZero = true) {
  std::tm tm{};
  localtime_r(&t, &tm);
  Parts p;
  p.hours = tm.tm_hour;
  p.minutes = tm.tm_min;
  p.seconds = tm.tm_sec;
  p.h12 = tm.tm_hour % 12 == 0 ? 12 : tm.tm_hour % 12;
  const int hVal = clock24 ? tm.tm_hour : p.h12;
  p.hh = leadingZero ? pad2(hVal) : std::to_string(hVal);
  p.mm = pad2(tm.tm_min);
  p.ss = pad2(tm.tm_sec);
  p.ampm = tm.tm_hour < 12 ? "AM" : "PM";
  p.hourAngle = ((tm.tm_hour % 12) + tm.tm_min / 60.0F) * 30;
  p.minuteAngle = (tm.tm_min + tm.tm_sec / 60.0F) * 6;
  p.secondAngle = tm.tm_sec * 6.0F;
  p.wday = tm.tm_wday;
  p.mday = tm.tm_mday;
  p.mon = tm.tm_mon;
  p.year = tm.tm_year + 1900;
  if (lang == "en" || lang == "es") {
    const bool es = lang == "es";
    p.weekday = capitalize(es ? kEsDays[tm.tm_wday] : kEnDays[tm.tm_wday]);
    p.weekdayShort = capitalize(es ? kEsDaysShort[tm.tm_wday] : kEnDaysShort[tm.tm_wday]);
    p.month = capitalize(es ? kEsMonths[tm.tm_mon] : kEnMonths[tm.tm_mon]);
  } else {
    p.weekday = capitalize(strftimeLocal("%A", tm));
    p.weekdayShort = capitalize(strftimeLocal("%a", tm));
    p.month = capitalize(strftimeLocal("%B", tm));
  }
  // the first three letters of the month ("Sep", "Sep"), accents kept
  {
    const gchar* end = p.month.c_str();
    for (int i = 0; i < 3 && *end; ++i) end = g_utf8_next_char(end);
    p.monthShort = std::string(p.month.c_str(), end);
  }
  return p;
}

bool systemSpanish() { return spanishDates(); }

// the good-night greeting, split into two stacked words
std::pair<std::string, std::string> greeting(int hour, bool es) {
  const int idx = (hour >= 5 && hour < 12) ? 0 : (hour >= 12 && hour < 17) ? 1 : (hour >= 17 && hour < 21) ? 2 : 3;
  static const char* en[] = {"Morning", "Afternoon", "Evening", "Night"};
  static const char* esp[] = {"Días", "Tardes", "Tardes", "Noches"};
  return {es ? "Buenas" : "Good", es ? esp[idx] : en[idx]};
}

// Ryoku's faux-kana stroke alphabet (clock/lib/kana.js) plus the letters the
// Spanish weekdays need. Polylines in a 0..1 cell, y down.
using Stroke = std::vector<std::array<float, 2>>;
const std::unordered_map<char, std::vector<Stroke>>& kanaGlyphs() {
  static const std::unordered_map<char, std::vector<Stroke>> g = {
      {'A', {{{0.5F, 0.06F}, {0.12F, 0.94F}}, {{0.5F, 0.06F}, {0.88F, 0.94F}}, {{0.26F, 0.62F}, {0.74F, 0.62F}}}},
      {'S', {{{0.82F, 0.12F}, {0.2F, 0.12F}, {0.2F, 0.5F}, {0.82F, 0.5F}, {0.82F, 0.88F}, {0.2F, 0.88F}}}},
      {'U', {{{0.18F, 0.06F}, {0.18F, 0.9F}, {0.82F, 0.9F}, {0.82F, 0.06F}}}},
      {'N', {{{0.18F, 0.94F}, {0.18F, 0.06F}, {0.82F, 0.94F}, {0.82F, 0.06F}}}},
      {'M', {{{0.12F, 0.94F}, {0.12F, 0.06F}, {0.5F, 0.62F}, {0.88F, 0.06F}, {0.88F, 0.94F}}}},
      {'O', {{{0.2F, 0.1F}, {0.8F, 0.1F}, {0.8F, 0.9F}, {0.2F, 0.9F}, {0.2F, 0.1F}}}},
      {'T', {{{0.1F, 0.22F}, {0.9F, 0.22F}}, {{0.6F, 0.22F}, {0.5F, 0.94F}}}},
      {'E', {{{0.82F, 0.12F}, {0.2F, 0.12F}, {0.2F, 0.9F}, {0.82F, 0.9F}}, {{0.2F, 0.5F}, {0.68F, 0.5F}}}},
      {'W', {{{0.08F, 0.06F}, {0.28F, 0.94F}, {0.5F, 0.4F}, {0.72F, 0.94F}, {0.92F, 0.06F}}}},
      {'D', {{{0.2F, 0.1F}, {0.2F, 0.9F}, {0.62F, 0.9F}, {0.82F, 0.68F}, {0.82F, 0.32F}, {0.62F, 0.1F}, {0.2F, 0.1F}}}},
      {'H', {{{0.2F, 0.06F}, {0.2F, 0.94F}}, {{0.8F, 0.06F}, {0.8F, 0.94F}}, {{0.2F, 0.5F}, {0.8F, 0.5F}}}},
      {'F', {{{0.2F, 0.94F}, {0.2F, 0.06F}, {0.82F, 0.06F}}, {{0.2F, 0.5F}, {0.66F, 0.5F}}}},
      {'R', {{{0.2F, 0.94F}, {0.2F, 0.06F}, {0.7F, 0.06F}, {0.82F, 0.26F}, {0.7F, 0.46F}, {0.2F, 0.46F}}, {{0.48F, 0.46F}, {0.82F, 0.94F}}}},
      {'I', {{{0.5F, 0.06F}, {0.5F, 0.94F}}, {{0.3F, 0.06F}, {0.7F, 0.06F}}, {{0.3F, 0.94F}, {0.7F, 0.94F}}}},
      // additions in the same angular hand
      {'L', {{{0.22F, 0.06F}, {0.22F, 0.9F}, {0.84F, 0.9F}}}},
      {'J', {{{0.3F, 0.1F}, {0.8F, 0.1F}}, {{0.68F, 0.1F}, {0.68F, 0.9F}, {0.2F, 0.9F}, {0.2F, 0.66F}}}},
      {'V', {{{0.1F, 0.06F}, {0.5F, 0.94F}, {0.9F, 0.06F}}}},
      {'B', {{{0.2F, 0.08F}, {0.2F, 0.92F}}, {{0.2F, 0.08F}, {0.7F, 0.08F}, {0.8F, 0.28F}, {0.68F, 0.48F}}, {{0.2F, 0.48F}, {0.72F, 0.48F}, {0.84F, 0.7F}, {0.72F, 0.92F}, {0.2F, 0.92F}}}},
      {'C', {{{0.82F, 0.1F}, {0.2F, 0.1F}, {0.2F, 0.9F}, {0.82F, 0.9F}}}},
      {'G', {{{0.82F, 0.1F}, {0.2F, 0.1F}, {0.2F, 0.9F}, {0.82F, 0.9F}, {0.82F, 0.54F}, {0.52F, 0.54F}}}},
      {'P', {{{0.2F, 0.94F}, {0.2F, 0.06F}, {0.78F, 0.06F}, {0.78F, 0.48F}, {0.2F, 0.48F}}}},
      {'Y', {{{0.12F, 0.06F}, {0.5F, 0.5F}}, {{0.88F, 0.06F}, {0.5F, 0.5F}, {0.5F, 0.94F}}}},
  };
  return g;
}

// Noctalia's weather cache: "Condition , 12°C" (Ryoku's spacing) or "".
std::string weatherClause(bool es, bool fahrenheit) {
  static double at = -1e9;
  static std::string cached;
  static bool cachedEs = false, cachedF = false;
  const double now = nowSeconds();
  if (now - at < 300 && cachedEs == es && cachedF == fahrenheit) return cached;
  at = now;
  cachedEs = es;
  cachedF = fahrenheit;
  cached.clear();
  const std::string json = readFile(expandHome("~/.cache/noctalia/weather.json"));
  const auto cur = json.find("\"current\"");
  if (cur == std::string::npos) return cached;
  const std::string tail = json.substr(cur, 1200);
  std::smatch m;
  double temp = 0;
  int code = -1;
  // the file is written by another program: a half-written number must not
  // throw out of the clock's draw()
  try {
    if (std::regex_search(tail, m, std::regex(R"re("temperature_c"\s*:\s*(-?[\d.]+))re"))) temp = std::stod(m[1]);
    else return cached;
    if (std::regex_search(tail, m, std::regex(R"re("weather_code"\s*:\s*(\d+))re"))) code = std::stoi(m[1]);
  } catch (const std::exception&) {
    return cached;
  }
  auto name = [&](int c) -> std::string {
    struct N {
      int code;
      const char *en, *es;
    };
    static const N names[] = {{0, "Clear", "Despejado"},       {1, "Mostly clear", "Mayormente despejado"},
                              {2, "Partly cloudy", "Parcialmente nublado"}, {3, "Overcast", "Nublado"},
                              {45, "Fog", "Niebla"},           {48, "Fog", "Niebla"},
                              {51, "Drizzle", "Llovizna"},     {53, "Drizzle", "Llovizna"},
                              {55, "Drizzle", "Llovizna"},     {61, "Rain", "Lluvia"},
                              {63, "Rain", "Lluvia"},          {65, "Heavy rain", "Lluvia fuerte"},
                              {71, "Snow", "Nieve"},           {73, "Snow", "Nieve"},
                              {75, "Heavy snow", "Nevada fuerte"}, {80, "Showers", "Chubascos"},
                              {81, "Showers", "Chubascos"},    {82, "Heavy showers", "Chubascos fuertes"},
                              {95, "Thunderstorm", "Tormenta"}, {96, "Thunderstorm", "Tormenta"},
                              {99, "Thunderstorm", "Tormenta"}};
    for (auto& n : names)
      if (n.code == c) return es ? n.es : n.en;
    return {};
  };
  const std::string cond = name(code);
  if (fahrenheit) temp = temp * 9 / 5 + 32;
  cached = (cond.empty() ? "" : cond + " , ") + std::format("{}°{}", static_cast<int>(std::lround(temp)), fahrenheit ? "F" : "C");
  return cached;
}

}  // namespace

// ── config ──────────────────────────────────────────────────────────────────

ClockConfig ClockConfig::fromTable(const toml::table& t) {
  ClockConfig c;
  c.face = t["face"].value_or(c.face);
  c.date = t["date"].value_or(c.date);
  c.datePosition = t["date_position"].value_or(c.datePosition);
  c.align = t["align"].value_or(c.align);
  c.valign = t["valign"].value_or(c.valign);
  c.font = t["font"].value_or(c.font);
  c.fontWeight = t["font_weight"].value_or(c.fontWeight);
  c.italic = t["italic"].value_or(c.italic);
  c.letterSpacing = std::clamp(t["letter_spacing"].value_or(c.letterSpacing), -10.0, 40.0);
  c.colonStyle = t["colon_style"].value_or(c.colonStyle);
  c.leadingZero = t["leading_zero"].value_or(c.leadingZero);
  c.shadow = std::clamp(t["shadow"].value_or(c.shadow), 0.0, 1.0);
  c.shadowColor = t["shadow_color"].value_or(c.shadowColor);
  c.plate = t["plate"].value_or(c.plate);
  c.theme = t["theme"].value_or(c.theme);
  c.plateColor = t["plate_color"].value_or(c.plateColor);
  c.plateOpacity = std::clamp(t["plate_opacity"].value_or(c.plateOpacity), 0.1, 1.0);
  c.plateRadius = std::clamp(t["plate_radius"].value_or(c.plateRadius), 0.0, 64.0);
  c.ornament = t["ornament"].value_or(c.ornament);
  c.ornamentLayout = t["ornament_layout"].value_or(c.ornamentLayout);
  c.ornamentDetail = t["ornament_detail"].value_or(c.ornamentDetail);
  c.ornamentColor = t["ornament_color"].value_or(c.ornamentColor);
  c.ornamentScale = std::clamp(t["ornament_scale"].value_or(c.ornamentScale), 0.5, 2.5);
  c.ornamentThickness = std::clamp(t["ornament_thickness"].value_or(c.ornamentThickness), 0.5, 2.5);
  c.clock24 = t["clock_24h"].value_or(c.clock24);
  c.seconds = t["seconds"].value_or(c.seconds);
  c.accent = t["accent"].value_or(c.accent);
  c.accentColor = t["accent_color"].value_or(c.accentColor);
  c.ink = t["ink"].value_or(c.ink);
  c.language = t["language"].value_or(c.language);
  c.weather = t["weather"].value_or(c.weather);
  c.fahrenheit = t["fahrenheit"].value_or(c.fahrenheit);
  c.lineSpacing = std::clamp(t["line_spacing"].value_or(c.lineSpacing), 0.3, 3.0);
  c.opacity = std::clamp(t["opacity"].value_or(c.opacity), 0.0, 1.0);
  return c;
}

const std::vector<std::string>& ClockWidget::faces() {
  static const std::vector<std::string> f = {"digital", "minimal",  "analog",   "flip",    "rings",   "bighour",
                                             "metal",   "goodnight", "grand",   "column",  "outline", "banner",
                                             "stacked", "chinese",  "japanese", "korean",  "medieval", "islamic",
                                             "egyptian", "greek",   "roman",   "orbit",   "neon"};
  return f;
}

void ClockWidget::configure(const WidgetConfig& cfg, const NoctaliaState& noct) {
  m_wall = noct.wallpaperFor(cfg.output);
  configure(ClockConfig::fromTable(cfg.options), noct);
  m_opts = cfg.options;
}

void ClockWidget::configure(const ClockConfig& cfg, const NoctaliaState& noct) {
  m_cfg = cfg;
  m_opts = toml::table{};
  m_noct = noct;
  m_ink = noct.color(cfg.ink, Color::fromHex("#f4f1ea"));
  if (cfg.accent == "brand") m_accent = Color::fromHex("#e2342a");
  else if (cfg.accent == "mono") m_accent = m_ink;
  else if (cfg.accent == "custom") m_accent = noct.color(cfg.accentColor, Color::fromHex("#e2342a"));
  else if (cfg.accent == "auto") {  // the wallpaper's own accent: the theme's when the wallpaper made it, ours over the picture
    m_accent = noct.color("primary", Color::fromHex("#e2342a"));
    Color wall;
    bool known = false;  // not worked out yet: the primary until it is (App::requestAccents)
    const bool dark = noct.themeMode != "light";
    if (cachedWallpaperAccent(m_wall, wall, known, noct.themeScheme, dark)) m_accent = wall;
  }
  else m_accent = noct.color(cfg.accent);
  if (const ThemeSpec* th = resolveActiveTheme(m_cfg.theme)) {
    themeLibrary().registerFonts(*th);
    m_themeColors = th->palette.resolve(noct);
    if (cfg.ink == "on_surface") m_ink = m_themeColors.onSurface;
    if (cfg.accent == "primary" || cfg.accent == "auto") m_accent = m_themeColors.primary;
    if (m_cfg.font == "auto" && !th->fonts.display.empty()) m_cfg.font = th->fonts.display;
  }
  m_measures.clear();
}

std::time_t ClockWidget::currentTime() const {
  if (s_fixedTime) return s_fixedTime;
  // Use the same high-res CLOCK_REALTIME source as nextWakeup(): std::time()
  // reads Linux CLOCK_REALTIME_COARSE and can lag by several ms right at :00.
  return std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
}

Canvas::Size ClockWidget::measure(const std::string& text, const TextStyle& st) {
  const std::string key = std::format("{}\x1f{}\x1f{}\x1f{}\x1f{}\x1f{}\x1f{}", text, st.family, st.size, st.weight,
                                      st.letterSpacing, st.italic ? 1 : 0, st.stroke);
  auto it = m_measures.find(key);
  if (it != m_measures.end()) return it->second;
  if (m_measures.size() > 512) m_measures.clear();
  return m_measures[key] = Canvas::measure(text, st);
}

// ── face builder helpers ────────────────────────────────────────────────────

struct FaceBuilder {
  ClockWidget& w;
  ClockWidget::Scene& sc;
  const ClockConfig& cfg;
  Color ink, inkDim, inkSoft, accent;

  TextStyle st(const char* family, float size, int weight, float ls = 0, float stroke = 0) {
    TextStyle s;
    const bool globalFont = !cfg.font.empty() && cfg.font != "auto";
    const bool globalWeight = !cfg.fontWeight.empty() && cfg.fontWeight != "auto";
    s.family = globalFont ? cfg.font : family;
    s.size = size;
    s.weight = globalWeight ? weightValue(cfg.fontWeight) : weight;
    s.letterSpacing = ls + static_cast<float>(cfg.letterSpacing);
    s.italic = cfg.italic;
    s.stroke = stroke;
    return s;
  }
  std::string colon() const {
    if (cfg.colonStyle == "dot") return "·";
    if (cfg.colonStyle == "space") return " ";
    if (cfg.colonStyle == "none") return "";
    return ":";
  }
  std::string resolvedAlign(const std::string& faceDefault) const {
    return (cfg.align == "left" || cfg.align == "center" || cfg.align == "right") ? cfg.align : faceDefault;
  }
  static float alignX(float totalW, float itemW, const std::string& al) {
    if (al == "right") return totalW - itemW;
    if (al == "center") return (totalW - itemW) * 0.5F;
    return 0.0F;
  }
  Canvas::Size size(const std::string& t, const TextStyle& s) { return w.measure(t, s); }
  // an element's colour: the face's inks by name, else a palette role / #hex
  Color colorOf(const std::string& name) const {
    if (name == "ink") return ink;
    if (name == "accent") return accent;
    if (name == "dim") return inkDim;
    if (name == "soft") return inkSoft;
    if (name == "card") return Color{0.02F, 0.02F, 0.025F, 0.86F};  // flip's dark cards
    return w.m_noct.color(name, ink);
  }
  TextStyle st(const ClockElement& e) {
    const bool elemFont = !option(elementKey(cfg.face, e.spec->id, "font"), "").empty();
    const bool elemWeight = !option(elementKey(cfg.face, e.spec->id, "weight"), "").empty();
    TextStyle s;
    const bool globalFont = !cfg.font.empty() && cfg.font != "auto";
    const bool globalWeight = !cfg.fontWeight.empty() && cfg.fontWeight != "auto";
    s.family = elemFont ? e.family : (globalFont ? cfg.font : e.family);
    s.size = e.spec->size * e.scale;
    s.weight = elemWeight ? e.weight : (globalWeight ? weightValue(cfg.fontWeight) : e.weight);
    s.letterSpacing = e.spacing + static_cast<float>(cfg.letterSpacing);
    s.italic = cfg.italic;
    return s;
  }
  const toml::table& opts() const { return w.m_opts; }
  double number(const std::string& key, double def) const {
    if (const toml::node* n = w.m_opts.get(key))
      if (auto v = n->value<double>()) return *v;
    return def;
  }
  bool flag(const std::string& key, bool def) const {
    if (const toml::node* n = w.m_opts.get(key))
      if (auto v = n->value<bool>()) return *v;
    return def;
  }
  // the element `id` of a structure's resolved list
  static const ClockElement* find(const std::vector<ClockElement>& els, const char* id) {
    for (const auto& e : els)
      if (std::string_view(e.spec->id) == id) return &e;
    return nullptr;
  }
  std::string option(const std::string& key, const std::string& def) const {
    if (const toml::node* n = w.m_opts.get(key))
      if (auto v = n->value<std::string>(); v && !v->empty()) return *v;
    return def;
  }
  void text(const std::string& t, const TextStyle& s, float x, float y, Color c, float opacity = 1, float sy = 1,
            float blur = 0) {
    ClockWidget::Item it;
    it.kind = ClockWidget::Item::Text;
    it.text = t;
    it.style = s;
    it.x = x;
    it.y = y;
    it.color = c;
    it.opacity = opacity;
    it.sy = sy;
    it.blur = blur;
    sc.items.push_back(std::move(it));
  }
  void rect(float x, float y, float ww, float hh, float r, Color fill, float strokeW = 0, Color stroke = {}) {
    ClockWidget::Item it;
    it.kind = ClockWidget::Item::Rect;
    it.x = x;
    it.y = y;
    it.w = ww;
    it.h = hh;
    it.r = r;
    it.color = fill;
    it.strokeW = strokeW;
    it.stroke = stroke;
    sc.items.push_back(it);
  }
  void circle(float cx, float cy, float r, Color fill, float strokeW = 0, Color stroke = {}) {
    ClockWidget::Item it;
    it.kind = ClockWidget::Item::Circle;
    it.x = cx;
    it.y = cy;
    it.r = r;
    it.color = fill;
    it.strokeW = strokeW;
    it.stroke = stroke;
    sc.items.push_back(it);
  }
  void segment(float x1, float y1, float x2, float y2, float width, Color c, bool round = true) {
    ClockWidget::Item it;
    it.kind = ClockWidget::Item::Segment;
    it.x = x1;
    it.y = y1;
    it.x2 = x2;
    it.y2 = y2;
    it.w = width;
    it.color = c;
    it.roundCap = round;
    sc.items.push_back(it);
  }
  void arc(float cx, float cy, float r, float width, float a0, float a1, Color c, bool round) {
    ClockWidget::Item it;
    it.kind = ClockWidget::Item::Arc;
    it.x = cx;
    it.y = cy;
    it.r = r;
    it.w = width;
    it.a0 = a0;
    it.a1 = a1;
    it.color = c;
    it.roundCap = round;
    sc.items.push_back(it);
  }
  // a hand: a rounded bar from the centre, rotated `deg` clockwise from 12
  void hand(float cx, float cy, float deg, float width, float len, Color c) {
    const float a = deg * PI / 180;
    const float dx = std::sin(a), dy = -std::cos(a), hw = width / 2;
    segment(cx + dx * hw, cy + dy * hw, cx + dx * (len - hw), cy + dy * (len - hw), width, c);
  }
  // horological hand with cast drop shadow (top-left key light -> down-right shadow) and optional counterweight
  void craftHand(float cx, float cy, float deg, float width, float len, Color c, float backLen = 0.0F) {
    const float a = deg * PI / 180;
    const float dx = std::sin(a), dy = -std::cos(a);
    const float x0 = cx - dx * backLen, y0 = cy - dy * backLen;
    const float x1 = cx + dx * len, y1 = cy + dy * len;
    // Soft contact shadow projected onto the dial down-right
    segment(x0 + 2.2F, y0 + 3.0F, x1 + 2.2F, y1 + 3.0F, width + 1.2F, Color{0, 0, 0, 0.44F}, true);
    // Main metallic hand body
    segment(x0, y0, x1, y1, width, c, true);
    // Subtle specular ridge shifted slightly toward top-left key light
    if (width >= 3.5F) {
      segment(x0 - 0.5F, y0 - 0.6F, x1 - 0.5F, y1 - 0.6F, width * 0.28F, Color{1, 1, 1, 0.32F}, true);
    }
  }
  // text with tight directional contact shadow matching top-left key light
  void shadowText(const std::string& t, const TextStyle& s, float x, float y, Color c, float opacity = 1, float sy = 1) {
    const float off = std::clamp(s.size * 0.025F, 1.2F, 2.4F);
    const float bl = std::clamp(s.size * 0.045F, 1.6F, 3.2F);
    text(t, s, x + off * 0.85F, y + off, Color{0, 0, 0, 0.56F}, opacity, sy, bl);
    text(t, s, x, y, c, opacity, sy, 0);
  }
};

// ── the faces ───────────────────────────────────────────────────────────────

// digital: big tabular mono time; seconds and AM/PM stacked small to the right
static void faceDigital(FaceBuilder& b, const Parts& t) {
  const float px = 88;
  auto big = b.st(MONO, px, 700);
  const std::string sep = b.colon();
  auto s1 = b.size(t.hh, big), s2 = sep.empty() ? Canvas::Size{} : b.size(sep, big), s3 = b.size(t.mm, big);
  float x = 0;
  b.text(t.hh, big, x, 0, b.ink);
  x += s1.w;
  if (!sep.empty()) {
    b.text(sep, big, x, 0, b.accent);
    x += s2.w;
  }
  b.text(t.mm, big, x, 0, b.ink);
  x += s3.w;
  const float hmH = s1.h;
  const bool side = b.cfg.seconds || !b.cfg.clock24;
  float right = x;
  if (side) {
    x += 14;
    auto ss = b.st(MONO, std::round(px * 0.3F), 600), ap = b.st(MONO, std::round(px * 0.24F), 600, 1);
    std::vector<std::pair<std::string, TextStyle>> col;
    std::vector<Color> cols;
    if (b.cfg.seconds) col.push_back({t.ss, ss}), cols.push_back(b.accent);
    if (!b.cfg.clock24) col.push_back({t.ampm, ap}), cols.push_back(b.inkDim);
    float colH = 0, colW = 0;
    for (auto& [s, st] : col) {
      auto z = b.size(s, st);
      colH += z.h;
      colW = std::max(colW, z.w);
    }
    const float rowGap = 4.0F * static_cast<float>(b.cfg.lineSpacing);
    colH += rowGap * (col.size() - 1);
    float y = (hmH - colH) / 2;
    const std::string al = b.resolvedAlign("left");
    for (size_t i = 0; i < col.size(); ++i) {
      auto z = b.size(col[i].first, col[i].second);
      b.text(col[i].first, col[i].second, x + FaceBuilder::alignX(colW, z.w, al), y, cols[i]);
      y += z.h + rowGap;
    }
    right = x + colW;
  }
  b.sc.w = right;
  b.sc.h = hmH;
}

// minimal: thin airy time, wide tracking, a short accent rule, a quiet caption
static void faceMinimal(FaceBuilder& b, const Parts& t) {
  const float px = 82;
  auto ts = b.st(FONT, px, 300, 2);
  const std::string time = t.hh + b.colon() + t.mm;
  auto sz = b.size(time, ts);
  const float ls = static_cast<float>(b.cfg.lineSpacing);
  const float ruleW = std::round(sz.w * 0.34F);
  const float ruleH = std::max(2.0F, 3.0F);
  std::string caption = (b.cfg.seconds ? t.ss : "") + ((b.cfg.seconds && !b.cfg.clock24) ? "  " : "") +
                        (!b.cfg.clock24 ? std::string(t.ampm == "AM" ? "am" : "pm") : "");
  auto cs = b.st(FONT, std::round(px * 0.22F), 500, 3);
  const Canvas::Size c = caption.empty() ? Canvas::Size{} : b.size(caption, cs);
  const float w = std::max({sz.w, ruleW, c.w});
  const std::string al = b.resolvedAlign("left");
  b.text(time, ts, FaceBuilder::alignX(w, sz.w, al), 0, b.ink);
  float y = sz.h + 10 * ls;
  const float rx = FaceBuilder::alignX(w, ruleW, al);
  b.rect(rx + 1.2F, y + 1.6F, ruleW, ruleH, ruleH / 2, Color{0, 0, 0, 0.45F});
  b.rect(rx, y, ruleW, ruleH, ruleH / 2, b.accent);
  b.rect(rx + 1.0F, y + 0.4F, ruleW - 2.0F, 1.0F, 0.5F, Color{1, 1, 1, 0.35F});
  y += ruleH;
  if (!caption.empty()) {
    y += 10 * ls;
    b.text(caption, cs, FaceBuilder::alignX(w, c.w, al), y, b.inkSoft);
    y += c.h;
  }
  b.sc.w = w;
  b.sc.h = y;
}

// analog: precision dark-slate Swiss watch dial with chamfered steel bezel,
// 60-minute chapter ticks, ivory batons, cast-shadow horological hands & jeweled hub
static void faceAnalog(FaceBuilder& b, const Parts& t) {
  const float dia = 232, c = dia * 0.5F;
  const Color ivory{0.957F, 0.945F, 0.918F, 1.0F};
  const Color tickDim{0.784F, 0.769F, 0.863F, 0.62F};
  const Color goldMix = b.accent.mix(Color{0.86F, 0.78F, 0.60F, 1.0F}, 0.35F);

  // 60 fine minute chapter ticks + 12 crisp baton indices (quarters sculpted)
  for (int i = 0; i < 60; ++i) {
    const float a = static_cast<float>(i) * 6.0F * PI / 180.0F;
    const float dx = std::sin(a), dy = -std::cos(a);
    const bool hour = (i % 5) == 0;
    const bool quarter = (i % 15) == 0;
    if (hour) {
      const float rOut = c - 15.0F;
      const float rIn = c - (quarter ? 30.0F : 24.5F);
      const float w = quarter ? 4.2F : 2.6F;
      b.segment(c + dx * rOut + 1.0F, c + dy * rOut + 1.4F, c + dx * rIn + 1.0F, c + dy * rIn + 1.4F,
                w, Color{0, 0, 0, 0.42F}, true);
      b.segment(c + dx * rOut, c + dy * rOut, c + dx * rIn, c + dy * rIn, w, quarter ? ivory : goldMix, true);
    } else {
      const float rOut = c - 15.0F, rIn = c - 19.5F;
      b.segment(c + dx * rOut, c + dy * rOut, c + dx * rIn, c + dy * rIn, 1.1F, tickDim, false);
    }
  }
  // Horological hands with cast drop shadows & counterweights
  b.craftHand(c, c, t.hourAngle, 6.8F, dia * 0.25F, ivory, dia * 0.06F);
  b.craftHand(c, c, t.minuteAngle, 4.6F, dia * 0.36F, ivory, dia * 0.08F);
  b.craftHand(c, c, t.secondAngle, 2.0F, dia * 0.39F, b.accent, dia * 0.11F);
  // Jeweled central pinion cap
  b.circle(c + 1.2F, c + 1.8F, 7.2F, Color{0, 0, 0, 0.48F});
  b.circle(c, c, 6.8F, b.accent, 1.8F, ivory);
  b.circle(c - 1.4F, c - 1.6F, 2.0F, Color{1, 1, 1, 0.55F});
  b.sc.w = dia;
  b.sc.h = dia;
}

// rings: precision anodized chronometer housing with 3 recessed concentric groove tracks
static void faceRings(FaceBuilder& b, const Parts& t, const NoctaliaState& noct) {
  const float w = 232, cx = w / 2;
  const float lineW = w * 0.048F, gap = lineW * 1.72F, r0 = w / 2 - lineW * 0.7F - 10.0F;
  const float radii[3] = {r0 - 2 * gap, r0 - gap, r0};
  const float fr[3] = {((t.hours % 12) + t.minutes / 60.0F) / 12.0F, (t.minutes + t.seconds / 60.0F) / 60.0F,
                       t.seconds / 60.0F};
  Color cols[3];
  if (b.cfg.accent == "brand") {
    for (int i = 0; i < 3; ++i) cols[i] = Color::fromHex("#e2342a").mix(Color{1, 1, 1, 1}, i * 0.14F);
  } else if (b.cfg.accent == "mono") {
    for (int i = 0; i < 3; ++i) cols[i] = withAlpha(b.ink, 0.55F + i * 0.22F);
  } else {
    const Color p = b.accent, ter = noct.color("tertiary", p), sec = noct.color("secondary", p);
    cols[0] = ter;
    cols[1] = sec.mix(p, 0.5F);
    cols[2] = p;
  }
  for (int i = 0; i < 3; ++i) {
    if (fr[i] > 0.0001F) {
      b.arc(cx, cx, radii[i], lineW, 0, fr[i] * 2 * PI, cols[i], true);
      // Subtle specular tip highlight at leading head of each chronometer arc
      const float aEnd = fr[i] * 2 * PI;
      const float hx = cx + std::sin(aEnd) * radii[i], hy = cx - std::cos(aEnd) * radii[i];
      b.circle(hx - 0.6F, hy - 0.6F, lineW * 0.22F, Color{1, 1, 1, 0.52F});
    }
  }
  const Color ivory{0.957F, 0.945F, 0.918F, 1.0F};
  const Color softInk{0.784F, 0.769F, 0.863F, 1.0F};
  auto ts = b.st(MONO, std::round(w * 0.145F), 700);
  const std::string time = t.hh + b.colon() + t.mm;
  auto sz = b.size(time, ts);
  float total = sz.h;
  TextStyle as = b.st(MONO, std::round(w * 0.062F), 600, 2);
  Canvas::Size az;
  if (!b.cfg.clock24) {
    az = b.size(t.ampm, as);
    total += az.h;
  }
  float y = cx - total / 2;
  b.shadowText(time, ts, cx - sz.w / 2, y, ivory);
  if (!b.cfg.clock24) b.text(t.ampm, as, cx - az.w / 2, y + sz.h, softInk);
  b.sc.w = w;
  b.sc.h = w;
}

// flip: mechanical split-flap cards rendered via 3D split-flap shader with hinge pins
static void faceFlip(FaceBuilder& b, const Parts& t, const std::vector<std::pair<std::string, float>>& cards, double now) {
  const auto els = clockElements(b.opts(), *clockStructure("flip"));
  const ClockElement& cardEl = *FaceBuilder::find(els, "cards");
  const ClockElement& digitEl = *FaceBuilder::find(els, "digits");
  const ClockElement& colonEl = *FaceBuilder::find(els, "colon");
  const float ch = 104 * cardEl.scale, cw = std::round(ch * 0.72F), gap = 7 * cardEl.scale;
  const Color card = b.colorOf(cardEl.color);
  const float radius = std::round(ch * static_cast<float>(std::clamp(b.number("flip_radius", 0.16), 0.0, 0.5)));
  b.sc.flipColor = card;
  auto ds = b.st(digitEl);
  ds.size = std::round(ch * 0.64F) * digitEl.scale;
  auto cs = b.st(colonEl);
  cs.size = std::round(ch * 0.5F) * colonEl.scale;
  const std::string sep = b.colon();
  const Color digitC = b.colorOf(digitEl.color), colonC = b.colorOf(colonEl.color);
  float x = 0;
  auto drawCard = [&](size_t i) {
    const float sy = cards[i].second;
    const float h = std::max(1.0F, ch * sy);
    if (cardEl.show) {
      b.sc.flipCards.push_back({x, (ch - h) * 0.5F, cw, h, radius * std::min(1.0F, sy * 1.4F)});
    }
    if (digitEl.show) {
      auto d = b.size(cards[i].first, ds);
      // Tight contact shadow under split-flap printed numeral
      b.text(cards[i].first, ds, x + (cw - d.w) / 2 + 1.2F, (ch - d.h) / 2 + 1.6F, Color{0, 0, 0, 0.45F}, 1, sy, 1.5F);
      b.text(cards[i].first, ds, x + (cw - d.w) / 2, (ch - d.h) / 2, digitC, 1, sy);
    }
    // Mechanical equatorial fold shadow & specular lower-lip glint over the numeral
    if (cardEl.show) {
      b.rect(x + 1.0F, ch * 0.5F - 1.4F, cw - 2.0F, 2.8F, 0, Color{0, 0, 0, 0.78F});
      b.rect(x + 3.0F, ch * 0.5F + 1.4F, cw - 6.0F, 1.0F, 0, Color{1, 1, 1, 0.14F});
      // Left & right metallic split-flap hinge lugs
      b.rect(x - 0.5F, ch * 0.5F - 5.0F, 3.6F, 10.0F, 1.2F, Color{0.32F, 0.33F, 0.38F, 0.95F}, 0.7F, Color{0.75F, 0.76F, 0.82F, 0.45F});
      b.rect(x + cw - 3.1F, ch * 0.5F - 5.0F, 3.6F, 10.0F, 1.2F, Color{0.32F, 0.33F, 0.38F, 0.95F}, 0.7F, Color{0.75F, 0.76F, 0.82F, 0.45F});
    }
    x += cw + gap;
  };
  auto colon = [&](float opacity) {
    if (!colonEl.show || sep.empty()) return;
    auto z = b.size(sep, cs);
    b.shadowText(sep, cs, x, (ch - z.h) / 2, colonC, opacity);
    x += z.w + gap;
  };
  const float pulse = b.flag("flip_pulse", true)
                          ? 0.65F + 0.35F * static_cast<float>(std::cos(std::fmod(now, 1.24) / 1.24 * 2 * std::numbers::pi))
                          : 1.0F;
  drawCard(0);
  drawCard(1);
  colon(pulse);
  drawCard(2);
  drawCard(3);
  if (b.cfg.seconds) {
    colon(1);
    drawCard(4);
    drawCard(5);
  }
  (void)t;
  b.sc.w = x - gap;
  b.sc.h = ch;
}

// big hour: a giant hour; minute over hollow second at its right; weekday/day
// and the hollow month down its left
static void faceBigHour(FaceBuilder& b, const Parts& t) {
  auto wdS = b.st(INTER, 33, 700, 2);
  auto moS = b.st(INTER, 74, 900, 1, 2.0F);
  auto hhS = b.st(INTER, 300, 900, -8);
  auto mmS = b.st(INTER, 116, 900, -4);
  auto ssS = b.st(INTER, 116, 900, 0, 2.6F);
  const std::string wd = upper(t.weekdayShort + ", " + pad2(t.mday)), mo = upper(t.month);
  auto wdZ = b.size(wd, wdS), moZ = b.size(mo, moS), hhZ = b.size(t.hh, hhS), mmZ = b.size(t.mm, mmS);
  auto ssZ = b.size(t.ss, ssS);
  const float leftW = std::max(wdZ.w, moZ.w), leftH = wdZ.h + 2 + moZ.h + 2 + 30;
  const float rightH = mmZ.h + (b.cfg.seconds ? ssZ.h : 0), rightW = std::max(mmZ.w, b.cfg.seconds ? ssZ.w : 0.0F);
  const float H = std::max({hhZ.h, leftH, rightH});
  // left column hangs from the row's bottom
  const std::string al = b.resolvedAlign("left");
  float y = H - leftH;
  b.text(wd, wdS, FaceBuilder::alignX(leftW, wdZ.w, al), y, b.ink);
  b.text(mo, moS, FaceBuilder::alignX(leftW, moZ.w, al), y + wdZ.h + 2, b.ink);
  float x = leftW + 22;
  b.text(t.hh, hhS, x, (H - hhZ.h) / 2, b.ink);
  x += hhZ.w + 22;
  y = (H - rightH) / 2;
  b.text(t.mm, mmS, x + FaceBuilder::alignX(rightW, mmZ.w, al), y, b.ink);
  if (b.cfg.seconds) b.text(t.ss, ssS, x + FaceBuilder::alignX(rightW, ssZ.w, al), y + mmZ.h, b.ink);
  b.sc.w = x + rightW;
  b.sc.h = H;
}

// metal: a heavy condensed time over one line of details (AM/PM, weekday,
// date, weather), each piece its own element, joined by a separator
static void faceMetal(FaceBuilder& b, const Parts& t, bool es) {
  const auto els = clockElements(b.opts(), *clockStructure("metal"));
  const std::string sepName = b.option("metal_separator", "bar");
  const std::string sep = sepName == "dot" ? "  ·  " : sepName == "slash" ? "  /  " : sepName == "dash" ? "  —  "
                        : sepName == "space" ? "     " : "  |  ";
  struct Piece {
    std::string text;
    TextStyle style;
    Color color;
  };
  std::vector<std::vector<Piece>> lines;  // the time is a line of its own; details gather between
  bool lastWasTime = true;
  const std::string csep = b.colon();
  for (const auto& e : els) {
    if (!e.show) continue;
    const std::string_view id = e.spec->id;
    std::string text;
    if (id == "time") text = t.hh + csep + t.mm + (b.cfg.seconds ? csep + t.ss : "");
    else if (id == "ampm") text = b.cfg.clock24 ? "" : t.ampm;
    else if (id == "weekday") text = t.weekday;
    else if (id == "date") text = std::to_string(t.mday) + " " + t.month;
    else if (id == "weather" && b.cfg.weather) text = weatherClause(es, b.cfg.fahrenheit);
    if (text.empty()) continue;
    if (e.upper) text = upper(text);
    Piece piece{text, b.st(e), b.colorOf(e.color)};
    if (id == "time") {
      lines.push_back({piece});
      lastWasTime = true;
    } else {
      if (lastWasTime) lines.emplace_back();
      lines.back().push_back(piece);
      lastWasTime = false;
    }
  }
  struct MeasuredLine {
    float w = 0, h = 0;
  };
  std::vector<MeasuredLine> dims(lines.size());
  float maxW = 0;
  for (size_t li = 0; li < lines.size(); ++li) {
    float x = 0, h = 0;
    for (size_t i = 0; i < lines[li].size(); ++i) {
      if (i > 0) x += b.size(sep, lines[li][i].style).w;
      auto z = b.size(lines[li][i].text, lines[li][i].style);
      x += z.w;
      h = std::max(h, z.h);
    }
    dims[li] = {x, h};
    maxW = std::max(maxW, x);
  }
  const std::string al = b.resolvedAlign("left");
  float y = 0;
  bool first = true;
  const float ls = static_cast<float>(b.cfg.lineSpacing);
  for (size_t li = 0; li < lines.size(); ++li) {
    if (!first) y += 12 * ls;
    first = false;
    float x = FaceBuilder::alignX(maxW, dims[li].w, al);
    for (size_t i = 0; i < lines[li].size(); ++i) {
      if (i > 0) {
        auto z = b.size(sep, lines[li][i].style);
        b.text(sep, lines[li][i].style, x, y, lines[li][i].color);
        x += z.w;
      }
      auto z = b.size(lines[li][i].text, lines[li][i].style);
      b.text(lines[li][i].text, lines[li][i].style, x, y, lines[li][i].color);
      x += z.w;
    }
    y += dims[li].h;
  }
  b.sc.w = maxW;
  b.sc.h = y;
}

// stacked (the Modern Clock plugin): a big weekday, the date and the time,
// one per line
static void faceStacked(FaceBuilder& b, const Parts& t, bool es) {
  const auto els = clockElements(b.opts(), *clockStructure("stacked"));
  const std::string align = b.resolvedAlign(b.option("stacked_align", "center"));
  const std::string fmt = b.option("stacked_date_format", "long");
  const float gap = static_cast<float>(b.number("stacked_gap", 5)) * static_cast<float>(b.cfg.lineSpacing);
  auto lower = [](const std::string& s) {
    gchar* l = g_utf8_strdown(s.c_str(), -1);
    std::string out(l);
    g_free(l);
    return out;
  };
  struct Line {
    std::string text;
    TextStyle style;
    Color color;
    float w, h;
  };
  std::vector<Line> lines;
  const std::string csep = b.colon();
  for (const auto& e : els) {
    if (!e.show) continue;
    const std::string_view id = e.spec->id;
    std::string text;
    if (id == "day") text = t.weekday;
    else if (id == "time") text = t.hh + csep + t.mm + (b.cfg.seconds ? csep + t.ss : "") + (b.cfg.clock24 ? "" : " " + t.ampm);
    else if (fmt == "numeric") text = es ? std::format("{:02d}/{:02d}/{}", t.mday, t.mon + 1, t.year) : std::format("{:02d}/{:02d}/{}", t.mon + 1, t.mday, t.year);
    else if (fmt == "short") text = es ? std::format("{} {}", t.mday, lower(t.monthShort)) : std::format("{} {}", t.monthShort, t.mday);
    else text = es ? std::format("{} de {}, {}", t.mday, lower(t.month), t.year) : std::format("{} {}, {}", t.month, t.mday, t.year);
    if (e.upper) text = upper(text);
    auto st = b.st(e);
    auto z = b.size(text, st);
    lines.push_back({text, st, b.colorOf(e.color), z.w, z.h});
  }
  float W = 0;
  for (const auto& l : lines) W = std::max(W, l.w);
  float y = 0;
  for (size_t i = 0; i < lines.size(); ++i) {
    if (i > 0) y += gap;
    const auto& l = lines[i];
    const float x = align == "left" ? 0 : align == "right" ? W - l.w : (W - l.w) / 2;
    b.text(l.text, l.style, x, y, l.color);
    y += l.h;
  }
  b.sc.w = W;
  b.sc.h = y;
}

// good night (the card): a greeting card; the weekday in the angular faux-kana
// alphabet, or in a font. An editable structure: every element's font, size,
// colour, case and place come from clockparts (defaults = Ryoku's design).
static void faceGoodNight(FaceBuilder& b, const Parts& t, bool es) {
  const float ls = static_cast<float>(b.cfg.lineSpacing);
  const float W0 = 431, H0 = 765, pad = 120, gap = 26 * ls;
  const auto elements = clockElements(b.opts(), *clockStructure("goodnight"));
  // a font chosen for the weekday means it is set in that font, unless the
  // drawn strokes were asked for explicitly
  const bool dayFont = !b.option("goodnight_day_font", "").empty();
  const bool glyphDay = b.option("goodnight_day_style", dayFont ? "font" : "strokes") != "font";
  auto [good, part] = greeting(t.hours, es);
  auto cased = [](const ClockElement& e, const std::string& s) { return e.upper ? upper(s) : s; };
  const std::string csep = b.colon();
  const std::string timeStr = t.hh + csep + t.mm + (b.cfg.seconds ? csep + t.ss : "") + (b.cfg.clock24 ? "" : " " + t.ampm);
  // measure first: the card widens for bigger fonts
  float maxW = 0;
  for (const auto& e : elements) {
    if (!e.show) continue;
    if (e.spec->kind == ClockElementSpec::Text) {
      auto s = b.st(e);
      if (std::string_view(e.spec->id) == "greeting") {
        maxW = std::max({maxW, b.size(cased(e, good), s).w, b.size(cased(e, part), s).w});
      } else if (std::string_view(e.spec->id) == "date") {
        maxW = std::max(maxW, b.size(cased(e, pad2(t.mday) + " " + t.month), s).w);
      } else {
        maxW = std::max(maxW, b.size(cased(e, timeStr), s).w);
      }
    }
  }
  const float W = std::max(W0, maxW + 40);
  const std::string al = b.resolvedAlign("center");
  auto xFor = [&](float itemW) {
    if (al == "left") return 20.0F;
    if (al == "right") return W - 20.0F - itemW;
    return (W - itemW) * 0.5F;
  };
  float y = pad;
  bool first = true;
  for (const auto& e : elements) {
    if (!e.show) continue;
    if (!first) y += gap;
    first = false;
    const Color c = b.colorOf(e.color);
    const std::string_view id = e.spec->id;
    if (e.spec->kind == ClockElementSpec::Rule) {
      const float len = e.spec->size * e.scale;
      b.rect(xFor(e.thickness), y, e.thickness, len, 0, withAlpha(c, 0.85F));
      y += len;
    } else if (id == "greeting") {
      auto s = b.st(e);
      bool firstLine = true;
      for (const std::string& word : {cased(e, good), cased(e, part)}) {
        if (!firstLine) y += 12 * ls;
        firstLine = false;
        auto z = b.size(word, s);
        b.text(word, s, xFor(z.w), y, c);
        y += z.h;
      }
    } else if (id == "day") {
      // a font has accents; the drawn alphabet does not
      const std::string wk = e.upper ? upper(t.weekdayShort) : t.weekdayShort;
      const std::string glyphsText = upper(stripAccents(t.weekdayShort));
      if (glyphDay && !glyphsText.empty()) {
        const float cell = e.spec->size * e.scale, dgap = e.spacing, lw = 11 * e.scale * (e.weight / 700.0F);
        const float kw = glyphsText.size() * cell + (glyphsText.size() - 1) * dgap;
        float kx = xFor(kw);
        const auto& glyphs = kanaGlyphs();
        for (char ch : glyphsText) {
          auto it = glyphs.find(ch);
          if (it != glyphs.end())
            for (const Stroke& st : it->second)
              for (size_t i = 1; i < st.size(); ++i)
                b.segment(kx + st[i - 1][0] * cell, y + 6 + st[i - 1][1] * cell, kx + st[i][0] * cell, y + 6 + st[i][1] * cell, lw,
                          c, false);
          kx += cell + dgap;
        }
        y += cell + 12;
      } else {
        // the weekday set in a font, sized to match the drawn one
        auto s = b.st(e);
        s.size = e.spec->size * e.scale * 1.15F;
        s.letterSpacing = e.spacing * 0.5F + static_cast<float>(b.cfg.letterSpacing);
        auto z = b.size(wk, s);
        b.text(wk, s, xFor(z.w), y, c);
        y += z.h;
      }
    } else if (id == "date") {
      const std::string date = cased(e, pad2(t.mday) + " " + t.month);
      auto s = b.st(e);
      auto z = b.size(date, s);
      b.text(date, s, xFor(z.w), y, c);
      y += z.h;
    } else if (id == "time") {
      const std::string time = cased(e, timeStr);
      auto s = b.st(e);
      auto z = b.size(time, s);
      b.text(time, s, xFor(z.w), y, c);
      y += z.h;
    }
  }
  b.sc.w = W;
  b.sc.h = std::max(H0, y + pad);
}

// grand: one giant time in the display serif; accent colon
static void faceGrand(FaceBuilder& b, const Parts& t) {
  const float px = 168;
  auto big = b.st(DISPLAY, px, 500);
  const std::string sep = b.colon();
  auto s1 = b.size(t.hh, big), s2 = sep.empty() ? Canvas::Size{} : b.size(sep, big), s3 = b.size(t.mm, big);
  b.text(t.hh, big, 0, 0, b.ink);
  if (!sep.empty()) b.text(sep, big, s1.w, 0, b.accent);
  b.text(t.mm, big, s1.w + s2.w, 0, b.ink);
  float right = s1.w + s2.w + s3.w;
  if (b.cfg.seconds || !b.cfg.clock24) {
    const float x = right + 24;
    auto ss = b.st(FONT, std::round(px * 0.23F), 600), ap = b.st(FONT, std::round(px * 0.14F), 600, 3);
    const Canvas::Size ssZ = b.cfg.seconds ? b.size(t.ss, ss) : Canvas::Size{};
    const Canvas::Size apZ = !b.cfg.clock24 ? b.size(t.ampm, ap) : Canvas::Size{};
    float colH = ssZ.h + apZ.h + ((b.cfg.seconds && !b.cfg.clock24) ? 6.0F : 0.0F);
    float colW = std::max(ssZ.w, apZ.w);
    const std::string al = b.resolvedAlign("left");
    float y = (s1.h - colH) / 2;
    if (b.cfg.seconds) {
      b.text(t.ss, ss, x + FaceBuilder::alignX(colW, ssZ.w, al), y, b.accent);
      y += ssZ.h + 6;
    }
    if (!b.cfg.clock24) b.text(t.ampm, ap, x + FaceBuilder::alignX(colW, apZ.w, al), y, b.inkDim);
    right = x + colW;
  }
  b.sc.w = right;
  b.sc.h = s1.h;
}

// column: the hour stacked over the minute, huge and tight; accent minute
static void faceColumn(FaceBuilder& b, const Parts& t) {
  const auto els = clockElements(b.opts(), *clockStructure("column"));
  const ClockElement* hoursEl = FaceBuilder::find(els, "hours");
  const float px = hoursEl->spec->size * hoursEl->scale;
  const float step = std::round(static_cast<float>(b.number("column_leading", -0.2)) * px);
  const std::string align = b.resolvedAlign(b.option("column_align", "left"));
  struct Run {
    std::string text;
    TextStyle style;
    Color color;
    float x, w;
  };
  struct Row {
    std::vector<Run> runs;
    float y, w, h;
  };
  std::vector<Row> rows;
  float y = 0;
  for (const auto& e : els) {
    if (!e.show) continue;
    const std::string_view id = e.spec->id;
    Row row;
    const Color c = b.colorOf(e.color);
    auto st = b.st(e);
    if (id == "extra") {
      if (!b.cfg.seconds && b.cfg.clock24) continue;
      auto ap = b.st(e.family.c_str(), e.spec->size * e.scale, e.weight, e.spacing + 2);
      float x = 0, h = 0;
      if (b.cfg.seconds) {
        auto z = b.size(t.ss, st);
        row.runs.push_back({t.ss, st, c, x, z.w});
        x += z.w + 8;
        h = z.h;
      }
      if (!b.cfg.clock24) {
        auto z = b.size(t.ampm, ap);
        row.runs.push_back({t.ampm, ap, c, x, z.w});
        x += z.w;
        h = std::max(h, z.h);
      }
      row.w = x;
      row.h = h;
      if (!rows.empty()) y += std::round(0.1F * px) + step;
    } else {
      const std::string text = id == "hours" ? t.hh : t.mm;
      auto z = b.size(text, st);
      row.runs.push_back({text, st, c, 0, z.w});
      row.w = z.w;
      row.h = z.h;
      if (!rows.empty()) y += step;
    }
    row.y = y;
    y += row.h;
    rows.push_back(std::move(row));
  }
  float W = 0;
  for (const auto& r : rows) W = std::max(W, r.w);
  for (const auto& r : rows) {
    const float ox = align == "right" ? W - r.w : align == "center" ? (W - r.w) / 2 : 0;
    for (const auto& run : r.runs) b.text(run.text, run.style, ox + run.x, r.y, run.color);
  }
  b.sc.w = W;
  b.sc.h = y;
}

// outline: giant hollow-stroked numerals and a filled accent colon
static void faceOutline(FaceBuilder& b, const Parts& t) {
  const float px = 190;
  auto hollow = b.st(FONT, px, 700, 0, 3), solid = b.st(FONT, px, 700);
  const std::string sep = b.colon();
  auto s1 = b.size(t.hh, hollow), s2 = sep.empty() ? Canvas::Size{} : b.size(sep, solid), s3 = b.size(t.mm, hollow);
  const float H = std::max({s1.h, s2.h, s3.h});
  float x = 0;
  b.text(t.hh, hollow, x, (H - s1.h) / 2, b.ink);
  x += s1.w + 6;
  if (!sep.empty()) {
    b.text(sep, solid, x, (H - s2.h) / 2, b.accent);
    x += s2.w + 6;
  }
  b.text(t.mm, hollow, x, (H - s3.h) / 2, b.ink);
  b.sc.w = x + s3.w;
  b.sc.h = H;
}

// banner: one wide line "hh:mm AP – MM/DD" with a soft adaptive halo
static void faceBanner(FaceBuilder& b, const Parts& t) {
  const float px = 150, track = std::round(px * -0.01F);
  auto big = b.st(FONT, px, 700, track), dash = b.st(FONT, px, 700), ap = b.st(FONT, std::round(px * 0.24F), 600, 2);
  const std::string md = pad2(t.mon + 1) + "/" + pad2(t.mday);
  // halo colour: dark behind light ink, light behind dark ink
  const float lum = 0.2126F * b.ink.r + 0.7152F * b.ink.g + 0.0722F * b.ink.b;
  const Color halo = lum > 0.5F ? Color{0, 0, 0, 0.55F} : Color{1, 1, 1, 0.6F};
  const float blur = px * 0.07F;
  auto both = [&](const std::string& s, const TextStyle& st, float x, float y, Color c) {
    b.text(s, st, x, y, halo, 1, 1, blur);
    b.text(s, st, x, y, c);
  };
  const std::string sep = b.colon();
  auto s1 = b.size(t.hh, big), s2 = sep.empty() ? Canvas::Size{} : b.size(sep, big), s3 = b.size(t.mm, big);
  const float hmH = s1.h;
  float x = 0;
  both(t.hh, big, x, 0, b.ink);
  x += s1.w;
  if (!sep.empty()) {
    both(sep, big, x, 0, b.accent);
    x += s2.w;
  }
  both(t.mm, big, x, 0, b.ink);
  x += s3.w + px * 0.16F;
  if (!b.cfg.clock24) {
    auto a = b.size(t.ampm, ap);
    both(t.ampm, ap, x, hmH - px * 0.14F - a.h, b.inkDim);
    x += a.w + px * 0.16F;
  }
  auto dz = b.size("–", dash);
  both("–", dash, x, (hmH - dz.h) / 2, b.inkDim);
  x += dz.w + px * 0.16F;
  auto mz = b.size(md, big);
  both(md, big, x, (hmH - mz.h) / 2, b.ink);
  x += mz.w;
  b.sc.w = x;
  b.sc.h = hmH;
}

// ── dedicated cultural faces ────────────────────────────────────────────────

static int ornamentDetailLvl(const std::string& d) {
  if (d == "minimal") return 0;
  if (d == "ornate") return 2;
  return 1;
}

// Helper: centered HH:MM with accent colon, directional contact shadow & optional seconds / AM-PM row
static void drawCenteredTime(FaceBuilder& b, const Parts& t, float cx, float cy, const char* family,
                             float px, int weight, float tracking, bool stackSub = true, bool craftPalette = false) {
  const Color primary = craftPalette ? Color{0.957F, 0.945F, 0.918F, 1.0F} : b.ink;  // #f4f1ea (AAA on lacquer)
  const Color goldMix = craftPalette ? b.accent.mix(Color{0.86F, 0.78F, 0.60F, 1.0F}, 0.35F) : b.accent;
  const Color subCol = craftPalette ? goldMix : b.inkDim;
  auto big = b.st(family, px, weight, tracking);
  const std::string sep = b.colon();
  auto s1 = b.size(t.hh, big), s2 = sep.empty() ? Canvas::Size{} : b.size(sep, big), s3 = b.size(t.mm, big);
  const float hmW = s1.w + s2.w + s3.w;
  const float hmH = s1.h;
  const bool hasSub = b.cfg.seconds || !b.cfg.clock24;
  std::string sub;
  if (b.cfg.seconds) sub += t.ss;
  if (b.cfg.seconds && !b.cfg.clock24) sub += " · ";
  if (!b.cfg.clock24) sub += t.ampm;
  auto subS = b.st(MONO, std::round(px * 0.24F), 600, 2.5F);
  const Canvas::Size subZ = hasSub ? b.size(sub, subS) : Canvas::Size{};

  const float ls = static_cast<float>(b.cfg.lineSpacing);
  const std::string al = b.resolvedAlign("center");
  auto put = [&](const std::string& txt, const TextStyle& st, float x, float y, Color c) {
    if (craftPalette) b.shadowText(txt, st, x, y, c);
    else b.text(txt, st, x, y, c);
  };
  if (stackSub || !hasSub) {
    const float subGap = 6.0F * ls;
    const float totalH = hmH + (hasSub ? subGap + subZ.h : 0.0F);
    const float y0 = cy - totalH * 0.5F;
    const float x0 = cx - hmW * 0.5F;
    put(t.hh, big, x0, y0, primary);
    if (!sep.empty()) put(sep, big, x0 + s1.w, y0, goldMix);
    put(t.mm, big, x0 + s1.w + s2.w, y0, primary);
    if (hasSub) put(sub, subS, x0 + FaceBuilder::alignX(hmW, subZ.w, al), y0 + hmH + subGap, subCol);
  } else {
    const float totalW = hmW + 12.0F + subZ.w;
    const float x0 = cx - totalW * 0.5F;
    const float y0 = cy - hmH * 0.5F;
    put(t.hh, big, x0, y0, primary);
    if (!sep.empty()) put(sep, big, x0 + s1.w, y0, goldMix);
    put(t.mm, big, x0 + s1.w + s2.w, y0, primary);
    put(sub, subS, x0 + hmW + 12.0F, cy - subZ.h * 0.5F, subCol);
  }
}

// chinese: imperial cinnabar-ebony lacquer plaque (shader body) with sculpted
// gilt huiwen fretwork corners, binglie lattice rails, ruyi bosses & vermilion seal
static void faceChinese(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 428, H = 252, m = 14, cx = W * 0.5F, cy = H * 0.5F;
  const float cs = lvl == 0 ? 28.0F : lvl == 1 ? 38.0F : 46.0F;
  const Color ivory{0.957F, 0.945F, 0.918F, 1.0F};
  const Color softInk{0.784F, 0.769F, 0.863F, 1.0F};
  const Color gold = b.accent.mix(Color{0.88F, 0.78F, 0.54F, 1.0F}, 0.48F);
  const Color bronzeDark{0.18F, 0.11F, 0.10F, 0.96F};
  const Color shC{0, 0, 0, 0.45F};

  // Sculpted stepped huiwen bronze-gilt corner brackets (shadow + dark bronze + bright gilt)
  for (int sx : {-1, 1}) {
    for (int sy : {-1, 1}) {
      const float kx = sx < 0 ? m : W - m;
      const float ky = sy < 0 ? m : H - m;
      const float dx = static_cast<float>(-sx), dy = static_cast<float>(-sy);
      clock_art::chineseCorner(b.sc.items, kx + 1.5F, ky + 2.0F, dx, dy, cs, 3.0F, shC, lvl);
      clock_art::chineseCorner(b.sc.items, kx, ky, dx, dy, cs, 2.8F, gold, lvl);
    }
  }

  if (lvl >= 1) {
    // Side binglie carved timber lattice rails with beveled diamond bosses
    for (float lx : {m + 24.0F, W - m - 24.0F}) {
      b.segment(lx + 1.2F, m + 42, lx + 1.2F, H - m - 42, 2.2F, shC, false);
      b.segment(lx, m + 42, lx, H - m - 42, 1.6F, withAlpha(gold, 0.62F), false);
      b.rect(lx - 4.5F + 1.2F, cy - 18.0F + 1.8F, 9.0F, 36.0F, 2.0F, shC);
      b.rect(lx - 4.5F, cy - 18.0F, 9.0F, 36.0F, 2.0F, bronzeDark, 1.4F, gold);
      b.circle(lx, cy, 2.0F, ivory);
    }
    // Sculpted ruyi cloud-scepter medallions crowning top & bottom center
    for (float ky : {m + 1.0F, H - m - 1.0F}) {
      b.rect(cx - 24.0F + 1.5F, ky - 5.5F + 2.0F, 48.0F, 11.0F, 5.5F, shC);
      b.rect(cx - 24.0F, ky - 5.5F, 48.0F, 11.0F, 5.5F, bronzeDark, 1.5F, gold);
      b.circle(cx - 16.0F, ky, 3.2F, gold);
      b.circle(cx + 16.0F, ky, 3.2F, gold);
      b.circle(cx, ky, 7.2F, bronzeDark, 1.8F, gold);
      b.circle(cx, ky, 3.4F, b.accent);
      b.circle(cx - 1.0F, ky - 1.0F, 1.2F, Color{1, 1, 1, 0.55F});
    }
    // Hand-carved vermilion yinzhang imperial seal stamp (6.36:1 AA ivory on #a62626)
    const float sx = W - m - 62.0F, sy = m + 22.0F, sz = 25.0F;
    const Color vermilion{0.651F, 0.149F, 0.149F, 0.96F};
    b.rect(sx + 1.5F, sy + 2.0F, sz, sz, 3.0F, shC);
    b.rect(sx, sy, sz, sz, 3.0F, vermilion, 1.3F, Color{0.92F, 0.45F, 0.38F, 0.78F});
    b.rect(sx + 2.4F, sy + 2.4F, sz - 4.8F, sz - 4.8F, 1.5F, Color{0, 0, 0, 0}, 0.85F, withAlpha(ivory, 0.45F));
    auto sealS = b.st(DISPLAY, 14, 700);
    auto sealZ = b.size("時", sealS);
    b.text("時", sealS, sx + (sz - sealZ.w) * 0.5F, sy + (sz - sealZ.h) * 0.5F - 0.5F, ivory);
  }

  drawCenteredTime(b, t, cx, cy - 8.0F, DISPLAY, 86, 600, 0, true, true);
  if (b.cfg.date != "none") {
    const std::string dt = upper(t.weekdayShort + " · " + pad2(t.mday) + " " + t.monthShort);
    auto dtS = b.st(FONT, 13, 600, 2.6F);
    auto dtZ = b.size(dt, dtS);
    b.text(dt, dtS, cx - dtZ.w * 0.5F, H - m - 34.0F, softInk);
  }
  b.sc.w = W;
  b.sc.h = H;
}

// japanese: kuro-urushi lacquer timepiece with Myojin torii crown, 3D sunlit
// solar medallion, recessed inner bevel, layered seigaiha waves & hanko seal.
// The lacquer body, bevel lighting, 3D sun cabochon, seigaiha waves and bottom
// jikusaki roller are rendered in a single analytic GLES 3.00 shader pass in
// ClockWidget::draw() for studio-grade materiality; this builder adds the
// sculptural torii, crisp maki-e divider, typography and hanko stamp on top.
static void faceJapanese(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 320, cx = W * 0.5F;
  const float ls = static_cast<float>(b.cfg.lineSpacing);
  const float extra = (ls - 1.0F) * 24.0F;
  const float Htot = std::max(430.0F, 472.0F + extra * 2.0F);

  // ── Architectural Myojin Torii crown (y = 8..72) ──
  // Dark lacquered timber with slight inward korobi batter on the hashira pillars,
  // stone nemaki bases seated onto the lacquer roof, dark kasagi ridge cap over
  // accent shimaki lintel, protruding nuki tie-beam with kusabi wedges & gakuzuka.
  const Color timber{0.10F, 0.095F, 0.13F, 0.98F};
  const Color timberRim{0.34F, 0.33F, 0.42F, 0.85F};
  const Color stone{0.16F, 0.155F, 0.20F, 0.98F};
  const float spanHalf = 134.0F;
  const float y0 = 10.0F, tipLift = 19.0F, nukiY = 53.0F, roofY = 70.0F;

  // Twin hashira pillars with authentic inward korobi tilt (top slightly narrower)
  for (float sgn : {-1.0F, 1.0F}) {
    const float xTop = cx + sgn * 82.0F;
    const float xBot = cx + sgn * 86.0F;
    // Contact shadow on right-bottom of each pillar (light from top-left)
    b.segment(xTop + 2.0F, y0 + tipLift + 3, xBot + 2.0F, roofY + 1, 9.5F, Color{0, 0, 0, 0.34F}, false);
    b.segment(xTop, y0 + tipLift + 2, xBot, roofY, 8.6F, timber, false);
    // Subtle top-left specular edge highlight along the left flank of each pillar
    b.segment(xTop - 3.6F, y0 + tipLift + 3, xBot - 3.6F, roofY - 1, 1.3F, timberRim, false);
    // Stone nemaki base plinth seated directly on top of the lacquer tablet
    b.rect(xBot - 7.5F, roofY - 7.5F, 15.0F, 8.5F, 1.5F, stone, 1.0F, withAlpha(b.ink, 0.28F));
  }

  // Lower nuki tie-beam extending cleanly beyond both pillars
  b.segment(cx - 114, nukiY + 2.0F, cx + 114, nukiY + 2.0F, 6.0F, Color{0, 0, 0, 0.30F}, false);
  b.segment(cx - 114, nukiY, cx + 114, nukiY, 5.4F, timber, false);
  b.segment(cx - 113, nukiY - 2.0F, cx + 113, nukiY - 2.0F, 1.1F, withAlpha(b.accent, 0.72F), false);
  // Kusabi locking wedges where nuki crosses each hashira
  for (float sgn : {-1.0F, 1.0F}) {
    const float wx = cx + sgn * 84.5F;
    b.rect(wx - 5.5F, nukiY - 4.5F, 11.0F, 9.0F, 1.2F, b.accent, 1.0F, timber);
  }

  // Curved kasagi upper cap + shimaki lacquered under-beam (authentic sori curve)
  std::vector<std::pair<float, float>> kasagi, shimaki, highlight;
  const int kSegs = 16;
  for (int i = 0; i <= kSegs; ++i) {
    const float u = static_cast<float>(i) / kSegs * 2.0F - 1.0F;
    const float x = cx + u * spanHalf;
    const float lift = std::pow(std::abs(u), 2.35F) * tipLift;
    const float y = y0 + tipLift - lift;
    kasagi.push_back({x, y});
    shimaki.push_back({x * 0.97F + cx * 0.03F, y + 6.2F});
    highlight.push_back({x, y - 2.6F});
  }
  // Drop shadow under lintel
  std::vector<std::pair<float, float>> lintelSh = shimaki;
  for (auto& pt : lintelSh) pt.second += 2.6F;
  clock_art::polyline(b.sc.items, lintelSh, 5.0F, Color{0, 0, 0, 0.28F}, false, true);
  // Accent shimaki under-beam + dark sculpted kasagi ridge cap + top specular rim
  clock_art::polyline(b.sc.items, shimaki, 5.4F, b.accent, false, true);
  clock_art::polyline(b.sc.items, kasagi, 7.2F, timber, false, true);
  clock_art::polyline(b.sc.items, highlight, 1.25F, timberRim, false, true);

  // Central gakuzuka tablet plaque between kasagi and nuki
  const float tabW = 18.0F, tabH = nukiY - (y0 + tipLift) + 1.0F;
  b.rect(cx - tabW * 0.5F, y0 + tipLift + 2.0F, tabW, tabH, 2.0F, Color{0.07F, 0.065F, 0.095F, 0.98F}, 1.3F, b.accent);
  b.segment(cx, y0 + tipLift + 7.0F, cx, y0 + tipLift + tabH - 4.0F, 1.5F, withAlpha(b.ink, 0.78F), true);

  // ── Typography with watchmaking hierarchy & verified AAA contrast ──
  // Hours lead in bold weight; minutes follow in regular weight; both cast a
  // tight contact shadow down-right matching the top-left key light.
  const Color ivory{0.957F, 0.945F, 0.918F, 1.0F};  // #f4f1ea (16.6:1 AAA on lacquer)
  const Color softInk{0.784F, 0.769F, 0.863F, 1.0F}; // #c8c4dc (11.1:1 AAA on lacquer)
  const Color goldMix = b.accent.mix(Color{0.85F, 0.78F, 0.62F, 1.0F}, 0.35F);

  auto hhS = b.st(FONT, 82, 700, 3);
  auto mmS = b.st(FONT, 82, 400, 3);
  auto hhZ = b.size(t.hh, hhS), mmZ = b.size(t.mm, mmS);
  const float hhY = 160.0F;
  const float ruleY = 256.0F + extra;
  const float mmY = 268.0F + extra * 1.5F;
  const std::string al = b.resolvedAlign("center");
  const float innerL = 48.0F, innerW = W - 96.0F;
  auto jx = [&](float itemW) { return innerL + FaceBuilder::alignX(innerW, itemW, al); };

  const float hhX = jx(hhZ.w), mmX = jx(mmZ.w);
  b.text(t.hh, hhS, hhX + 1.8F, hhY + 2.2F, Color{0, 0, 0, 0.55F}, 1.0F, 1.0F, 2.0F);
  b.text(t.hh, hhS, hhX, hhY, ivory);

  // Maki-e tapered divider centered equidistantly between hours and minutes
  const float divX = jx(76.0F) + 38.0F;
  b.segment(divX - 38.0F, ruleY, divX - 9.0F, ruleY, 1.5F, withAlpha(goldMix, 0.72F), true);
  b.segment(divX + 9.0F, ruleY, divX + 38.0F, ruleY, 1.5F, withAlpha(goldMix, 0.72F), true);
  clock_art::polyline(b.sc.items, {{divX, ruleY - 4.5F}, {divX + 4.5F, ruleY}, {divX, ruleY + 4.5F}, {divX - 4.5F, ruleY}},
                      1.4F, goldMix, true, false);
  b.circle(divX, ruleY, 1.6F, ivory);

  b.text(t.mm, mmS, mmX + 1.8F, mmY + 2.2F, Color{0, 0, 0, 0.55F}, 1.0F, 1.0F, 2.0F);
  b.text(t.mm, mmS, mmX, mmY, withAlpha(ivory, 0.92F));

  // Optional seconds / AM-PM (tabular mono, crisp hierarchy)
  if (b.cfg.seconds || !b.cfg.clock24) {
    std::string sub = (b.cfg.seconds ? t.ss : "") + (b.cfg.seconds && !b.cfg.clock24 ? " · " : "") +
                      (!b.cfg.clock24 ? t.ampm : "");
    auto subS = b.st(MONO, 19, 600, 3.5F);
    auto subZ = b.size(sub, subS);
    b.text(sub, subS, jx(subZ.w), 358.0F + extra * 1.8F, goldMix);
  }

  // Integrated date inside the lacquer tablet with clean air above the seigaiha frieze
  if (b.cfg.date != "none") {
    const std::string dt = upper(t.weekdayShort + " · " + pad2(t.mday) + " " + t.monthShort);
    auto dtS = b.st(FONT, 13, 600, 2.4F);
    auto dtZ = b.size(dt, dtS);
    b.text(dt, dtS, jx(dtZ.w), 385.0F + extra * 1.9F, softInk);
  }

  // Hand-carved vermilion hanko artist seal in lower-right recess
  if (lvl >= 1) {
    const float hx = W - 66.0F, hy = 356.0F + extra * 1.8F, hs = 22.0F;
    const Color vermilion{0.651F, 0.149F, 0.149F, 0.96F};  // #a62626 (6.36:1 AA with ivory)
    b.rect(hx + 1.5F, hy + 2.0F, hs, hs, 3.0F, Color{0, 0, 0, 0.42F});
    b.rect(hx, hy, hs, hs, 3.0F, vermilion, 1.2F, Color{0.92F, 0.45F, 0.38F, 0.72F});
    b.rect(hx + 2.2F, hy + 2.2F, hs - 4.4F, hs - 4.4F, 1.5F, Color{0, 0, 0, 0}, 0.8F, withAlpha(ivory, 0.45F));
    auto hkS = b.st(DISPLAY, 12, 700);
    auto hkZ = b.size("和", hkS);
    b.text("和", hkS, hx + (hs - hkZ.w) * 0.5F, hy + (hs - hkZ.h) * 0.5F - 0.5F, ivory);
  }

  b.sc.w = W;
  b.sc.h = Htot;
}

// korean: Joseon black-lacquer & mother-of-pearl hanok plaque (shader body +
// 3D sunlit Taegeuk medallion) with beveled joinery & inlaid Gwae trigrams
static void faceKorean(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 428, H = 258, cx = W * 0.5F, cy = H * 0.5F, inset = 22.0F;
  const Color softInk{0.784F, 0.769F, 0.863F, 1.0F};
  const Color pearl = b.accent.mix(Color{0.84F, 0.86F, 0.94F, 1.0F}, 0.42F);
  const Color timber{0.13F, 0.13F, 0.18F, 0.96F};
  const Color timberRim{0.44F, 0.44F, 0.56F, 0.80F};
  const Color shC{0, 0, 0, 0.44F};

  // Sculpted hanok wooden joinery corner beams (cheoma) with shadow & top-left rim
  const float ext = 10.0F, box = 28.0F;
  for (int sx : {-1, 1}) {
    for (int sy : {-1, 1}) {
      const float kx = sx < 0 ? inset : W - inset;
      const float ky = sy < 0 ? inset : H - inset;
      const float dx = static_cast<float>(-sx), dy = static_cast<float>(-sy);
      b.segment(kx - dx * ext + 1.5F, ky + 2.0F, kx + dx * box + 1.5F, ky + 2.0F, 5.2F, shC, false);
      b.segment(kx + 1.5F, ky - dy * ext + 2.0F, kx + 1.5F, ky + dy * box + 2.0F, 5.2F, shC, false);
      b.segment(kx - dx * ext, ky, kx + dx * box, ky, 4.6F, timber, false);
      b.segment(kx, ky - dy * ext, kx, ky + dy * box, 4.6F, timber, false);
      b.segment(kx - dx * ext, ky - 1.5F, kx + dx * box, ky - 1.5F, 1.1F, timberRim, false);
      b.segment(kx - 1.5F, ky - dy * ext, kx - 1.5F, ky + dy * box, 1.1F, timberRim, false);
      b.rect(kx - 3.0F, ky - 3.0F, 6.0F, 6.0F, 1.0F, pearl);
    }
  }

  // All four authentic Joseon Gwae trigrams (Geon, Gam, Ri, Gon) inlaid in mother-of-pearl
  if (lvl >= 1) {
    struct Tri {
      float x, y;
      int brokenMask;
    };
    const Tri tris[4] = {
        {inset + 38.0F, inset + 34.0F, 0b000},
        {W - inset - 38.0F, inset + 34.0F, 0b101},
        {inset + 38.0F, H - inset - 34.0F, 0b010},
        {W - inset - 38.0F, H - inset - 34.0F, 0b111},
    };
    for (const auto& tr : tris) {
      for (int k = 0; k < 3; ++k) {
        const float gy = tr.y + (k - 1) * 6.8F;
        if ((tr.brokenMask >> k) & 1) {
          b.segment(tr.x - 12.0F + 1.0F, gy + 1.4F, tr.x - 2.6F + 1.0F, gy + 1.4F, 2.8F, shC, false);
          b.segment(tr.x + 2.6F + 1.0F, gy + 1.4F, tr.x + 12.0F + 1.0F, gy + 1.4F, 2.8F, shC, false);
          b.segment(tr.x - 12.0F, gy, tr.x - 2.6F, gy, 2.6F, pearl, false);
          b.segment(tr.x + 2.6F, gy, tr.x + 12.0F, gy, 2.6F, pearl, false);
        } else {
          b.segment(tr.x - 12.0F + 1.0F, gy + 1.4F, tr.x + 12.0F + 1.0F, gy + 1.4F, 2.8F, shC, false);
          b.segment(tr.x - 12.0F, gy, tr.x + 12.0F, gy, 2.6F, pearl, false);
        }
      }
    }
    // Bottom center beveled dancheong bar with mother-of-pearl end studs
    b.rect(cx - 48.0F + 1.4F, H - inset - 2.5F + 1.8F, 96.0F, 5.0F, 2.5F, shC);
    b.rect(cx - 48.0F, H - inset - 2.5F, 96.0F, 5.0F, 2.5F, timber, 1.2F, pearl);
    b.circle(cx - 40.0F, H - inset, 1.8F, pearl);
    b.circle(cx + 40.0F, H - inset, 1.8F, pearl);
  }

  drawCenteredTime(b, t, cx, cy - 4.0F, FONT, 80, 600, 3, true, true);
  if (b.cfg.date != "none") {
    const std::string dt = upper(t.weekdayShort + " · " + pad2(t.mday) + " " + t.monthShort);
    auto dtS = b.st(FONT, 13, 600, 2.6F);
    auto dtZ = b.size(dt, dtS);
    b.text(dt, dtS, cx - dtZ.w * 0.5F, H - inset - 30.0F, softInk);
  }
  b.sc.w = W;
  b.sc.h = H;
}

// medieval: Gothic carved limestone & smoked cathedral lancet (shader ogive body +
// illuminated stained-glass rose window) with clustered stone columns & trefoil finial
static void faceMedieval(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 326, H = 448, cx = W * 0.5F;
  const float x0 = 26, x1 = W - 26, archBase = 162, apexY = 26, botY = H - 26;
  const Color softInk{0.784F, 0.769F, 0.863F, 1.0F};
  const Color stoneDark{0.15F, 0.145F, 0.19F, 0.96F};
  const Color stoneRim{0.46F, 0.45F, 0.56F, 0.84F};
  const Color gold = b.accent.mix(Color{0.86F, 0.78F, 0.58F, 1.0F}, 0.40F);
  const Color shC{0, 0, 0, 0.46F};

  // Sculpted Gothic trefoil finial cross crowning the apex
  b.segment(cx + 1.5F, apexY - 14.0F + 1.8F, cx + 1.5F, apexY + 8.0F + 1.8F, 4.6F, shC, true);
  b.segment(cx - 10.0F + 1.5F, apexY - 5.0F + 1.8F, cx + 10.0F + 1.5F, apexY - 5.0F + 1.8F, 4.2F, shC, true);
  b.segment(cx, apexY - 14.0F, cx, apexY + 8.0F, 4.2F, stoneDark, true);
  b.segment(cx - 10.0F, apexY - 5.0F, cx + 10.0F, apexY - 5.0F, 3.8F, stoneDark, true);
  b.segment(cx, apexY - 13.0F, cx, apexY + 7.0F, 2.0F, gold, true);
  b.segment(cx - 9.0F, apexY - 5.0F, cx + 9.0F, apexY - 5.0F, 1.8F, gold, true);
  b.circle(cx, apexY - 14.0F, 2.6F, gold);
  b.circle(cx - 10.0F, apexY - 5.0F, 2.2F, gold);
  b.circle(cx + 10.0F, apexY - 5.0F, 2.2F, gold);

  // Clustered carved stone lance columns flanking the nave
  for (float sx : {x0, x1}) {
    b.segment(sx + 2.0F, archBase, sx + 2.0F, botY, 8.5F, shC, false);
    b.segment(sx, archBase, sx, botY, 7.6F, stoneDark, false);
    b.segment(sx - 2.6F, archBase + 2.0F, sx - 2.6F, botY - 2.0F, 1.4F, stoneRim, false);
    // Molded Gothic impost capital at arch springpoint
    b.rect(sx - 9.5F + 1.4F, archBase - 5.0F + 1.8F, 19.0F, 9.5F, 2.0F, shC);
    b.rect(sx - 9.5F, archBase - 5.0F, 19.0F, 9.5F, 2.0F, stoneDark, 1.2F, gold);
    b.rect(sx - 9.5F, archBase - 5.0F, 19.0F, 2.2F, 1.0F, stoneRim);
  }

  // Molded horizontal stone transom bar separating rose window from nave
  if (lvl >= 1) {
    b.rect(x0 + 10.0F, 174.0F, (x1 - x0) - 20.0F, 4.4F, 1.5F, stoneDark, 0.9F, withAlpha(gold, 0.65F));
    b.segment(x0 + 12.0F, 174.8F, x1 - 12.0F, 174.8F, 1.0F, stoneRim, false);
  }

  // Stepped cathedral stone plinth + carved diamond boss at base
  b.rect(x0 - 10.0F + 1.8F, botY - 2.0F + 2.2F, (x1 - x0) + 20.0F, 8.0F, 2.0F, shC);
  b.rect(x0 - 10.0F, botY - 2.0F, (x1 - x0) + 20.0F, 8.0F, 2.0F, stoneDark, 1.1F, stoneRim);
  b.rect(x0 - 16.0F, botY + 6.0F, (x1 - x0) + 32.0F, 6.0F, 2.0F, stoneDark, 1.0F, withAlpha(gold, 0.72F));
  clock_art::polyline(b.sc.items, {{cx, botY - 7.5F}, {cx + 11.0F, botY + 2.0F}, {cx, botY + 11.5F}, {cx - 11.0F, botY + 2.0F}},
                      2.2F, gold, true, false);
  b.circle(cx, botY + 2.0F, 2.8F, Color{0.957F, 0.945F, 0.918F, 1.0F});

  // Bold gothic serif time centered cleanly in the dark cathedral nave
  drawCenteredTime(b, t, cx, 270.0F, DISPLAY, 78, 700, 0, true, true);
  if (b.cfg.date != "none") {
    const std::string dt = upper(t.weekdayShort + " · " + pad2(t.mday) + " " + t.monthShort);
    auto dtS = b.st(DISPLAY, 15, 600, 3.0F);
    auto dtZ = b.size(dt, dtS);
    b.shadowText(dt, dtS, cx - dtZ.w * 0.5F, 366.0F, softInk);
  }

  b.sc.w = W;
  b.sc.h = H;
}

// islamic: Andalusian carved brass & lapis lazuli Shamsa astrolabe (shader body,
// recessed Rub el Hizb relief & 3D gold crescent) with jeweled vertices & degree ticks
static void faceIslamic(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 320, H = 320, cx = W * 0.5F, cy = H * 0.5F;
  const float R = 140.0F;
  const Color ivory{0.957F, 0.945F, 0.918F, 1.0F};
  const Color softInk{0.784F, 0.769F, 0.863F, 1.0F};
  const Color gold = b.accent.mix(Color{0.88F, 0.78F, 0.52F, 1.0F}, 0.50F);
  const Color shC{0, 0, 0, 0.48F};

  // 24 engraved astrolabe degree ticks inside the outer brass chapter ring
  if (lvl >= 1) {
    for (int i = 0; i < 24; ++i) {
      const float a = static_cast<float>(i) * (2.0F * PI / 24.0F);
      const float dx = std::sin(a), dy = -std::cos(a);
      const bool maj = (i % 3) == 0;
      const float r0 = R - 10.5F, r1 = R - (maj ? 4.0F : 6.0F);
      b.segment(cx + dx * r0, cy + dy * r0, cx + dx * r1, cy + dy * r1, maj ? 1.8F : 1.0F,
                maj ? gold : withAlpha(ivory, 0.42F), false);
    }
    // 8 jeweled star-point bosses at the Rub el Hizb octagram vertices
    for (int i = 0; i < 8; ++i) {
      const float a = static_cast<float>(i) * (PI / 4.0F);
      const float vx = cx + std::sin(a) * (R * 0.87F);
      const float vy = cy - std::cos(a) * (R * 0.87F);
      b.circle(vx + 1.0F, vy + 1.5F, 4.6F, shC);
      b.circle(vx, vy, 4.4F, Color{0.16F, 0.14F, 0.12F, 0.96F}, 1.3F, gold);
      b.circle(vx - 0.8F, vy - 0.8F, 1.7F, ivory);
    }
  }

  drawCenteredTime(b, t, cx, cy - 6.0F, DISPLAY, 62, 600, 1, true, true);
  if (b.cfg.date != "none") {
    const std::string dt = upper(t.weekdayShort + " · " + pad2(t.mday) + " " + t.monthShort);
    auto dtS = b.st(FONT, 12, 600, 2.2F);
    auto dtZ = b.size(dt, dtS);
    b.text(dt, dtS, cx - dtZ.w * 0.5F, cy + 52.0F, softInk);
  }
  b.sc.w = W;
  b.sc.h = H;
}

// egyptian: carved Nubian basalt temple pylon & recessed royal shenu cartouche
// (shader battered pylon + 3D solar cabochon) with sculpted falcon wings & lotus columns
static void faceEgyptian(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 440, H = 282, cx = W * 0.5F;
  const float topY = 74.0F, botY = H - 22.0F, cL = 46.0F, cR = W - 46.0F;
  const Color softInk{0.784F, 0.769F, 0.863F, 1.0F};
  const Color gold = b.accent.mix(Color{0.88F, 0.76F, 0.48F, 1.0F}, 0.52F);
  const Color basalt{0.17F, 0.145F, 0.115F, 0.98F};
  const Color basaltRim{0.48F, 0.42F, 0.34F, 0.80F};
  const Color shC{0, 0, 0, 0.46F};

  // Sculpted winged solar disc (Behdety) crowning the portal
  clock_art::wingedSun(b.sc.items, cx, 36.0F, 372.0F, 15.5F, b.accent, Color{0.957F, 0.945F, 0.918F, 1.0F}, lvl);

  // Carved cavetto cornice lintel + alternating temple frieze blocks
  b.rect(cL - 22.0F + 1.5F, topY - 4.0F + 2.0F, (cR - cL) + 44.0F, 9.0F, 2.0F, shC);
  b.rect(cL - 22.0F, topY - 4.0F, (cR - cL) + 44.0F, 9.0F, 2.0F, basalt, 1.1F, gold);
  b.segment(cL - 20.0F, topY - 3.0F, cR + 20.0F, topY - 3.0F, 1.2F, basaltRim, false);
  if (lvl >= 1) {
    for (int i = 0; i <= 14; ++i) {
      const float tx = cL - 8.0F + (cR - cL + 16.0F) * (static_cast<float>(i) / 14.0F);
      b.segment(tx, topY + 5.0F, tx, topY + 12.0F, 2.2F, i % 2 == 0 ? gold : basaltRim, false);
    }
  }

  // Sculpted lotus-bud columns flanking the recessed royal cartouche
  for (float sx : {cL + 2.0F, cR - 2.0F}) {
    b.segment(sx + 2.0F, topY + 24.0F, sx + 2.0F, botY - 12.0F, 8.6F, shC, false);
    b.segment(sx, topY + 24.0F, sx, botY - 12.0F, 7.6F, basalt, false);
    b.segment(sx - 2.6F, topY + 25.0F, sx - 2.6F, botY - 13.0F, 1.5F, basaltRim, false);
    // Flared lotus capital (filled trapezoid feel via layered strokes + gold collar)
    b.rect(sx - 11.5F, topY + 14.0F, 23.0F, 6.0F, 1.5F, basalt, 1.2F, gold);
    b.rect(sx - 8.5F, topY + 20.0F, 17.0F, 5.0F, 1.2F, gold);
    // Column base plinth
    b.rect(sx - 11.0F, botY - 16.0F, 22.0F, 7.5F, 1.5F, basalt, 1.2F, gold);
  }

  // Royal cartouche tying bar on the right end of the shenu oval
  const float cartX = cL + 24.0F, cartY = topY + 22.0F, cartW = (cR - cL) - 56.0F, cartH = (botY - topY) - 46.0F;
  b.segment(cartX + cartW + 8.0F + 1.4F, cartY + 10.0F + 1.8F, cartX + cartW + 8.0F + 1.4F, cartY + cartH - 10.0F + 1.8F,
            5.0F, shC, true);
  b.segment(cartX + cartW + 8.0F, cartY + 10.0F, cartX + cartW + 8.0F, cartY + cartH - 10.0F, 4.4F, gold, true);
  b.segment(cartX + cartW + 7.2F, cartY + 11.0F, cartX + cartW + 7.2F, cartY + cartH - 11.0F, 1.2F, Color{1, 1, 1, 0.45F}, true);

  // Stepped basalt temple plinth + sculpted Ankh medallion at bottom center
  b.rect(cL - 26.0F, botY - 4.0F, (cR - cL) + 52.0F, 8.0F, 2.0F, basalt, 1.1F, gold);
  if (lvl >= 1) {
    const float ay = botY - 1.0F;
    b.circle(cx + 1.2F, ay - 9.0F + 1.4F, 5.4F, shC);
    b.circle(cx, ay - 9.0F, 5.2F, basalt, 2.4F, gold);
    b.segment(cx, ay - 3.6F, cx, ay + 9.0F, 2.8F, gold, true);
    b.segment(cx - 7.5F, ay + 0.5F, cx + 7.5F, ay + 0.5F, 2.6F, gold, true);
  }

  drawCenteredTime(b, t, cartX + cartW * 0.5F, cartY + cartH * 0.5F - 14.0F, FONT, 66, 600, 4, true, true);
  if (b.cfg.date != "none") {
    const std::string dt = upper(t.weekdayShort + " · " + pad2(t.mday) + " " + t.monthShort);
    auto dtS = b.st(FONT, 12, 600, 2.4F);
    auto dtZ = b.size(dt, dtS);
    b.text(dt, dtS, cartX + (cartW - dtZ.w) * 0.5F, cartY + cartH - 20.0F, softInk);
  }
  b.sc.w = W;
  b.sc.h = H;
}

// greek: carved dark-Pentelic marble Parthenon portico (solid shader pediment,
// tympanum, sculpted Gorgoneion boss, cella & 3-step stylobate) with fluted Doric columns
static void faceGreek(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 436, H = 286, cx = W * 0.5F;
  const float x0 = 24.0F, x1 = W - 24.0F, entY = 74.0F, botY = H - 28.0F;
  const Color softInk{0.784F, 0.769F, 0.863F, 1.0F};
  const Color marble{0.18F, 0.19F, 0.24F, 0.98F};
  const Color marbleRim{0.58F, 0.60F, 0.70F, 0.85F};
  const Color gold = b.accent.mix(Color{0.86F, 0.78F, 0.58F, 1.0F}, 0.44F);
  const Color shC{0, 0, 0, 0.45F};

  // Sculpted acroteria palmette finials at apex & both eaves
  for (auto [ax, ay, ar] : {std::tuple{cx, 13.0F, 5.2F}, std::tuple{x0 - 8.0F, entY - 4.0F, 4.0F},
                            std::tuple{x1 + 8.0F, entY - 4.0F, 4.0F}}) {
    b.circle(ax + 1.2F, ay + 1.6F, ar, shC);
    b.circle(ax, ay, ar, marble, 1.4F, gold);
    b.circle(ax - ar * 0.25F, ay - ar * 0.25F, ar * 0.35F, Color{1, 1, 1, 0.55F});
  }

  // Carved Greek key (meander) frieze under entablature & above stylobate
  if (lvl >= 1) {
    clock_art::greekMeander(b.sc.items, x0 + 12.0F, x1 - 12.0F, entY + 13.0F, 12.0F, 1.8F, gold);
    clock_art::greekMeander(b.sc.items, x0 + 12.0F, x1 - 12.0F, botY - 13.0F, 12.0F, 1.8F, gold);
  }

  // Sculpted fluted Doric columns with cylindrical light/shadow & echinus/abacus capitals
  const float cTop = entY + (lvl >= 1 ? 24.0F : 10.0F);
  const float cBot = botY - (lvl >= 1 ? 24.0F : 4.0F);
  for (float sx : {x0 + 24.0F, x1 - 24.0F}) {
    b.rect(sx - 9.0F + 2.0F, cTop + 7.0F, 18.0F, cBot - cTop - 14.0F, 1.0F, shC);
    b.rect(sx - 9.0F, cTop + 7.0F, 18.0F, cBot - cTop - 14.0F, 1.0F, marble);
    // Cylindrical fluting: sunlit left arris, mid flute, shadowed right flute
    b.segment(sx - 7.0F, cTop + 7.0F, sx - 7.0F, cBot - 7.0F, 2.0F, marbleRim, false);
    b.segment(sx - 2.0F, cTop + 7.0F, sx - 2.0F, cBot - 7.0F, 1.5F, withAlpha(marbleRim, 0.52F), false);
    b.segment(sx + 3.0F, cTop + 7.0F, sx + 3.0F, cBot - 7.0F, 1.6F, Color{0, 0, 0, 0.38F}, false);
    b.segment(sx + 7.5F, cTop + 7.0F, sx + 7.5F, cBot - 7.0F, 1.8F, Color{0, 0, 0, 0.55F}, false);
    // Abacus slab + echinus cushion capital + base plinth
    b.rect(sx - 14.0F, cTop, 28.0F, 5.5F, 1.0F, marble, 1.0F, marbleRim);
    b.rect(sx - 11.5F, cTop + 5.0F, 23.0F, 3.0F, 1.0F, gold);
    b.rect(sx - 14.0F, cBot - 6.0F, 28.0F, 6.0F, 1.0F, marble, 1.0F, withAlpha(gold, 0.72F));
  }

  drawCenteredTime(b, t, cx, (cTop + cBot) * 0.5F - 12.0F, DISPLAY, 72, 600, 2, true, true);
  if (b.cfg.date != "none") {
    const std::string dt = upper(t.weekdayShort + " · " + pad2(t.mday) + " " + t.monthShort);
    auto dtS = b.st(FONT, 12, 600, 2.6F);
    auto dtZ = b.size(dt, dtS);
    b.text(dt, dtS, cx - dtZ.w * 0.5F, cBot - 16.0F, softInk);
  }
  b.sc.w = W;
  b.sc.h = H;
}

// roman: imperial bronze & obsidian horological analog dial (shader brushed case,
// chamfered bronze bezel, guilloché recess & sapphire crystal sheen) + sculpted laurel wreath
static void faceRoman(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 324, H = 324, c = W * 0.5F;
  const float dialR = 114.0F;
  const Color ivory{0.957F, 0.945F, 0.918F, 1.0F};
  const Color softInk{0.784F, 0.769F, 0.863F, 1.0F};
  const Color gold = b.accent.mix(Color{0.88F, 0.78F, 0.52F, 1.0F}, 0.52F);

  // Sculpted bronze & gold laurel wreath framing the dial
  const int leaves = lvl == 0 ? 8 : lvl == 1 ? 10 : 13;
  clock_art::laurelArc(b.sc.items, c, c, dialR + 28.0F, dialR + 28.0F, PI * 1.08F, PI * 1.92F, leaves, 2.4F, softInk,
                       b.accent, lvl);
  clock_art::laurelArc(b.sc.items, c, c, dialR + 28.0F, dialR + 28.0F, PI * 0.92F, PI * 0.08F, leaves, 2.4F, softInk,
                       b.accent, lvl);
  // Sculpted imperial diamond crest at 12 o'clock & bronze ribbon clasp at 6 o'clock
  clock_art::polyline(b.sc.items, {{c + 1.2F, c - dialR - 38.0F + 1.8F}, {c + 11.2F, c - dialR - 28.0F + 1.8F},
                                   {c + 1.2F, c - dialR - 18.0F + 1.8F}, {c - 8.8F, c - dialR - 28.0F + 1.8F}},
                      2.8F, Color{0, 0, 0, 0.42F}, true, false);
  clock_art::polyline(b.sc.items, {{c, c - dialR - 38.0F}, {c + 10.0F, c - dialR - 28.0F},
                                   {c, c - dialR - 18.0F}, {c - 10.0F, c - dialR - 28.0F}},
                      2.4F, gold, true, false);
  b.circle(c, c - dialR - 28.0F, 3.2F, ivory);
  b.circle(c + 1.2F, c + dialR + 26.0F + 1.6F, 6.4F, Color{0, 0, 0, 0.42F});
  b.circle(c, c + dialR + 26.0F, 6.2F, Color{0.18F, 0.14F, 0.10F, 0.96F}, 1.8F, gold);
  b.circle(c - 1.2F, c + dialR + 24.8F, 2.0F, ivory);

  // Roman numerals I..XII with watchmaking hierarchy & tight contact shadow
  static const char* kRoman[12] = {"XII", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X", "XI"};
  auto numS = b.st(DISPLAY, 16, 700, 0);
  auto majorS = b.st(DISPLAY, 19, 700, 0);
  for (int i = 0; i < 12; ++i) {
    const bool major = (i % 3 == 0);
    const float a = static_cast<float>(i) * 30.0F * PI / 180.0F;
    const float r = dialR - 20.0F;
    const auto& st = major ? majorS : numS;
    auto z = b.size(kRoman[i], st);
    b.shadowText(kRoman[i], st, c + std::sin(a) * r - z.w * 0.5F, c - std::cos(a) * r - z.h * 0.5F,
                 major ? ivory : gold);
  }
  if (lvl >= 1) {
    // 60 fine minute railroad chapter ticks inside the recessed inner ring
    for (int i = 0; i < 60; ++i) {
      const float a = static_cast<float>(i) * 6.0F * PI / 180.0F;
      const float dx = std::sin(a), dy = -std::cos(a);
      const bool maj = (i % 5 == 0);
      b.segment(c + dx * (dialR - 35.0F), c + dy * (dialR - 35.0F), c + dx * (dialR - (maj ? 42.0F : 39.0F)),
                c + dy * (dialR - (maj ? 42.0F : 39.0F)), maj ? 1.8F : 1.0F,
                maj ? gold : withAlpha(ivory, 0.36F), false);
    }
  }

  // Classical horological hands with cast drop shadows & counterweights
  b.craftHand(c, c, t.hourAngle, 6.8F, dialR * 0.46F, ivory, dialR * 0.11F);
  b.craftHand(c, c, t.minuteAngle, 4.4F, dialR * 0.68F, ivory, dialR * 0.14F);
  b.craftHand(c, c, t.secondAngle, 1.9F, dialR * 0.74F, gold, dialR * 0.18F);
  // Jeweled central pinion boss
  b.circle(c + 1.2F, c + 1.8F, 7.6F, Color{0, 0, 0, 0.48F});
  b.circle(c, c, 7.2F, gold, 1.8F, ivory);
  b.circle(c, c, 2.4F, Color{0.08F, 0.07F, 0.10F, 1.0F});

  b.sc.w = W;
  b.sc.h = H;
}

// orbit: astronomical orrery dial (shader obsidian case, precision bezel, etched
// orbital grooves & domed central core) with 3D-shaded planetary satellites
static void faceOrbit(FaceBuilder& b, const Parts& t, const NoctaliaState& noct) {
  const float W = 280, c = W * 0.5F;
  const float radii[3] = {74.0F, 100.0F, 124.0F};
  const float angles[3] = {t.hourAngle * PI / 180.0F, t.minuteAngle * PI / 180.0F, t.secondAngle * PI / 180.0F};
  const Color sec = noct.color("secondary", b.accent);
  const Color ter = noct.color("tertiary", b.inkSoft);
  const Color cols[3] = {ter, sec.mix(b.accent, 0.45F), b.accent};
  const float planetR[3] = {6.8F, 5.6F, 4.6F};
  const Color ivory{0.957F, 0.945F, 0.918F, 1.0F};
  const Color gold = b.accent.mix(Color{0.86F, 0.78F, 0.60F, 1.0F}, 0.35F);

  // 12 precision astronomical bezel ticks
  for (int i = 0; i < 12; ++i) {
    const float a = static_cast<float>(i) * (2.0F * PI / 12.0F);
    const float dx = std::sin(a), dy = -std::cos(a);
    const bool major = (i % 3) == 0;
    const float r0 = major ? 129.0F : 131.0F, r1 = 135.0F;
    b.segment(c + dx * r0, c + dy * r0, c + dx * r1, c + dy * r1, major ? 2.0F : 1.1F,
              major ? gold : withAlpha(ivory, 0.38F), true);
  }

  for (int i = 0; i < 3; ++i) {
    // Luminous comet tail trailing behind each satellite
    const float span = i == 2 ? 1.15F : 0.75F;
    const float a1 = angles[i];
    const float a0 = a1 - span;
    b.arc(c, c, radii[i], 2.6F, a0, a1, withAlpha(cols[i], 0.58F), true);
    // 3D-shaded planetary sphere with contact shadow & top-left specular glint
    const float px = c + std::sin(a1) * radii[i];
    const float py = c - std::cos(a1) * radii[i];
    b.circle(px + 1.5F, py + 2.0F, planetR[i] + 0.8F, Color{0, 0, 0, 0.50F});
    b.circle(px, py, planetR[i] * 2.0F, withAlpha(cols[i], 0.20F));
    b.circle(px, py, planetR[i], cols[i], 1.0F, withAlpha(ivory, 0.45F));
    b.circle(px - planetR[i] * 0.28F, py - planetR[i] * 0.28F, planetR[i] * 0.36F, Color{1, 1, 1, 0.78F});
  }

  // Crisp digital readout inside the domed central orrery core
  auto ts = b.st(MONO, 30, 700);
  const std::string time = t.hh + b.colon() + t.mm;
  auto sz = b.size(time, ts);
  float totalH = sz.h;
  TextStyle apS = b.st(MONO, 12, 600, 2);
  Canvas::Size apZ;
  if (!b.cfg.clock24) {
    apZ = b.size(t.ampm, apS);
    totalH += apZ.h + 2;
  }
  const float y0 = c - totalH * 0.5F;
  b.shadowText(time, ts, c - sz.w * 0.5F, y0, ivory);
  if (!b.cfg.clock24) b.text(t.ampm, apS, c - apZ.w * 0.5F, y0 + sz.h + 2, gold);

  b.sc.w = W;
  b.sc.h = W;
}

// neon: smoked-glass encased neon sign (shader brushed aluminum frame, interior wall
// light bounce, 3D glass neon border tube & clips) with incandescent tabular numerals
static void faceNeon(FaceBuilder& b, const Parts& t) {
  const float W = 400, H = 152;
  const Color ivory{0.97F, 0.96F, 1.0F, 1.0F};

  auto big = b.st(MONO, 84, 700);
  const std::string sep = b.colon();
  auto s1 = b.size(t.hh, big), s2 = sep.empty() ? Canvas::Size{} : b.size(sep, big), s3 = b.size(t.mm, big);
  float contentW = s1.w + s2.w + s3.w;
  auto subS = b.st(MONO, 24, 700);
  Canvas::Size ssZ = b.cfg.seconds ? b.size(t.ss, subS) : Canvas::Size{};
  auto apS = b.st(FONT, 15, 700, 2);
  Canvas::Size apZ = !b.cfg.clock24 ? b.size(t.ampm, apS) : Canvas::Size{};
  const float sideW = std::max(ssZ.w, apZ.w);
  if (sideW > 0) contentW += 14 + sideW;

  const float x0 = (W - contentW) * 0.5F;
  const float y0 = (H - s1.h) * 0.5F;
  // Restrained neon bloom + bright incandescent tube core
  b.text(t.hh, big, x0, y0, withAlpha(b.accent, 0.72F), 1, 1, 9);
  b.text(t.hh, big, x0, y0, ivory);
  if (!sep.empty()) {
    b.text(sep, big, x0 + s1.w, y0, withAlpha(b.accent, 0.85F), 1, 1, 9);
    b.text(sep, big, x0 + s1.w, y0, b.accent.mix(ivory, 0.35F));
  }
  const float mx = x0 + s1.w + s2.w;
  b.text(t.mm, big, mx, y0, withAlpha(b.accent, 0.72F), 1, 1, 9);
  b.text(t.mm, big, mx, y0, ivory);

  if (sideW > 0) {
    const float sx = mx + s3.w + 14;
    const float colH = ssZ.h + apZ.h + ((b.cfg.seconds && !b.cfg.clock24) ? 4.0F : 0.0F);
    float sy = (H - colH) * 0.5F;
    if (b.cfg.seconds) {
      b.text(t.ss, subS, sx, sy, withAlpha(b.accent, 0.75F), 1, 1, 5);
      b.text(t.ss, subS, sx, sy, b.accent.mix(ivory, 0.38F));
      sy += ssZ.h + 4;
    }
    if (!b.cfg.clock24) b.text(t.ampm, apS, sx, sy, Color{0.784F, 0.769F, 0.863F, 1.0F});
  }

  b.sc.w = W;
  b.sc.h = H;
}

// ── date strips ─────────────────────────────────────────────────────────────

static void dateStrip(FaceBuilder& b, const Parts& t, ClockWidget::Scene& ds) {
  FaceBuilder d{b.w, ds, b.cfg, b.ink, b.inkDim, b.inkSoft, b.accent};
  const Color ivory{0.957F, 0.945F, 0.918F, 1.0F};
  const Color softInk{0.784F, 0.769F, 0.863F, 1.0F};
  if (b.cfg.date == "badge") {
    // Smoked-obsidian beveled pill with AAA contrast on both light and dark wallpapers
    auto domS = d.st(MONO, 38, 700), wdS = d.st(FONT, 14, 700, 2.2F), moS = d.st(FONT, 14, 500);
    const std::string dom = std::to_string(t.mday), wd = upper(t.weekdayShort);
    auto a = d.size(dom, domS), w1 = d.size(wd, wdS), w2 = d.size(t.month, moS);
    const float colW = std::max(w1.w, w2.w), colH = w1.h + 3 + w2.h;
    const float innerW = a.w + 14 + colW, innerH = std::max(a.h, colH);
    const float W = innerW + 38, H = innerH + 22;
    d.rect(2.0F, 3.0F, W, H, 16, Color{0, 0, 0, 0.36F});
    d.rect(0, 0, W, H, 16, Color{0.082F, 0.080F, 0.115F, 0.92F}, 1.3F, withAlpha(ivory, 0.24F));
    d.rect(1.5F, 1.5F, W - 3.0F, H - 3.0F, 14.5F, Color{0, 0, 0, 0}, 0.9F, withAlpha(b.accent, 0.42F));
    d.shadowText(dom, domS, 19, 11 + (innerH - a.h) / 2, ivory);
    const float cx = 19 + a.w + 14, cy = 11 + (innerH - colH) / 2;
    d.text(wd, wdS, cx, cy, b.accent.mix(ivory, 0.22F));
    d.text(t.month, moS, cx, cy + w1.h + 3, softInk);
    ds.w = W;
    ds.h = H;
  } else if (b.cfg.date == "stacked") {
    auto domS = d.st(MONO, 52, 700), wdS = d.st(FONT, 22, 600), myS = d.st(FONT, 17, 500);
    const std::string dom = std::to_string(t.mday), my = t.month + " " + std::to_string(t.year);
    auto a = d.size(dom, domS), w1 = d.size(t.weekday, wdS), w2 = d.size(my, myS);
    const float colH = w1.h + 3 + w2.h, H = std::max(a.h, colH);
    d.shadowText(dom, domS, 0, (H - a.h) / 2, b.ink);
    const float cx = a.w + 14, cy = (H - colH) / 2;
    d.shadowText(t.weekday, wdS, cx, cy, b.accent);
    d.shadowText(my, myS, cx, cy + w1.h + 3, b.inkSoft);
    ds.w = cx + std::max(w1.w, w2.w);
    ds.h = H;
  } else {  // inline
    auto wdS = d.st(FONT, 22, 600), dotS = d.st(FONT, 22, 700), mdS = d.st(FONT, 22, 500);
    const std::string md = t.month + " " + std::to_string(t.mday);
    auto a = d.size(t.weekday, wdS), dot = d.size("·", dotS), m = d.size(md, mdS);
    d.shadowText(t.weekday, wdS, 0, 0, b.accent);
    d.shadowText("·", dotS, a.w + 8, 0, b.inkSoft);
    d.shadowText(md, mdS, a.w + 8 + dot.w + 8, 0, b.ink);
    ds.w = a.w + 8 + dot.w + 8 + m.w;
    ds.h = std::max({a.h, dot.h, m.h});
  }
}

// ── widget ──────────────────────────────────────────────────────────────────

ClockWidget::Scene ClockWidget::build(std::time_t now) {
  Scene face;
  const std::string lang = m_cfg.language == "system" ? "system" : m_cfg.language;
  const bool es = m_cfg.language == "es" || (m_cfg.language == "system" && systemSpanish());
  const Parts t = partsOf(now, m_cfg.clock24, lang, m_cfg.leadingZero);
  FaceBuilder b{*this, face, m_cfg, m_ink, withAlpha(m_ink, 0.62F), withAlpha(m_ink, 0.8F), m_accent};
  const std::string& f = m_cfg.face;
  if (f == "minimal") faceMinimal(b, t);
  else if (f == "analog") faceAnalog(b, t);
  else if (f == "rings") faceRings(b, t, m_noct);
  else if (f == "flip") {
    // hours always two cards, so the look holds in 12 h and 24 h
    const std::string hh = m_cfg.clock24 ? pad2(t.hours) : pad2(t.h12);
    std::string digits = hh + t.mm + (m_cfg.seconds ? t.ss : "");
    if (m_cards.size() != digits.size()) m_cards.assign(digits.size(), {});
    std::vector<std::pair<std::string, float>> cards;
    for (size_t i = 0; i < digits.size(); ++i) {
      Card& c = m_cards[i];
      const std::string d(1, digits[i]);
      if (c.shown.empty()) c.shown = c.target = d;
      if (d != c.target) {
        c.target = d;
        if (c.start < 0) c.start = m_now;
      }
      float sy = 1;
      if (c.start >= 0) {
        // fold edge-on (120 ms, ease-in), swap, unfold (150 ms, ease-out)
        const double el = m_now - c.start;
        if (el < 0.12) {
          const double k = el / 0.12;
          sy = static_cast<float>(std::cos(k * k * 88 * std::numbers::pi / 180));
        } else if (el < 0.27) {
          c.shown = c.target;
          const double k = (el - 0.12) / 0.15;
          const double e = 1 - (1 - k) * (1 - k);
          sy = static_cast<float>(std::cos((1 - e) * 88 * std::numbers::pi / 180));
        } else {
          c.shown = c.target;
          c.start = -1;
        }
      }
      cards.push_back({c.shown, std::max(0.02F, sy)});
    }
    faceFlip(b, t, cards, m_now);
  } else if (f == "bighour") faceBigHour(b, t);
  else if (f == "metal") faceMetal(b, t, es);
  else if (f == "goodnight") faceGoodNight(b, t, es);
  else if (f == "stacked") faceStacked(b, t, es);
  else if (f == "grand") faceGrand(b, t);
  else if (f == "column") faceColumn(b, t);
  else if (f == "outline") faceOutline(b, t);
  else if (f == "banner") faceBanner(b, t);
  else if (f == "chinese") faceChinese(b, t);
  else if (f == "japanese") faceJapanese(b, t);
  else if (f == "korean") faceKorean(b, t);
  else if (f == "medieval") faceMedieval(b, t);
  else if (f == "islamic") faceIslamic(b, t);
  else if (f == "egyptian") faceEgyptian(b, t);
  else if (f == "greek") faceGreek(b, t);
  else if (f == "roman") faceRoman(b, t);
  else if (f == "orbit") faceOrbit(b, t, m_noct);
  else if (f == "neon") faceNeon(b, t);
  else faceDigital(b, t);

  auto finish = [&](Scene sc) {
    Color ornInk = m_ink, ornAcc = m_accent;
    if (m_cfg.ornamentColor == "accent") ornInk = ornAcc = m_accent;
    else if (m_cfg.ornamentColor == "ink") ornInk = ornAcc = m_ink;
    else if (!m_cfg.ornamentColor.empty() && m_cfg.ornamentColor != "auto")
      ornInk = ornAcc = m_noct.color(m_cfg.ornamentColor, m_accent);
    applyClockOrnament(sc, m_cfg.ornament, m_cfg.ornamentDetail, ornInk, ornAcc, m_cfg.ornamentLayout,
                       static_cast<float>(m_cfg.ornamentScale), static_cast<float>(m_cfg.ornamentThickness));
    const ThemeSpec* activeTheme = resolveActiveTheme(m_cfg.theme);
    const bool themeDrawsBg = activeTheme && themeHasBackdropFor(*activeTheme, "clock");
    if (!themeDrawsBg && m_cfg.plate != "none" && sc.w > 0 && sc.h > 0) {
      const float padX = std::max(18.0F, sc.w * 0.06F);
      const float padY = std::max(14.0F, sc.h * 0.06F);
      for (auto& it : sc.items) {
        it.x += padX;
        it.x2 += padX;
        it.y += padY;
        it.y2 += padY;
      }
      sc.faceX += padX;
      sc.faceY += padY;
      for (auto& fc : sc.flipCards) {
        fc.x += padX;
        fc.y += padY;
      }
      sc.w += 2 * padX;
      sc.h += 2 * padY;
      const Color pc = m_noct.color(m_cfg.plateColor, Color::fromHex("#16161c"));
      const float pop = static_cast<float>(m_cfg.plateOpacity);
      const float rad = std::min({static_cast<float>(m_cfg.plateRadius), sc.w * 0.5F, sc.h * 0.5F});
      Item bg;
      bg.kind = Item::Rect;
      bg.x = 0;
      bg.y = 0;
      bg.w = sc.w;
      bg.h = sc.h;
      bg.r = rad;
      if (m_cfg.plate == "solid") {
        bg.color = withAlpha(pc.mix(m_accent, 0.06F), 0.94F * pop);
        bg.strokeW = 1.2F;
        bg.stroke = withAlpha(m_ink, 0.14F * pop);
      } else if (m_cfg.plate == "outline") {
        bg.color = Color{0, 0, 0, 0};
        bg.strokeW = 2.2F;
        bg.stroke = withAlpha(pc, 0.85F * pop);
      } else {  // glass
        bg.color = withAlpha(pc.mix(m_accent, 0.08F), 0.66F * pop);
        bg.strokeW = 1.4F;
        bg.stroke = withAlpha(m_ink, 0.22F * pop);
      }
      sc.items.insert(sc.items.begin(), std::move(bg));
    }
    return sc;
  };
  face.faceX = 0.0F;
  face.faceY = 0.0F;
  face.faceW = face.w;
  face.faceH = face.h;
  // Faces that already include a date inside their own composition skip the
  // redundant bottom date strip unless the user explicitly chooses another date style.
  const bool carriesDate = f == "stacked" || f == "medieval" || f == "japanese" || f == "chinese" || f == "korean" ||
                           f == "islamic" || f == "egyptian" || f == "greek" || f == "banner" || f == "bighour" ||
                           f == "goodnight" || f == "metal";
  if (m_cfg.date == "none" || carriesDate) return finish(std::move(face));
  Scene date;
  dateStrip(b, t, date);
  // the date strip aligned with the face, 14 * lineSpacing apart (below or above)
  Scene all;
  all.w = std::max(face.w, date.w);
  const float fx = m_cfg.align == "left" ? 0.0F : m_cfg.align == "right" ? all.w - face.w : (all.w - face.w) / 2;
  const float dx = m_cfg.align == "left" ? 0.0F : m_cfg.align == "right" ? all.w - date.w : (all.w - date.w) / 2;
  const float gap = 14.0F * static_cast<float>(m_cfg.lineSpacing);
  const bool dateTop = m_cfg.datePosition == "top";
  const float faceY = dateTop ? date.h + gap : 0.0F;
  const float dateY = dateTop ? 0.0F : face.h + gap;
  all.faceX = fx;
  all.faceY = faceY;
  all.faceW = face.w;
  all.faceH = face.h;
  all.flipColor = face.flipColor;
  all.flipCards = face.flipCards;
  for (auto& fc : all.flipCards) {
    fc.x += fx;
    fc.y += faceY;
  }
  for (auto& it : face.items) {
    it.x += fx;
    it.x2 += fx;
    it.y += faceY;
    it.y2 += faceY;
    all.items.push_back(std::move(it));
  }
  for (auto& it : date.items) {
    it.x += dx;
    it.x2 += dx;
    it.y += dateY;
    it.y2 += dateY;
    all.items.push_back(std::move(it));
  }
  all.h = face.h + gap + date.h;
  return finish(std::move(all));
}

void ClockWidget::tick(const TickContext& ctx) { m_now = ctx.now; }

bool ClockWidget::animating(const TickContext& ctx) const {
  (void)ctx;
  const ThemeSpec* th = resolveActiveTheme(m_cfg.theme);
  if (th && (th->clock.animated || th->surface.animated)) return true;
  if (m_cfg.face != "flip") return false;
  if (m_opts["flip_pulse"].value_or(true)) return true;  // the colon breathes
  return std::ranges::any_of(m_cards, [](const Card& c) { return c.start >= 0; });
}

double ClockWidget::nextWakeup(double now) const {
  // redraw on the next wall-clock second (or minute when nothing shows seconds)
  const bool perSecond = m_cfg.seconds || m_cfg.face == "analog" || m_cfg.face == "rings" || m_cfg.face == "roman" || m_cfg.face == "orbit";
  const auto sys = std::chrono::system_clock::now().time_since_epoch();
  const double wall = std::chrono::duration<double>(sys).count();
  const double period = perSecond ? 1.0 : 60.0;
  const double toNext = period - std::fmod(wall, period) + 0.02;
  return now + toNext;
}

namespace {
constexpr const char* kJpLacquerVert = R"(#version 300 es
precision highp float;
const vec2 kPos[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
out vec2 v_uv;
void main() {
  vec2 p = kPos[gl_VertexID];
  v_uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
  gl_Position = vec4(p, 0.0, 1.0);
}
)";

constexpr const char* kJpLacquerFrag = R"(#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_surface;
uniform vec2 u_offset;
uniform float u_scale;
uniform vec2 u_design;
uniform vec3 u_accent;
uniform vec3 u_ink;
uniform float u_opacity;
uniform int u_detail;

float sdRoundBox(vec2 p, vec2 b, float r) {
  vec2 q = abs(p) - b + r;
  return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

vec2 sdRoundBoxGrad(vec2 p, vec2 b, float r) {
  const float e = 0.75;
  return normalize(vec2(
    sdRoundBox(p + vec2(e, 0.0), b, r) - sdRoundBox(p - vec2(e, 0.0), b, r),
    sdRoundBox(p + vec2(0.0, e), b, r) - sdRoundBox(p - vec2(0.0, e), b, r)
  ) + 1e-5);
}

float hash21(vec2 p) {
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}

// Single row of overlapping Seigaiha concentric wave fans
float seigaihaRow(vec2 p, float yBase, float cellW, float radius, float aa) {
  float localX = mod(p.x + cellW * 0.5, cellW) - cellW * 0.5;
  vec2 q = vec2(localX, p.y - yBase);
  if (q.y > 1.0) return 0.0;
  float r = length(q);
  if (r > radius + aa) return 0.0;
  float w = 0.0;
  for (int k = 0; k < 3; ++k) {
    float rk = radius - float(k) * (radius * 0.28);
    float ring = 1.0 - smoothstep(0.65, 0.65 + aa, abs(r - rk));
    w = max(w, ring * (1.0 - float(k) * 0.14));
  }
  return w;
}

void main() {
  vec2 px = v_uv * u_surface;
  vec2 d = (px - u_offset) / max(0.001, u_scale);
  float aa = max(0.65, 1.0 / max(0.25, u_scale));
  float W = u_design.x, H = u_design.y;
  vec2 lightDir = normalize(vec2(-0.58, -0.81));  // coherent top-left key light

  vec4 outCol = vec4(0.0);

  // 1. Lacquer tablet geometry [24..W-24] x [68..H-14]
  vec2 boxCenter = vec2(W * 0.5, (68.0 + (H - 14.0)) * 0.5);
  vec2 boxHalf = vec2(W * 0.5 - 24.0, ((H - 14.0) - 68.0) * 0.5);
  float sdTablet = sdRoundBox(d - boxCenter, boxHalf, 9.0);

  // Outer drop shadow cast down-right
  float sdSh = sdRoundBox(d - (boxCenter + vec2(3.5, 5.5)), boxHalf + vec2(1.0), 10.0);
  float shA = (1.0 - smoothstep(-2.0, 11.0, sdSh)) * 0.38 * u_opacity;
  outCol = vec4(0.0, 0.0, 0.0, shA);

  // Lacquer body
  float tabMask = 1.0 - smoothstep(-aa, aa, sdTablet);
  if (tabMask > 0.001) {
    vec2 uv = clamp((d - (boxCenter - boxHalf)) / (boxHalf * 2.0), 0.0, 1.0);
    // Kuro-urushi deep lacquer gradient: satin sheen upper-left -> rich black-indigo lower-right
    vec3 lacqTop = mix(vec3(0.115, 0.108, 0.148), u_accent * 0.22, 0.24);
    vec3 lacqBot = mix(vec3(0.042, 0.040, 0.058), u_accent * 0.08, 0.15);
    float diag = clamp(uv.x * 0.42 + uv.y * 0.72, 0.0, 1.0);
    vec3 col = mix(lacqTop, lacqBot, diag);
    // Soft broad lacquer specular reflection in top-left quadrant
    float specSpot = exp(-dot(uv - vec2(0.18, 0.14), uv - vec2(0.18, 0.14)) * 5.2);
    col += mix(vec3(1.0), u_accent, 0.35) * (specSpot * 0.095);
    // Subtle hand-rubbed urushi micro-grain
    col += (hash21(floor(d * 1.5)) - 0.5) * 0.012;

    // Carved outer bevel (2.6 px): bright rim top-left, shadowed bottom-right
    float bevelBand = smoothstep(-3.2, -0.4, sdTablet) * (1.0 - smoothstep(-0.2, aa, sdTablet));
    vec2 nOut = sdRoundBoxGrad(d - boxCenter, boxHalf, 9.0);
    float ndl = dot(nOut, lightDir);
    col += vec3(1.0) * max(0.0, ndl) * bevelBand * 0.26;
    col *= 1.0 - max(0.0, -ndl) * bevelBand * 0.42;

    // Recessed inner panel [34..W-34] x [78..H-24] with real inverted recess lighting
    vec2 inHalf = boxHalf - vec2(10.0, 10.0);
    float sdRecess = sdRoundBox(d - boxCenter, inHalf, 5.0);
    float inMask = 1.0 - smoothstep(-aa, aa, sdRecess);
    // Inner wall AO at top-left, faint catch-light at bottom-right
    float rimBand = smoothstep(-2.4, 0.0, sdRecess) * (1.0 - smoothstep(0.0, 1.8, sdRecess));
    vec2 nIn = sdRoundBoxGrad(d - boxCenter, inHalf, 5.0);
    float ndlIn = dot(nIn, lightDir);
    col *= 1.0 - max(0.0, ndlIn) * rimBand * 0.48;
    col += mix(vec3(1.0), u_accent, 0.45) * max(0.0, -ndlIn) * rimBand * 0.16;
    // Fine gold/maki-e hairline inlay framing the recess
    float inlay = 1.0 - smoothstep(0.55, 0.55 + aa, abs(sdRecess + 0.5));
    vec3 goldCol = mix(u_accent, vec3(0.86, 0.78, 0.60), 0.42);
    col = mix(col, goldCol, inlay * 0.44);

    // Subtle vertical kumiko/washi framing rails inside left & right recess margins
    if (u_detail >= 1) {
      float railL = 1.0 - smoothstep(0.45, 0.45 + aa, abs(d.x - 42.0));
      float railR = 1.0 - smoothstep(0.45, 0.45 + aa, abs(d.x - (W - 42.0)));
      float railV = smoothstep(88.0, 96.0, d.y) * (1.0 - smoothstep(H - 76.0, H - 68.0, d.y));
      col = mix(col, goldCol, max(railL, railR) * railV * (u_detail >= 2 ? 0.34 : 0.22));
    }

    // 2. Layered authentic Seigaiha wave frieze along the foot of the recess
    if (u_detail >= 1 && inMask > 0.01 && d.y > H - 70.0 && d.y < H - 22.0) {
      float cellW = 54.0, rad = 25.0;
      float wBack = seigaihaRow(d - vec2(cellW * 0.5, 0.0), H - 35.0, cellW, rad, aa);
      float wFront = seigaihaRow(d, H - 23.0, cellW, rad, aa);
      float frontFill = 1.0 - smoothstep(rad - aa, rad + aa, length(vec2(mod(d.x + cellW * 0.5, cellW) - cellW * 0.5, d.y - (H - 23.0))));
      float wave = max(wFront, wBack * (1.0 - frontFill * 0.85) * 0.68);
      float edgeFade = smoothstep(35.0, 58.0, d.x) * smoothstep(W - 35.0, W - 58.0, d.x);
      col = mix(col, mix(u_ink, goldCol, 0.55), wave * edgeFade * inMask * (u_detail >= 2 ? 0.56 : 0.44));
    }

    // 3. 3D sunlit lacquer solar/lunar cabochon medallion at (W/2, 122), r = 25
    vec2 sunC = vec2(W * 0.5, 122.0);
    float sunR = 25.0;
    float dSunSh = length(d - (sunC + vec2(2.6, 3.6))) - sunR;
    col *= 1.0 - (1.0 - smoothstep(-1.5, 5.5, dSunSh)) * 0.48;
    // Soft ambient halo around medallion
    float dSun = length(d - sunC);
    float halo = exp(-max(0.0, dSun - sunR) * 0.14) * 0.16;
    col += u_accent * halo;
    // Beveled maki-e bezel ring around cabochon
    float bezel = 1.0 - smoothstep(1.3, 1.3 + aa, abs(dSun - (sunR + 2.2)));
    col = mix(col, goldCol, bezel * 0.82);
    // 3D lit sphere shading on the cabochon itself
    if (dSun < sunR + aa) {
      float sMask = 1.0 - smoothstep(sunR - aa, sunR + aa, dSun);
      vec2 sp = (d - sunC) / sunR;
      float z = sqrt(max(0.0, 1.0 - dot(sp, sp)));
      vec3 N = normalize(vec3(sp.x, sp.y, z));
      vec3 L = normalize(vec3(-0.48, -0.58, 0.66));
      vec3 Hvec = normalize(L + vec3(0.0, 0.0, 1.0));
      float diff = clamp(dot(N, L), 0.0, 1.0);
      float spec = pow(clamp(dot(N, Hvec), 0.0, 1.0), 22.0);
      float rim = pow(1.0 - z, 3.0);
      vec3 sunBase = mix(u_accent * 0.45, u_accent, 0.25 + 0.75 * diff);
      vec3 sunCol = clamp(sunBase + vec3(1.0, 0.98, 0.94) * (spec * 0.48) + goldCol * (rim * 0.24), 0.0, 1.0);
      col = mix(col, sunCol, sMask);
    }

    col = clamp(col, 0.0, 1.0);
    float a = tabMask * 0.96 * u_opacity;
    outCol = vec4(col * a + outCol.rgb * (1.0 - a), a + outCol.a * (1.0 - a));
  }

  // 4. Bottom jikusaki wooden roller bar with cylindrical shading & metallic endcaps
  vec2 rolCenter = vec2(W * 0.5, H - 9.0);
  vec2 rolHalf = vec2(W * 0.5 - 14.0, 5.2);
  float sdRol = sdRoundBox(d - rolCenter, rolHalf, 4.5);
  float rolMask = 1.0 - smoothstep(-aa, aa, sdRol);
  if (rolMask > 0.001) {
    float ty = clamp((d.y - (rolCenter.y - rolHalf.y)) / (rolHalf.y * 2.0), 0.0, 1.0);
    float cyl = sin(ty * 3.14159265);
    float topSpec = exp(-pow((ty - 0.26) * 5.0, 2.0));
    bool endcap = (d.x < 34.0 || d.x > W - 34.0);
    vec3 base = endcap ? mix(u_accent, vec3(0.84, 0.75, 0.56), 0.55) : vec3(0.13, 0.12, 0.16);
    vec3 rCol = clamp(base * (0.45 + 0.55 * cyl) + vec3(1.0) * (topSpec * (endcap ? 0.34 : 0.18)), 0.0, 1.0);
    float a = rolMask * 0.98 * u_opacity;
    outCol = vec4(rCol * a + outCol.rgb * (1.0 - a), a + outCol.a * (1.0 - a));
  }

  fragColor = outCol;
}
)";

// Single-pass analytic GLES 3.00 shader for the 7 cultural artisan timepieces:
// 1=chinese (cinnabar-ebony lacquer), 2=korean (Joseon lacquer + 3D Taegeuk),
// 3=medieval (Gothic limestone lancet + stained-glass rose window),
// 4=islamic (Andalusian brass & lapis astrolabe + Rub el Hizb + 3D crescent),
// 5=egyptian (battered Nubian basalt pylon + recessed royal cartouche),
// 6=greek (solid Pentelic marble Parthenon pediment + Gorgoneion + stylobate),
// 7=roman (brushed-bronze & obsidian watch case + guilloche + sapphire sheen).
constexpr const char* kCulturalCraftFrag = R"(#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_surface;
uniform vec2 u_offset;
uniform float u_scale;
uniform vec4 u_faceRect;
uniform vec3 u_accent;
uniform vec3 u_ink;
uniform float u_opacity;
uniform int u_detail;
uniform int u_faceId;

float sdRoundBox(vec2 p, vec2 b, float r) {
  vec2 q = abs(p) - b + r;
  return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

vec2 sdRoundBoxGrad(vec2 p, vec2 b, float r) {
  const float e = 0.75;
  return normalize(vec2(
    sdRoundBox(p + vec2(e, 0.0), b, r) - sdRoundBox(p - vec2(e, 0.0), b, r),
    sdRoundBox(p + vec2(0.0, e), b, r) - sdRoundBox(p - vec2(0.0, e), b, r)
  ) + 1e-5);
}

float sdTriangle(vec2 p, vec2 p0, vec2 p1, vec2 p2) {
  vec2 e0 = p1 - p0, e1 = p2 - p1, e2 = p0 - p2;
  vec2 v0 = p - p0, v1 = p - p1, v2 = p - p2;
  vec2 pq0 = v0 - e0 * clamp(dot(v0, e0) / dot(e0, e0), 0.0, 1.0);
  vec2 pq1 = v1 - e1 * clamp(dot(v1, e1) / dot(e1, e1), 0.0, 1.0);
  vec2 pq2 = v2 - e2 * clamp(dot(v2, e2) / dot(e2, e2), 0.0, 1.0);
  float s = sign(e0.x * e2.y - e0.y * e2.x);
  vec2 d = min(min(vec2(dot(pq0, pq0), s * (v0.x * e0.y - v0.y * e0.x)),
                   vec2(dot(pq1, pq1), s * (v1.x * e1.y - v1.y * e1.x))),
               vec2(dot(pq2, pq2), s * (v2.x * e2.y - v2.y * e2.x)));
  return -sqrt(d.x) * sign(d.y);
}

float sdTrapezoid(vec2 p, float r1, float r2, float he) {
  vec2 k1 = vec2(r2, he);
  vec2 k2 = vec2(r2 - r1, 2.0 * he);
  p.x = abs(p.x);
  vec2 ca = vec2(p.x - min(p.x, (p.y < 0.0) ? r1 : r2), abs(p.y) - he);
  vec2 cb = p - k1 + k2 * clamp(dot(k1 - p, k2) / dot(k2, k2), 0.0, 1.0);
  float s = (cb.x < 0.0 && ca.y < 0.0) ? -1.0 : 1.0;
  return s * sqrt(min(dot(ca, ca), dot(cb, cb)));
}

float hash21(vec2 p) {
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}

// Gothic pointed lancet arch: seamless union of pointed ogive (y <= 162) & nave rect (y >= 162)
float sdGothicLancet(vec2 d, float cx, float inset) {
  float halfW = 137.0 - inset;
  float botY = 422.0 - inset;
  float k = 44.0;
  float yC = 207.325;
  float R = 186.587 - inset;
  float dArch = max(length(d - vec2(cx + k, yC)) - R, length(d - vec2(cx - k, yC)) - R);
  float dNave = sdRoundBox(d - vec2(cx, (162.0 + botY) * 0.5), vec2(halfW, (botY - 162.0) * 0.5), 2.0);
  // Clip ogive below y=162 so it joins the nave cleanly with zero bulge
  float dArchClip = max(dArch, d.y - 164.0);
  return min(dArchClip, dNave);
}

vec4 over(vec4 top, vec4 bot) {
  return vec4(top.rgb + bot.rgb * (1.0 - top.a), top.a + bot.a * (1.0 - top.a));
}

void main() {
  vec2 px = v_uv * u_surface;
  vec2 d = (px - u_offset) / max(0.001, u_scale) - u_faceRect.xy;
  float aa = max(0.65, 1.0 / max(0.25, u_scale));
  float W = u_faceRect.z, H = u_faceRect.w;
  float cx = W * 0.5, cy = H * 0.5;
  vec2 lightDir = normalize(vec2(-0.58, -0.81));  // coherent top-left key light
  vec3 goldCol = mix(u_accent, vec3(0.88, 0.78, 0.54), 0.48);
  vec4 outCol = vec4(0.0);

  // ── 1. CHINESE: Cinnabar-ebony imperial lacquer plaque ──
  if (u_faceId == 1) {
    vec2 bC = vec2(cx, cy), bH = vec2(cx - 14.0, cy - 14.0);
    float sd = sdRoundBox(d - bC, bH, 5.0);
    float sdSh = sdRoundBox(d - (bC + vec2(3.5, 5.0)), bH + vec2(1.0), 6.0);
    outCol = vec4(0.0, 0.0, 0.0, (1.0 - smoothstep(-2.0, 11.0, sdSh)) * 0.40 * u_opacity);
    float mask = 1.0 - smoothstep(-aa, aa, sd);
    if (mask > 0.001) {
      vec2 uv = clamp((d - (bC - bH)) / (bH * 2.0), 0.0, 1.0);
      vec3 topC = mix(vec3(0.155, 0.088, 0.092), u_accent * 0.24, 0.20);
      vec3 botC = mix(vec3(0.056, 0.032, 0.038), u_accent * 0.08, 0.14);
      vec3 col = mix(topC, botC, clamp(uv.x * 0.42 + uv.y * 0.70, 0.0, 1.0));
      float spec = exp(-dot(uv - vec2(0.18, 0.16), uv - vec2(0.18, 0.16)) * 5.0);
      col += mix(vec3(1.0), goldCol, 0.45) * (spec * 0.09);
      col += (hash21(floor(d * 1.5)) - 0.5) * 0.012;
      // Outer carved lacquer bevel
      float bev = smoothstep(-3.4, -0.4, sd) * (1.0 - smoothstep(-0.2, aa, sd));
      float ndl = dot(sdRoundBoxGrad(d - bC, bH, 5.0), lightDir);
      col += vec3(1.0, 0.96, 0.90) * max(0.0, ndl) * bev * 0.28;
      col *= 1.0 - max(0.0, -ndl) * bev * 0.44;
      // Recessed inner tablet
      vec2 inH = bH - vec2(12.0, 12.0);
      float sdIn = sdRoundBox(d - bC, inH, 3.0);
      float rim = smoothstep(-2.4, 0.0, sdIn) * (1.0 - smoothstep(0.0, 1.8, sdIn));
      float ndlIn = dot(sdRoundBoxGrad(d - bC, inH, 3.0), lightDir);
      col *= 1.0 - max(0.0, ndlIn) * rim * 0.50;
      col += goldCol * max(0.0, -ndlIn) * rim * 0.18;
      float inlay = 1.0 - smoothstep(0.55, 0.55 + aa, abs(sdIn + 0.5));
      col = mix(col, goldCol, inlay * 0.48);
      float a = mask * 0.96 * u_opacity;
      outCol = over(vec4(clamp(col, 0.0, 1.0) * a, a), outCol);
    }
  }
  // ── 2. KOREAN: Joseon ink-lacquer & mother-of-pearl plaque + 3D Taegeuk ──
  else if (u_faceId == 2) {
    vec2 bC = vec2(cx, cy), bH = vec2(cx - 22.0, cy - 22.0);
    float sd = sdRoundBox(d - bC, bH, 4.0);
    float sdSh = sdRoundBox(d - (bC + vec2(3.5, 5.0)), bH + vec2(1.0), 5.0);
    outCol = vec4(0.0, 0.0, 0.0, (1.0 - smoothstep(-2.0, 11.0, sdSh)) * 0.40 * u_opacity);
    float mask = 1.0 - smoothstep(-aa, aa, sd);
    if (mask > 0.001) {
      vec2 uv = clamp((d - (bC - bH)) / (bH * 2.0), 0.0, 1.0);
      vec3 topC = mix(vec3(0.115, 0.122, 0.168), u_accent * 0.22, 0.22);
      vec3 botC = mix(vec3(0.044, 0.048, 0.072), u_accent * 0.08, 0.15);
      vec3 col = mix(topC, botC, clamp(uv.x * 0.40 + uv.y * 0.72, 0.0, 1.0));
      // Subtle mother-of-pearl iridescent sheen top-left
      float spec = exp(-dot(uv - vec2(0.20, 0.15), uv - vec2(0.20, 0.15)) * 5.2);
      col += mix(vec3(0.86, 0.92, 1.0), u_accent, 0.40) * (spec * 0.095);
      col += (hash21(floor(d * 1.5)) - 0.5) * 0.011;
      float bev = smoothstep(-3.2, -0.4, sd) * (1.0 - smoothstep(-0.2, aa, sd));
      float ndl = dot(sdRoundBoxGrad(d - bC, bH, 4.0), lightDir);
      col += vec3(0.95, 0.97, 1.0) * max(0.0, ndl) * bev * 0.28;
      col *= 1.0 - max(0.0, -ndl) * bev * 0.44;
      vec2 inH = bH - vec2(10.0, 10.0);
      float sdIn = sdRoundBox(d - bC, inH, 2.0);
      float rim = smoothstep(-2.4, 0.0, sdIn) * (1.0 - smoothstep(0.0, 1.8, sdIn));
      float ndlIn = dot(sdRoundBoxGrad(d - bC, inH, 2.0), lightDir);
      col *= 1.0 - max(0.0, ndlIn) * rim * 0.48;
      col += mix(vec3(0.90, 0.94, 1.0), u_accent, 0.50) * max(0.0, -ndlIn) * rim * 0.18;
      float inlay = 1.0 - smoothstep(0.55, 0.55 + aa, abs(sdIn + 0.5));
      col = mix(col, mix(u_accent, vec3(0.86, 0.88, 0.96), 0.45), inlay * 0.45);
      float a = mask * 0.96 * u_opacity;
      outCol = over(vec4(clamp(col, 0.0, 1.0) * a, a), outCol);
    }
    // 3D sunlit Taegeuk medallion crowning top-center (cx, 22), r = 19
    vec2 tC = vec2(cx, 22.0);
    float tR = (u_detail == 0) ? 15.5 : 19.0;
    float dTSh = length(d - (tC + vec2(2.0, 3.0))) - (tR + 1.5);
    float shA = (1.0 - smoothstep(-1.0, 5.0, dTSh)) * 0.45 * u_opacity;
    outCol = over(vec4(0.0, 0.0, 0.0, shA), outCol);
    float dT = length(d - tC);
    if (dT < tR + 2.6 + aa) {
      float mOut = 1.0 - smoothstep(tR + 2.0 - aa, tR + 2.0 + aa, dT);
      float mIn = 1.0 - smoothstep(tR - aa, tR + aa, dT);
      vec2 sp = (d - tC) / tR;
      float z = sqrt(max(0.0, 1.0 - dot(sp, sp)));
      vec3 N = normalize(vec3(sp.x, sp.y, z));
      vec3 L = normalize(vec3(-0.48, -0.58, 0.66));
      vec3 Hv = normalize(L + vec3(0.0, 0.0, 1.0));
      float diff = clamp(dot(N, L), 0.0, 1.0);
      float spec = pow(clamp(dot(N, Hv), 0.0, 1.0), 26.0);
      // Exact Taegeuk S-curve: upper half Yang (crimson-accent), lower half Yin (deep cobalt-slate)
      float dLeft = length(sp - vec2(-0.5, 0.0)) - 0.5;
      float dRight = length(sp - vec2(0.5, 0.0)) - 0.5;
      float yang = smoothstep(0.04, -0.04, sp.y);
      yang = max(yang, 1.0 - smoothstep(-0.04, 0.04, dLeft));
      yang = min(yang, smoothstep(-0.04, 0.04, dRight));
      vec3 cYang = mix(vec3(0.78, 0.22, 0.24), u_accent, 0.42);
      vec3 cYin = mix(vec3(0.18, 0.30, 0.58), u_ink * 0.68, 0.28);
      vec3 tCol = mix(cYin, cYang, yang) * (0.42 + 0.65 * diff) + vec3(1.0, 0.98, 0.94) * (spec * 0.45);
      // Outer metallic bezel
      vec2 nb = normalize(d - tC + 1e-5);
      vec3 bezC = goldCol * (0.62 + 0.38 * clamp(dot(nb, lightDir), -0.4, 1.0));
      vec3 finalT = mix(bezC, clamp(tCol, 0.0, 1.0), mIn);
      float a = mOut * 0.98 * u_opacity;
      outCol = over(vec4(finalT * a, a), outCol);
    }
  }
  // ── 3. MEDIEVAL: Gothic carved limestone lancet + illuminated stained-glass Rose Window ──
  else if (u_faceId == 3) {
    float sd = sdGothicLancet(d, cx, 0.0);
    float sdSh = sdGothicLancet(d - vec2(3.5, 5.0), cx, -1.0);
    outCol = vec4(0.0, 0.0, 0.0, (1.0 - smoothstep(-2.0, 12.0, sdSh)) * 0.42 * u_opacity);
    float mask = 1.0 - smoothstep(-aa, aa, sd);
    if (mask > 0.001) {
      vec2 uv = clamp(vec2((d.x - 26.0) / 274.0, (d.y - 26.0) / 396.0), 0.0, 1.0);
      vec3 topC = mix(vec3(0.125, 0.122, 0.165), u_accent * 0.20, 0.20);
      vec3 botC = mix(vec3(0.048, 0.046, 0.068), u_accent * 0.08, 0.14);
      vec3 col = mix(topC, botC, clamp(uv.x * 0.38 + uv.y * 0.72, 0.0, 1.0));
      col += (hash21(floor(d * 1.2)) - 0.5) * 0.018;  // carved limestone micro-grain
      // Analytic outer carved Gothic molding
      const float e = 0.85;
      vec2 nOut = normalize(vec2(
        sdGothicLancet(d + vec2(e, 0.0), cx, 0.0) - sdGothicLancet(d - vec2(e, 0.0), cx, 0.0),
        sdGothicLancet(d + vec2(0.0, e), cx, 0.0) - sdGothicLancet(d - vec2(0.0, e), cx, 0.0)
      ) + 1e-5);
      float bev = smoothstep(-5.0, -0.5, sd) * (1.0 - smoothstep(-0.3, aa, sd));
      float ndl = dot(nOut, lightDir);
      col += vec3(0.92, 0.90, 0.98) * max(0.0, ndl) * bev * 0.30;
      col *= 1.0 - max(0.0, -ndl) * bev * 0.46;
      // Recessed inner cathedral lancet panel
      float sdIn = sdGothicLancet(d, cx, 11.0);
      float rim = smoothstep(-2.6, 0.0, sdIn) * (1.0 - smoothstep(0.0, 2.0, sdIn));
      vec2 nIn = normalize(vec2(
        sdGothicLancet(d + vec2(e, 0.0), cx, 11.0) - sdGothicLancet(d - vec2(e, 0.0), cx, 11.0),
        sdGothicLancet(d + vec2(0.0, e), cx, 11.0) - sdGothicLancet(d - vec2(0.0, e), cx, 11.0)
      ) + 1e-5);
      float ndlIn = dot(nIn, lightDir);
      col *= 1.0 - max(0.0, ndlIn) * rim * 0.52;
      col += goldCol * max(0.0, -ndlIn) * rim * 0.18;
      float inlay = 1.0 - smoothstep(0.65, 0.65 + aa, abs(sdIn + 0.5));
      col = mix(col, goldCol, inlay * 0.42);
      // Illuminated Gothic Stained-Glass Rose Window at (cx, 114), r = 38
      vec2 rC = vec2(cx, 114.0);
      float rR = (u_detail == 0) ? 31.0 : 38.0;
      float dr = length(d - rC);
      // Soft stained-glass aura inside the upper arch
      col += u_accent * exp(-max(0.0, dr - rR) * 0.09) * 0.14;
      if (dr < rR + 3.0 + aa) {
        float ang = atan(d.y - rC.y, d.x - rC.x);
        float rn = dr / rR;
        float petals = (u_detail == 0) ? 8.0 : 12.0;
        float sector = abs(fract((ang / 6.2831853) * petals + 0.5) - 0.5) * 2.0;
        // Jewel-toned stained glass gradient (deep sapphire/amethyst/accent)
        vec3 glass = mix(u_accent * 0.95, vec3(0.32, 0.42, 0.85), 0.35 + 0.35 * sin(ang * petals * 0.5));
        glass *= 0.65 + 0.55 * (1.0 - rn * 0.65) + 0.25 * smoothstep(0.35, 0.0, sector);
        // Specular light hitting upper-left of stained glass
        vec2 rp = (d - rC) / rR;
        glass += vec3(1.0, 0.96, 0.92) * exp(-dot(rp - vec2(-0.32, -0.35), rp - vec2(-0.32, -0.35)) * 4.5) * 0.24;
        // Dark lead tracery mullions (radial spokes + concentric trefoil rings)
        float spoke = 1.0 - smoothstep(0.04, 0.11, sector * rn);
        float ringMid = 1.0 - smoothstep(0.028, 0.055, abs(rn - 0.54));
        float ringIn = 1.0 - smoothstep(0.032, 0.062, abs(rn - 0.24));
        float lead = max(max(spoke, ringMid), ringIn);
        vec3 roseCol = mix(glass, vec3(0.08, 0.08, 0.11), lead * 0.88);
        // Central gold boss cabochon
        if (rn < 0.22) {
          float bossM = 1.0 - smoothstep(0.16, 0.22, rn);
          roseCol = mix(roseCol, goldCol * (0.75 + 0.35 * (1.0 - rn * 3.0)), bossM);
        }
        // Carved stone outer bezel around rose window
        float rBezel = 1.0 - smoothstep(1.8, 1.8 + aa, abs(dr - (rR + 1.0)));
        vec2 nr = normalize(d - rC + 1e-5);
        vec3 bezCol = mix(vec3(0.28, 0.27, 0.34), goldCol, 0.45) * (0.70 + 0.38 * dot(nr, lightDir));
        float mGlass = 1.0 - smoothstep(rR - aa, rR + aa, dr);
        col = mix(col, clamp(roseCol, 0.0, 1.0), mGlass);
        col = mix(col, clamp(bezCol, 0.0, 1.0), rBezel);
      }
      float a = mask * 0.96 * u_opacity;
      outCol = over(vec4(clamp(col, 0.0, 1.0) * a, a), outCol);
    }
  }
  // ── 4. ISLAMIC: Andalusian carved brass & lapis lazuli Shamsa astrolabe ──
  else if (u_faceId == 4) {
    float R = 142.0;
    float dSh = length(d - (vec2(cx, cy) + vec2(3.5, 5.0))) - (R + 1.0);
    outCol = vec4(0.0, 0.0, 0.0, (1.0 - smoothstep(-2.0, 12.0, dSh)) * 0.42 * u_opacity);
    vec2 p = d - vec2(cx, cy);
    float r = length(p);
    float mask = 1.0 - smoothstep(R - aa, R + aa, r);
    if (mask > 0.001) {
      vec2 nrm = p / max(r, 1e-4);
      float ndl = dot(nrm, lightDir);
      // Deep lapis lazuli radial dial
      vec3 lapisTop = mix(vec3(0.095, 0.125, 0.225), u_accent * 0.24, 0.22);
      vec3 lapisBot = mix(vec3(0.036, 0.048, 0.098), u_accent * 0.08, 0.14);
      vec3 col = mix(lapisTop, lapisBot, clamp(0.45 - ndl * 0.55, 0.0, 1.0));
      col += (hash21(floor(d * 1.4)) - 0.5) * 0.012;
      // Carved recessed Rub el Hizb (two concentric rotated squares)
      float s0 = sdRoundBox(p, vec2(85.0), 1.5);
      vec2 pr = vec2(p.x * 0.70710678 - p.y * 0.70710678, p.x * 0.70710678 + p.y * 0.70710678);
      float s45 = sdRoundBox(pr, vec2(85.0), 1.5);
      float starOuter = min(s0, s45);
      float starLine = 1.0 - smoothstep(1.3, 1.3 + aa, min(abs(s0), abs(s45)));
      float starIn = 1.0 - smoothstep(0.8, 0.8 + aa, min(abs(s0 + 9.0), abs(s45 + 9.0)));
      // Subtle recessed dark medallion behind the star
      float mStar = 1.0 - smoothstep(-aa, aa, starOuter);
      col = mix(col, col * 0.72, mStar * 0.45);
      col = mix(col, goldCol * (0.78 + 0.25 * ndl), starLine * 0.85);
      col = mix(col, goldCol, starIn * 0.38);
      // Inner recessed circular dial (r = 84) with inverted recess lighting
      float inR = 84.0;
      float inRim = smoothstep(-2.4, 0.0, r - inR) * (1.0 - smoothstep(0.0, 2.0, r - inR));
      if (r < inR) col *= 0.84;
      col *= 1.0 - max(0.0, ndl) * inRim * 0.48;
      col += goldCol * max(0.0, -ndl) * inRim * 0.22;
      float inGold = 1.0 - smoothstep(0.7, 0.7 + aa, abs(r - inR));
      col = mix(col, goldCol, inGold * 0.65);
      // 3D sculpted gold crescent moon at 12 o'clock (cx, cy - 102)
      vec2 cP = p - vec2(0.0, -101.0);
      float dMoon = max(length(cP) - 9.0, -(length(cP - vec2(3.6, -2.6)) - 7.8));
      float mMoon = 1.0 - smoothstep(-aa, aa, dMoon);
      if (mMoon > 0.01) {
        vec3 mCol = goldCol * (0.85 + 0.32 * clamp(-cP.x * 0.08 - cP.y * 0.08, -0.3, 1.0));
        col = mix(col, clamp(mCol + vec3(0.18), 0.0, 1.0), mMoon);
      }
      // Thick chamfered outer brass bezel (130..142)
      float bezMask = smoothstep(R - 11.5 - aa, R - 11.5 + aa, r);
      float bezProf = sin(clamp((r - (R - 11.5)) / 11.5, 0.0, 1.0) * 3.14159265);
      vec3 brassBase = mix(vec3(0.24, 0.20, 0.14), goldCol, 0.58);
      vec3 brassCol = brassBase * (0.48 + 0.58 * bezProf) * (0.72 + 0.42 * ndl);
      brassCol += vec3(1.0, 0.96, 0.86) * pow(max(0.0, ndl), 5.0) * bezProf * 0.36;
      col = mix(col, clamp(brassCol, 0.0, 1.0), bezMask);
      float a = mask * 0.97 * u_opacity;
      outCol = over(vec4(clamp(col, 0.0, 1.0) * a, a), outCol);
    }
  }
  // ── 5. EGYPTIAN: Battered Nubian basalt temple pylon + recessed royal shenu cartouche ──
  else if (u_faceId == 5) {
    vec2 pC = vec2(cx, (74.0 + 260.0) * 0.5);
    float sd = sdTrapezoid(d - pC, 192.0, 206.0, 93.0);
    float sdSh = sdTrapezoid(d - (pC + vec2(3.5, 5.0)), 193.0, 207.0, 94.0);
    outCol = vec4(0.0, 0.0, 0.0, (1.0 - smoothstep(-2.0, 11.0, sdSh)) * 0.42 * u_opacity);
    float mask = 1.0 - smoothstep(-aa, aa, sd);
    if (mask > 0.001) {
      vec2 uv = clamp(vec2((d.x - 20.0) / 400.0, (d.y - 74.0) / 186.0), 0.0, 1.0);
      vec3 topC = mix(vec3(0.165, 0.140, 0.112), u_accent * 0.18, 0.16);
      vec3 botC = mix(vec3(0.068, 0.056, 0.044), u_accent * 0.07, 0.12);
      vec3 col = mix(topC, botC, clamp(uv.x * 0.40 + uv.y * 0.72, 0.0, 1.0));
      col += (hash21(floor(d * 1.2)) - 0.5) * 0.020;  // carved basalt sandstone grain
      const float e = 0.85;
      vec2 nOut = normalize(vec2(
        sdTrapezoid(d + vec2(e, 0.0) - pC, 192.0, 206.0, 93.0) - sdTrapezoid(d - vec2(e, 0.0) - pC, 192.0, 206.0, 93.0),
        sdTrapezoid(d + vec2(0.0, e) - pC, 192.0, 206.0, 93.0) - sdTrapezoid(d - vec2(0.0, e) - pC, 192.0, 206.0, 93.0)
      ) + 1e-5);
      float bev = smoothstep(-3.6, -0.4, sd) * (1.0 - smoothstep(-0.2, aa, sd));
      float ndl = dot(nOut, lightDir);
      col += vec3(1.0, 0.94, 0.84) * max(0.0, ndl) * bev * 0.26;
      col *= 1.0 - max(0.0, -ndl) * bev * 0.46;
      // Recessed Royal Shenu Cartouche oval cavity [70..362] x [96..236]
      vec2 cC = vec2(216.0, 166.0);
      vec2 cH = vec2(146.0, 70.0);
      float sdCart = sdRoundBox(d - cC, cH, 70.0);
      float inMask = 1.0 - smoothstep(-aa, aa, sdCart);
      col = mix(col, col * 0.58, inMask * 0.85);
      float rim = smoothstep(-3.0, 0.0, sdCart) * (1.0 - smoothstep(0.0, 2.2, sdCart));
      float ndlIn = dot(sdRoundBoxGrad(d - cC, cH, 70.0), lightDir);
      col *= 1.0 - max(0.0, ndlIn) * rim * 0.55;
      col += goldCol * max(0.0, -ndlIn) * rim * 0.24;
      float cartGold = 1.0 - smoothstep(1.2, 1.2 + aa, abs(sdCart));
      col = mix(col, goldCol, cartGold * 0.82);
      float a = mask * 0.97 * u_opacity;
      outCol = over(vec4(clamp(col, 0.0, 1.0) * a, a), outCol);
    }
  }
  // ── 6. GREEK: Solid Pentelic dark-marble Parthenon temple + sculpted Gorgoneion boss ──
  else if (u_faceId == 6) {
    // Pediment triangle [(14, 74), (cx, 16), (W-14, 74)] + cella [30..W-30] x [74..258] + 3-step stylobate
    float sdPed = sdTriangle(d, vec2(14.0, 74.0), vec2(cx, 16.0), vec2(W - 14.0, 74.0));
    float sdCella = sdRoundBox(d - vec2(cx, 166.0), vec2(cx - 30.0, 92.0), 1.5);
    float sdSt1 = sdRoundBox(d - vec2(cx, 261.0), vec2(cx - 18.0, 3.5), 1.0);
    float sdSt2 = sdRoundBox(d - vec2(cx, 267.5), vec2(cx - 12.0, 3.5), 1.0);
    float sdSt3 = sdRoundBox(d - vec2(cx, 274.0), vec2(cx - 6.0, 3.5), 1.0);
    float sdAll = min(min(sdPed, sdCella), min(sdSt1, min(sdSt2, sdSt3)));
    vec2 ds = d - vec2(3.5, 5.0);
    float sdSh = min(min(sdTriangle(ds, vec2(14.0, 74.0), vec2(cx, 16.0), vec2(W - 14.0, 74.0)),
                         sdRoundBox(ds - vec2(cx, 166.0), vec2(cx - 30.0, 92.0), 1.5)),
                     sdRoundBox(ds - vec2(cx, 274.0), vec2(cx - 6.0, 3.5), 1.0));
    outCol = vec4(0.0, 0.0, 0.0, (1.0 - smoothstep(-2.0, 10.0, sdSh)) * 0.40 * u_opacity);
    float mask = 1.0 - smoothstep(-aa, aa, sdAll);
    if (mask > 0.001) {
      vec2 uv = clamp(d / vec2(W, H), 0.0, 1.0);
      vec3 topC = mix(vec3(0.145, 0.152, 0.195), u_accent * 0.16, 0.18);
      vec3 botC = mix(vec3(0.056, 0.060, 0.086), u_accent * 0.07, 0.12);
      vec3 col = mix(topC, botC, clamp(uv.x * 0.42 + uv.y * 0.70, 0.0, 1.0));
      // Subtle diagonal Pentelic marble veining
      float vein = sin(d.x * 0.055 + d.y * 0.09 + sin(d.x * 0.025) * 2.2) * 0.5 + 0.5;
      col += vec3(0.75, 0.78, 0.88) * pow(vein, 7.0) * 0.045;
      col += (hash21(floor(d * 1.4)) - 0.5) * 0.012;
      // Recessed dark tympanum inside the triangular pediment
      float sdTymp = sdTriangle(d, vec2(48.0, 68.0), vec2(cx, 26.0), vec2(W - 48.0, 68.0));
      float mTymp = 1.0 - smoothstep(-aa, aa, sdTymp);
      col = mix(col, col * 0.56, mTymp * 0.88);
      float tympRim = 1.0 - smoothstep(0.8, 0.8 + aa, abs(sdTymp));
      col = mix(col, goldCol, tympRim * 0.55);
      // 3D sculpted golden Gorgoneion sun-rosette boss in the tympanum (cx, 51), r = 10.5
      vec2 gC = vec2(cx, 51.0);
      float gR = 10.5;
      float dg = length(d - gC);
      if (dg < gR + 1.5 + aa) {
        float mg = 1.0 - smoothstep(gR - aa, gR + aa, dg);
        vec2 sp = (d - gC) / gR;
        float z = sqrt(max(0.0, 1.0 - dot(sp, sp)));
        vec3 N = normalize(vec3(sp.x, sp.y, z));
        vec3 L = normalize(vec3(-0.48, -0.58, 0.66));
        float diff = clamp(dot(N, L), 0.0, 1.0);
        float spec = pow(clamp(dot(N, normalize(L + vec3(0.0, 0.0, 1.0))), 0.0, 1.0), 20.0);
        vec3 gCol = goldCol * (0.45 + 0.68 * diff) + vec3(1.0, 0.98, 0.90) * (spec * 0.45);
        col = mix(col, clamp(gCol, 0.0, 1.0), mg);
      }
      // Recessed dark cella interior
      vec2 inC = vec2(cx, 166.0), inH = vec2(cx - 56.0, 68.0);
      float sdIn = sdRoundBox(d - inC, inH, 2.0);
      float mIn = 1.0 - smoothstep(-aa, aa, sdIn);
      col = mix(col, col * 0.72, mIn * 0.68);
      // Top-left bevel highlight on stylobate steps & pediment eaves
      float stepHi = max(1.0 - smoothstep(0.0, 1.6, abs(d.y - 258.0)),
                         max(1.0 - smoothstep(0.0, 1.6, abs(d.y - 264.5)),
                             1.0 - smoothstep(0.0, 1.6, abs(d.y - 271.0))));
      col += vec3(0.86, 0.88, 0.96) * stepHi * 0.16;
      float pedRim = 1.0 - smoothstep(0.9, 0.9 + aa, abs(sdPed + 1.0));
      col = mix(col, mix(vec3(0.72, 0.74, 0.82), goldCol, 0.35), pedRim * 0.55);
      float a = mask * 0.97 * u_opacity;
      outCol = over(vec4(clamp(col, 0.0, 1.0) * a, a), outCol);
    }
  }
  // ── 7. ROMAN: Imperial brushed-bronze & obsidian horological watch case ──
  else if (u_faceId == 7) {
    float R = 115.0;
    float dSh = length(d - (vec2(cx, cy) + vec2(3.5, 5.5))) - (R + 1.0);
    outCol = vec4(0.0, 0.0, 0.0, (1.0 - smoothstep(-2.0, 12.0, dSh)) * 0.44 * u_opacity);
    vec2 p = d - vec2(cx, cy);
    float r = length(p);
    float mask = 1.0 - smoothstep(R - aa, R + aa, r);
    if (mask > 0.001) {
      vec2 nrm = p / max(r, 1e-4);
      float ndl = dot(nrm, lightDir);
      // Sunburst-brushed obsidian watch dial
      float ang = atan(p.y, p.x);
      float sunb = 0.5 + 0.5 * cos(ang * 2.0 + 1.15);
      vec3 dialTop = mix(vec3(0.115, 0.110, 0.145), u_accent * 0.18, 0.16);
      vec3 dialBot = mix(vec3(0.044, 0.042, 0.062), u_accent * 0.06, 0.12);
      vec3 col = mix(dialTop, dialBot, clamp(0.46 - ndl * 0.52, 0.0, 1.0));
      col += vec3(0.85, 0.82, 0.92) * (sunb * 0.032);
      col += (hash21(floor(d * 1.6)) - 0.5) * 0.010;
      // Recessed inner guilloche chapter ring (r = 79)
      float inR = 79.0;
      if (r < inR) {
        float guill = sin(r * 1.45) * 0.5 + 0.5;
        col = col * 0.86 + vec3(0.014) * guill;
      }
      float inRim = smoothstep(-2.2, 0.0, r - inR) * (1.0 - smoothstep(0.0, 1.8, r - inR));
      col *= 1.0 - max(0.0, ndl) * inRim * 0.48;
      col += goldCol * max(0.0, -ndl) * inRim * 0.22;
      col = mix(col, goldCol, (1.0 - smoothstep(0.6, 0.6 + aa, abs(r - inR))) * 0.55);
      // Curved sapphire crystal subtle reflection in upper-left quadrant
      float glass = smoothstep(0.35, -0.35, (p.x * 0.58 + p.y * 0.81) / R) * smoothstep(R * 0.94, R * 0.35, r);
      col += vec3(0.92, 0.94, 1.0) * (glass * 0.048);
      // Thick chamfered imperial bronze outer bezel (107..115)
      float bezMask = smoothstep(R - 7.8 - aa, R - 7.8 + aa, r);
      float bezProf = sin(clamp((r - (R - 7.8)) / 7.8, 0.0, 1.0) * 3.14159265);
      vec3 bronze = mix(vec3(0.24, 0.20, 0.15), goldCol, 0.55);
      vec3 bezCol = bronze * (0.50 + 0.56 * bezProf) * (0.72 + 0.42 * ndl);
      bezCol += vec3(1.0, 0.96, 0.88) * pow(max(0.0, ndl), 5.0) * bezProf * 0.38;
      col = mix(col, clamp(bezCol, 0.0, 1.0), bezMask);
      float a = mask * 0.98 * u_opacity;
      outCol = over(vec4(clamp(col, 0.0, 1.0) * a, a), outCol);
    }
  }

  fragColor = outCol;
}
)";

// Single-pass analytic GLES 3.00 shader for the 5 physical horology & instrument faces:
// 1=analog (Swiss dark-slate watch case + chamfered steel bezel + sapphire sheen),
// 2=flip (mechanical split-flap tiles with top/bottom half lighting & bevels),
// 3=rings (anodized chronometer case + 3 recessed concave groove tracks),
// 4=orbit (obsidian astronomical orrery + etched grooves + domed central core),
// 5=neon (smoked-glass frame + interior colored bounce + 3D glass neon border tube).
constexpr const char* kHorologyCraftFrag = R"(#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_surface;
uniform vec2 u_offset;
uniform float u_scale;
uniform vec4 u_faceRect;
uniform vec3 u_accent;
uniform vec3 u_ink;
uniform float u_opacity;
uniform int u_faceId;
uniform int u_cardCount;
uniform vec4 u_cards[6];
uniform float u_cardR[6];
uniform vec3 u_cardCol;

float sdRoundBox(vec2 p, vec2 b, float r) {
  vec2 q = abs(p) - b + r;
  return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - r;
}

vec2 sdRoundBoxGrad(vec2 p, vec2 b, float r) {
  const float e = 0.75;
  return normalize(vec2(
    sdRoundBox(p + vec2(e, 0.0), b, r) - sdRoundBox(p - vec2(e, 0.0), b, r),
    sdRoundBox(p + vec2(0.0, e), b, r) - sdRoundBox(p - vec2(0.0, e), b, r)
  ) + 1e-5);
}

float hash21(vec2 p) {
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}

vec4 over(vec4 top, vec4 bot) {
  return vec4(top.rgb + bot.rgb * (1.0 - top.a), top.a + bot.a * (1.0 - top.a));
}

void main() {
  vec2 px = v_uv * u_surface;
  vec2 dAbs = (px - u_offset) / max(0.001, u_scale);
  vec2 d = dAbs - u_faceRect.xy;
  float aa = max(0.65, 1.0 / max(0.25, u_scale));
  float W = u_faceRect.z, H = u_faceRect.w;
  float cx = W * 0.5, cy = H * 0.5;
  vec2 lightDir = normalize(vec2(-0.58, -0.81));
  vec4 outCol = vec4(0.0);

  // ── 1. ANALOG: Precision machined dark-slate Swiss watch case ──
  if (u_faceId == 1) {
    float R = 110.0;
    vec2 p = d - vec2(cx, cy);
    float dSh = length(p - vec2(3.2, 5.2)) - (R + 1.0);
    outCol = vec4(0.0, 0.0, 0.0, (1.0 - smoothstep(-2.0, 11.0, dSh)) * 0.42 * u_opacity);
    float r = length(p);
    float mask = 1.0 - smoothstep(R - aa, R + aa, r);
    if (mask > 0.001) {
      vec2 nrm = p / max(r, 1e-4);
      float ndl = dot(nrm, lightDir);
      float ang = atan(p.y, p.x);
      float sunb = 0.5 + 0.5 * cos(ang * 2.0 + 1.15);
      vec3 topC = mix(vec3(0.118, 0.122, 0.162), u_accent * 0.16, 0.14);
      vec3 botC = mix(vec3(0.048, 0.050, 0.072), u_accent * 0.06, 0.10);
      vec3 col = mix(topC, botC, clamp(0.46 - ndl * 0.52, 0.0, 1.0));
      col += vec3(0.86, 0.88, 0.96) * (sunb * 0.028);
      col += (hash21(floor(d * 1.6)) - 0.5) * 0.010;
      // Subtle recessed inner chapter ring (r = 84)
      float inR = 84.0;
      if (r < inR) col *= 0.90;
      float inRim = smoothstep(-2.0, 0.0, r - inR) * (1.0 - smoothstep(0.0, 1.6, r - inR));
      col *= 1.0 - max(0.0, ndl) * inRim * 0.42;
      col += vec3(0.90, 0.92, 1.0) * max(0.0, -ndl) * inRim * 0.14;
      // Sapphire crystal subtle upper-left sheen
      float glass = smoothstep(0.32, -0.36, (p.x * 0.58 + p.y * 0.81) / R) * smoothstep(R * 0.94, R * 0.35, r);
      col += vec3(0.92, 0.95, 1.0) * (glass * 0.052);
      // Chamfered brushed-steel outer bezel (103..110)
      float bezMask = smoothstep(R - 6.8 - aa, R - 6.8 + aa, r);
      float bezProf = sin(clamp((r - (R - 6.8)) / 6.8, 0.0, 1.0) * 3.14159265);
      vec3 steel = vec3(0.32, 0.33, 0.38) * (0.48 + 0.58 * bezProf) * (0.72 + 0.44 * ndl);
      steel += vec3(1.0) * pow(max(0.0, ndl), 5.0) * bezProf * 0.40;
      col = mix(col, clamp(steel, 0.0, 1.0), bezMask);
      float a = mask * 0.98 * u_opacity;
      outCol = over(vec4(clamp(col, 0.0, 1.0) * a, a), outCol);
    }
  }
  // ── 2. FLIP: Mechanical split-flap departure-board tiles ──
  else if (u_faceId == 2) {
    for (int i = 0; i < 6; ++i) {
      if (i >= u_cardCount) break;
      vec4 cr = u_cards[i];
      vec2 cC = cr.xy + cr.zw * 0.5;
      vec2 cH = cr.zw * 0.5;
      float rad = min(u_cardR[i], min(cH.x, cH.y));
      float sdSh = sdRoundBox(dAbs - (cC + vec2(1.0, 1.8)), cH, rad);
      float shA = (1.0 - smoothstep(-0.5, 3.2, sdSh)) * 0.36 * u_opacity;
      outCol = over(vec4(0.0, 0.0, 0.0, shA), outCol);
      float sd = sdRoundBox(dAbs - cC, cH, rad);
      float mask = 1.0 - smoothstep(-aa, aa, sd);
      if (mask > 0.001) {
        vec2 uv = clamp((dAbs - cr.xy) / max(cr.zw, vec2(1.0)), 0.0, 1.0);
        // Respect custom card color (e.g. default dark graphite or edited crimson)
        vec3 base = max(u_cardCol, vec3(0.065, 0.066, 0.082));
        // Physical split-flap half-plane lighting: upper flap catches key light, lower flap slightly recessed
        float lower = smoothstep(0.495, 0.515, uv.y);
        vec3 topCol = base * mix(1.36, 1.06, uv.y * 2.0) + vec3(0.032, 0.032, 0.042) * (1.0 - uv.y * 1.6);
        vec3 botCol = base * mix(0.84, 0.68, (uv.y - 0.5) * 2.0);
        vec3 col = mix(topCol, botCol, lower);
        col += (hash21(floor(dAbs * 1.5)) - 0.5) * 0.010;
        // Top-left specular chamfer rim + bottom-right bevel shadow
        float bev = smoothstep(-2.8, -0.3, sd) * (1.0 - smoothstep(-0.2, aa, sd));
        float ndl = dot(sdRoundBoxGrad(dAbs - cC, cH, rad), lightDir);
        col += vec3(1.0) * max(0.0, ndl) * bev * 0.28;
        col *= 1.0 - max(0.0, -ndl) * bev * 0.44;
        // Subtle recessed inner lip around the hinge fold
        float hingeAO = exp(-abs(uv.y - 0.5) * 32.0);
        col *= 1.0 - hingeAO * 0.36;
        float a = mask * 0.97 * u_opacity;
        outCol = over(vec4(clamp(col, 0.0, 1.0) * a, a), outCol);
      }
    }
  }
  // ── 3. RINGS: Anodized chronometer dial + 3 recessed concave groove tracks ──
  else if (u_faceId == 3) {
    float R = 113.0;
    vec2 p = d - vec2(cx, cy);
    float dSh = length(p - vec2(3.2, 5.0)) - (R + 1.0);
    outCol = vec4(0.0, 0.0, 0.0, (1.0 - smoothstep(-2.0, 11.0, dSh)) * 0.42 * u_opacity);
    float r = length(p);
    float mask = 1.0 - smoothstep(R - aa, R + aa, r);
    if (mask > 0.001) {
      vec2 nrm = p / max(r, 1e-4);
      float ndl = dot(nrm, lightDir);
      vec3 topC = mix(vec3(0.112, 0.115, 0.158), u_accent * 0.16, 0.14);
      vec3 botC = mix(vec3(0.044, 0.046, 0.068), u_accent * 0.06, 0.10);
      vec3 col = mix(topC, botC, clamp(0.46 - ndl * 0.52, 0.0, 1.0));
      col += (hash21(floor(d * 1.5)) - 0.5) * 0.010;
      // 3 recessed circular chronometer groove tracks matching faceRings radii
      float lineW = W * 0.048;
      float gap = lineW * 1.72;
      float r0 = W * 0.5 - lineW * 0.7 - 10.0;
      for (int i = 0; i < 3; ++i) {
        float ri = r0 - float(2 - i) * gap;
        float dg = abs(r - ri) - (lineW * 0.5 + 0.8);
        float inG = 1.0 - smoothstep(-aa, aa, dg);
        if (inG > 0.01) {
          // Concave groove shading: dark cavity + directional inner wall AO & catch-light
          float wall = (r - ri) / (lineW * 0.5 + 0.8);
          vec3 gCol = col * 0.48;
          gCol += vec3(0.85, 0.88, 1.0) * max(0.0, wall * ndl) * 0.10;
          gCol *= 1.0 - max(0.0, -wall * ndl) * 0.35;
          col = mix(col, gCol, inG);
        }
      }
      // Chamfered metallic outer bezel (108..113)
      float bezMask = smoothstep(R - 4.8 - aa, R - 4.8 + aa, r);
      float bezProf = sin(clamp((r - (R - 4.8)) / 4.8, 0.0, 1.0) * 3.14159265);
      vec3 bez = vec3(0.30, 0.31, 0.38) * (0.50 + 0.56 * bezProf) * (0.72 + 0.44 * ndl);
      bez += vec3(1.0) * pow(max(0.0, ndl), 5.0) * bezProf * 0.36;
      col = mix(col, clamp(bez, 0.0, 1.0), bezMask);
      float a = mask * 0.97 * u_opacity;
      outCol = over(vec4(clamp(col, 0.0, 1.0) * a, a), outCol);
    }
  }
  // ── 4. ORBIT: Obsidian astronomical orrery + etched grooves + domed central core ──
  else if (u_faceId == 4) {
    float R = 138.0;
    vec2 p = d - vec2(cx, cy);
    float dSh = length(p - vec2(3.2, 5.2)) - (R + 1.0);
    outCol = vec4(0.0, 0.0, 0.0, (1.0 - smoothstep(-2.0, 11.0, dSh)) * 0.44 * u_opacity);
    float r = length(p);
    float mask = 1.0 - smoothstep(R - aa, R + aa, r);
    if (mask > 0.001) {
      vec2 nrm = p / max(r, 1e-4);
      float ndl = dot(nrm, lightDir);
      vec3 topC = mix(vec3(0.095, 0.102, 0.155), u_accent * 0.18, 0.16);
      vec3 botC = mix(vec3(0.036, 0.040, 0.068), u_accent * 0.06, 0.12);
      vec3 col = mix(topC, botC, clamp(0.46 - ndl * 0.52, 0.0, 1.0));
      col += (hash21(floor(d * 1.5)) - 0.5) * 0.010;
      // 3 finely etched concentric orbital grooves (74, 100, 124)
      float orbR[3] = float[3](74.0, 100.0, 124.0);
      for (int i = 0; i < 3; ++i) {
        float tr = 1.0 - smoothstep(0.9, 0.9 + aa, abs(r - orbR[i]));
        col = mix(col, vec3(0.025, 0.028, 0.045), tr * 0.72);
        float hi = 1.0 - smoothstep(0.5, 0.5 + aa, abs(r - (orbR[i] + 1.2)));
        col += vec3(0.75, 0.78, 0.92) * hi * max(0.0, -ndl) * 0.18;
      }
      // Raised domed central core (r = 54) with cast shadow & metallic bezel
      float coreR = 54.0;
      float dCSh = length(p - vec2(2.4, 3.6)) - coreR;
      col *= 1.0 - (1.0 - smoothstep(-1.5, 6.0, dCSh)) * 0.52;
      if (r < coreR + 2.5 + aa) {
        float cm = 1.0 - smoothstep(coreR - aa, coreR + aa, r);
        vec3 coreCol = mix(vec3(0.115, 0.120, 0.175), vec3(0.042, 0.045, 0.075), clamp(0.45 - ndl * 0.55, 0.0, 1.0));
        float cGlass = smoothstep(0.28, -0.35, (p.x * 0.58 + p.y * 0.81) / coreR);
        coreCol += vec3(0.90, 0.94, 1.0) * (cGlass * 0.065);
        col = mix(col, coreCol, cm);
        float cRim = 1.0 - smoothstep(1.2, 1.2 + aa, abs(r - coreR));
        col = mix(col, mix(vec3(0.52, 0.54, 0.64), u_accent, 0.35) * (0.72 + 0.38 * ndl), cRim * 0.88);
      }
      // Precision outer metallic bezel (134..138)
      float bezMask = smoothstep(R - 4.2 - aa, R - 4.2 + aa, r);
      float bezProf = sin(clamp((r - (R - 4.2)) / 4.2, 0.0, 1.0) * 3.14159265);
      vec3 bez = mix(vec3(0.32, 0.33, 0.42), u_accent, 0.22) * (0.52 + 0.55 * bezProf) * (0.72 + 0.42 * ndl);
      bez += vec3(1.0) * pow(max(0.0, ndl), 5.0) * bezProf * 0.35;
      col = mix(col, clamp(bez, 0.0, 1.0), bezMask);
      float a = mask * 0.97 * u_opacity;
      outCol = over(vec4(clamp(col, 0.0, 1.0) * a, a), outCol);
    }
  }
  // ── 5. NEON: Smoked-acrylic instrument case + interior light bounce + 3D neon glass tube ──
  else if (u_faceId == 5) {
    vec2 bC = vec2(cx, cy), bH = vec2(cx - 8.0, cy - 8.0);
    float sd = sdRoundBox(d - bC, bH, 24.0);
    float sdSh = sdRoundBox(d - (bC + vec2(3.5, 5.5)), bH + vec2(1.0), 25.0);
    outCol = vec4(0.0, 0.0, 0.0, (1.0 - smoothstep(-2.0, 12.0, sdSh)) * 0.44 * u_opacity);
    float mask = 1.0 - smoothstep(-aa, aa, sd);
    if (mask > 0.001) {
      vec2 uv = clamp((d - (bC - bH)) / (bH * 2.0), 0.0, 1.0);
      vec3 col = mix(vec3(0.075, 0.075, 0.112), vec3(0.032, 0.032, 0.052), clamp(uv.x * 0.35 + uv.y * 0.72, 0.0, 1.0));
      col += (hash21(floor(d * 1.5)) - 0.5) * 0.008;
      // Recessed neon tube channel [15..W-15] x [15..H-15], r = 18
      float sdTube = sdRoundBox(d - bC, bH - vec2(7.0, 7.0), 18.0);
      float dt = abs(sdTube);
      // Realistic colored neon light bounce illuminating the dark smoked interior walls
      float bounce = exp(-dt * 0.085) * 0.34;
      vec3 neonCol = mix(u_accent, vec3(0.95, 0.92, 1.0), 0.18);
      col += neonCol * bounce;
      // 3D cylindrical glass neon tube (bright incandescent core + soft colored sheath)
      float sheath = exp(-dt * 0.45) * 0.72;
      float core = 1.0 - smoothstep(1.1, 2.2, dt);
      col += neonCol * sheath;
      col = mix(col, mix(neonCol, vec3(1.0, 0.99, 1.0), 0.78), core);
      // Soft ACES-like highlight compression so the tube looks incandescent, not clipped flat
      col = col / (1.0 + col * 0.25);
      // Chamfered brushed-aluminum outer housing bevel
      float bev = smoothstep(-3.4, -0.4, sd) * (1.0 - smoothstep(-0.2, aa, sd));
      float ndl = dot(sdRoundBoxGrad(d - bC, bH, 24.0), lightDir);
      col += vec3(0.94, 0.95, 1.0) * max(0.0, ndl) * bev * 0.32;
      col *= 1.0 - max(0.0, -ndl) * bev * 0.46;
      float a = mask * 0.97 * u_opacity;
      outCol = over(vec4(clamp(col, 0.0, 1.0) * a, a), outCol);
    }
  }

  fragColor = outCol;
}
)";
}  // namespace

void ClockWidget::draw(const DrawContext& ctx) {
  Scene sc = build(currentTime());
  if (sc.w <= 0 || sc.h <= 0) return;
  // Fit the design into the box, centred, with a small margin. The design's
  // size comes from font metrics; decorative fonts paint past them (brush
  // strokes, swashes, slanted letters), so it is grown to everything its text
  // really draws, or that would be cut at the widget's edge.
  float x0 = 0, y0 = 0, x1 = sc.w, y1 = sc.h;
  for (const Item& it : sc.items) {
    if (it.kind != Item::Text || it.text.empty()) continue;
    const TextRenderer::Ink ink = TextRenderer::measureInk(it.text, it.style);
    const float cy = it.y + ink.boxH / 2;  // drawn scaled by sy about its box's centre
    const float ta = cy + (it.y + ink.y - cy) * it.sy, tb = cy + (it.y + ink.y + ink.h - cy) * it.sy;
    x0 = std::min(x0, it.x + ink.x);
    x1 = std::max(x1, it.x + ink.x + ink.w);
    y0 = std::min(y0, std::min(ta, tb));
    y1 = std::max(y1, std::max(ta, tb));
  }
  const float margin = (m_cfg.face == "flip" || m_cfg.face == "stacked" || m_cfg.face == "column") ? 7.0F : 4.0F;
  const float bw = std::max(1.0F, x1 - x0), bh = std::max(1.0F, y1 - y0);
  const float k = std::min((ctx.w - 2 * margin) / bw, (ctx.h - 2 * margin) / bh);
  const float ox = (m_cfg.align == "left"    ? margin
                    : m_cfg.align == "right" ? (ctx.w - margin - bw * k)
                                             : (ctx.w - bw * k) / 2) -
                   x0 * k;
  const float oy = (m_cfg.valign == "top"      ? margin
                    : m_cfg.valign == "bottom" ? (ctx.h - margin - bh * k)
                                               : (ctx.h - bh * k) / 2) -
                   y0 * k;
  const float op = static_cast<float>(m_cfg.opacity);

  const ThemeSpec* activeTheme = resolveActiveTheme(m_cfg.theme);
  const float themeTime = (activeTheme && (activeTheme->clock.animated || activeTheme->surface.animated))
                              ? static_cast<float>(ctx.now)
                              : 0.0F;
  if (activeTheme) {
    m_themeColors = activeTheme->palette.resolve(m_noct);
    m_themeRender.drawSurfaceBackdrop(*activeTheme, nullptr, activeTheme->clock.shader, 0, 0, ctx.w,
                                      ctx.h, ctx.w, ctx.h, m_themeColors, themeTime, op);
    // Custom analog sprite clock: dial + rotated hands around clock.pivot
    if (activeTheme->clock.dial.valid()) {
      const float dialSize = std::min(ctx.w, ctx.h) * 0.92F;
      const float dx = (ctx.w - dialSize) * 0.5F;
      const float dy = (ctx.h - dialSize) * 0.5F;
      m_themeRender.drawSprite(*activeTheme, activeTheme->clock.dial, dx, dy, dialSize, dialSize,
                               ctx.w, ctx.h, m_themeColors, op);
      const std::time_t nowT = currentTime();
      std::tm lt{};
      localtime_r(&nowT, &lt);
      constexpr float kTwoPi = 6.283185307F;
      const float secAng = (static_cast<float>(lt.tm_sec) / 60.0F) * kTwoPi;
      const float minAng = ((static_cast<float>(lt.tm_min) + static_cast<float>(lt.tm_sec) / 60.0F) / 60.0F) * kTwoPi;
      const float hrAng = ((static_cast<float>(lt.tm_hour % 12) + static_cast<float>(lt.tm_min) / 60.0F) / 12.0F) * kTwoPi;
      const float pivX = activeTheme->clock.pivot[0];
      const float pivY = activeTheme->clock.pivot[1];
      const float cx = ctx.w * 0.5F;
      const float cy = ctx.h * 0.5F;
      auto drawHand = [&](const SpriteRef& hand, float lenFrac, float widthFrac, float ang) {
        if (!hand.valid()) return;
        const float hh = dialSize * lenFrac;
        const float hw = dialSize * widthFrac;
        m_themeRender.drawRotatedSprite(*activeTheme, hand, cx - hw * pivX, cy - hh * pivY, hw, hh,
                                        pivX, pivY, ang, ctx.w, ctx.h, m_themeColors, op);
      };
      drawHand(activeTheme->clock.hourHand, 0.34F, 0.08F, hrAng);
      drawHand(activeTheme->clock.minuteHand, 0.44F, 0.06F, minAng);
      if (m_cfg.seconds) drawHand(activeTheme->clock.secondHand, 0.46F, 0.035F, secAng);
      m_themeRender.drawSurfaceForeground(*activeTheme, activeTheme->clock.overlayShader, 0, 0,
                                          ctx.w, ctx.h, ctx.w, ctx.h, m_themeColors, themeTime, op);
      return;
    }
  }

  // Single-pass analytic lacquer / bevel / 3D solar cabochon / seigaiha shader
  // for the Japanese handcrafted timepiece before Canvas draws torii & text.
  if (m_cfg.face == "japanese") {
    if (!m_jpLacquer.valid()) m_jpLacquer.create(kJpLacquerVert, kJpLacquerFrag, "jp_lacquer");
    if (m_jpLacquer.valid()) {
      glUseProgram(m_jpLacquer.id());
      glUniform2f(m_jpLacquer.uniform("u_surface"), ctx.w, ctx.h);
      glUniform2f(m_jpLacquer.uniform("u_offset"), ox, oy);
      glUniform1f(m_jpLacquer.uniform("u_scale"), k);
      glUniform2f(m_jpLacquer.uniform("u_design"), sc.w, sc.h);
      glUniform3f(m_jpLacquer.uniform("u_accent"), m_accent.r, m_accent.g, m_accent.b);
      glUniform3f(m_jpLacquer.uniform("u_ink"), m_ink.r, m_ink.g, m_ink.b);
      glUniform1f(m_jpLacquer.uniform("u_opacity"), op);
      glUniform1i(m_jpLacquer.uniform("u_detail"), ornamentDetailLvl(m_cfg.ornamentDetail));
      glEnable(GL_BLEND);
      glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
      drawUnitQuad();
      glDisable(GL_BLEND);
    }
  } else {
    const int cultId = m_cfg.face == "chinese" ? 1
                     : m_cfg.face == "korean"  ? 2
                     : m_cfg.face == "medieval" ? 3
                     : m_cfg.face == "islamic"  ? 4
                     : m_cfg.face == "egyptian" ? 5
                     : m_cfg.face == "greek"    ? 6
                     : m_cfg.face == "roman"    ? 7
                                                : 0;
    const int horoId = m_cfg.face == "analog" ? 1
                     : m_cfg.face == "flip"   ? 2
                     : m_cfg.face == "rings"  ? 3
                     : m_cfg.face == "orbit"  ? 4
                     : m_cfg.face == "neon"   ? 5
                                              : 0;
    if (cultId > 0) {
      if (!m_culturalCraft.valid()) m_culturalCraft.create(kJpLacquerVert, kCulturalCraftFrag, "cultural_craft");
      if (m_culturalCraft.valid()) {
        glUseProgram(m_culturalCraft.id());
        glUniform2f(m_culturalCraft.uniform("u_surface"), ctx.w, ctx.h);
        glUniform2f(m_culturalCraft.uniform("u_offset"), ox, oy);
        glUniform1f(m_culturalCraft.uniform("u_scale"), k);
        glUniform4f(m_culturalCraft.uniform("u_faceRect"), sc.faceX, sc.faceY, sc.faceW, sc.faceH);
        glUniform3f(m_culturalCraft.uniform("u_accent"), m_accent.r, m_accent.g, m_accent.b);
        glUniform3f(m_culturalCraft.uniform("u_ink"), m_ink.r, m_ink.g, m_ink.b);
        glUniform1f(m_culturalCraft.uniform("u_opacity"), op);
        glUniform1i(m_culturalCraft.uniform("u_detail"), ornamentDetailLvl(m_cfg.ornamentDetail));
        glUniform1i(m_culturalCraft.uniform("u_faceId"), cultId);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        drawUnitQuad();
        glDisable(GL_BLEND);
      }
    } else if (horoId > 0) {
      if (!m_horologyCraft.valid()) m_horologyCraft.create(kJpLacquerVert, kHorologyCraftFrag, "horology_craft");
      if (m_horologyCraft.valid()) {
        glUseProgram(m_horologyCraft.id());
        glUniform2f(m_horologyCraft.uniform("u_surface"), ctx.w, ctx.h);
        glUniform2f(m_horologyCraft.uniform("u_offset"), ox, oy);
        glUniform1f(m_horologyCraft.uniform("u_scale"), k);
        glUniform4f(m_horologyCraft.uniform("u_faceRect"), sc.faceX, sc.faceY, sc.faceW, sc.faceH);
        glUniform3f(m_horologyCraft.uniform("u_accent"), m_accent.r, m_accent.g, m_accent.b);
        glUniform3f(m_horologyCraft.uniform("u_ink"), m_ink.r, m_ink.g, m_ink.b);
        glUniform1f(m_horologyCraft.uniform("u_opacity"), op);
        glUniform1i(m_horologyCraft.uniform("u_faceId"), horoId);
        const int cardCount = static_cast<int>(std::min<size_t>(sc.flipCards.size(), 6));
        glUniform1i(m_horologyCraft.uniform("u_cardCount"), cardCount);
        float rects[24] = {};
        float rads[6] = {};
        for (int i = 0; i < cardCount; ++i) {
          rects[i * 4 + 0] = sc.flipCards[i].x;
          rects[i * 4 + 1] = sc.flipCards[i].y;
          rects[i * 4 + 2] = sc.flipCards[i].w;
          rects[i * 4 + 3] = sc.flipCards[i].h;
          rads[i] = sc.flipCards[i].r;
        }
        glUniform4fv(m_horologyCraft.uniform("u_cards"), 6, rects);
        glUniform1fv(m_horologyCraft.uniform("u_cardR"), 6, rads);
        glUniform3f(m_horologyCraft.uniform("u_cardCol"), sc.flipColor.r, sc.flipColor.g, sc.flipColor.b);
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        drawUnitQuad();
        glDisable(GL_BLEND);
      }
    }
  }

  m_canvas.begin(ctx.w, ctx.h, ctx.scale, ctx.text);
  // Optional contrasted two-tone split badges behind hours/minutes ([clock].split_badges = true)
  if (activeTheme && activeTheme->clock.splitBadges) {
    const float padX = ctx.w * 0.06F;
    const float padY = ctx.h * 0.10F;
    const float gap = std::max(8.0F, ctx.w * 0.035F);
    const float bh = ctx.h * 0.56F;
    const float bw = (ctx.w - padX * 2.0F - gap) * 0.5F;
    const float rad = std::clamp(bh * 0.14F, 4.0F, 12.0F);
    const Color leftC = m_themeColors.secondary;
    const Color rightC = m_themeColors.primary;
    const Color bdDark{0.03F, 0.05F, 0.07F, 0.90F * op};
    m_canvas.roundRect(padX, padY + 2.0F, bw, bh, rad, Color{0, 0, 0, 0.32F * op});
    m_canvas.roundRect(padX, padY, bw, bh, rad, Color{leftC.r, leftC.g, leftC.b, 0.88F * op}, 2.0F,
                       bdDark);
    const float rx = padX + bw + gap;
    m_canvas.roundRect(rx, padY + 2.0F, bw, bh, rad, Color{0, 0, 0, 0.32F * op});
    m_canvas.roundRect(rx, padY, bw, bh, rad, Color{rightC.r, rightC.g, rightC.b, 0.88F * op}, 2.0F,
                       bdDark);
  }
  m_canvas.setTransform(k, ox, oy);
  // Floating typographic faces get a crisp directional contact shadow by default
  // so pale ink remains legible on both light and dark wallpapers.
  const bool floatingTypo = m_cfg.face == "digital" || m_cfg.face == "minimal" || m_cfg.face == "grand" ||
                            m_cfg.face == "column" || m_cfg.face == "outline" || m_cfg.face == "stacked" ||
                            m_cfg.face == "bighour" || m_cfg.face == "metal" || m_cfg.face == "goodnight";
  const bool drawShadow = m_cfg.shadow > 0.001 || (floatingTypo && m_cfg.plate == "none");
  const Color shColor =
      m_cfg.shadow > 0.001
          ? withAlpha(m_noct.color(m_cfg.shadowColor, Color{0, 0, 0, 1}), static_cast<float>(m_cfg.shadow) * op)
          : Color{0.02F, 0.02F, 0.04F, 0.56F * op};
  for (const Item& it : sc.items) {
    Color c = withAlpha(it.color, op);
    switch (it.kind) {
      case Item::Text:
        if (drawShadow && it.blur <= 0.0F) {
          const bool userSh = m_cfg.shadow > 0.001;
          const float shBlur = userSh ? std::max(2.0F, it.style.size * 0.09F)
                                      : (it.style.stroke > 0.0F ? 0.0F : std::clamp(it.style.size * 0.022F, 0.8F, 2.2F));
          const float shOff = userSh ? std::max(1.0F, it.style.size * 0.03F)
                                     : std::clamp(it.style.size * 0.016F, 0.9F, 2.0F);
          m_canvas.text(it.text, it.style, it.x + shOff * 0.8F, it.y + shOff, shColor, it.opacity, it.sy, shBlur);
        }
        m_canvas.text(it.text, it.style, it.x, it.y, c, it.opacity, it.sy, it.blur);
        break;
      case Item::Rect: m_canvas.roundRect(it.x, it.y, it.w, it.h, it.r, c, it.strokeW, withAlpha(it.stroke, op)); break;
      case Item::Circle: m_canvas.circle(it.x, it.y, it.r, c, it.strokeW, withAlpha(it.stroke, op)); break;
      case Item::Segment: m_canvas.segment(it.x, it.y, it.x2, it.y2, it.w, c, it.roundCap); break;
      case Item::Arc: m_canvas.arc(it.x, it.y, it.r, it.w, it.a0, it.a1, c, it.roundCap); break;
    }
  }
  if (activeTheme) {
    m_themeRender.drawSurfaceForeground(*activeTheme, activeTheme->clock.overlayShader, 0, 0, ctx.w,
                                        ctx.h, ctx.w, ctx.h, m_themeColors, themeTime, op);
  }
  if (ctx.text) ctx.text->collect(10);
}

}  // namespace undershell

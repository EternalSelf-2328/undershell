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
  b.rect(FaceBuilder::alignX(w, ruleW, al), y, ruleW, ruleH, ruleH / 2, b.accent);
  y += ruleH;
  if (!caption.empty()) {
    y += 10 * ls;
    b.text(caption, cs, FaceBuilder::alignX(w, c.w, al), y, b.inkDim);
    y += c.h;
  }
  b.sc.w = w;
  b.sc.h = y;
}

// analog: clean dial, twelve ticks (quarters bright), ink hands, accent second hand
static void faceAnalog(FaceBuilder& b, const Parts& t) {
  const float dia = 220, c = dia / 2, s = 1;
  b.circle(c, c, c - 0.5F, Color{0, 0, 0, 0}, 1, withAlpha(b.ink, 0.14F));
  for (int i = 0; i < 12; ++i) {
    const bool major = i % 3 == 0;
    const float w = major ? 4 : 2, h = major ? 15 : 8, y0 = 8;
    const float a = i * 30 * PI / 180, dx = std::sin(a), dy = -std::cos(a);
    const float r0 = c - y0 - w / 2, r1 = c - y0 - h + w / 2;
    b.segment(c + dx * r0, c + dy * r0, c + dx * r1, c + dy * r1, w, major ? b.ink : b.inkDim);
  }
  b.hand(c, c, t.hourAngle, 8 * s, dia * 0.28F, b.ink);
  b.hand(c, c, t.minuteAngle, 6 * s, dia * 0.40F, b.ink);
  b.hand(c, c, t.secondAngle, std::max(2.0F, 2.5F * s), dia * 0.44F, b.accent);
  b.circle(c, c, 7, b.accent, 2, b.ink);
  b.sc.w = dia;
  b.sc.h = dia;
}

// rings: three concentric arcs sweeping hour / minute / second
static void faceRings(FaceBuilder& b, const Parts& t, const NoctaliaState& noct) {
  const float w = 232, cx = w / 2;
  const float lineW = w * 0.05F, gap = lineW * 1.75F, r0 = w / 2 - lineW * 0.7F - 2;
  const float radii[3] = {r0 - 2 * gap, r0 - gap, r0};
  const float fr[3] = {((t.hours % 12) + t.minutes / 60.0F) / 12.0F, (t.minutes + t.seconds / 60.0F) / 60.0F,
                       t.seconds / 60.0F};
  Color cols[3];
  if (b.cfg.accent == "brand") {
    for (int i = 0; i < 3; ++i) cols[i] = Color::fromHex("#e2342a").mix(Color{1, 1, 1, 1}, i * 0.14F);
  } else if (b.cfg.accent == "mono") {
    for (int i = 0; i < 3; ++i) cols[i] = withAlpha(b.ink, 0.55F + i * 0.22F);
  } else {
    // Ryoku walks the palette ramp at 0.2 / 0.5 / 0.85
    const Color p = b.accent, ter = noct.color("tertiary", p), sec = noct.color("secondary", p);
    cols[0] = ter;
    cols[1] = sec.mix(p, 0.5F);
    cols[2] = p;
  }
  for (int i = 0; i < 3; ++i) {
    b.arc(cx, cx, radii[i], lineW, 0, 2 * PI, withAlpha(b.ink, 0.12F), false);
    if (fr[i] > 0.0001F) b.arc(cx, cx, radii[i], lineW, 0, fr[i] * 2 * PI, cols[i], true);
  }
  auto ts = b.st(MONO, std::round(w * 0.16F), 700);
  const std::string time = t.hh + b.colon() + t.mm;
  auto sz = b.size(time, ts);
  float total = sz.h;
  TextStyle as = b.st(MONO, std::round(w * 0.066F), 600, 2);
  Canvas::Size az;
  if (!b.cfg.clock24) {
    az = b.size(t.ampm, as);
    total += az.h;
  }
  float y = cx - total / 2;
  b.text(time, ts, cx - sz.w / 2, y, b.ink);
  if (!b.cfg.clock24) b.text(t.ampm, as, cx - az.w / 2, y + sz.h, b.inkDim);
  b.sc.w = w;
  b.sc.h = w;
}

// flip: split-flap cards that fold edge-on, swap and unfold when a digit changes
static void faceFlip(FaceBuilder& b, const Parts& t, const std::vector<std::pair<std::string, float>>& cards, double now) {
  const auto els = clockElements(b.opts(), *clockStructure("flip"));
  const ClockElement& cardEl = *FaceBuilder::find(els, "cards");
  const ClockElement& digitEl = *FaceBuilder::find(els, "digits");
  const ClockElement& colonEl = *FaceBuilder::find(els, "colon");
  const float ch = 104 * cardEl.scale, cw = std::round(ch * 0.72F), gap = 7 * cardEl.scale;
  const Color card = b.colorOf(cardEl.color);
  const float radius = std::round(ch * static_cast<float>(std::clamp(b.number("flip_radius", 0.16), 0.0, 0.5)));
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
    if (cardEl.show)
      b.rect(x, (ch - h) / 2, cw, h, radius * std::min(1.0F, sy * 1.4F), card, 1, withAlpha(b.accent, 0.24F));
    if (digitEl.show) {
      auto d = b.size(cards[i].first, ds);
      b.text(cards[i].first, ds, x + (cw - d.w) / 2, (ch - d.h) / 2, digitC, 1, sy);
    }
    // the fold seam across the middle
    if (cardEl.show) b.rect(x, ch / 2 - 1, cw, 2, 0, Color{0, 0, 0, 0.4F});
    x += cw + gap;
  };
  auto colon = [&](float opacity) {
    if (!colonEl.show || sep.empty()) return;
    auto z = b.size(sep, cs);
    b.text(sep, cs, x, (ch - z.h) / 2, colonC, opacity);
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

// Helper: centered HH:MM with accent colon and optional seconds / AM-PM row
static void drawCenteredTime(FaceBuilder& b, const Parts& t, float cx, float cy, const char* family,
                             float px, int weight, float tracking, bool stackSub = true) {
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
  auto subS = b.st(MONO, std::round(px * 0.24F), 600, 2);
  const Canvas::Size subZ = hasSub ? b.size(sub, subS) : Canvas::Size{};

  const float ls = static_cast<float>(b.cfg.lineSpacing);
  const std::string al = b.resolvedAlign("center");
  if (stackSub || !hasSub) {
    const float subGap = 8.0F * ls;
    const float totalH = hmH + (hasSub ? subGap + subZ.h : 0.0F);
    const float y0 = cy - totalH * 0.5F;
    const float x0 = cx - hmW * 0.5F;
    b.text(t.hh, big, x0, y0, b.ink);
    if (!sep.empty()) b.text(sep, big, x0 + s1.w, y0, b.accent);
    b.text(t.mm, big, x0 + s1.w + s2.w, y0, b.ink);
    if (hasSub) b.text(sub, subS, x0 + FaceBuilder::alignX(hmW, subZ.w, al), y0 + hmH + subGap, b.inkDim);
  } else {
    const float totalW = hmW + 12.0F + subZ.w;
    const float x0 = cx - totalW * 0.5F;
    const float y0 = cy - hmH * 0.5F;
    b.text(t.hh, big, x0, y0, b.ink);
    if (!sep.empty()) b.text(sep, big, x0 + s1.w, y0, b.accent);
    b.text(t.mm, big, x0 + s1.w + s2.w, y0, b.ink);
    b.text(sub, subS, x0 + hmW + 12.0F, cy - subZ.h * 0.5F, b.accent);
  }
}

// chinese: imperial lacquered plaque with huiwen lattice corners, side fretwork,
// ruyi cloud knots & authentic vermilion seal stamp
static void faceChinese(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 420, H = 236, m = 12, cx = W * 0.5F, cy = H * 0.5F;
  const float cs = lvl == 0 ? 30.0F : lvl == 1 ? 40.0F : 48.0F;
  const float sw = 2.6F;

  // Lacquered dark plaque backing for rich contrast on any wallpaper
  b.rect(m, m, W - 2 * m, H - 2 * m, 4, Color{0.075F, 0.042F, 0.048F, 0.76F}, 1.4F, withAlpha(b.accent, 0.35F));

  clock_art::chineseCorner(b.sc.items, m, m, 1, 1, cs, sw, b.accent, lvl);
  clock_art::chineseCorner(b.sc.items, W - m, m, -1, 1, cs, sw, b.accent, lvl);
  clock_art::chineseCorner(b.sc.items, m, H - m, 1, -1, cs, sw, b.accent, lvl);
  clock_art::chineseCorner(b.sc.items, W - m, H - m, -1, -1, cs, sw, b.accent, lvl);

  b.segment(m + cs, m, W - m - cs, m, 2.2F, b.inkSoft, false);
  b.segment(m + cs, H - m, W - m - cs, H - m, 2.2F, b.inkSoft, false);
  b.segment(m, m + cs, m, H - m - cs, 2.2F, b.inkSoft, false);
  b.segment(W - m, m + cs, W - m, H - m - cs, 2.2F, b.inkSoft, false);

  if (lvl >= 1) {
    // Inner gilt frame line
    b.rect(m + 14, m + 14, W - 2 * (m + 14), H - 2 * (m + 14), 2, Color{0, 0, 0, 0}, 1.3F, withAlpha(b.ink, 0.34F));
    // Side traditional window-lattice (binglie) bars
    for (float lx : {m + 24.0F, W - m - 24.0F}) {
      b.segment(lx, m + 42, lx, H - m - 42, 1.4F, withAlpha(b.accent, 0.45F), false);
      b.rect(lx - 4, cy - 16, 8, 32, 1.5F, withAlpha(b.accent, 0.16F), 1.3F, withAlpha(b.accent, 0.75F));
    }
    // Authentic imperial seal stamp (yinzhang) top-right with stylized calligraphy glyph
    const float sx = W - m - 58, sy = m + 22, sz = 26;
    b.rect(sx, sy, sz, sz, 2.5F, withAlpha(b.accent, 0.88F), 1.4F, withAlpha(b.ink, 0.85F));
    auto sealS = b.st(DISPLAY, 16, 700);
    auto sealZ = b.size("時", sealS);
    b.text("時", sealS, sx + (sz - sealZ.w) * 0.5F, sy + (sz - sealZ.h) * 0.5F - 1, Color{0.08F, 0.03F, 0.03F, 0.95F});
    // Top & bottom ruyi cloud-knot medallions
    for (float ky : {m, H - m}) {
      b.circle(cx, ky, 6.5F, Color{0.075F, 0.042F, 0.048F, 0.95F}, 1.8F, b.accent);
      b.circle(cx, ky, 2.5F, b.accent);
      b.arc(cx - 14, ky, 6.5F, 1.7F, -PI * 0.5F, PI * 0.5F, withAlpha(b.accent, 0.85F), true);
      b.arc(cx + 14, ky, 6.5F, 1.7F, PI * 0.5F, PI * 1.5F, withAlpha(b.accent, 0.85F), true);
    }
  }

  drawCenteredTime(b, t, cx, cy, DISPLAY, 92, 600, 0, true);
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

// korean: Joseon hanok changsal lattice window with filled Taegeuk emblem & all
// four authentic corner trigrams (Geon, Gam, Ri, Gon)
static void faceKorean(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 420, H = 248, cx = W * 0.5F, cy = H * 0.5F, inset = 22, sw = 2.6F;

  // Translucent dark hanji paper / timber window backing
  b.rect(inset, inset, W - 2 * inset, H - 2 * inset, 4, Color{0.055F, 0.058F, 0.075F, 0.76F}, sw, b.inkSoft);
  b.rect(inset + 10, inset + 10, W - 2 * (inset + 10), H - 2 * (inset + 10), 2, Color{0, 0, 0, 0}, 1.3F,
         withAlpha(b.accent, 0.42F));

  // Extended hanok wooden joinery corners (cheoma / changsal)
  const float ext = 12, box = 30;
  for (int sx : {-1, 1}) {
    for (int sy : {-1, 1}) {
      const float kx = sx < 0 ? inset : W - inset;
      const float ky = sy < 0 ? inset : H - inset;
      const float dx = static_cast<float>(-sx), dy = static_cast<float>(-sy);
      b.segment(kx - dx * ext, ky, kx + dx * box, ky, sw * 1.15F, b.accent, false);
      b.segment(kx, ky - dy * ext, kx, ky + dy * box, sw * 1.15F, b.accent, false);
    }
  }

  // Authentic filled Taegeuk emblem crowning top center
  clock_art::taegeuk(b.sc.items, cx, inset, lvl == 0 ? 15.0F : 19.0F, 2.0F, b.ink, b.accent);

  // All four authentic Joseon trigrams (Geon ☰, Gam ☵, Ri ☲, Gon ☷) in the four inner corners
  if (lvl >= 1) {
    struct Tri {
      float x, y;
      int brokenMask;
    };
    const Tri tris[4] = {
        {inset + 34, inset + 32, 0b000},        // Geon (Heaven) top-left
        {W - inset - 34, inset + 32, 0b101},    // Gam (Water) top-right
        {inset + 34, H - inset - 32, 0b010},    // Ri (Fire) bottom-left
        {W - inset - 34, H - inset - 32, 0b111} // Gon (Earth) bottom-right
    };
    for (const auto& tr : tris) {
      for (int k = 0; k < 3; ++k) {
        const float gy = tr.y + (k - 1) * 6.5F;
        if ((tr.brokenMask >> k) & 1) {
          b.segment(tr.x - 12, gy, tr.x - 2.5F, gy, 2.4F, withAlpha(b.accent, 0.90F), false);
          b.segment(tr.x + 2.5F, gy, tr.x + 12, gy, 2.4F, withAlpha(b.accent, 0.90F), false);
        } else {
          b.segment(tr.x - 12, gy, tr.x + 12, gy, 2.4F, withAlpha(b.accent, 0.90F), false);
        }
      }
    }
    // Bottom center dancheong bar accent
    b.segment(cx - 48, H - inset, cx + 48, H - inset, 3.2F, b.accent, true);
  }

  drawCenteredTime(b, t, cx, cy + 4, FONT, 84, 500, 3, true);
  b.sc.w = W;
  b.sc.h = H;
}

// medieval: Gothic stained-glass lancet cathedral arch with luminous rose window,
// clustered stone columns & integrated nave date
static void faceMedieval(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 326, H = 438, cx = W * 0.5F;
  const float x0 = 26, x1 = W - 26, archBase = 158, apexY = 22, botY = H - 24;

  // Stained-glass dark nave backing
  b.rect(x0, archBase, x1 - x0, botY - archBase, 4, Color{0.05F, 0.048F, 0.078F, 0.78F});
  b.circle(cx, archBase - 14, (x1 - x0) * 0.44F, Color{0.05F, 0.048F, 0.078F, 0.68F});

  // Double pointed Gothic ogive arch + apex finial
  clock_art::gothicArch(b.sc.items, x0, x1, archBase, apexY, 3.4F, b.accent);
  if (lvl >= 1) clock_art::gothicArch(b.sc.items, x0 + 12, x1 - 12, archBase + 6, apexY + 18, 1.8F, b.inkSoft);

  // Luminous rose-window tracery inside upper arch
  clock_art::roseWindow(b.sc.items, cx, 114, lvl == 0 ? 30.0F : 38.0F, 2.2F, b.ink, b.accent, lvl);

  // Clustered stone lance pillars + stepped cathedral plinth
  b.segment(x0, archBase, x0, botY, 3.4F, b.inkSoft, false);
  b.segment(x1, archBase, x1, botY, 3.4F, b.inkSoft, false);
  b.segment(x0 - 8, botY, x1 + 8, botY, 3.4F, b.inkSoft, false);
  b.segment(x0 - 14, botY + 7, x1 + 14, botY + 7, 2.2F, withAlpha(b.accent, 0.65F), false);
  if (lvl >= 1) {
    b.segment(x0 + 12, archBase + 6, x0 + 12, botY - 12, 1.5F, withAlpha(b.ink, 0.36F), false);
    b.segment(x1 - 12, archBase + 6, x1 - 12, botY - 12, 1.5F, withAlpha(b.ink, 0.36F), false);
    b.segment(x0 + 12, botY - 12, x1 - 12, botY - 12, 1.5F, withAlpha(b.ink, 0.36F), false);
    // Horizontal tracery transom bar separating rose window from time nave
    b.segment(x0 + 16, 174, x1 - 16, 174, 1.4F, withAlpha(b.accent, 0.45F), false);
    // Capitals at arch springpoints
    for (float sx : {x0, x1})
      b.rect(sx - 7, archBase - 4, 14, 8, 2, withAlpha(b.accent, 0.85F));
  }
  clock_art::polyline(b.sc.items, {{cx, botY - 9}, {cx + 13, botY}, {cx, botY + 9}, {cx - 13, botY}}, 2.2F, b.accent, true, false);

  // Bold gothic serif time centered in lower nave
  drawCenteredTime(b, t, cx, 266, DISPLAY, 78, 700, 0, true);
  // Date inside cathedral base
  const std::string dt = upper(t.weekdayShort + " · " + pad2(t.mday) + " " + t.monthShort);
  auto dtS = b.st(DISPLAY, 17, 600, 3);
  auto dtZ = b.size(dt, dtS);
  b.text(dt, dtS, cx - dtZ.w * 0.5F, 354, b.inkSoft);

  b.sc.w = W;
  b.sc.h = H;
}

// islamic: geometric Shamsa / Andalusian rub el hizb 8-pointed star astrolabe medallion
static void faceIslamic(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 320, H = 320, cx = W * 0.5F, cy = H * 0.5F;
  const float R = 138;

  // Deep lapis/midnight astrolabe disc backing + outer engraved ring
  b.circle(cx, cy, R, Color{0.045F, 0.052F, 0.085F, 0.78F}, 2.4F, withAlpha(b.ink, 0.55F));
  clock_art::rubElHizb(b.sc.items, cx, cy, R * 0.96F, 2.8F, b.accent, false, {});
  if (lvl >= 1) {
    // 8 cardinal star-tip gems + inner octagonal medallion ring framing the time
    for (int i = 0; i < 8; ++i) {
      const float a = static_cast<float>(i) * (PI / 4.0F);
      b.circle(cx + std::sin(a) * R * 0.96F, cy - std::cos(a) * R * 0.96F, 4.2F, b.accent);
      b.circle(cx + std::sin(a) * R * 0.96F, cy - std::cos(a) * R * 0.96F, 1.8F, b.ink);
    }
    b.circle(cx, cy, R * 0.64F, Color{0.035F, 0.042F, 0.070F, 0.68F}, 1.5F, withAlpha(b.accent, 0.62F));
  }
  if (lvl >= 2) {
    // 24 delicate astrolabe degree ticks around the outer rim
    for (int i = 0; i < 24; ++i) {
      const float a = static_cast<float>(i) * (2.0F * PI / 24.0F);
      const float dx = std::sin(a), dy = -std::cos(a);
      b.segment(cx + dx * (R + 2), cy + dy * (R + 2), cx + dx * (R + 10), cy + dy * (R + 10), 1.7F,
                i % 3 == 0 ? b.accent : withAlpha(b.ink, 0.45F), false);
    }
  }
  // Delicate crescent crowning 12 o'clock
  b.arc(cx, cy - R * 0.76F, 7.5F, 2.0F, PI * 0.25F, PI * 1.45F, b.accent, true);

  drawCenteredTime(b, t, cx, cy, DISPLAY, 66, 600, 1, true);
  b.sc.w = W;
  b.sc.h = H;
}

// egyptian: monumental battered temple pylon crowned by sculpted Behdety winged sun,
// lotus columns, royal shenu cartouche & ankh
static void faceEgyptian(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 436, H = 276, cx = W * 0.5F;
  const float topY = 74, botY = H - 24, cL = 44, cR = W - 44;

  // Monumental dark sandstone backing inside the pylon portal
  b.rect(cL - 8, topY, (cR - cL) + 16, botY - topY, 4, Color{0.07F, 0.058F, 0.045F, 0.78F});

  // Sculpted winged solar disc (Behdety) crowning the portal
  clock_art::wingedSun(b.sc.items, cx, 36, 376, 16, b.accent, b.ink, lvl);

  // Cavetto cornice & stepped temple plinth
  b.segment(cL - 22, topY, cR + 22, topY, 3.6F, b.inkSoft, false);
  b.segment(cL - 16, topY + 7, cR + 16, topY + 7, 1.8F, withAlpha(b.accent, 0.75F), false);
  b.segment(cL - 26, botY, cR + 26, botY, 3.8F, b.inkSoft, false);
  b.segment(cL - 16, botY - 9, cR + 16, botY - 9, 1.8F, withAlpha(b.accent, 0.65F), false);

  // Battered (sloped) pylon walls + lotus columns on left & right
  b.segment(cL - 14, topY, cL - 24, botY, 2.4F, withAlpha(b.ink, 0.45F), false);
  b.segment(cR + 14, topY, cR + 24, botY, 2.4F, withAlpha(b.ink, 0.45F), false);
  for (float sx : {cL, cR}) {
    b.segment(sx, topY + 18, sx, botY - 12, 4.4F, b.inkSoft, false);
    // Flared lotus capital
    clock_art::polyline(b.sc.items,
                        {{sx - 14, topY + 6}, {sx - 7, topY + 20}, {sx + 7, topY + 20}, {sx + 14, topY + 6}},
                        2.2F, b.accent, true, false);
    b.rect(sx - 11, botY - 18, 22, 8, 1, withAlpha(b.accent, 0.25F), 1.8F, b.accent);
  }

  // Authentic Royal Cartouche (shenu oval + tying bar on the right end)
  const float cartX = cL + 22, cartY = topY + 20, cartW = (cR - cL) - 52, cartH = (botY - topY) - 38;
  b.rect(cartX, cartY, cartW, cartH, cartH * 0.5F, Color{0.05F, 0.042F, 0.032F, 0.55F}, 2.2F, withAlpha(b.accent, 0.80F));
  b.segment(cartX + cartW + 6, cartY + 8, cartX + cartW + 6, cartY + cartH - 8, 3.2F, b.accent, true);

  if (lvl >= 1) {
    // Cornice frieze ticks & bottom Ankh emblem
    for (int i = 0; i <= 16; ++i) {
      const float tx = cL - 6 + (cR - cL + 12) * (static_cast<float>(i) / 16.0F);
      b.segment(tx, topY, tx, topY + 7, 1.6F, i % 2 == 0 ? b.accent : withAlpha(b.ink, 0.45F), false);
    }
    const float ay = botY - 4;
    b.circle(cx, ay - 9, 4.8F, Color{0, 0, 0, 0}, 1.9F, b.accent);
    b.segment(cx, ay - 4, cx, ay + 8, 1.9F, b.accent, false);
    b.segment(cx - 7, ay, cx + 7, ay, 1.9F, b.accent, false);
  }

  drawCenteredTime(b, t, cartX + cartW * 0.5F, cartY + cartH * 0.5F, FONT, 78, 600, 4, true);
  b.sc.w = W;
  b.sc.h = H;
}

// greek: classical Parthenon temple with filled pediment, acroteria, Greek key meander,
// fluted Doric columns & 3-step stylobate
static void faceGreek(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 432, H = 278, cx = W * 0.5F;
  const float x0 = 24, x1 = W - 24, entY = 68, botY = H - 24;

  // Marble-dark portico cella backing
  b.rect(x0 + 8, entY, (x1 - x0) - 16, botY - entY, 2, Color{0.055F, 0.058F, 0.072F, 0.76F});

  // Triangular pediment + inner tympanum + corner/apex acroteria
  clock_art::polyline(b.sc.items, {{x0 - 8, entY}, {cx, 14}, {x1 + 8, entY}}, 3.4F, b.inkSoft, true, false);
  clock_art::polyline(b.sc.items, {{x0 + 28, entY - 6}, {cx, 25}, {x1 - 28, entY - 6}}, 1.5F,
                      withAlpha(b.accent, 0.65F), true, false);
  b.circle(cx, 46, 8.0F, withAlpha(b.accent, 0.25F), 1.8F, b.accent);
  b.circle(cx, 46, 3.2F, b.accent);
  // Acroteria finials at apex & both eaves
  b.circle(cx, 11, 4.0F, b.accent);
  b.circle(x0 - 8, entY - 3, 3.2F, b.accent);
  b.circle(x1 + 8, entY - 3, 3.2F, b.accent);

  // Greek key (meander) frieze under pediment & above stylobate
  if (lvl >= 1) {
    clock_art::greekMeander(b.sc.items, x0 + 10, x1 - 10, entY + 14, 13, 1.8F, b.accent);
    clock_art::greekMeander(b.sc.items, x0 + 10, x1 - 10, botY - 14, 13, 1.8F, b.accent);
  } else {
    b.segment(x0, botY, x1, botY, 2.6F, b.inkSoft, false);
  }

  // Fluted Doric columns with echinus & abacus capitals
  const float cTop = entY + (lvl >= 1 ? 26.0F : 10.0F);
  const float cBot = botY - (lvl >= 1 ? 26.0F : 4.0F);
  for (float sx : {x0 + 22.0F, x1 - 22.0F}) {
    b.rect(sx - 9, cTop + 5, 18, cBot - cTop - 10, 1, withAlpha(b.ink, 0.08F));
    b.segment(sx - 7, cTop + 5, sx - 7, cBot - 5, 1.8F, b.inkSoft, false);
    b.segment(sx, cTop + 5, sx, cBot - 5, 1.5F, withAlpha(b.ink, 0.55F), false);
    b.segment(sx + 7, cTop + 5, sx + 7, cBot - 5, 1.8F, b.inkSoft, false);
    // Abacus & base plinth
    b.rect(sx - 14, cTop, 28, 5, 1, b.inkSoft);
    b.rect(sx - 14, cBot - 5, 28, 5, 1, b.inkSoft);
  }

  // Three-step classical stylobate base
  b.segment(x0 - 6, botY, x1 + 6, botY, 3.0F, b.inkSoft, false);
  b.segment(x0 - 12, botY + 6, x1 + 12, botY + 6, 2.8F, withAlpha(b.ink, 0.70F), false);
  b.segment(x0 - 18, botY + 12, x1 + 18, botY + 12, 2.6F, withAlpha(b.accent, 0.72F), false);

  drawCenteredTime(b, t, cx, (cTop + cBot) * 0.5F, DISPLAY, 86, 500, 2, true);
  b.sc.w = W;
  b.sc.h = H;
}

// roman: imperial dark-marble analog dial with sculpted laurel wreath, railroad
// minute track, Roman numerals I..XII & classical counterweighted hands
static void faceRoman(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 324, H = 324, c = W * 0.5F;
  const float dialR = 114;

  // Sculpted laurel wreath framing the dial
  const int leaves = lvl == 0 ? 8 : lvl == 1 ? 11 : 14;
  clock_art::laurelArc(b.sc.items, c, c, dialR + 28, dialR + 28, PI * 1.07F, PI * 1.93F, leaves, 2.2F, b.inkSoft,
                       b.accent, lvl);
  clock_art::laurelArc(b.sc.items, c, c, dialR + 28, dialR + 28, PI * 0.93F, PI * 0.07F, leaves, 2.2F, b.inkSoft,
                       b.accent, lvl);
  // Top imperial diamond crest & bottom ribbon tie
  clock_art::polyline(b.sc.items, {{c, c - dialR - 38}, {c + 10, c - dialR - 28}, {c, c - dialR - 18}, {c - 10, c - dialR - 28}},
                      2.2F, b.accent, true, false);
  b.circle(c, c - dialR - 28, 3.0F, b.ink);
  b.circle(c, c + dialR + 26, 6.0F, b.accent, 1.5F, b.ink);

  // Dark imperial dial plate + double railroad chapter ring
  b.circle(c, c, dialR, Color{0.05F, 0.048F, 0.068F, 0.80F}, 2.6F, withAlpha(b.ink, 0.78F));
  b.circle(c, c, dialR - 5, Color{0, 0, 0, 0}, 1.0F, withAlpha(b.accent, 0.45F));
  b.circle(c, c, dialR - 32, Color{0, 0, 0, 0}, 1.3F, withAlpha(b.ink, 0.34F));

  // Roman numerals I..XII
  static const char* kRoman[12] = {"XII", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X", "XI"};
  auto numS = b.st(DISPLAY, 17, 700, 0);
  auto majorS = b.st(DISPLAY, 20, 700, 0);
  for (int i = 0; i < 12; ++i) {
    const bool major = (i % 3 == 0);
    const float a = static_cast<float>(i) * 30.0F * PI / 180.0F;
    const float r = dialR - 18.0F;
    const auto& st = major ? majorS : numS;
    auto z = b.size(kRoman[i], st);
    b.text(kRoman[i], st, c + std::sin(a) * r - z.w * 0.5F, c - std::cos(a) * r - z.h * 0.5F,
           major ? b.ink : b.inkSoft);
  }
  if (lvl >= 1) {
    // 60 fine minute ticks on inner chapter ring
    for (int i = 0; i < 60; ++i) {
      const float a = static_cast<float>(i) * 6.0F * PI / 180.0F;
      const float dx = std::sin(a), dy = -std::cos(a);
      const bool maj = (i % 5 == 0);
      b.segment(c + dx * (dialR - 32), c + dy * (dialR - 32), c + dx * (dialR - (maj ? 39 : 36)),
                c + dy * (dialR - (maj ? 39 : 36)), maj ? 1.8F : 1.0F,
                maj ? b.accent : withAlpha(b.ink, 0.36F), false);
    }
  }

  // Classical hands with counterweights
  b.hand(c, c, t.hourAngle, 7.2F, dialR * 0.48F, b.ink);
  b.hand(c, c, t.hourAngle + PI, 5.0F, dialR * 0.12F, withAlpha(b.ink, 0.7F));
  b.hand(c, c, t.minuteAngle, 4.8F, dialR * 0.70F, b.ink);
  b.hand(c, c, t.minuteAngle + PI, 3.4F, dialR * 0.15F, withAlpha(b.ink, 0.7F));
  b.hand(c, c, t.secondAngle, 2.0F, dialR * 0.76F, b.accent);
  b.hand(c, c, t.secondAngle + PI, 2.0F, dialR * 0.20F, b.accent);
  b.circle(c, c, 7.5F, b.accent, 2.0F, b.ink);
  b.circle(c, c, 2.5F, Color{0.05F, 0.05F, 0.07F, 1});

  b.sc.w = W;
  b.sc.h = H;
}

// orbit: planetary dial with three orbital tracks, glowing trailing arcs and
// satellites marking hours (inner), minutes (middle) and seconds (outer).
static void faceOrbit(FaceBuilder& b, const Parts& t, const NoctaliaState& noct) {
  const float W = 280, c = W * 0.5F;
  const float radii[3] = {74.0F, 100.0F, 126.0F};
  const float angles[3] = {t.hourAngle, t.minuteAngle, t.secondAngle};
  const Color sec = noct.color("secondary", b.accent);
  const Color ter = noct.color("tertiary", b.inkSoft);
  const Color cols[3] = {ter, sec.mix(b.accent, 0.45F), b.accent};
  const float planetR[3] = {6.5F, 5.5F, 4.4F};

  // Subtle 12 cardinal ticks outside the outermost orbit
  for (int i = 0; i < 12; ++i) {
    const float a = static_cast<float>(i) * (2.0F * PI / 12.0F);
    const float dx = std::sin(a), dy = -std::cos(a);
    const bool major = (i % 3) == 0;
    const float r0 = major ? 132.0F : 133.5F, r1 = 137.0F;
    b.segment(c + dx * r0, c + dy * r0, c + dx * r1, c + dy * r1, major ? 2.0F : 1.1F,
              withAlpha(major ? b.accent : b.ink, major ? 0.72F : 0.28F), true);
  }

  for (int i = 0; i < 3; ++i) {
    // Orbital track ring
    b.circle(c, c, radii[i], Color{0, 0, 0, 0}, 1.3F, withAlpha(b.ink, 0.16F));
    // Glowing comet tail trailing behind the satellite
    const float span = i == 2 ? 1.15F : 0.75F;
    const float a1 = angles[i];
    const float a0 = a1 - span;
    b.arc(c, c, radii[i], 2.4F, a0, a1, withAlpha(cols[i], 0.42F), true);
    // Satellite body + ambient halo
    const float px = c + std::sin(a1) * radii[i];
    const float py = c - std::cos(a1) * radii[i];
    b.circle(px, py, planetR[i] * 2.1F, withAlpha(cols[i], 0.22F));
    b.circle(px, py, planetR[i], cols[i]);
    b.circle(px, py, planetR[i] * 0.48F, withAlpha(b.ink, 0.95F));
  }

  // Central dark core housing crisp digital readout
  b.circle(c, c, 54.0F, Color{0.05F, 0.05F, 0.08F, 0.78F}, 1.4F, withAlpha(b.ink, 0.18F));
  auto ts = b.st(MONO, 32, 700);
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
  b.text(time, ts, c - sz.w * 0.5F, y0, b.ink);
  if (!b.cfg.clock24) b.text(t.ampm, apS, c - apZ.w * 0.5F, y0 + sz.h + 2, b.accent);

  b.sc.w = W;
  b.sc.h = W;
}

// neon: glowing neon-tube frame with soft halo digits and crisp bright core.
static void faceNeon(FaceBuilder& b, const Parts& t) {
  const float W = 400, H = 152;
  // Soft outer tube bloom + crisp inner tube
  b.rect(10, 10, W - 20, H - 20, 24, Color{0.04F, 0.04F, 0.07F, 0.72F}, 6.5F, withAlpha(b.accent, 0.24F));
  b.rect(10, 10, W - 20, H - 20, 24, Color{0, 0, 0, 0}, 2.2F, b.accent);
  b.rect(17, 17, W - 34, H - 34, 18, Color{0, 0, 0, 0}, 1.0F, withAlpha(b.ink, 0.18F));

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
  // Glow pass then bright incandescent core
  b.text(t.hh, big, x0, y0, withAlpha(b.accent, 0.85F), 1, 1, 10);
  b.text(t.hh, big, x0, y0, b.ink);
  if (!sep.empty()) {
    b.text(sep, big, x0 + s1.w, y0, withAlpha(b.accent, 0.9F), 1, 1, 10);
    b.text(sep, big, x0 + s1.w, y0, b.accent);
  }
  const float mx = x0 + s1.w + s2.w;
  b.text(t.mm, big, mx, y0, withAlpha(b.accent, 0.85F), 1, 1, 10);
  b.text(t.mm, big, mx, y0, b.ink);

  if (sideW > 0) {
    const float sx = mx + s3.w + 14;
    const float colH = ssZ.h + apZ.h + ((b.cfg.seconds && !b.cfg.clock24) ? 4.0F : 0.0F);
    float sy = (H - colH) * 0.5F;
    if (b.cfg.seconds) {
      b.text(t.ss, subS, sx, sy, withAlpha(b.accent, 0.8F), 1, 1, 6);
      b.text(t.ss, subS, sx, sy, b.accent);
      sy += ssZ.h + 4;
    }
    if (!b.cfg.clock24) b.text(t.ampm, apS, sx, sy, b.inkSoft);
  }

  b.sc.w = W;
  b.sc.h = H;
}

// ── date strips ─────────────────────────────────────────────────────────────

static void dateStrip(FaceBuilder& b, const Parts& t, ClockWidget::Scene& ds) {
  FaceBuilder d{b.w, ds, b.cfg, b.ink, b.inkDim, b.inkSoft, b.accent};
  if (b.cfg.date == "badge") {
    auto domS = d.st(MONO, 40, 700), wdS = d.st(FONT, 15, 600, 2), moS = d.st(FONT, 15, 500);
    const std::string dom = std::to_string(t.mday), wd = upper(t.weekdayShort);
    auto a = d.size(dom, domS), w1 = d.size(wd, wdS), w2 = d.size(t.month, moS);
    const float colW = std::max(w1.w, w2.w), colH = w1.h + 3 + w2.h;
    const float innerW = a.w + 14 + colW, innerH = std::max(a.h, colH);
    const float W = innerW + 36, H = innerH + 22;
    d.rect(0, 0, W, H, 16, withAlpha(b.accent, 0.16F), 1, withAlpha(b.accent, 0.42F));
    d.text(dom, domS, 18, 11 + (innerH - a.h) / 2, b.ink);
    const float cx = 18 + a.w + 14, cy = 11 + (innerH - colH) / 2;
    d.text(wd, wdS, cx, cy, b.accent);
    d.text(t.month, moS, cx, cy + w1.h + 3, b.inkSoft);
    ds.w = W;
    ds.h = H;
  } else if (b.cfg.date == "stacked") {
    auto domS = d.st(MONO, 52, 700), wdS = d.st(FONT, 22, 600), myS = d.st(FONT, 17, 500);
    const std::string dom = std::to_string(t.mday), my = t.month + " " + std::to_string(t.year);
    auto a = d.size(dom, domS), w1 = d.size(t.weekday, wdS), w2 = d.size(my, myS);
    const float colH = w1.h + 3 + w2.h, H = std::max(a.h, colH);
    d.text(dom, domS, 0, (H - a.h) / 2, b.ink);
    const float cx = a.w + 14, cy = (H - colH) / 2;
    d.text(t.weekday, wdS, cx, cy, b.accent);
    d.text(my, myS, cx, cy + w1.h + 3, b.inkDim);
    ds.w = cx + std::max(w1.w, w2.w);
    ds.h = H;
  } else {  // inline
    auto wdS = d.st(FONT, 22, 600), dotS = d.st(FONT, 22, 700), mdS = d.st(FONT, 22, 500);
    const std::string md = t.month + " " + std::to_string(t.mday);
    auto a = d.size(t.weekday, wdS), dot = d.size("·", dotS), m = d.size(md, mdS);
    d.text(t.weekday, wdS, 0, 0, b.accent);
    d.text("·", dotS, a.w + 8, 0, b.inkDim);
    d.text(md, mdS, a.w + 8 + dot.w + 8, 0, b.inkSoft);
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
    if (m_cfg.plate != "none" && sc.w > 0 && sc.h > 0) {
      const float padX = std::max(18.0F, sc.w * 0.06F);
      const float padY = std::max(14.0F, sc.h * 0.06F);
      for (auto& it : sc.items) {
        it.x += padX;
        it.x2 += padX;
        it.y += padY;
        it.y2 += padY;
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
  // Faces that already include a date inside their own composition skip the
  // redundant bottom date strip unless the user explicitly chooses another date style.
  const bool carriesDate = f == "stacked" || f == "medieval" || f == "japanese" || f == "banner" || f == "bighour" || f == "goodnight" || f == "metal";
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
  const float margin = 4, bw = std::max(1.0F, x1 - x0), bh = std::max(1.0F, y1 - y0);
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
  }

  m_canvas.begin(ctx.w, ctx.h, ctx.scale, ctx.text);
  m_canvas.setTransform(k, ox, oy);
  const bool drawShadow = m_cfg.shadow > 0.001;
  const Color shColor =
      drawShadow ? withAlpha(m_noct.color(m_cfg.shadowColor, Color{0, 0, 0, 1}), static_cast<float>(m_cfg.shadow) * op)
                 : Color{0, 0, 0, 0};
  for (const Item& it : sc.items) {
    Color c = withAlpha(it.color, op);
    switch (it.kind) {
      case Item::Text:
        if (drawShadow && it.blur <= 0.0F) {
          const float shBlur = std::max(2.0F, it.style.size * 0.09F);
          const float shOff = std::max(1.0F, it.style.size * 0.03F);
          m_canvas.text(it.text, it.style, it.x + shOff, it.y + shOff, shColor, it.opacity, it.sy, shBlur);
        }
        m_canvas.text(it.text, it.style, it.x, it.y, c, it.opacity, it.sy, it.blur);
        break;
      case Item::Rect: m_canvas.roundRect(it.x, it.y, it.w, it.h, it.r, c, it.strokeW, withAlpha(it.stroke, op)); break;
      case Item::Circle: m_canvas.circle(it.x, it.y, it.r, c, it.strokeW, withAlpha(it.stroke, op)); break;
      case Item::Segment: m_canvas.segment(it.x, it.y, it.x2, it.y2, it.w, c, it.roundCap); break;
      case Item::Arc: m_canvas.arc(it.x, it.y, it.r, it.w, it.a0, it.a1, c, it.roundCap); break;
    }
  }
  if (ctx.text) ctx.text->collect(10);
}

}  // namespace undershell

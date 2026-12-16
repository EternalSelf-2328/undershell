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

// chinese: imperial lattice plaque with huiwen corners, red/accent seal & cloud knot
static void faceChinese(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 400, H = 230, m = 10, cx = W * 0.5F, cy = H * 0.5F;
  const float cs = lvl == 0 ? 28.0F : lvl == 1 ? 38.0F : 48.0F;
  const float sw = 2.6F;

  clock_art::chineseCorner(b.sc.items, m, m, 1, 1, cs, sw, b.accent, lvl);
  clock_art::chineseCorner(b.sc.items, W - m, m, -1, 1, cs, sw, b.accent, lvl);
  clock_art::chineseCorner(b.sc.items, m, H - m, 1, -1, cs, sw, b.accent, lvl);
  clock_art::chineseCorner(b.sc.items, W - m, H - m, -1, -1, cs, sw, b.accent, lvl);

  b.segment(m + cs, m, W - m - cs, m, 2.0F, b.inkSoft, false);
  b.segment(m + cs, H - m, W - m - cs, H - m, 2.0F, b.inkSoft, false);
  b.segment(m, m + cs, m, H - m - cs, 2.0F, b.inkSoft, false);
  b.segment(W - m, m + cs, W - m, H - m - cs, 2.0F, b.inkSoft, false);

  if (lvl >= 1) {
    b.rect(m + 14, m + 14, W - 2 * (m + 14), H - 2 * (m + 14), 2, Color{0, 0, 0, 0}, 1.5F, withAlpha(b.ink, 0.35F));
    // Imperial seal stamp (yinzhang) top-right
    const float sx = W - m - 48, sy = m + 24, sz = 24;
    b.rect(sx, sy, sz, sz, 2, withAlpha(b.accent, 0.25F), 1.8F, b.accent);
    b.segment(sx + 5, sy + sz * 0.5F, sx + sz - 5, sy + sz * 0.5F, 1.5F, b.accent, false);
    b.segment(sx + sz * 0.5F, sy + 5, sx + sz * 0.5F, sy + sz - 5, 1.5F, b.accent, false);
    // Top & bottom cloud-knot diamonds
    clock_art::polyline(b.sc.items, {{cx, m - 5}, {cx + 12, m}, {cx, m + 5}, {cx - 12, m}}, 1.8F, b.accent, true, false);
    clock_art::polyline(b.sc.items, {{cx, H - m - 5}, {cx + 12, H - m}, {cx, H - m + 5}, {cx - 12, H - m}}, 1.8F, b.accent, true, false);
  }
  if (lvl >= 2) {
    // Cloud scroll arcs flanking top & bottom knots + side diamond medallions
    for (float y : {m + 14.0F, H - m - 14.0F}) {
      b.arc(cx - 26, y, 8, 1.8F, -PI * 0.5F, PI * 0.5F, withAlpha(b.accent, 0.8F), true);
      b.arc(cx + 26, y, 8, 1.8F, -PI * 0.5F, PI * 0.5F, withAlpha(b.accent, 0.8F), true);
    }
    for (float x : {m + 14.0F, W - m - 14.0F}) {
      clock_art::polyline(b.sc.items, {{x, cy - 12}, {x + 6, cy}, {x, cy + 12}, {x - 6, cy}}, 1.6F, b.accent, true, false);
    }
  }

  drawCenteredTime(b, t, cx, cy, DISPLAY, 92, 600, 0, true);
  b.sc.w = W;
  b.sc.h = H;
}

// japanese: tall serene zen card with torii crown, rising sun disc, shoji rules & seigaiha waves
static void faceJapanese(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 310, H = 448, cx = W * 0.5F;
  // Torii crown at top
  clock_art::toriiCrown(b.sc.items, cx, 14, 240, 56, 3.0F, b.inkSoft, b.accent, lvl);

  // Rising sun / moon disc
  const float sunY = 118;
  b.circle(cx, sunY, 28, withAlpha(b.accent, 0.24F), 2.2F, b.accent);
  if (lvl >= 2) b.circle(cx, sunY, 38, Color{0, 0, 0, 0}, 1.2F, withAlpha(b.ink, 0.28F));

  // Stacked vertical-rhythm time
  const float ls = static_cast<float>(b.cfg.lineSpacing);
  const float extra = (ls - 1.0F) * 26.0F;
  const float Htot = std::max(396.0F, H + extra * 2.0F);

  // Subtle shoji side pillars
  if (lvl >= 1) {
    b.segment(36, 72, 36, Htot - 36, 1.8F, withAlpha(b.ink, 0.28F), false);
    b.segment(W - 36, 72, W - 36, Htot - 36, 1.8F, withAlpha(b.ink, 0.28F), false);
  }
  auto hhS = b.st(FONT, 86, 300, 4);
  auto mmS = b.st(FONT, 86, 500, 4);
  auto hhZ = b.size(t.hh, hhS), mmZ = b.size(t.mm, mmS);
  const float hhY = 160;
  const float ruleY = 252 + extra;
  const float mmY = 262 + extra * 1.5F;
  const std::string al = b.resolvedAlign("center");
  const float innerL = 52.0F, innerW = W - 104.0F;
  auto jx = [&](float itemW) { return innerL + FaceBuilder::alignX(innerW, itemW, al); };
  b.text(t.hh, hhS, jx(hhZ.w), hhY, b.ink);
  // Crisp horizontal zen divider rule
  b.rect(jx(56), ruleY, 56, 2.5F, 1.2F, b.accent);
  b.text(t.mm, mmS, jx(mmZ.w), mmY, b.ink);

  // Optional seconds / AM-PM (kept clear of the seigaiha wave arcs below)
  if (b.cfg.seconds || !b.cfg.clock24) {
    std::string sub = (b.cfg.seconds ? t.ss : "") + (b.cfg.seconds && !b.cfg.clock24 ? " · " : "") +
                      (!b.cfg.clock24 ? t.ampm : "");
    auto subS = b.st(MONO, 20, 600, 3);
    auto subZ = b.size(sub, subS);
    b.text(sub, subS, jx(subZ.w), 356 + extra * 2.0F, b.accent);
  }

  // Seigaiha wave arcs along the base in balanced/ornate
  if (lvl >= 1) {
    const int n = lvl == 2 ? 5 : 3;
    const float r = 24.0F, step = 42.0F;
    const float sx = cx - (n - 1) * step * 0.5F;
    for (int i = 0; i < n; ++i) {
      b.arc(sx + i * step, Htot - 10, r, 1.6F, -PI * 0.45F, PI * 0.45F, withAlpha(b.ink, 0.35F), false);
      if (lvl >= 2) b.arc(sx + i * step, Htot - 10, r * 0.58F, 1.4F, -PI * 0.45F, PI * 0.45F, withAlpha(b.accent, 0.65F), false);
    }
  }
  b.sc.w = W;
  b.sc.h = Htot;
}

// korean: hanok timber lattice window with taegeuk emblem & flanking trigram bars
static void faceKorean(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 400, H = 240, cx = W * 0.5F, cy = H * 0.5F, inset = 22, sw = 2.6F;

  b.rect(inset, inset, W - 2 * inset, H - 2 * inset, 2, Color{0, 0, 0, 0}, sw, b.inkSoft);
  // Extended hanok wooden joinery corners
  const float ext = 11, box = 28;
  for (int sx : {-1, 1}) {
    for (int sy : {-1, 1}) {
      const float kx = sx < 0 ? inset : W - inset;
      const float ky = sy < 0 ? inset : H - inset;
      const float dx = static_cast<float>(-sx), dy = static_cast<float>(-sy);
      b.segment(kx - dx * ext, ky, kx + dx * box, ky, sw * 1.1F, b.accent, false);
      b.segment(kx, ky - dy * ext, kx, ky + dy * box, sw * 1.1F, b.accent, false);
      if (lvl >= 1) {
        b.segment(kx, ky + dy * 16, kx + dx * 16, ky + dy * 16, 1.6F, withAlpha(b.ink, 0.38F), false);
        b.segment(kx + dx * 16, ky, kx + dx * 16, ky + dy * 16, 1.6F, withAlpha(b.ink, 0.38F), false);
      }
    }
  }

  // Taegeuk emblem at top center
  clock_art::taegeuk(b.sc.items, cx, inset, lvl == 0 ? 13.0F : 16.0F, 2.0F, b.ink, b.accent);

  // Flanking trigram bars (gwae) on left & right
  if (lvl >= 1) {
    for (int side : {-1, 1}) {
      const float gx = side < 0 ? inset + 22 : W - inset - 22;
      for (int k = -1; k <= 1; ++k) {
        const float gy = cy + k * 10.0F;
        if (side > 0 && k == 0) {
          b.segment(gx - 9, gy, gx - 2, gy, 2.4F, b.accent, false);
          b.segment(gx + 2, gy, gx + 9, gy, 2.4F, b.accent, false);
        } else {
          b.segment(gx - 9, gy, gx + 9, gy, 2.4F, b.accent, false);
        }
      }
    }
  }
  if (lvl >= 2) {
    b.rect(inset + 12, inset + 12, W - 2 * (inset + 12), H - 2 * (inset + 12), 1.5F, Color{0, 0, 0, 0}, 1.4F,
           withAlpha(b.accent, 0.5F));
    b.segment(cx - 42, H - inset, cx + 42, H - inset, 3.2F, b.accent, true);
  }

  drawCenteredTime(b, t, cx, cy + 4, FONT, 84, 500, 3, true);
  b.sc.w = W;
  b.sc.h = H;
}

// medieval: tall gothic cathedral arch with rose-window tracery & lance pillars
static void faceMedieval(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 320, H = 430, cx = W * 0.5F;
  const float x0 = 24, x1 = W - 24, archBase = 152, apexY = 16, botY = H - 24;

  // Pointed gothic arch
  clock_art::gothicArch(b.sc.items, x0, x1, archBase, apexY, 3.2F, b.accent);
  if (lvl >= 1) clock_art::gothicArch(b.sc.items, x0 + 12, x1 - 12, archBase + 6, apexY + 16, 1.8F, b.inkSoft);

  // Rose-window rosette inside upper arch
  clock_art::roseWindow(b.sc.items, cx, 108, lvl == 0 ? 28.0F : 36.0F, 2.0F, b.ink, b.accent, lvl);

  // Side lance pillars + base
  b.segment(x0, archBase, x0, botY, 2.8F, b.inkSoft, false);
  b.segment(x1, archBase, x1, botY, 2.8F, b.inkSoft, false);
  b.segment(x0, botY, x1, botY, 2.8F, b.inkSoft, false);
  if (lvl >= 1) {
    b.segment(x0 + 12, archBase + 6, x0 + 12, botY - 12, 1.4F, withAlpha(b.ink, 0.35F), false);
    b.segment(x1 - 12, archBase + 6, x1 - 12, botY - 12, 1.4F, withAlpha(b.ink, 0.35F), false);
    b.segment(x0 + 12, botY - 12, x1 - 12, botY - 12, 1.4F, withAlpha(b.ink, 0.35F), false);
    // Spear finials at arch springpoints & base center
    for (float sx : {x0, x1})
      clock_art::polyline(b.sc.items, {{sx, archBase - 9}, {sx + 6, archBase}, {sx, archBase + 9}, {sx - 6, archBase}},
                          2.0F, b.accent, true, false);
  }
  clock_art::polyline(b.sc.items, {{cx, botY - 8}, {cx + 12, botY}, {cx, botY + 8}, {cx - 12, botY}}, 2.2F, b.accent, true, false);

  // Bold gothic serif time centered in lower nave
  drawCenteredTime(b, t, cx, 268, DISPLAY, 76, 700, 0, true);
  // Date inside cathedral base
  const std::string dt = upper(t.weekdayShort + " · " + pad2(t.mday) + " " + t.monthShort);
  auto dtS = b.st(DISPLAY, 17, 600, 3);
  auto dtZ = b.size(dt, dtS);
  b.text(dt, dtS, cx - dtZ.w * 0.5F, 356, b.inkDim);

  b.sc.w = W;
  b.sc.h = H;
}

// islamic: geometric rub el hizb 8-pointed star astrolabe medallion
static void faceIslamic(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 310, H = 310, cx = W * 0.5F, cy = H * 0.5F;
  const float R = 136;

  // Outer astrolabe ring + 8-pointed rub el hizb star
  b.circle(cx, cy, R, Color{0, 0, 0, 0}, 2.2F, withAlpha(b.ink, 0.45F));
  clock_art::rubElHizb(b.sc.items, cx, cy, R * 0.96F, 2.8F, b.accent, false, {});
  if (lvl >= 1) {
    clock_art::rubElHizb(b.sc.items, cx, cy, R * 0.84F, 1.5F, withAlpha(b.ink, 0.45F), false, {});
    // 8 cardinal star-tip gems
    for (int i = 0; i < 8; ++i) {
      const float a = i * (PI / 4.0F);
      b.circle(cx + std::sin(a) * R * 0.96F, cy - std::cos(a) * R * 0.96F, 3.5F, b.accent);
    }
  }
  if (lvl >= 2) {
    // 24 delicate astrolabe degree ticks + inner medallion ring
    for (int i = 0; i < 24; ++i) {
      const float a = i * (2 * PI / 24.0F);
      const float dx = std::sin(a), dy = -std::cos(a);
      b.segment(cx + dx * (R + 2), cy + dy * (R + 2), cx + dx * (R + 9), cy + dy * (R + 9), 1.6F,
                i % 3 == 0 ? b.accent : withAlpha(b.ink, 0.4F), false);
    }
    b.circle(cx, cy, R * 0.66F, Color{0, 0, 0, 0}, 1.3F, withAlpha(b.accent, 0.42F));
  }

  drawCenteredTime(b, t, cx, cy, DISPLAY, 64, 600, 1, true);
  b.sc.w = W;
  b.sc.h = H;
}

// egyptian: monumental temple portal crowned by winged solar disc & lotus columns
static void faceEgyptian(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 420, H = 264, cx = W * 0.5F;

  // Winged solar disc (Behdety)
  clock_art::wingedSun(b.sc.items, cx, 34, 356, 15, b.accent, b.ink, lvl);

  // Temple cornice & stepped plinth
  const float topY = 66, botY = H - 22, cL = 38, cR = W - 38;
  b.segment(cL - 18, topY, cR + 18, topY, 3.2F, b.inkSoft, false);
  b.segment(cL - 22, botY, cR + 22, botY, 3.4F, b.inkSoft, false);
  b.segment(cL - 12, botY - 10, cR + 12, botY - 10, 1.8F, withAlpha(b.ink, 0.45F), false);

  // Lotus columns on left & right
  for (float sx : {cL, cR}) {
    b.segment(sx, topY + 14, sx, botY - 12, 4.0F, b.inkSoft, false);
    clock_art::polyline(b.sc.items,
                        {{sx - 13, topY + 2}, {sx - 6, topY + 16}, {sx + 6, topY + 16}, {sx + 13, topY + 2}},
                        2.2F, b.accent, true, false);
    b.rect(sx - 10, botY - 18, 20, 8, 0, Color{0, 0, 0, 0}, 1.8F, b.accent);
  }

  if (lvl >= 1) {
    // Subtle royal cartouche oval framing the time
    b.rect(cL + 24, topY + 16, (cR - cL) - 48, (botY - topY) - 34, 48, Color{0, 0, 0, 0}, 1.8F,
           withAlpha(b.accent, 0.48F));
  }
  if (lvl >= 2) {
    // Temple cornice frieze ticks & bottom ankh
    for (int i = 0; i <= 14; ++i) {
      const float tx = cL + (cR - cL) * (static_cast<float>(i) / 14.0F);
      b.segment(tx, topY, tx, topY + 9, 1.6F, i % 2 == 0 ? b.accent : withAlpha(b.ink, 0.4F), false);
    }
    const float ay = botY - 4;
    b.circle(cx, ay - 10, 5, Color{0, 0, 0, 0}, 1.8F, b.accent);
    b.segment(cx, ay - 5, cx, ay + 8, 1.8F, b.accent, false);
    b.segment(cx - 7, ay - 1, cx + 7, ay - 1, 1.8F, b.accent, false);
  }

  drawCenteredTime(b, t, cx, (topY + botY) * 0.5F - 2, FONT, 80, 600, 4, true);
  b.sc.w = W;
  b.sc.h = H;
}

// greek: classical Parthenon pediment, Doric columns & Greek key meander frieze
static void faceGreek(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 420, H = 268, cx = W * 0.5F;
  const float x0 = 22, x1 = W - 22, entY = 66, botY = H - 22;

  // Triangular pediment
  clock_art::polyline(b.sc.items, {{x0, entY}, {cx, 14}, {x1, entY}}, 3.0F, b.inkSoft, true, false);
  b.circle(cx, 44, 7.5F, b.accent);
  if (lvl >= 2) {
    clock_art::polyline(b.sc.items, {{x0 + 36, entY - 6}, {cx, 26}, {x1 - 36, entY - 6}}, 1.5F,
                        withAlpha(b.ink, 0.35F), true, false);
  }

  // Greek key (meander) frieze under pediment & above stylobate
  if (lvl >= 1) {
    clock_art::greekMeander(b.sc.items, x0 + 10, x1 - 10, entY + 13, 14, 1.9F, b.accent);
    clock_art::greekMeander(b.sc.items, x0 + 10, x1 - 10, botY - 12, 14, 1.9F, b.accent);
  } else {
    b.segment(x0, botY, x1, botY, 2.4F, b.inkSoft, false);
  }

  // Doric columns on left & right
  const float cTop = entY + (lvl >= 1 ? 26.0F : 10.0F);
  const float cBot = botY - (lvl >= 1 ? 24.0F : 4.0F);
  for (float sx : {x0 + 18.0F, x1 - 18.0F}) {
    b.segment(sx, cTop, sx, cBot, 4.0F, b.inkSoft, false);
    b.segment(sx - 12, cTop, sx + 12, cTop, 3.0F, b.inkSoft, false);
    b.segment(sx - 12, cBot, sx + 12, cBot, 3.0F, b.inkSoft, false);
    if (lvl >= 2) {
      b.segment(sx - 6, cTop + 3, sx - 6, cBot - 3, 1.3F, withAlpha(b.ink, 0.38F), false);
      b.segment(sx + 6, cTop + 3, sx + 6, cBot - 3, 1.3F, withAlpha(b.ink, 0.38F), false);
    }
  }
  if (lvl >= 2) b.segment(x0 - 8, botY + 6, x1 + 8, botY + 6, 2.6F, b.inkSoft, false);

  drawCenteredTime(b, t, cx, (cTop + cBot) * 0.5F, DISPLAY, 86, 500, 2, true);
  b.sc.w = W;
  b.sc.h = H;
}

// roman: imperial analog dial with Roman numerals I..XII framed by a laurel wreath
static void faceRoman(FaceBuilder& b, const Parts& t) {
  const int lvl = ornamentDetailLvl(b.cfg.ornamentDetail);
  const float W = 310, H = 310, c = W * 0.5F;
  const float dialR = 112;

  // Laurel wreath framing the dial
  const int leaves = lvl == 0 ? 7 : lvl == 1 ? 10 : 13;
  clock_art::laurelArc(b.sc.items, c, c, dialR + 26, dialR + 26, PI * 1.08F, PI * 1.92F, leaves, 2.2F, b.inkSoft,
                       b.accent, lvl);
  clock_art::laurelArc(b.sc.items, c, c, dialR + 26, dialR + 26, PI * 0.92F, PI * 0.08F, leaves, 2.2F, b.inkSoft,
                       b.accent, lvl);
  // Top imperial diamond & bottom wreath tie
  clock_art::polyline(b.sc.items, {{c, c - dialR - 34}, {c + 9, c - dialR - 25}, {c, c - dialR - 16}, {c - 9, c - dialR - 25}},
                      2.0F, b.accent, true, false);
  b.circle(c, c + dialR + 24, 5.5F, b.accent);

  // Dial rings
  b.circle(c, c, dialR, Color{0, 0, 0, 0}, 2.2F, withAlpha(b.ink, 0.65F));
  if (lvl >= 1) b.circle(c, c, dialR - 30, Color{0, 0, 0, 0}, 1.2F, withAlpha(b.ink, 0.28F));

  // Roman numerals I..XII
  static const char* kRoman[12] = {"XII", "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X", "XI"};
  auto numS = b.st(DISPLAY, 17, 700, 0);
  auto majorS = b.st(DISPLAY, 20, 700, 0);
  for (int i = 0; i < 12; ++i) {
    const bool major = (i % 3 == 0);
    const float a = i * 30.0F * PI / 180.0F;
    const float r = dialR - 15.5F;
    const auto& st = major ? majorS : numS;
    auto z = b.size(kRoman[i], st);
    b.text(kRoman[i], st, c + std::sin(a) * r - z.w * 0.5F, c - std::cos(a) * r - z.h * 0.5F,
           major ? b.ink : b.inkSoft);
  }
  if (lvl >= 2) {
    // 60 fine minute ticks on inner chapter ring
    for (int i = 0; i < 60; ++i) {
      if (i % 5 == 0) continue;
      const float a = i * 6.0F * PI / 180.0F;
      const float dx = std::sin(a), dy = -std::cos(a);
      b.segment(c + dx * (dialR - 30), c + dy * (dialR - 30), c + dx * (dialR - 35), c + dy * (dialR - 35), 1.1F,
                withAlpha(b.ink, 0.35F), false);
    }
  }

  // Classical hands
  b.hand(c, c, t.hourAngle, 7.0F, dialR * 0.50F, b.ink);
  b.hand(c, c, t.minuteAngle, 4.8F, dialR * 0.72F, b.ink);
  b.hand(c, c, t.secondAngle, 2.0F, dialR * 0.78F, b.accent);
  b.circle(c, c, 6.5F, b.accent, 2.0F, b.ink);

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
  const bool carriesDate = f == "stacked" || f == "medieval" || f == "banner" || f == "bighour" || f == "goodnight" || f == "metal";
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
  m_canvas.begin(ctx.w, ctx.h, ctx.scale, ctx.text);
  m_canvas.setTransform(k, ox, oy);
  const float op = static_cast<float>(m_cfg.opacity);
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

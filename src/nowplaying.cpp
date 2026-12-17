// SPDX-License-Identifier: GPL-3.0-or-later
// Translated from ryoku/shell/.../modules/desktop/music/{MusicWidget,
// MusicLyrics, MusicViz, MusicSeek, MusicTransport, MusicPulse}.qml (GPL-3.0).
#include "nowplaying.hpp"
#include "i18n.hpp"

#include "m3shapes.hpp"

#include "media.hpp"
#include "motion.hpp"

#include "common.hpp"

#include <EGL/egl.h>
#include <cmath>
#include <linux/input-event-codes.h>
#include <numbers>
#include <sys/wait.h>
#include <unistd.h>

namespace undershell {

namespace {
constexpr float PAD = 16, GAP = 14, COVER = 168, INFO_H = 42, SEEK_H = 38;
const char* FONT = "Space Grotesk";
const char* MONO = "JetBrains Mono";
const char* DISPLAY = "Fraunces 144pt";
// Color's own default is opaque white, which is never what an outline wants
constexpr Color kClear{0, 0, 0, 0};
// the cyber console's neon pair
constexpr Color kCyan{0.54F, 0.97F, 1.0F}, kMag{1.0F, 0.24F, 0.80F}, kChrome{0.03F, 0.04F, 0.055F};
constexpr float kLead = 5;    // between the title's ink and the artist's
constexpr float kRailH = 18;  // the row the seek rail lives on

Color withAlpha(Color c, float a) {
  c.a *= a;
  return c;
}

bool spanish() { return spanishUi(); }

std::string stamp(double sec) {
  const long s = static_cast<long>(std::max(0.0, sec));
  if (s >= 3600) return std::format("{}:{:02d}:{:02d}", s / 3600, (s % 3600) / 60, s % 60);
  return std::format("{}:{:02d}", s / 60, s % 60);
}

void spawnDetached(const std::string& cmd) {
  if (cmd.empty()) return;
  const pid_t pid = fork();
  if (pid == 0) {
    setsid();
    if (fork() == 0) {
      execl("/bin/sh", "sh", "-c", cmd.c_str(), static_cast<char*>(nullptr));
      _exit(127);
    }
    _exit(0);
  }
  if (pid > 0) waitpid(pid, nullptr, 0);  // the go-between exits at once: no zombie left behind
}

// a music note glyph drawn as one union shape (Canvas::note); Ryoku's
// GlyphIcon "music"
void noteGlyph(Canvas& c, float cx, float cy, float size, Color col) { c.note(cx, cy, size, col); }
}  // namespace

NowPlayingConfig NowPlayingConfig::fromTable(const toml::table& t) {
  NowPlayingConfig c;
  c.layout = t["layout"].value_or(c.layout);
  c.plate = t["plate"].value_or(c.plate);
  c.theme = t["theme"].value_or(c.theme);
  c.showLyrics = t["show_lyrics"].value_or(c.showLyrics);
  c.showCover = t["show_cover"].value_or(c.showCover);
  c.coverFile = t["cover_file"].value_or(c.coverFile);
  c.coverFileUse = t["cover_file_use"].value_or(c.coverFileUse);
  c.coverFileMotion = t["cover_file_motion"].value_or(c.coverFileMotion);
  c.showArtist = t["show_artist"].value_or(c.showArtist);
  c.showTime = t["show_time"].value_or(c.showTime);
  c.showRail = t["show_rail"].value_or(c.showRail);
  c.showTransport = t["show_transport"].value_or(c.showTransport);
  c.showOpen = t["show_open"].value_or(c.showOpen);
  c.showPulse = t["show_pulse"].value_or(c.showPulse);
  c.showViz = t["show_viz"].value_or(c.showViz);
  c.viz = t["viz"].value_or(c.viz);
  c.musicApp = t["music_app"].value_or(c.musicApp);
  c.accentSource = t["accent_source"].value_or(c.accentSource);
  c.ink = t["ink"].value_or(c.ink);
  c.opacity = std::clamp(t["opacity"].value_or(c.opacity), 0.0, 1.0);
  c.fps = static_cast<int>(std::clamp<int64_t>(t["fps"].value_or(int64_t{30}), 5, 120));
  c.coverShape = t["cover_shape"].value_or(c.coverShape);
  c.railStyle = t["rail_style"].value_or(c.railStyle);
  c.titleSize = std::clamp(t["title_size"].value_or(c.titleSize), 0.4, 2.5);
  c.artistSize = std::clamp(t["artist_size"].value_or(c.artistSize), 0.4, 2.5);
  c.timeSize = std::clamp(t["time_size"].value_or(c.timeSize), 0.4, 2.5);
  c.titleFont = t["title_font"].value_or(c.titleFont);
  c.artistFont = t["artist_font"].value_or(c.artistFont);
  c.timeFont = t["time_font"].value_or(c.timeFont);
  c.lyricsStyle = t["lyrics_style"].value_or(c.lyricsStyle);
  if (c.lyricsStyle == "poster") c.lyricsStyle = "focus";  // what replaced it
  c.textForm = t["text_form"].value_or(c.textForm);
  c.textAlign = t["text_align"].value_or(c.textAlign);
  c.textValign = t["text_valign"].value_or(c.textValign);
  c.textOverflow = t["text_overflow"].value_or(c.textOverflow);
  c.textScrollSpeed = std::clamp(t["text_scroll_speed"].value_or(c.textScrollSpeed), 0.2, 3.0);
  return c;
}

// the cover of one's own keeps GL textures: WidgetImpl has no release hook,
// so they go here, like ImageWidget's
NowPlayingWidget::~NowPlayingWidget() {
  if (m_coverSrc && eglGetCurrentContext() != EGL_NO_CONTEXT) m_coverSrc->releaseGl();
}

void NowPlayingWidget::configure(const WidgetConfig& cfg, const NoctaliaState& noct) {
  configure(NowPlayingConfig::fromTable(cfg.options), noct);
}

void NowPlayingWidget::configure(const NowPlayingConfig& cfg, const NoctaliaState& noct) {
  m_cfg = cfg;
  m_noct = noct;
  m_ink = noct.color(cfg.ink, Color::fromHex("#f4f1ea"));
  m_theme = noct.color("primary");
  if (const ThemeSpec* th = resolveActiveTheme(m_cfg.theme)) {
    themeLibrary().registerFonts(*th);
    m_themeColors = th->palette.resolve(noct);
    if (cfg.ink == "on_surface") m_ink = m_themeColors.onSurface;
    m_theme = m_themeColors.primary;
    if (m_cfg.titleFont.empty() && !th->fonts.display.empty()) m_cfg.titleFont = th->fonts.display;
    if (m_cfg.artistFont.empty() && !th->fonts.ui.empty()) m_cfg.artistFont = th->fonts.ui;
    if (m_cfg.timeFont.empty() && !th->fonts.mono.empty()) m_cfg.timeFont = th->fonts.mono;
  }
  m_accent = m_theme;
  m_measures.clear();
  if (m_viz.empty()) m_viz.assign(40, 0.0F);
  if (cfg.coverShape != "rounded" && cfg.coverShape != "cycle") setCoverShape(cfg.coverShape, !m_shapeNow.empty());
  m_shapeTrack.clear();  // "cycle" picks again
  if (expandHome(cfg.coverFile) != m_coverPath && m_coverSrc) {  // another file: decoded again at the next draw
    if (eglGetCurrentContext() != EGL_NO_CONTEXT) m_coverSrc->releaseGl();
    m_coverSrc.reset();
    m_coverPath.clear();
  }
}

// the cover of one's own moves now: while the song plays, or always
bool NowPlayingWidget::coverMoves() const {
  if (!m_coverSrc || m_cfg.coverFile.empty()) return false;
  if (m_cfg.coverFileMotion == "always") return true;
  return m_media && m_media->state().present && m_media->state().playing;
}

double NowPlayingWidget::nextWakeup(double now) const {
  if (m_cfg.coverFile.empty()) return 1e18;
  if (m_cfg.layout == "text" && m_cfg.plate != "cover") return 1e18;
  if (m_cfg.coverFileUse == "missing" && m_media && m_media->state().cover && m_media->state().coverW > 0) return 1e18;
  if (!m_coverSrc) return now + 0.05;  // opened at the next draw
  if (!coverMoves()) return 1e18;      // paused with the music: no frames, no wake-ups
  const double in = m_coverSrc->nextFrameIn(1);
  return in > 1e8 ? 1e18 : now + std::max(0.004, in);
}

// The artwork to draw: the song's, or the cover of one's own (opened at the
// size the sleeve -- or the card, when the artwork is the card -- is drawn)
NowPlayingWidget::Art NowPlayingWidget::artFor(const MediaState& s, const Places& p, float scale) {
  const bool songArt = s.cover && s.coverW > 0;
  if (m_cfg.coverFile.empty() || (m_cfg.coverFileUse == "missing" && songArt)) {
    if (m_coverSrc && m_cfg.coverFile.empty()) {
      if (eglGetCurrentContext() != EGL_NO_CONTEXT) m_coverSrc->releaseGl();
      m_coverSrc.reset();
      m_coverPath.clear();
    }
    return songArt ? Art{s.cover, s.coverW, s.coverH} : Art{};
  }
  const Rect& r = p.coverPlate || p.cover.w <= 0 ? p.plate : p.cover;
  const int devW = std::max(16, static_cast<int>(std::lround(r.w * m_k * scale)));
  const int devH = std::max(16, static_cast<int>(std::lround(r.h * m_k * scale)));
  const std::string path = expandHome(m_cfg.coverFile);
  if (!m_coverSrc || (m_coverSrc->still() && (devW > m_coverSrc->wantWidth() * 1.4 || devH > m_coverSrc->wantHeight() * 1.4))) {
    if (m_coverSrc && eglGetCurrentContext() != EGL_NO_CONTEXT) m_coverSrc->releaseGl();
    m_coverSrc = std::make_unique<VideoSource>();
    if (!m_coverSrc->open(path, devW, devH, true)) US_WARN("now_playing: cannot open the cover {}", path);
    m_coverPath = path;
    m_coverLast = -1;
    m_coverSrc->advance(0, 1);
  }
  if (!m_coverSrc->texture() || m_coverSrc->width() <= 0)  // still decoding its first frame
    return songArt ? Art{s.cover, s.coverW, s.coverH} : Art{};
  return {m_coverSrc->texture(), m_coverSrc->width(), m_coverSrc->height()};
}

// Starts a morph from the shape on screen to `name` (or jumps there).
void NowPlayingWidget::setCoverShape(const std::string& name, bool animate) {
  if (name == m_shapeName && !m_shapeNow.empty()) return;
  m_shapeName = name;
  m_shapeTo = m3ShapeRadii(name, 128);
  m_shapeFrom = m_shapeNow.empty() || !animate ? m_shapeTo : m_shapeNow;
  m_morph = animate ? 0 : 1;
  m_morphVel = 0;
  if (m_shapeNow.empty()) m_shapeNow = m_shapeTo;
}

Canvas::Size NowPlayingWidget::measure(const std::string& text, const TextStyle& st) {
  const std::string key = std::format("{}\x1f{}\x1f{}\x1f{}\x1f{}\x1f{}\x1f{}", text, st.family, st.size, st.weight, st.maxWidth,
                                      st.maxLines, st.variations);
  auto it = m_measures.find(key);
  if (it != m_measures.end()) return it->second;
  if (m_measures.size() > 1024) m_measures.clear();
  return m_measures[key] = Canvas::measure(text, st);
}

void NowPlayingWidget::tick(const TickContext& ctx) {
  const double dt = std::clamp(ctx.dt, 0.0, 0.1);
  m_now = ctx.now;
  m_media = ctx.media;
  // the no-lyrics spectrum: 40 bands of the shared analyser, eased (~90 ms)
  static std::vector<float> src;
  if (!ctx.audio.silent && ctx.audio.bands && !ctx.audio.bands->empty()) Motion::resample(*ctx.audio.bands, 40, src);
  else src.assign(40, 0.0F);
  const float k = static_cast<float>(1 - std::exp(-dt / 0.06));
  for (size_t i = 0; i < m_viz.size(); ++i) m_viz[i] += (src[i] - m_viz[i]) * k;
  // lyric glide toward the sung line (Theme.slow)
  const float kg = static_cast<float>(1 - std::exp(-dt / 0.12));
  m_glide += (0 - m_glide) * kg;
  // the cover of one's own, on its own clock (a slow GIF wakes once a frame)
  if (m_coverSrc) {
    const double cdt = m_coverLast < 0 ? 0 : std::clamp(ctx.now - m_coverLast, 0.0, 2.0);
    m_coverLast = ctx.now;
    if (coverMoves()) m_coverSrc->advance(cdt, 1);
  }
  // the record turns while the song plays
  if (m_media && m_media->state().playing) m_spin = std::fmod(m_spin + dt * 1.1, 6.283185307179586);
  // "cycle": each song gets its own shape (the same song, the same shape)
  if (m_cfg.coverShape == "cycle" && m_media && m_media->state().present && m_media->state().trackKey != m_shapeTrack) {
    m_shapeTrack = m_media->state().trackKey;
    static const char* kCycle[] = {"cookie12Sided", "flower", "clover8Leaf", "softBurst", "cookie9Sided", "sunny",
                                   "puffyDiamond", "cookie6Sided", "clover4Leaf", "cookie7Sided", "pentagon", "verySunny"};
    const size_t pick = std::hash<std::string>{}(m_shapeTrack) % std::size(kCycle);
    setCoverShape(kCycle[pick], !m_shapeNow.empty());
  }
  // the morph: Material's expressive spatial spring (it overshoots a little)
  if (!m_shapeTo.empty() && (m_morph < 1 || std::abs(m_morphVel) > 1e-4)) {
    const double omega = 11.0, zeta = 0.62;
    m_morphVel += (omega * omega * (1 - m_morph) - 2 * zeta * omega * m_morphVel) * dt;
    m_morph += m_morphVel * dt;
    if (std::abs(1 - m_morph) < 1e-3 && std::abs(m_morphVel) < 1e-3) m_morph = 1, m_morphVel = 0;
    m_shapeNow.resize(m_shapeTo.size());
    for (size_t i = 0; i < m_shapeTo.size(); ++i)
      m_shapeNow[i] = std::clamp(m_shapeFrom[i] + (m_shapeTo[i] - m_shapeFrom[i]) * static_cast<float>(m_morph), 0.05F, 1.15F);
  }
}

bool NowPlayingWidget::animating(const TickContext& ctx) const {
  const ThemeSpec* th = resolveActiveTheme(m_cfg.theme);
  if (th && (th->nowPlaying.animated || th->surface.animated)) return true;
  const MediaService* m = ctx.media;
  const bool playing = m && m->state().present && m->state().playing;
  if (m_cfg.layout == "text") return m_textScrolls && playing;
  return playing || std::abs(m_glide) > 0.5F || m_morph < 1 || std::abs(m_morphVel) > 1e-4;
}

// ── where each piece of the card goes ─────────────────────────────────────
// A layout is drawn at its own design size and says where every piece
// belongs. The drawing and the hit targets both read it, so they cannot
// drift apart, and a new layout is a new block here plus nothing else.
std::pair<float, float> NowPlayingWidget::designSize() const {
  const Places p = places();
  return {p.w, p.h};
}

static void designSizeOf(const NowPlayingConfig& cfg, float& w, float& h) {
  NowPlayingWidget np;
  np.configure(cfg, NoctaliaState{});
  const auto p = np.designSize();
  w = p.first;
  h = p.second;
}

void nowPlayingDesignSize(const std::string& layout, float& w, float& h) {
  NowPlayingConfig cfg;
  cfg.layout = layout;
  designSizeOf(cfg, w, h);
}

void nowPlayingDesignSize(const toml::table& options, float& w, float& h) {
  designSizeOf(NowPlayingConfig::fromTable(options), w, h);
}

// How tall the track's own band comes out, from what its faces really paint:
// the title, and the artist under it when it is shown. It is measured on a
// stand-in, not on this song's words, so the card does not resize per track.
float NowPlayingWidget::textBandHeight() const {
  const float th = TextRenderer::measureInk("Ag", titleStyle()).h;
  return m_cfg.showArtist ? th + kLead + TextRenderer::measureInk("Ag", artistStyle()).h : th;
}

TextStyle NowPlayingWidget::titleStyle() const {
  // cyber reads mono: the console's type is fixed-width unless another face is
  // asked for
  if (m_cfg.layout == "cyber" && m_cfg.titleFont.empty())
    return {.family = MONO, .size = 16.5F * static_cast<float>(m_cfg.titleSize), .weight = 700};
  return {.family = m_cfg.titleFont.empty() ? DISPLAY : m_cfg.titleFont,
          .size = 20 * static_cast<float>(m_cfg.titleSize),
          .weight = 600};
}
TextStyle NowPlayingWidget::artistStyle() const {
  if (m_cfg.layout == "cyber" && m_cfg.artistFont.empty())
    return {.family = MONO, .size = 10.5F * static_cast<float>(m_cfg.artistSize), .weight = 500};
  return {.family = m_cfg.artistFont.empty() ? FONT : m_cfg.artistFont,
          .size = 12.5F * static_cast<float>(m_cfg.artistSize),
          .weight = 500};
}
TextStyle NowPlayingWidget::clockStyle() const {
  return {.family = m_cfg.timeFont.empty() ? MONO : m_cfg.timeFont,
          .size = 11 * static_cast<float>(m_cfg.timeSize),
          .weight = 600};
}

NowPlayingWidget::Places NowPlayingWidget::places() const {
  Places p;
  const std::string& l = m_cfg.layout;
  const bool moves = m_cfg.showTransport, rail = m_cfg.showRail;
  const bool cover = m_cfg.showCover && l != "poster";
  const float textH = textBandHeight();
  // measured through the ink cache, since this runs for every frame drawn
  const float clockW = m_cfg.showTime ? TextRenderer::measureInk("0:00 / 0:00", clockStyle()).boxW : 0;
  p.clock = m_cfg.showTime;

  // The rows every layout but the sheet stacks, in this order: the track, the
  // rail (with the clock at its end where the band is too narrow to hold it)
  // and the three moves, centred. Only the ones that are shown take any room,
  // which is what makes a card close up around what is left of it.
  auto rowsHeight = [&](float playR, float gap) {
    float h = textH;
    if (rail) h += gap + kRailH;
    if (moves) h += gap + 2 * playR;
    return h;
  };
  auto stack = [&](float x, float y, float w, float gap, float playR, float sideR, bool clockOnRail) {
    p.text = {x, y, w, textH};
    y += textH;
    if (rail) {
      y += gap;
      float rw = w;
      if (clockOnRail && clockW > 0) {
        rw = std::max(40.0F, w - clockW - 12);
        p.time = {x + w - clockW, y, clockW, kRailH};
      }
      p.rail = {x, y, rw, kRailH};
      y += kRailH;
    }
    if (moves) {
      y += gap;
      p.playR = playR;
      p.sideR = sideR;
      p.ctrlY = y + playR;
      p.playX = x + w / 2;
      p.prevX = p.playX - playR - 9 - sideR;
      p.nextX = p.playX + playR + 9 + sideR;
      y += 2 * playR;
    } else {
      p.playR = 0;
    }
  };

  // Only the track: drawn at the widget's own box, which it fills
  if (l == "text") {
    p.w = m_boxW;
    p.h = m_boxH;
    p.plate = {0, 0, p.w, p.h};
    p.radius = std::min(22.0F, p.h / 2);
    p.text = {0, 0, p.w, p.h};
    p.playR = 0;
    p.clock = false;
    return p;
  }
  // The cyber console: a dark, square-cornered plate. The sleeve leads on the
  // left under neon; the track, its rail and the three moves stack to the
  // right; the music runs as a thin data stream along the foot.
  if (l == "cyber") {
    const float pad = 18, gap = 12, stream = 16;  // `stream`: the foot's strip
    p.w = 430;
    const float rows = rowsHeight(16, gap);
    // the artwork follows what stands beside it, as at the vinyl's deck: a
    // card showing little keeps the square small instead of all edge
    const float art = cover ? std::clamp(rows + 24, 84.0F, 112.0F) : 0;
    p.h = std::max(art, rows) + 2 * pad + stream;
    p.plate = {0, 0, p.w, p.h};
    p.radius = 6;  // corners are square, like the chrome's
    if (cover) {
      p.cover = {pad, pad + 2, art, art};
      p.coverRadius = 4;
    }
    // the corner button rides the top-right, clear of the cover and bracket frames
    if (m_cfg.showOpen) p.open = {p.w - pad - 24, pad - 4, 24, 24};
    const float x = pad + (cover ? art + 16 : 0);
    stack(x, pad + 2 + (art > rows ? (art - rows) / 2 : 0), p.w - pad - x, gap, 16, 12, true);
    return p;
  }

  // Floating Dynamic-Island style capsule: round sleeve on the left, compact
  // track readout in the middle, and a single crisp play/pause button on the right.
  if (l == "pill") {
    const float pad = 10, art = cover ? 48.0F : 0;
    p.w = 356;
    const float playR = moves ? 17.0F : 0;
    const float baseH = std::max({art, textH, 2 * playR}) + 2 * pad;
    p.h = baseH + (rail ? 14.0F : 0.0F);
    p.plate = {0, 0, p.w, p.h};
    p.radius = std::min(34.0F, p.h * 0.5F);
    float x = pad;
    const float midY = pad + (baseH - 2 * pad) * 0.5F;
    if (cover) {
      p.cover = {x, midY - art * 0.5F, art, art};
      p.coverRadius = art * 0.5F;
      x += art + 12;
    }
    float right = p.w - pad - 4;
    if (moves) {
      p.playR = playR;
      p.sideR = 0;
      p.ctrlY = midY;
      p.playX = right - playR;
      p.prevX = p.nextX = -1000;  // single play/pause pill
      right = p.playX - playR - 12;
    } else {
      p.playR = 0;
    }
    p.text = {x, midY - textH * 0.5F, std::max(60.0F, right - x), textH};
    if (rail) p.rail = {pad + 34.0F, p.h - 15.0F, p.w - 2 * (pad + 34.0F), 10.0F};
    return p;
  }

  // A retro translucent cassette shell: top label for the track, central tape
  // window with twin spinning reels, and the rail + transport controls below.
  if (l == "cassette") {
    const float pad = 22;
    p.w = 420;
    p.text = {pad + 10, 30, p.w - 2 * (pad + 10) - 66, std::min(textH, 52.0F)};
    p.align = 0;
    float y = 166;
    if (rail || clockW > 0) {
      const float railY = y + 12;
      float rx = pad + 4, rw = p.w - 2 * (pad + 4);
      if (clockW > 0) {
        p.time = {rx + rw - clockW, railY - 10, clockW, 20};
        rw -= clockW + 12;
      }
      if (rail && rw > 30) p.rail = {rx, railY - 10, rw, 20};
      y += 26;
    }
    if (moves) {
      p.playR = 17;
      p.sideR = 13;
      p.ctrlY = y + 26;
      p.playX = p.w / 2;
      p.prevX = p.playX - p.playR - 14 - p.sideR;
      p.nextX = p.playX + p.playR + 14 + p.sideR;
      y += 52;
    } else {
      p.playR = 0;
    }
    p.h = y + 14;
    p.plate = {0, 0, p.w, p.h};
    p.radius = 20;
    return p;
  }

  // A record on its deck: the sleeve is the label, and the disc turns while
  // the song plays. Everything else stands to its right.
  if (l == "vinyl") {
    const float pad = 18, gap = 12;
    p.w = 440;
    const float rows = rowsHeight(17, gap);
    // the record follows what stands beside it, so a card showing little does
    // not end up as one big disc and a line of text
    const float disc = cover ? std::clamp(rows + 24, 92.0F, 124.0F) : 0;
    p.h = std::max(disc, rows) + 2 * pad;
    p.plate = {0, 0, p.w, p.h};
    p.radius = std::min(46.0F, p.h / 2);
    if (cover) {
      p.record = disc / 2;
      p.cover = {pad + disc / 2 - 26, (p.h - 52) / 2, 52, 52};
      p.coverRadius = 26;
    }
    const float x = pad + (cover ? disc + 22 : 0);
    stack(x, (p.h - rows) / 2, p.w - pad - x, gap, 17, 13, true);
    return p;
  }
  // A small card the sleeve steps out of on the left, the track set against
  // the right edge and the three moves centred under it.
  if (l == "tile") {
    const float pad = 16, gap = 12, art = cover ? 82.0F : 0;
    p.w = 324;
    const float rows = rowsHeight(15, gap);
    p.h = std::max(art + 2 * pad, rows + 2 * pad + 6);
    p.plate = {cover ? 42.0F : 0, 6, p.w - (cover ? 42 : 0), p.h - 12};
    p.radius = 24;
    if (cover) {
      p.cover = {6, (p.h - art) / 2, art, art};
      p.coverRadius = 18;
    }
    const float x = (cover ? 102.0F : 20);
    stack(x, (p.h - rows) / 2, p.w - 18 - x, gap, 15, 11, true);
    p.align = 2;
    return p;
  }
  // The sleeve is the card: the track and its moves sit on it, under a veil
  // that keeps them readable whatever the artwork does.
  if (l == "poster") {
    const float pad = 18, gap = 12;
    p.w = 276;
    const float rows = rowsHeight(17, gap);
    p.h = 248 + rows + pad;
    p.plate = {0, 0, p.w, p.h};
    p.radius = 24;
    p.coverPlate = true;
    stack(pad, p.h - pad - rows, p.w - 2 * pad, gap, 17, 13, true);
    return p;
  }
  // One line of it, for a narrow gap: everything side by side, and whatever
  // is left out gives its width back to the track.
  if (l == "strip") {
    const float pad = 10, art = cover ? 56.0F : 0;
    p.w = 560;
    const float playR = 15, sideR = 11;
    const float railW = rail ? 96.0F : 0;
    p.h = std::max({art, textH, 2 * playR, kRailH}) + 2 * pad + 6;
    p.plate = {0, 0, p.w, p.h};
    p.radius = std::min(22.0F, p.h / 2);
    float x = pad;
    if (cover) {
      p.cover = {x, (p.h - art) / 2, art, art};
      p.coverRadius = 12;
      x += art + 12;
    }
    float right = p.w - pad;
    if (moves) {
      p.playR = playR;
      p.sideR = sideR;
      p.ctrlY = p.h / 2;
      p.nextX = right - sideR;
      p.playX = p.nextX - sideR - 9 - playR;
      p.prevX = p.playX - playR - 9 - sideR;
      right = p.prevX - sideR - 14;
    } else {
      p.playR = 0;
    }
    if (rail) {
      p.rail = {right - railW, p.h / 2 - kRailH / 2, railW, kRailH};
      right -= railW + 14;
    }
    if (clockW > 0) {
      p.time = {right - clockW, p.h / 2 - 10, clockW, 20};
      right -= clockW + 14;
    }
    p.text = {x, (p.h - textH) / 2, std::max(60.0F, right - x), textH};
    return p;
  }
  // Standing up: the sleeve on top and everything else centred under it.
  if (l == "portrait") {
    const float pad = 18, gap = 12, art = cover ? 210.0F : 0;
    p.w = 256;
    const float rows = rowsHeight(17, gap);
    p.h = pad + art + (cover ? 14 : 0) + rows + pad;
    p.plate = {0, 0, p.w, p.h};
    p.radius = 24;
    if (cover) {
      p.cover = {(p.w - art) / 2, pad, art, art};
      p.coverRadius = 16;
    }
    stack(pad, pad + art + (cover ? 14 : 0), p.w - 2 * pad, gap, 17, 13, true);
    p.align = 1;
    return p;
  }

  // Ryoku's sheet: the sleeve leads, this song's lyrics run beside it, and
  // the track, its clock, the rail and the three moves close it out. Here the
  // rail and the moves share a line, so the rail takes the width the moves
  // leave it -- all of it, when they are not shown.
  const float pad = 16, gap = 14, art = cover ? 168.0F : 0;
  const bool side = m_cfg.showLyrics || m_cfg.showViz;
  p.w = 560;
  if (cover) {
    p.cover = {pad, pad, art, art};
    p.coverRadius = 10;
  }
  const float topH = side || cover ? 168.0F : 0;
  if (side) {
    const float sx = pad + (cover ? art + gap : 0);
    p.side = {sx, pad + 26, p.w - pad - sx, topH - 26};
  }
  float y = pad + topH + (topH > 0 ? gap : 0);
  p.text = {pad, y, p.w - 2 * pad, textH};
  y += textH;
  const float movesH = moves ? 38.0F : 0, rowH = std::max(rail ? 20.0F : 0, movesH);
  p.playR = 0;  // no moves unless the row below has them (it used to keep the default, a button at 0,0)
  if (rowH > 0) {
    y += 8;
    p.ctrlY = y + rowH / 2;
    if (moves) {
      p.playR = 19;
      p.sideR = 15;
      p.nextX = p.w - pad - 15;
      p.playX = p.nextX - 15 - 6 - 19;
      p.prevX = p.playX - 19 - 6 - 15;
    } else {
      p.playR = 0;
    }
    if (rail) {
      const float railRight = moves ? p.prevX - 15 - 14 : p.w - pad;
      p.rail = {pad, p.ctrlY - 10, railRight - pad, 20};
    }
    y += rowH;
  }
  p.h = y + pad;
  if (m_cfg.showOpen) p.open = {p.w - pad - 26, pad, 26, 26};
  p.plate = {0, 0, p.w, p.h};
  p.radius = 22;
  return p;
}

void NowPlayingWidget::layoutTargets(const Places& p, bool seekable) {
  m_targets.clear();
  if (p.playR > 0) {
    if (p.sideR > 0) m_targets.push_back({"next", {p.nextX - p.sideR, p.ctrlY - p.sideR, p.sideR * 2, p.sideR * 2}});
    m_targets.push_back({"play", {p.playX - p.playR, p.ctrlY - p.playR, p.playR * 2, p.playR * 2}});
    if (p.sideR > 0) m_targets.push_back({"prev", {p.prevX - p.sideR, p.ctrlY - p.sideR, p.sideR * 2, p.sideR * 2}});
  }
  if (seekable && p.rail.w > 0) m_targets.push_back({"rail", p.rail});
  if (p.open.w > 0) m_targets.push_back({"open", p.open});
}

std::vector<Rect> NowPlayingWidget::inputRects() const {
  std::vector<Rect> out;
  for (const auto& t : m_targets) out.push_back({m_ox + t.r.x * m_k, m_oy + t.r.y * m_k, t.r.w * m_k, t.r.h * m_k});
  return out;
}

bool NowPlayingWidget::onPointer(const PointerEvent& ev) {
  const float x = (ev.x - m_ox) / m_k, y = (ev.y - m_oy) / m_k;
  std::string hit;
  Rect hitRect;
  for (const auto& t : m_targets)
    if (t.r.contains(x, y)) {
      hit = t.id;
      hitRect = t.r;
    }
  bool redraw = false;
  if (ev.type == PointerEvent::Leave) hit.clear();
  if (hit != m_hover) {
    m_hover = hit;
    redraw = true;
  }
  if (ev.type == PointerEvent::Press && ev.button == BTN_LEFT && m_media) {
    const MediaState& s = m_media->state();
    if (hit == "play" && s.canToggle) m_media->toggle();
    else if (hit == "next" && s.canNext) m_media->next();
    else if (hit == "prev" && s.canPrev) m_media->previous();
    else if (hit == "rail" && s.canSeek && s.lengthUs > 0)
      m_media->seek(std::clamp((x - hitRect.x) / hitRect.w, 0.0F, 1.0F) * s.lengthUs / 1e6);
    else if (hit == "open") spawnDetached(m_cfg.musicApp);
    redraw = true;
  }
  return redraw;
}

Color NowPlayingWidget::tint(Color col, float a) const { return withAlpha(col, a * m_paint.op); }

// ── the pieces ────────────────────────────────────────────────────────────

// The sleeve as a record: single-pass anisotropic GLES 3.00 vinyl LP shader
// (cast shadow, 180g concentric micro-grooves, radial hourglass specular lobes,
// recessed center label & brushed-steel spindle pin) + optional circular artwork.
void NowPlayingWidget::drawRecord(Canvas& c, const MediaState& s, const Places& p) {
  (void)s;
  const float cx = p.cover.x + p.cover.w / 2, cy = p.cover.y + p.cover.h / 2, R = p.record, label = p.cover.w / 2;
  const auto turn = static_cast<float>(m_spin);

  static constexpr const char* kVinylVert = R"(#version 300 es
precision highp float;
const vec2 kPos[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
out vec2 v_uv;
void main() {
  vec2 p = kPos[gl_VertexID];
  v_uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
  gl_Position = vec4(p, 0.0, 1.0);
}
)";
  static constexpr const char* kVinylFrag = R"(#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_surface;
uniform vec2 u_offset;
uniform float u_scale;
uniform vec4 u_disc;    // xy = center (design), z = R, w = labelR
uniform float u_spin;
uniform vec3 u_accent;
uniform vec3 u_ink;
uniform float u_opacity;
uniform int u_hasArt;

float hash21(vec2 p) {
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}

void main() {
  vec2 px = v_uv * u_surface;
  vec2 d = (px - u_offset) / max(0.001, u_scale);
  float aa = max(0.65, 1.0 / max(0.25, u_scale));
  vec2 c = u_disc.xy;
  float R = u_disc.z;
  float labR = u_disc.w;
  vec2 lightDir = normalize(vec2(-0.58, -0.81));

  vec2 p = d - c;
  float r = length(p);
  if (r > R + 12.0) discard;

  // 1. Cast contact shadow beneath the vinyl disc onto the deck
  float dSh = length(p - vec2(2.2, 3.4)) - (R + 0.5);
  float shA = (1.0 - smoothstep(-1.5, 8.5, dSh)) * 0.48 * u_opacity;
  vec4 outCol = vec4(0.0, 0.0, 0.0, shA);

  float discMask = 1.0 - smoothstep(R - aa, R + aa, r);
  if (discMask > 0.001) {
    vec2 nrm = p / max(r, 1e-4);
    float ndl = dot(nrm, lightDir);
    float ang = atan(p.y, p.x);

    // 2. Deep jet-black 180g PVC vinyl with concentric micro-grooves & track bands
    float rn = clamp((r - labR) / max(1.0, R - labR), 0.0, 1.0);
    float grooveArea = smoothstep(0.06, 0.14, rn) * (1.0 - smoothstep(0.92, 0.97, rn));
    // Subtle track dividers (glossy silent bands at ~0.38 and ~0.68)
    float trackGap = exp(-pow((rn - 0.38) * 34.0, 2.0)) + exp(-pow((rn - 0.68) * 34.0, 2.0));
    float microGroove = (0.5 + 0.5 * sin(r * 2.85 + sin(ang - u_spin) * 0.6)) * grooveArea * (1.0 - trackGap * 0.72);
    float fineGroove = (0.5 + 0.5 * sin(r * 6.2)) * grooveArea * 0.35;

    // Physical anisotropic radial reflection: twin soft hourglass specular fans
    // perpendicular to the studio key light + subtle rotating groove shimmer
    float aniso = abs(cos(ang + 0.76));
    float fanBroad = pow(aniso, 5.5) * 0.19;
    float fanTight = pow(aniso, 22.0) * 0.28;
    float spinShimmer = 0.86 + 0.14 * cos((ang - u_spin) * 3.0 + rn * 5.0);
    float spec = (fanBroad + fanTight) * (0.45 + 0.55 * microGroove) * spinShimmer;
    // Whisper of spectral groove diffraction along the specular fan
    vec3 diffTint = mix(vec3(0.86, 0.90, 1.0), mix(u_accent, vec3(1.0, 0.92, 0.84), 0.5), 0.35 + 0.35 * sin(rn * 9.0 + ang * 2.0));

    vec3 vinyl = vec3(0.038, 0.038, 0.046) + vec3(0.022) * (microGroove * 0.7 + fineGroove * 0.3);
    vinyl += diffTint * spec;
    // Glossy silent lead-out ring near center label
    float runout = (1.0 - grooveArea) * step(labR, r) * step(r, R - 2.0);
    vinyl += vec3(0.045) * pow(aniso, 10.0) * runout;

    // Chamfered outer vinyl edge with crisp top-left specular glint
    float outerRim = smoothstep(R - 2.8, R - 0.4, r);
    vinyl += vec3(0.92, 0.94, 1.0) * max(0.0, ndl) * outerRim * 0.28;
    vinyl *= 1.0 - max(0.0, -ndl) * outerRim * 0.40;

    // 3. Center audiophile record label (drawn by shader when no album artwork)
    float labMask = 1.0 - smoothstep(labR - aa, labR + aa, r);
    if (labMask > 0.001 && u_hasArt == 0) {
      vec3 labBase = mix(vec3(0.115, 0.112, 0.138), u_accent * 0.32, 0.38);
      labBase *= 0.88 + 0.18 * ndl;
      labBase += (hash21(floor(d * 1.6)) - 0.5) * 0.012;
      // Crisp accent editorial ring + fine inner registration ring
      float ringOut = 1.0 - smoothstep(1.1, 1.1 + aa, abs(r - (labR - 3.2)));
      float ringIn = 1.0 - smoothstep(0.6, 0.6 + aa, abs(r - (labR - 8.5)));
      // Rotating small index marker dot on the label so spin is unmistakable
      vec2 dotPos = vec2(sin(u_spin), -cos(u_spin)) * (labR - 6.0);
      float dotM = 1.0 - smoothstep(1.4 - aa, 1.4 + aa, length(p - dotPos));
      labBase = mix(labBase, u_accent, ringOut * 0.82);
      labBase = mix(labBase, u_ink, ringIn * 0.24);
      labBase = mix(labBase, u_ink, dotM * 0.78);
      vinyl = mix(vinyl, clamp(labBase, 0.0, 1.0), labMask);
    }
    // Crisp recessed rim groove around the center label
    float labRim = 1.0 - smoothstep(0.9, 0.9 + aa, abs(r - labR));
    vinyl = mix(vinyl, vec3(0.015, 0.015, 0.020), labRim * 0.75);

    // 4. Machined brushed-steel center spindle pin (only if no art; if art, drawn over art below)
    if (u_hasArt == 0) {
      float spR = 4.6;
      float spSh = 1.0 - smoothstep(spR - 0.5, spR + 2.2, length(p - vec2(0.8, 1.2)));
      vinyl *= 1.0 - spSh * 0.55;
      float spM = 1.0 - smoothstep(spR - aa, spR + aa, r);
      if (spM > 0.001) {
        vec2 sp = p / spR;
        float z = sqrt(max(0.0, 1.0 - min(dot(sp, sp), 1.0)));
        vec3 N = normalize(vec3(sp.x, sp.y, z));
        vec3 L = normalize(vec3(-0.48, -0.58, 0.66));
        float diff = clamp(dot(N, L), 0.0, 1.0);
        float glint = pow(clamp(dot(N, normalize(L + vec3(0.0, 0.0, 1.0))), 0.0, 1.0), 22.0);
        vec3 steel = vec3(0.32, 0.33, 0.38) * (0.45 + 0.65 * diff) + vec3(1.0) * (glint * 0.55);
        vinyl = mix(vinyl, clamp(steel, 0.0, 1.0), spM);
      }
    }

    float a = discMask * u_opacity;
    outCol = vec4(clamp(vinyl, 0.0, 1.0) * a + outCol.rgb * (1.0 - a), a + outCol.a * (1.0 - a));
  }

  fragColor = outCol;
}
)";
  if (!m_vinylProg.valid()) m_vinylProg.create(kVinylVert, kVinylFrag, "np_vinyl");
  if (m_vinylProg.valid()) {
    glUseProgram(m_vinylProg.id());
    glUniform2f(m_vinylProg.uniform("u_surface"), m_boxW, m_boxH);
    glUniform2f(m_vinylProg.uniform("u_offset"), m_ox, m_oy);
    glUniform1f(m_vinylProg.uniform("u_scale"), m_k);
    glUniform4f(m_vinylProg.uniform("u_disc"), cx, cy, R, label);
    glUniform1f(m_vinylProg.uniform("u_spin"), turn);
    glUniform3f(m_vinylProg.uniform("u_accent"), m_accent.r, m_accent.g, m_accent.b);
    glUniform3f(m_vinylProg.uniform("u_ink"), m_paint.ink.r, m_paint.ink.g, m_paint.ink.b);
    glUniform1f(m_vinylProg.uniform("u_opacity"), m_paint.op);
    glUniform1i(m_vinylProg.uniform("u_hasArt"), m_art.tex ? 1 : 0);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    drawUnitQuad();
    glDisable(GL_BLEND);
  }
  // Restore Canvas transform state if artwork & spindle pin need to be drawn on top
  if (m_art.tex) {
    c.image(m_art.tex, m_art.w, m_art.h, p.cover.x, p.cover.y, p.cover.w, p.cover.h, label, m_paint.op);
    c.circle(cx + 0.8F, cy + 1.2F, 4.8F, Color{0, 0, 0, 0.45F * m_paint.op});
    c.circle(cx, cy, 4.6F, Color{0.48F, 0.49F, 0.54F, m_paint.op}, 0.9F, Color{0.85F, 0.87F, 0.92F, 0.75F * m_paint.op});
    c.circle(cx - 1.1F, cy - 1.1F, 1.3F, Color{1, 1, 1, 0.65F * m_paint.op});
  }
}

void NowPlayingWidget::drawSleeve(Canvas& c, const MediaState& s, const Places& p) {
  if (p.record > 0) {
    drawRecord(c, s, p);
    return;
  }
  if (p.cover.w <= 0) return;
  const Rect& r = p.cover;
  const bool shaped = m_cfg.coverShape != "rounded" && m_shapeNow.size() == 128;
  if (!shaped && m_cfg.layout != "cyber") {
    c.roundRect(r.x, r.y + 3, r.w, r.h, p.coverRadius, Color{0, 0, 0, 0.28F * m_paint.op});
    c.roundRect(r.x, r.y + 1.5F, r.w, r.h, p.coverRadius, Color{0, 0, 0, 0.16F * m_paint.op});
  }
  if (m_art.tex) {
    c.image(m_art.tex, m_art.w, m_art.h, r.x, r.y, r.w, r.h, p.coverRadius, m_paint.op, 0, shaped ? m_shapeNow.data() : nullptr);
    if (!shaped && m_cfg.layout != "cyber")
      c.roundRect(r.x, r.y, r.w, r.h, p.coverRadius, kClear, 1, tint(m_paint.ink, 0.14F));
  } else {
    c.roundRect(r.x, r.y, r.w, r.h, p.coverRadius, tint(m_noct.color("surface_variant", m_paint.surface)), 1, tint(m_paint.ink, 0.12F));
    noteGlyph(c, r.x + r.w / 2, r.y + r.h / 2, std::min(40.0F, r.w * 0.24F), tint(m_paint.dim, 0.85F));
  }
  // cyber: tick brackets bridging the sleeve's corners, cyan apposing magenta
  if (m_cfg.layout == "cyber" && m_art.tex) {
    c.segment(r.x, r.y + 13, r.x, r.y, 2, tint(kCyan), false);
    c.segment(r.x, r.y, r.x + 13, r.y, 2, tint(kCyan), false);
    c.segment(r.x + r.w, r.y + r.h - 13, r.x + r.w, r.y + r.h, 2, tint(kMag), false);
    c.segment(r.x + r.w - 13, r.y + r.h, r.x + r.w, r.y + r.h, 2, tint(kMag), false);
  }
  // now-playing pulse on the sleeve, only while sound is moving
  if (!s.playing || !m_cfg.showPulse || r.w < 90) return;
  const float barW = 3, gap = 2.5F, maxH = 13, pw = 4 * barW + 3 * gap;
  const float px = r.x + 8, py = r.y + r.h - 8 - 20;
  c.roundRect(px, py, pw + 14, 20, 10, Color{0, 0, 0, 0.42F * m_paint.op});
  for (int i = 0; i < 4; ++i) {
    const double t = m_paint.now * 1000 - i * 85;
    const float lv = 0.28F + 0.72F * static_cast<float>(0.5 + 0.5 * std::sin(t / 1120.0 * 2 * std::numbers::pi * 1.7 + i));
    const float h = lv * maxH;
    c.roundRect(px + 7 + i * (barW + gap), py + 10 + maxH / 2 - h, barW, h, barW / 2, Color{1, 1, 1, m_paint.op});
  }
}

// the side area: this song's lyrics, or a live spectrum when there are none
void NowPlayingWidget::drawSide(Canvas& c, const MediaState& s, const Places& p) {
  if (p.side.w <= 0) return;
  const float sx = p.side.x, sy = p.side.y, sw = p.side.w, sh = p.side.h;
  const Color ink = m_paint.ink, dim = m_paint.dim;
  const double now = m_paint.now, pos = s.positionSec(now);
  bool drewLyrics = false;
  if (m_cfg.showLyrics && s.lyrics == MediaState::Lyrics::Synced && !s.lines.empty()) {
    int idx = -1;
    const int ms = static_cast<int>(pos * 1000) + 250;
    for (size_t i = 0; i < s.lines.size(); ++i)
      if (s.lines[i].ms <= ms) idx = static_cast<int>(i);
    // `focus` gives the sung line a real jump of size and weight and takes the
    // neighbours further back; `plain` keeps Ryoku's gentler step. One face
    // and two sizes either way, so nothing can come out uneven.
    const bool focus = m_cfg.lyricsStyle == "focus";
    const float base = 15, lift = focus ? 7 : 2, spacing = focus ? 8 : 6;
    auto styleFor = [&](int i) {
      TextStyle t{.family = FONT, .size = i == idx ? base + lift : base, .weight = i == idx ? (focus ? 700 : 600) : 500};
      t.maxWidth = sw;
      t.maxLines = i == idx && focus ? 4 : 3;  // the sung line is set larger: give it a line more
      return t;
    };
    auto textFor = [&](int i) {
      return s.lines[static_cast<size_t>(i)].text.empty() ? std::string("♪") : s.lines[static_cast<size_t>(i)].text;
    };
    // glide: when the sung line changes, start from where the column was
    if (idx != m_lyricIndex) {
      if (m_lyricIndex >= 0 && idx >= 0) {
        float delta = 0;
        const int a = std::min(idx, m_lyricIndex), b = std::max(idx, m_lyricIndex);
        for (int i = a; i < b && i < static_cast<int>(s.lines.size()); ++i) delta += measure(textFor(i), styleFor(i)).h + spacing;
        m_glide += idx > m_lyricIndex ? delta : -delta;
      }
      m_lyricIndex = idx;
    }
    c.clip(sx, sy, sw, sh);  // its own area: a line must not run under the corner button
    const int centre = std::max(idx, 0);
    const auto cz = measure(textFor(centre), styleFor(centre));
    const float yTop = sy + sh / 2 - cz.h / 2 + m_glide;
    // the sung line and its neighbours, fading with distance and, at the edges
    // of the column, with how much of the line is still inside it: a line
    // leaves whole instead of being sliced through the middle. The sung line
    // always leads, even when it wraps to more lines than the column holds.
    auto drawLine = [&](int i, float y) {
      const int d = std::abs(i - idx);
      const float near = focus ? 0.50F : 0.62F;  // readable context while the sung line still leads
      float o = idx < 0 ? near : (d == 0 ? 1.0F : (d > 4 ? 0.0F : std::max(0.14F, near - (d - 1) * 0.16F)));
      if (i != idx) {
        // the first few pixels a line loses are the box's own padding; past
        // them it is gone, so the column never shows a line sliced in half
        const float h = measure(textFor(i), styleFor(i)).h;
        const float hidden = h - (std::min(y + h, sy + sh) - std::max(y, sy));
        o *= std::clamp(1 - hidden / 5, 0.0F, 1.0F);
      }
      if (o < 0.14F) return;
      c.text(textFor(i), styleFor(i), sx, y, i == idx ? tint(m_accent) : tint(ink), o);
    };
    drawLine(centre, yTop);
    float y = yTop;
    for (int i = centre - 1; i >= std::max(0, centre - 6); --i) {
      y -= measure(textFor(i), styleFor(i)).h + spacing;
      drawLine(i, y);
    }
    y = yTop + cz.h + spacing;
    for (int i = centre + 1; i < std::min(static_cast<int>(s.lines.size()), centre + 7); ++i) {
      drawLine(i, y);
      y += measure(textFor(i), styleFor(i)).h + spacing;
    }
    c.clip();
    drewLyrics = true;
  } else if (m_cfg.showLyrics && s.lyrics == MediaState::Lyrics::Plain && !s.plain.empty()) {
    TextStyle t{.family = FONT, .size = 15, .weight = 500};
    t.maxWidth = sw;
    t.maxLines = 7;
    c.clip(sx, sy, sw, sh);
    c.text(s.plain, t, sx, sy, tint(ink), 0.62F);
    c.clip();
    drewLyrics = true;
  } else if (m_cfg.showLyrics && s.lyrics == MediaState::Lyrics::Searching) {
    TextStyle t{.family = FONT, .size = 15, .weight = 500};
    const std::string msg = m_paint.es ? "Buscando letra…" : "Looking for lyrics…";
    auto z = measure(msg, t);
    c.text(msg, t, sx + (sw - z.w) / 2, sy + (sh - z.h) / 2, tint(dim), 0.8F);
    drewLyrics = true;
  }
  if (drewLyrics || !m_cfg.showViz) return;
  const int n = static_cast<int>(m_viz.size());
  const float pitch = sw / n, barW = std::max(2.0F, pitch * 0.55F), maxH = sh * 0.8F, mid = sy + sh / 2;
  if (m_cfg.viz == "wave") {
    for (int i = 0; i + 1 < n; ++i) {
      const float x0 = sx + (i + 0.5F) * pitch, x1 = sx + (i + 1.5F) * pitch;
      const float a0 = std::max(barW / 2, m_viz[static_cast<size_t>(i)] * maxH / 2);
      const float a1 = std::max(barW / 2, m_viz[static_cast<size_t>(i + 1)] * maxH / 2);
      c.triangle(x0, mid - a0, x1, mid - a1, x1, mid + a1, tint(m_accent, 0.5F));
      c.triangle(x0, mid - a0, x1, mid + a1, x0, mid + a0, tint(m_accent, 0.5F));
    }
  } else {
    for (int i = 0; i < n; ++i) {
      const float h = std::max(barW, m_viz[static_cast<size_t>(i)] * maxH);
      c.roundRect(sx + i * pitch + (pitch - barW) / 2, mid - h / 2, barW, h, barW / 2, tint(m_accent, 0.85F));
    }
  }
}

// the title, the artist and the clock, laid out on what they really paint
void NowPlayingWidget::drawText(Canvas& c, const MediaState& s, const Places& p) {
  if (p.text.w <= 0) return;
  const bool seekable = s.present && !s.radio() && s.lengthUs > 0;
  const std::string st = seekable && p.clock ? stamp(s.positionSec(m_paint.now)) + " / " + stamp(s.lengthUs / 1e6) : "";
  const TextStyle stS = clockStyle();
  const auto stZ = measure(st, stS);
  // the clock shares the band only where the layout gave it no slot of its own
  const bool clockHere = !st.empty() && p.time.w <= 0;
  const bool artist = m_cfg.showArtist && !s.artist.empty();
  TextStyle tS = titleStyle();
  // When an artist line is present, the inline clock sits on the artist row, so
  // the title keeps the full text band width instead of truncating prematurely.
  tS.maxWidth = p.text.w - ((clockHere && !artist) ? stZ.w + 12 : 0);
  tS.align = p.align;
  TextStyle aS = artistStyle();
  aS.maxWidth = p.text.w - (clockHere ? stZ.w + 12 : 0);
  aS.align = p.align;
  // laid out on what the pair really paints, not on its boxes: the display
  // face leaves a third of its box empty above and below, which left the title
  // and the artist adrift from each other and from the band (the clock faces
  // had the same trouble)
  const auto tI = TextRenderer::measureInk(s.title, tS);
  const auto aI = artist ? TextRenderer::measureInk(s.artist, aS) : TextRenderer::Ink{};
  const float lead = kLead;  // between the title's ink and the artist's
  const float colH = tI.h + (artist ? lead + aI.h : 0);
  const float y = p.text.y + (p.text.h - colH) / 2;  // the top of the ink, not of the box
  // ranged on what each line paints, not on its box: a line set right has to
  // end at the edge by its last letter, not by its box's trailing air
  const float band = tS.maxWidth;  // what is left of the band once the clock has its share
  auto xOf = [&](const TextRenderer::Ink& i) {
    if (p.align == 1) return p.text.x + (band - i.w) / 2 - i.x;
    if (p.align == 2) return p.text.x + band - i.w - i.x;
    return p.text.x - i.x;
  };
  const bool cyberLayout = m_cfg.layout == "cyber";
  if (cyberLayout) {
    // neon: restrained accent glow + crisp micro-chromatic edge that keeps text legible
    c.text(s.title, tS, xOf(tI), y - tI.y, tint(m_accent), 0.45F, 1, 2.0F);
    const float dx = s.playing && std::fmod(m_paint.now * 0.68, 5.3) < 0.34 ? 1.8F : 0.55F;
    c.text(s.title, tS, xOf(tI) - dx, y - tI.y, tint(Color{1, 0.20F, 0.55F}, 0.38F));
    c.text(s.title, tS, xOf(tI) + dx, y - tI.y, tint(kCyan, 0.38F));
  }
  c.text(s.title, tS, xOf(tI), y - tI.y, tint(m_paint.ink));
  if (artist) c.text(s.artist, aS, xOf(aI), y + tI.h + lead - aI.y, tint(m_paint.dim));
  // the clock, in the slot this layout gives it or, with none, on the same
  // line as the artist (or as the title alone)
  if (!st.empty()) {
    const auto sI = TextRenderer::measureInk(st, stS);
    if (p.time.w > 0)
      c.text(st, stS, p.time.x + p.time.w - sI.w - sI.x, p.time.y + (p.time.h - sI.h) / 2 - sI.y, tint(m_paint.dim));
    else
      c.text(st, stS, p.text.x + p.text.w - stZ.w, y + colH - sI.h - sI.y, tint(m_paint.dim));
  }
}

// The text layout: only the track, as large as the box allows. The title and
// the artist keep their sizes' proportion and are scaled together until the
// pair meets the box one way or the other, measured on what they really paint.
// Stacked, a long title takes two lines when that lets it be clearly larger;
// on one line the artist follows the title after a dot, on the same baseline.
void NowPlayingWidget::drawTrackOnly(Canvas& c, const MediaState& s, const Places& p) {
  m_textScrolls = false;
  if (s.title.empty()) return;
  const bool artist = m_cfg.showArtist && !s.artist.empty();
  const std::string trackKey = s.title + "\n" + (artist ? s.artist : std::string());
  if (trackKey != m_scrollTrack) {
    m_scrollTrack = trackKey;
    m_scrollStart = m_paint.now;
  }
  const double elapsed = std::max(0.0, m_paint.now - m_scrollStart);
  const bool fixedHeight = m_cfg.textOverflow != "fit";
  const bool scrollAnim = m_cfg.textOverflow == "marquee" || m_cfg.textOverflow == "bounce" ||
                          m_cfg.textOverflow == "slide" || m_cfg.textOverflow == "wave";
  const float pad = m_cfg.plate == "none" ? 0.0F : std::min(p.w, p.h) * 0.14F;  // off a plate's rounded edge
  const float aw = std::max(1.0F, p.w - 2 * pad), ah = std::max(1.0F, p.h - 2 * pad);
  const int align = m_cfg.textAlign == "center" ? 1 : m_cfg.textAlign == "right" ? 2 : 0;
  constexpr float R = 64;  // the size it is measured at, before it is scaled to the box
  // the artist at half the title by default (the card's 0.625 let a short
  // title and its artist come out nearly alike); artist_size still sets it
  const float ratio = std::clamp(0.8F * artistStyle().size / titleStyle().size, 0.2F, 2.0F);
  TextStyle tS = titleStyle(), aS = artistStyle();
  tS.size = R;
  aS.size = R * ratio;
  tS.align = aS.align = align;
  using Ink = TextRenderer::Ink;
  // where a block of `bw` x `bh` starts in the box, by the alignment
  auto blockX = [&](float bw) { return pad + (align == 1 ? (aw - bw) / 2 : align == 2 ? aw - bw : 0); };
  auto blockY = [&](float bh) {
    return pad + (m_cfg.textValign == "top" ? 0 : m_cfg.textValign == "bottom" ? ah - bh : (ah - bh) / 2);
  };

  struct ScrollPose {
    float dx = 0, dy = 0, alpha = 1, gap = 0;
    bool wrap = false;
  };
  auto scrollPose = [&](float contentW, float lineH) -> ScrollPose {
    ScrollPose sp;
    const float over = contentW - aw;
    if (!fixedHeight || over <= 1.0F || m_cfg.textOverflow == "clip") return sp;
    m_textScrolls = scrollAnim;
    const double spd = std::max(14.0, 56.0 * std::clamp(m_cfg.textScrollSpeed, 0.2, 3.0));
    auto smooth = [](double x) {
      x = std::clamp(x, 0.0, 1.0);
      return x * x * (3.0 - 2.0 * x);
    };
    if (m_cfg.textOverflow == "marquee") {
      sp.gap = std::max(48.0F, lineH * 0.85F);
      const double cycle = static_cast<double>(contentW + sp.gap);
      sp.dx = -static_cast<float>(std::fmod(elapsed * spd, cycle));
      sp.wrap = true;
    } else if (m_cfg.textOverflow == "bounce") {
      const double pause = 1.0 / std::clamp(m_cfg.textScrollSpeed, 0.4, 2.5);
      const double travel = std::max(1.0, static_cast<double>(over) / spd);
      const double half = pause + travel;
      const double u = std::fmod(elapsed, 2.0 * half);
      double t = 0;
      if (u < pause) t = 0;
      else if (u < half) t = smooth((u - pause) / travel);
      else if (u < half + pause) t = 1;
      else t = 1.0 - smooth((u - half - pause) / travel);
      sp.dx = -over * static_cast<float>(t);
    } else if (m_cfg.textOverflow == "slide") {
      const double p0 = 0.85, p1 = 0.75, fade = 0.45;
      const double travel = std::max(1.0, static_cast<double>(over) / spd);
      const double total = fade + p0 + travel + p1 + fade;
      const double u = std::fmod(elapsed, total);
      if (u < fade) {
        sp.dx = 0;
        sp.alpha = static_cast<float>(smooth(u / fade));
      } else if (u < fade + p0) {
        sp.dx = 0;
      } else if (u < fade + p0 + travel) {
        sp.dx = -over * static_cast<float>(smooth((u - fade - p0) / travel));
      } else if (u < fade + p0 + travel + p1) {
        sp.dx = -over;
      } else {
        sp.dx = -over;
        sp.alpha = static_cast<float>(1.0 - smooth((u - fade - p0 - travel - p1) / fade));
      }
    } else if (m_cfg.textOverflow == "wave") {
      const double freq = spd / std::max(40.0, static_cast<double>(over));
      const double t = 0.5 - 0.5 * std::cos(elapsed * freq * 1.4);
      sp.dx = -over * static_cast<float>(t);
      sp.dy = static_cast<float>(std::sin(elapsed * 2.4 * std::clamp(m_cfg.textScrollSpeed, 0.2, 3.0)) *
                                 std::min(3.0F, lineH * 0.05F));
    }
    return sp;
  };

  if (m_cfg.textForm == "line") {
    const std::string sep = "  ·  ";
    struct Run {
      const std::string* text;
      TextStyle st;
      Color col;
    };
    const std::string* sepText = &sep;
    std::vector<Run> runs = {{&s.title, tS, m_paint.ink}};
    if (artist) {
      runs.push_back({sepText, aS, withAlpha(m_paint.dim, 0.6F)});
      runs.push_back({&s.artist, aS, m_paint.dim});
    }
    // the runs side by side on one baseline: their painted extent around it
    struct Placed {
      float x, baseline;
      Ink ink;
    };
    auto lay = [&](std::vector<Placed>& out, float& left, float& right, float& top, float& bottom) {
      out.clear();
      float x = 0;
      left = top = 1e9F;
      right = bottom = -1e9F;
      for (const Run& r : runs) {
        const Ink ink = TextRenderer::measureInk(*r.text, r.st);
        out.push_back({x, ink.baseline, ink});
        left = std::min(left, x + ink.x);
        right = std::max(right, x + ink.x + ink.w);
        top = std::min(top, ink.y - ink.baseline);
        bottom = std::max(bottom, ink.y + ink.h - ink.baseline);
        x += ink.boxW;
      }
    };
    std::vector<Placed> placed;
    float l, r, t, b;
    lay(placed, l, r, t, b);
    if (b <= t + 0.5F || r <= l + 0.5F) return;
    const float kH = ah / std::max(1.0F, b - t);
    const float k = 0.98F * (fixedHeight ? kH : std::min(aw / std::max(1.0F, r - l), kH));
    for (Run& run : runs) run.st.size *= k;
    lay(placed, l, r, t, b);  // again at the size drawn, which does not scale quite linearly
    const float contentW = r - l, contentH = b - t;
    const ScrollPose sp = scrollPose(contentW, contentH);
    const float x0 = (fixedHeight && contentW > aw ? pad + sp.dx : blockX(contentW)) - l;
    const float base = blockY(contentH) - t + sp.dy;
    if (fixedHeight) c.clip(pad, 0, aw, p.h);
    auto drawAt = [&](float offX) {
      for (size_t i = 0; i < runs.size(); ++i)
        c.text(*runs[i].text, runs[i].st, x0 + offX + placed[i].x, base - placed[i].baseline, tint(runs[i].col, sp.alpha));
    };
    drawAt(0);
    if (sp.wrap) drawAt(contentW + sp.gap);
    if (fixedHeight) c.clip();
    return;
  }

  // stacked: the title (on one line or two in fit mode) over the artist
  const float leadR = R * 0.14F;
  const Ink aR = artist ? TextRenderer::measureInk(s.artist, aS) : Ink{};
  auto scaleFor = [&](const TextStyle& ts) {
    const Ink tI = TextRenderer::measureInk(s.title, ts);
    const float bw = std::max(tI.w, aR.w), bh = tI.h + (artist ? leadR + aR.h : 0);
    return fixedHeight ? (ah / std::max(1.0F, bh)) : std::min(aw / std::max(1.0F, bw), ah / std::max(1.0F, bh));
  };
  float k = scaleFor(tS);
  if (!fixedHeight && s.title.find(' ') != std::string::npos) {
    // two lines, broken at the space that leaves the wider of them narrowest
    // (a word is never split, and nothing is left over for a third line)
    float wrap = 1e9F;
    for (size_t at = s.title.find(' '); at != std::string::npos; at = s.title.find(' ', at + 1)) {
      const float a = TextRenderer::measureInk(s.title.substr(0, at), tS).boxW;
      const float b = TextRenderer::measureInk(s.title.substr(at + 1), tS).boxW;
      wrap = std::min(wrap, std::max(a, b) * 1.02F + 1);
    }
    TextStyle two = tS;
    two.maxWidth = wrap;
    two.maxLines = 2;
    const float k2 = scaleFor(two);
    if (k2 > k * 1.15F) {
      tS = two;
      k = k2;
    }
  }
  k *= 0.98F;
  tS.size *= k;
  tS.maxWidth *= k;
  aS.size *= k;
  const float lead = leadR * k;
  const Ink tI = TextRenderer::measureInk(s.title, tS);
  const Ink aI = artist ? TextRenderer::measureInk(s.artist, aS) : Ink{};
  const float bw = std::max(tI.w, aI.w), bh = tI.h + (artist ? lead + aI.h : 0);
  const float bx = blockX(bw), by = blockY(bh);
  if (!fixedHeight) {
    // each line ranged in the block by what it paints
    auto lineX = [&](const Ink& i) { return bx + (align == 1 ? (bw - i.w) / 2 : align == 2 ? bw - i.w : 0) - i.x; };
    c.text(s.title, tS, lineX(tI), by - tI.y, tint(m_paint.ink));
    if (artist) c.text(s.artist, aS, lineX(aI), by + tI.h + lead - aI.y, tint(m_paint.dim));
    return;
  }
  c.clip(pad, 0, aw, p.h);
  auto drawLine = [&](const std::string& txt, const TextStyle& st, const Ink& ink, float yTop, Color col) {
    const ScrollPose sp = scrollPose(ink.w, ink.h);
    const float x = (ink.w > aw ? pad + sp.dx : blockX(ink.w)) - ink.x;
    const float y = yTop - ink.y + sp.dy;
    c.text(txt, st, x, y, tint(col, sp.alpha));
    if (sp.wrap) c.text(txt, st, x + ink.w + sp.gap, y, tint(col, sp.alpha));
  };
  drawLine(s.title, tS, tI, by, m_paint.ink);
  if (artist) drawLine(s.artist, aS, aI, by + tI.h + lead, m_paint.dim);
  c.clip();
}

void NowPlayingWidget::drawRail(Canvas& c, const MediaState& s, const Places& p) {
  if (p.rail.w <= 0) return;
  const float x0 = p.rail.x, x1 = p.rail.x + p.rail.w, cy = p.rail.y + p.rail.h / 2;
  const bool seekable = s.present && !s.radio() && s.lengthUs > 0;
  if (!seekable) {
    if (!s.radio()) return;
    const TextStyle lS{.family = MONO, .size = 11, .weight = 600, .letterSpacing = 1.1F};
    c.text(m_paint.es ? "En vivo" : "Live", lS, x0, cy - 8, tint(m_paint.dim));
    return;
  }
  const float frac = std::clamp(static_cast<float>(s.positionSec(m_paint.now) / (s.lengthUs / 1e6)), 0.0F, 1.0F);
  const Color spent = tint(m_accent), left = tint(m_paint.ink, 0.16F);
  const std::string& look = m_cfg.railStyle;
  // A ring around the sleeve instead of a rail across the card. It only suits
  // a round sleeve -- the record, or a cover cut to a circle -- since around a
  // square one it would cut the corners off; anywhere else it keeps to the rail.
  const bool roundSleeve = p.record > 0 || (p.cover.w > 0 && (m_cfg.coverShape == "circle" || m_cfg.coverShape == "oval"));
  if (look == "ring" && roundSleeve) {
    const float r = (p.record > 0 ? p.record : p.cover.w / 2) + 8;
    const float ccx = p.cover.x + p.cover.w / 2, ccy = p.cover.y + p.cover.h / 2;
    const float w = m_hover == "rail" ? 4.4F : 3.2F;
    c.arc(ccx, ccy, r, w, 0, 6.2831F, left, false);
    if (frac > 0.002F) c.arc(ccx, ccy, r, w, 0, frac * 6.2831F, spent);
    return;
  }
  const float px = x0 + (x1 - x0) * frac;
  if (m_activeTheme && (m_activeTheme->nowPlaying.progressBg.valid() || m_activeTheme->nowPlaying.progressFill.valid())) {
    const float bh = 8.0F * m_k;
    const float sx = m_ox + x0 * m_k;
    const float sy = m_oy + cy * m_k - bh * 0.5F;
    const float sw = (x1 - x0) * m_k;
    if (m_activeTheme->nowPlaying.progressBg.valid()) {
      m_themeRender.drawSprite(*m_activeTheme, m_activeTheme->nowPlaying.progressBg, sx, sy, sw, bh,
                               m_boxW, m_boxH, m_themeColors, m_paint.op);
    }
    if (frac > 0.002F && m_activeTheme->nowPlaying.progressFill.valid()) {
      m_themeRender.drawSprite(*m_activeTheme, m_activeTheme->nowPlaying.progressFill, sx, sy,
                               std::max(bh, sw * frac), bh, m_boxW, m_boxH, m_themeColors, m_paint.op);
    }
    return;
  }
  if (look == "dots" || look == "bars") {
    const int n = std::max(6, static_cast<int>((x1 - x0) / 11));
    const float pitch = (x1 - x0) / n;
    for (int i = 0; i < n; ++i) {
      const float cx = x0 + (i + 0.5F) * pitch, done = (i + 0.5F) / n <= frac ? 1.0F : 0.0F;
      const Color col = done > 0 ? spent : left;
      if (look == "dots") c.circle(cx, cy, 1.9F, col);
      else {
        // the played bars stand taller, the way a meter fills
        const float h = done > 0 ? 11 : 5;
        c.roundRect(cx - 1.3F, cy - h / 2, 2.6F, h, 1.3F, col);
      }
    }
  } else if (look == "line") {
    c.segment(x0, cy, x1, cy, 3, left);
    if (frac > 0.002F) c.segment(x0, cy, px, cy, 3, spent);
  } else {
    c.segment(x0, cy, x1, cy, 2.2F, left);
    // the played part: a travelling wave in the sleeve's colour
    const float phase = s.playing ? static_cast<float>(std::fmod(m_paint.now, 1.1) / 1.1 * 15.0) : 0.0F;
    c.wave(x0, px, cy, 3, 15, phase, 2.2F, spent);
  }
  const float hs = m_hover == "rail" ? 1.35F : 1.0F;
  if (s.canSeek) c.roundRect(px - 1.5F * hs, cy - 6 * hs, 3 * hs, 12 * hs, 1.5F * hs, spent);
}

void NowPlayingWidget::drawTransport(Canvas& c, const MediaState& s, const Places& p) {
  if (p.playR <= 0) return;
  const float cy = p.ctrlY, k = p.playR / 19;  // the sheet's size is the measure
  auto moveBg = [&](const char* id, float x, float r, bool filled, bool enabled) {
    const bool hot = m_hover == id && enabled;
    if (filled) {
      // Tactile primary play/pause cap: contact shadow + restrained accent aura + domed cap + top-left rim
      c.circle(x + 1.2F, cy + 2.0F, r + 0.6F, Color{0, 0, 0, 0.42F * m_paint.op});
      if (enabled) c.circle(x, cy, r * (hot ? 1.28F : 1.20F), tint(m_accent, hot ? 0.24F : 0.16F));
      c.circle(x, cy, r, tint(m_accent, enabled ? 1.0F : 0.4F));
      if (enabled) c.arc(x, cy, r - 1.1F, 1.3F, 4.1F, 6.0F, Color{1, 1, 1, 0.34F * m_paint.op}, true);
    } else {
      // Subtle anodized tactile button cap so prev/next feel like real hardware controls
      c.circle(x + 0.8F, cy + 1.4F, r, Color{0, 0, 0, 0.32F * m_paint.op});
      c.circle(x, cy, r, tint(m_paint.ink, hot ? 0.18F : 0.085F), 1.0F, tint(m_paint.ink, hot ? 0.26F : 0.14F));
    }
  };
  if (p.sideR > 0 && m_cfg.layout != "cassette") moveBg("prev", p.prevX, p.sideR, false, s.canPrev);
  if (m_cfg.layout != "cassette") moveBg("play", p.playX, p.playR, true, s.canToggle);
  if (p.sideR > 0 && m_cfg.layout != "cassette") moveBg("next", p.nextX, p.sideR, false, s.canNext);
  const Color onAccent = tint(Color{0.075F, 0.072F, 0.095F, 1.0F});
  const Color glyph = tint(m_paint.ink);
  if (p.sideR > 0) {
    // previous: bar + left triangle
    c.roundRect(p.prevX - 5.5F * k, cy - 5 * k, 2 * k, 10 * k, k, withAlpha(glyph, s.canPrev ? 1 : 0.4F));
    c.triangle(p.prevX + 5 * k, cy - 5 * k, p.prevX + 5 * k, cy + 5 * k, p.prevX - 3 * k, cy, withAlpha(glyph, s.canPrev ? 1 : 0.4F));
    // next: right triangle + bar
    c.triangle(p.nextX - 5 * k, cy - 5 * k, p.nextX - 5 * k, cy + 5 * k, p.nextX + 3 * k, cy, withAlpha(glyph, s.canNext ? 1 : 0.4F));
    c.roundRect(p.nextX + 3.5F * k, cy - 5 * k, 2 * k, 10 * k, k, withAlpha(glyph, s.canNext ? 1 : 0.4F));
  }
  // play / pause on the filled tile
  if (s.playing) {
    c.roundRect(p.playX - 5 * k, cy - 6.5F * k, 3.5F * k, 13 * k, 1.2F * k, onAccent);
    c.roundRect(p.playX + 1.5F * k, cy - 6.5F * k, 3.5F * k, 13 * k, 1.2F * k, onAccent);
  } else {
    c.triangle(p.playX - 4 * k, cy - 7 * k, p.playX - 4 * k, cy + 7 * k, p.playX + 7 * k, cy, onAccent);
  }
}

void NowPlayingWidget::draw(const DrawContext& ctx) {
  m_media = ctx.media;
  static const MediaState kEmpty;
  const MediaState& s = m_media ? m_media->state() : kEmpty;
  m_boxW = std::max(1.0F, ctx.w);
  m_boxH = std::max(1.0F, ctx.h);
  const Places p = places();

  m_accent = (m_cfg.accentSource == "album" && s.hasAccent) ? s.accent : m_theme;
  m_paint.ink = m_ink;
  m_paint.dim = withAlpha(m_ink, 0.82F);
  m_paint.surface = m_noct.color("surface", Color::fromHex("#0b0b0c"));
  m_paint.op = static_cast<float>(m_cfg.opacity);
  m_paint.now = ctx.now > 0 ? ctx.now : m_now;
  m_paint.es = spanish();

  m_k = std::min(ctx.w / p.w, ctx.h / p.h);
  m_ox = (ctx.w - p.w * m_k) / 2;
  m_oy = (ctx.h - p.h * m_k) / 2;
  m_art = (m_cfg.layout == "text" && m_cfg.plate != "cover") ? Art{} : artFor(s, p, ctx.scale);

  // Single-pass analytic industrial cassette shader (chassis bevel, countersunk
  // corner screws, printed label, recessed acrylic tape window & tactile controls)
  if (m_cfg.layout == "cassette") {
    static constexpr const char* kCasVert = R"(#version 300 es
precision highp float;
const vec2 kPos[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
out vec2 v_uv;
void main() {
  vec2 p = kPos[gl_VertexID];
  v_uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
  gl_Position = vec4(p, 0.0, 1.0);
}
)";
    static constexpr const char* kCasFrag = R"(#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_surface;
uniform vec2 u_offset;
uniform float u_scale;
uniform vec2 u_design;
uniform float u_radius;
uniform vec3 u_surfCol;
uniform vec3 u_inkCol;
uniform vec3 u_accent;
uniform float u_opacity;
uniform vec4 u_ctrl;   // x=prevX, y=playX, z=nextX, w=ctrlY
uniform vec3 u_ctrlR;  // x=playR, y=sideR, z=hoverIdx (0 none, 1 prev, 2 play, 3 next)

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

void main() {
  vec2 px = v_uv * u_surface;
  vec2 d = (px - u_offset) / max(0.001, u_scale);
  float aa = max(0.65, 1.0 / max(0.25, u_scale));
  float W = u_design.x, H = u_design.y;
  vec2 lightDir = normalize(vec2(-0.58, -0.81));  // coherent top-left key light

  // 1. Outer industrial chassis [0..W] x [0..H]
  vec2 bC = vec2(W * 0.5, H * 0.5);
  vec2 bH = vec2(W * 0.5, H * 0.5);
  float sdShell = sdRoundBox(d - bC, bH, u_radius);
  float shellMask = 1.0 - smoothstep(-aa, aa, sdShell);
  if (shellMask <= 0.001) discard;

  vec2 uv = clamp(d / vec2(W, H), 0.0, 1.0);
  float isDark = step(0.5, dot(u_inkCol, vec3(0.2126, 0.7152, 0.0722)));

  // Bead-blasted anodized aluminum / Braun matte polymer derived from Noctalia surface
  vec3 baseDarkTop = mix(u_surfCol * 0.78, vec3(0.145, 0.142, 0.172), 0.52);
  vec3 baseDarkBot = mix(u_surfCol * 0.42, vec3(0.075, 0.074, 0.095), 0.58);
  vec3 baseLitTop = mix(u_surfCol, vec3(0.91, 0.90, 0.88), 0.40);
  vec3 baseLitBot = mix(u_surfCol * 0.88, vec3(0.79, 0.78, 0.76), 0.45);
  vec3 chTop = mix(baseLitTop, baseDarkTop, isDark);
  vec3 chBot = mix(baseLitBot, baseDarkBot, isDark);

  float diag = clamp(uv.x * 0.36 + uv.y * 0.74, 0.0, 1.0);
  vec3 col = mix(chTop, chBot, diag);
  // Subtle satin bead-blasted sheen top-left + tactile micro-grain
  float sheen = exp(-dot(uv - vec2(0.18, 0.12), uv - vec2(0.18, 0.12)) * 4.8);
  col += vec3(1.0) * (sheen * (isDark > 0.5 ? 0.045 : 0.07));
  col += (hash21(floor(d * 1.4)) - 0.5) * 0.014;

  // Machined outer chamfer bevel (3.2 px): bright specular top-left, shadowed bottom-right
  float bev = smoothstep(-3.4, -0.4, sdShell) * (1.0 - smoothstep(-0.2, aa, sdShell));
  float ndlShell = dot(sdRoundBoxGrad(d - bC, bH, u_radius), lightDir);
  col += vec3(1.0) * max(0.0, ndlShell) * bev * (isDark > 0.5 ? 0.28 : 0.36);
  col *= 1.0 - max(0.0, -ndlShell) * bev * 0.46;

  // Fine industrial mold parting seam below the label (y = 165)
  float seamY = abs(d.y - 165.0);
  float seamDark = (1.0 - smoothstep(0.4, 1.2, seamY)) * smoothstep(14.0, 26.0, d.x) * smoothstep(W - 14.0, W - 26.0, d.x);
  float seamHi = (1.0 - smoothstep(0.4, 1.2, abs(d.y - 166.2))) * smoothstep(14.0, 26.0, d.x) * smoothstep(W - 14.0, W - 26.0, d.x);
  col *= 1.0 - seamDark * 0.38;
  col += vec3(1.0) * seamHi * (isDark > 0.5 ? 0.08 : 0.16);

  // 2. Printed Upper Cassette Label [20..W-20] x [15..160], r = 10
  vec2 lC = vec2(W * 0.5, 87.5);
  vec2 lH = vec2(W * 0.5 - 20.0, 72.5);
  float sdLab = sdRoundBox(d - lC, lH, 10.0);
  // Subtle drop shadow cast by raised sticker label onto chassis
  float sdLabSh = sdRoundBox(d - (lC + vec2(1.2, 2.0)), lH, 10.0);
  col *= 1.0 - (1.0 - smoothstep(-0.5, 4.0, sdLabSh)) * (1.0 - (1.0 - smoothstep(-aa, aa, sdLab))) * 0.36;
  float labMask = 1.0 - smoothstep(-aa, aa, sdLab);
  if (labMask > 0.001) {
    vec2 luv = clamp((d - (lC - lH)) / (lH * 2.0), 0.0, 1.0);
    vec3 labDark = mix(vec3(0.172, 0.168, 0.198), vec3(0.124, 0.120, 0.146), luv.y * 0.78 + luv.x * 0.22);
    vec3 labLit = mix(vec3(0.96, 0.95, 0.93), vec3(0.90, 0.89, 0.87), luv.y * 0.8);
    vec3 lCol = mix(labLit, labDark, isDark);
    lCol += (hash21(floor(d * 1.8)) - 0.5) * 0.010;  // matte paper grain
    // Top accent identification band (y = 15..22) with crisp highlight & registration line
    float stripe = 1.0 - smoothstep(21.5 - aa, 21.5 + aa, d.y);
    vec3 stCol = u_accent * (0.94 + 0.14 * (1.0 - luv.x));
    stCol += vec3(1.0) * (1.0 - smoothstep(15.0, 17.5, d.y)) * 0.14;
    lCol = mix(lCol, clamp(stCol, 0.0, 1.0), stripe);
    // Fine registration hairline below stripe (y = 24.5)
    float regLine = (1.0 - smoothstep(0.4, 0.4 + aa, abs(d.y - 24.5))) * smoothstep(26.0, 32.0, d.x) * smoothstep(W - 26.0, W - 32.0, d.x);
    lCol = mix(lCol, u_accent, regLine * 0.35);
    // Label edge bevel highlight top-left
    float lBev = smoothstep(-2.0, -0.2, sdLab) * (1.0 - smoothstep(-0.1, aa, sdLab));
    float ndlL = dot(sdRoundBoxGrad(d - lC, lH, 10.0), lightDir);
    lCol += vec3(1.0) * max(0.0, ndlL) * lBev * 0.18;
    lCol *= 1.0 - max(0.0, -ndlL) * lBev * 0.25;
    col = mix(col, clamp(lCol, 0.0, 1.0), labMask);
  }

  // 3. Deeply Recessed Tape Window [54..W-54] x [90..150], pill r = 30
  vec2 wC = vec2(W * 0.5, 120.0);
  vec2 wH = vec2(W * 0.5 - 54.0, 30.0);
  float sdWin = sdRoundBox(d - wC, wH, 30.0);
  float winMask = 1.0 - smoothstep(-aa, aa, sdWin);
  // Outer bevel lip around recessed window (inverted lighting: top-left shadow, bottom-right catch-light)
  float wRim = smoothstep(-2.6, 0.0, sdWin) * (1.0 - smoothstep(0.0, 2.2, sdWin));
  float ndlW = dot(sdRoundBoxGrad(d - wC, wH, 30.0), lightDir);
  col *= 1.0 - max(0.0, ndlW) * wRim * 0.55;
  col += vec3(1.0) * max(0.0, -ndlW) * wRim * (isDark > 0.5 ? 0.22 : 0.35);
  if (winMask > 0.001) {
    // Deep recessed tape chamber interior
    vec3 chamber = vec3(0.036, 0.035, 0.046);
    // Internal wall AO: strong shadow along upper & left recess wall
    float innerAO = smoothstep(-10.0, 0.0, sdWin) * max(0.0, ndlW * 0.75 + 0.35);
    chamber *= 1.0 - innerAO * 0.65;
    // Subtle magnetic tape guide bridge & precision index ticks inside chamber
    float bridge = 1.0 - smoothstep(-aa, aa, sdRoundBox(d - wC, vec2(wH.x - 48.0, 10.5), 3.0));
    chamber = mix(chamber, vec3(0.072, 0.068, 0.086), bridge * 0.85);
    // Subtle diagonal acrylic glass sheen inside chamber
    float diagG = (d.x - wC.x) * 0.58 + (d.y - wC.y) * 0.81;
    float glare1 = exp(-pow((diagG + 46.0) * 0.055, 2.0)) * 0.075;
    float glare2 = exp(-pow((diagG - 18.0) * 0.11, 2.0)) * 0.045;
    chamber += vec3(0.88, 0.92, 1.0) * (glare1 + glare2);
    col = mix(col, clamp(chamber, 0.0, 1.0), winMask);
  }

  // 4. Countersunk Corner Screws (4 corners)
  for (int ix = 0; ix < 2; ++ix) {
    for (int iy = 0; iy < 2; ++iy) {
      vec2 sc = vec2(ix == 0 ? 12.5 : W - 12.5, iy == 0 ? 12.5 : H - 12.5);
      vec2 sp = d - sc;
      float sr = length(sp);
      if (sr < 6.0) {
        // Countersunk conical well
        float well = 1.0 - smoothstep(4.5 - aa, 4.5 + aa, sr);
        vec2 sn = sp / max(sr, 1e-4);
        float sndl = dot(sn, lightDir);
        vec3 wellCol = col * (0.58 - 0.22 * sndl);
        col = mix(col, wellCol, well);
        // Brushed steel screw head (r = 3.2)
        float head = 1.0 - smoothstep(3.2 - aa, 3.2 + aa, sr);
        vec3 metal = vec3(0.34, 0.34, 0.39) * (0.65 + 0.50 * sndl) + vec3(1.0) * pow(max(0.0, sndl), 4.0) * 0.25;
        // Diagonal recessed screw slot
        float slotDist = abs((sp.x - sp.y) * 0.7071);
        float slot = (1.0 - smoothstep(0.45, 0.45 + aa * 0.6, slotDist)) * step(sr, 2.5);
        metal *= 1.0 - slot * 0.78;
        col = mix(col, clamp(metal, 0.0, 1.0), head);
      }
    }
  }

  // 5. Recessed Lower Transport Control Bay & Tactile 3D Controls
  float playR = u_ctrlR.x;
  float sideR = u_ctrlR.y;
  float hov = u_ctrlR.z;
  if (playR > 0.5) {
    vec2 bayC = vec2(W * 0.5, u_ctrl.w);
    vec2 bayH = vec2(96.0, 23.5);
    float sdBay = sdRoundBox(d - bayC, bayH, 13.5);
    float bayMask = 1.0 - smoothstep(-aa, aa, sdBay);
    // Inverted bevel rim around recessed deck bay
    float bRim = smoothstep(-2.4, 0.0, sdBay) * (1.0 - smoothstep(0.0, 2.0, sdBay));
    float ndlB = dot(sdRoundBoxGrad(d - bayC, bayH, 13.5), lightDir);
    col *= 1.0 - max(0.0, ndlB) * bRim * 0.52;
    col += vec3(1.0) * max(0.0, -ndlB) * bRim * (isDark > 0.5 ? 0.16 : 0.28);
    if (bayMask > 0.001) {
      vec3 bayCol = mix(vec3(0.76, 0.75, 0.73), vec3(0.058, 0.057, 0.074), isDark);
      float bayAO = smoothstep(-8.0, 0.0, sdBay) * max(0.0, ndlB * 0.7 + 0.3);
      bayCol *= 1.0 - bayAO * 0.48;
      col = mix(col, bayCol, bayMask);
    }

    // Tactile prev & next anodized mechanical buttons
    if (sideR > 0.5) {
      for (int bi = 0; bi < 2; ++bi) {
        vec2 bc = vec2(bi == 0 ? u_ctrl.x : u_ctrl.z, u_ctrl.w);
        float br = sideR + 2.2;
        float isHov = (bi == 0 && abs(hov - 1.0) < 0.2) || (bi == 1 && abs(hov - 3.0) < 0.2) ? 1.0 : 0.0;
        // Contact shadow cast down-right inside bay
        float dSh = length(d - (bc + vec2(1.4, 2.2))) - br;
        col *= 1.0 - (1.0 - smoothstep(-1.0, 4.0, dSh)) * 0.46;
        vec2 bp = d - bc;
        float dr = length(bp);
        float bm = 1.0 - smoothstep(br - aa, br + aa, dr);
        if (bm > 0.001) {
          vec2 bn = bp / max(dr, 1e-4);
          float bndl = dot(bn, lightDir);
          vec3 btnBase = mix(vec3(0.84, 0.83, 0.81), vec3(0.165, 0.162, 0.200), isDark);
          btnBase += vec3(0.04) * isHov;
          vec3 bCol = btnBase * (0.86 + 0.24 * bndl);
          // Subtle concave finger dish + crisp top-left chamfer rim
          float dish = smoothstep(br * 0.78, 0.0, dr);
          bCol *= 1.0 - dish * 0.08 * (0.5 + 0.5 * bndl);
          float bRimBtn = smoothstep(br - 2.4, br - 0.3, dr);
          bCol += vec3(1.0) * max(0.0, bndl) * bRimBtn * 0.26;
          bCol *= 1.0 - max(0.0, -bndl) * bRimBtn * 0.36;
          col = mix(col, clamp(bCol, 0.0, 1.0), bm);
        }
      }
    }

    // Primary tactile Play/Pause button (sole accent-filled control)
    vec2 pc = vec2(u_ctrl.y, u_ctrl.w);
    float pr = playR + 0.5;
    float pHov = abs(hov - 2.0) < 0.2 ? 1.0 : 0.0;
    float dPSh = length(d - (pc + vec2(1.6, 2.6))) - (pr + 0.6);
    col *= 1.0 - (1.0 - smoothstep(-1.0, 4.8, dPSh)) * 0.52;
    // Soft restrained accent ambient reflection inside the bay
    col += u_accent * exp(-max(0.0, length(d - pc) - pr) * 0.22) * (0.14 + 0.08 * pHov) * bayMask;
    vec2 pp = d - pc;
    float pdr = length(pp);
    float pm = 1.0 - smoothstep(pr - aa, pr + aa, pdr);
    if (pm > 0.001) {
      vec2 sp = pp / pr;
      float z = sqrt(max(0.0, 1.0 - min(dot(sp, sp), 1.0)));
      vec3 N = normalize(vec3(sp.x * 0.45, sp.y * 0.45, z));
      vec3 L = normalize(vec3(-0.48, -0.58, 0.66));
      vec3 Hv = normalize(L + vec3(0.0, 0.0, 1.0));
      float diff = clamp(dot(N, L), 0.0, 1.0);
      float spec = pow(clamp(dot(N, Hv), 0.0, 1.0), 24.0);
      vec3 pCol = u_accent * (0.78 + 0.28 * diff + 0.08 * pHov) + vec3(1.0, 0.97, 0.94) * (spec * 0.18);
      // Fine top-left specular rim on the matte-satin ABS button cap
      float pRim = smoothstep(pr - 2.0, pr - 0.3, pdr);
      float pndl = dot(pp / max(pdr, 1e-4), lightDir);
      pCol += vec3(1.0) * max(0.0, pndl) * pRim * 0.24;
      pCol *= 1.0 - max(0.0, -pndl) * pRim * 0.34;
      col = mix(col, clamp(pCol, 0.0, 1.0), pm);
    }

    // Authentic Compact Cassette recessed capstan/guide pinholes flanking the lower control bay
    for (int side = -1; side <= 1; side += 2) {
      vec2 hc = vec2(W * 0.5 + float(side) * 124.0, u_ctrl.w + 5.0);
      vec2 hp = d - hc;
      float hr = length(hp);
      if (hr < 7.5) {
        float hm = 1.0 - smoothstep(4.6 - aa, 4.6 + aa, hr);
        vec2 hn = hp / max(hr, 1e-4);
        float hndl = dot(hn, lightDir);
        float hRim = smoothstep(4.0, 5.2, hr) * (1.0 - smoothstep(5.2, 6.4, hr));
        col *= 1.0 - max(0.0, hndl) * hRim * 0.45;
        col += vec3(1.0) * max(0.0, -hndl) * hRim * (isDark > 0.5 ? 0.16 : 0.28);
        vec3 holeCol = vec3(0.032, 0.031, 0.042) * (0.85 - 0.25 * hndl);
        col = mix(col, holeCol, hm);
      }
    }
  }

  float a = shellMask * 0.97 * u_opacity;
  fragColor = vec4(clamp(col, 0.0, 1.0) * a, a);
}
)";
    if (!m_cassetteProg.valid()) m_cassetteProg.create(kCasVert, kCasFrag, "np_cassette");
    if (m_cassetteProg.valid()) {
      const float hov = m_hover == "prev" ? 1.0F : m_hover == "play" ? 2.0F : m_hover == "next" ? 3.0F : 0.0F;
      glUseProgram(m_cassetteProg.id());
      glUniform2f(m_cassetteProg.uniform("u_surface"), ctx.w, ctx.h);
      glUniform2f(m_cassetteProg.uniform("u_offset"), m_ox, m_oy);
      glUniform1f(m_cassetteProg.uniform("u_scale"), m_k);
      glUniform2f(m_cassetteProg.uniform("u_design"), p.w, p.h);
      glUniform1f(m_cassetteProg.uniform("u_radius"), p.radius);
      glUniform3f(m_cassetteProg.uniform("u_surfCol"), m_paint.surface.r, m_paint.surface.g, m_paint.surface.b);
      glUniform3f(m_cassetteProg.uniform("u_inkCol"), m_paint.ink.r, m_paint.ink.g, m_paint.ink.b);
      glUniform3f(m_cassetteProg.uniform("u_accent"), m_accent.r, m_accent.g, m_accent.b);
      glUniform1f(m_cassetteProg.uniform("u_opacity"), m_paint.op);
      glUniform4f(m_cassetteProg.uniform("u_ctrl"), p.prevX, p.playX, p.nextX, p.ctrlY);
      glUniform3f(m_cassetteProg.uniform("u_ctrlR"), p.playR, p.sideR, hov);
      glEnable(GL_BLEND);
      glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
      drawUnitQuad();
      glDisable(GL_BLEND);
    }
  }

  // Single-pass analytic card surface / poster veil shader for NowPlaying cards
  auto drawCardShader = [&](int mode) {
    static constexpr const char* kCardVert = R"(#version 300 es
precision highp float;
const vec2 kPos[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
out vec2 v_uv;
void main() {
  vec2 p = kPos[gl_VertexID];
  v_uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
  gl_Position = vec4(p, 0.0, 1.0);
}
)";
    static constexpr const char* kCardFrag = R"(#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_surface;
uniform vec2 u_offset;
uniform float u_scale;
uniform vec4 u_rect;    // x, y, w, h in design units
uniform float u_radius;
uniform vec3 u_surfCol;
uniform vec3 u_inkCol;
uniform vec3 u_accent;
uniform float u_opacity;
uniform int u_mode;     // 0 = smoked glass/anodized card, 1 = smooth dithered poster veil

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

void main() {
  vec2 px = v_uv * u_surface;
  vec2 d = (px - u_offset) / max(0.001, u_scale);
  float aa = max(0.65, 1.0 / max(0.25, u_scale));
  vec2 bH = u_rect.zw * 0.5;
  vec2 bC = u_rect.xy + bH;
  float rad = min(u_radius, min(bH.x, bH.y));
  float sd = sdRoundBox(d - bC, bH, rad);
  float mask = 1.0 - smoothstep(-aa, aa, sd);
  if (mask <= 0.001) discard;

  vec2 uv = clamp((d - u_rect.xy) / max(u_rect.zw, vec2(1.0)), 0.0, 1.0);
  vec2 lightDir = normalize(vec2(-0.58, -0.81));
  float bev = smoothstep(-2.6, -0.3, sd) * (1.0 - smoothstep(-0.2, aa, sd));
  float ndl = dot(sdRoundBoxGrad(d - bC, bH, rad), lightDir);

  if (u_mode == 1) {
    // Smooth continuous poster bottom veil with 1-bit micro-dither (zero banding)
    float t = smoothstep(0.32, 0.96, uv.y);
    float veilA = (0.04 + 0.84 * t * t) * u_opacity;
    float dither = (hash21(px) - 0.5) * 0.006;
    vec3 col = vec3(0.035, 0.034, 0.046) + dither;
    // Crisp top-left glass rim highlight on the poster edge
    float rimA = bev * (0.16 + 0.24 * max(0.0, ndl)) * u_opacity;
    vec3 rimCol = mix(u_inkCol, vec3(1.0), 0.55) * (0.45 + 0.55 * max(0.0, ndl));
    vec4 base = vec4(col * veilA, veilA);
    vec4 rim = vec4(rimCol * rimA, rimA);
    vec4 outC = vec4(rim.rgb + base.rgb * (1.0 - rim.a), rim.a + base.a * (1.0 - rim.a));
    fragColor = outC * mask;
    return;
  }

  // Mode 0: Crafted smoked-anodized / frosted card derived from Noctalia surface
  float isDark = step(0.5, dot(u_inkCol, vec3(0.2126, 0.7152, 0.0722)));
  vec3 tintS = mix(u_surfCol, u_accent, 0.06);
  vec3 topDark = mix(tintS * 0.84, vec3(0.145, 0.140, 0.175), 0.48);
  vec3 botDark = mix(tintS * 0.48, vec3(0.078, 0.076, 0.102), 0.55);
  vec3 topLit = mix(tintS, vec3(0.94, 0.935, 0.95), 0.45);
  vec3 botLit = mix(tintS * 0.92, vec3(0.84, 0.835, 0.86), 0.48);
  vec3 col = mix(mix(topLit, botLit, clamp(uv.x * 0.35 + uv.y * 0.75, 0.0, 1.0)),
                 mix(topDark, botDark, clamp(uv.x * 0.35 + uv.y * 0.75, 0.0, 1.0)), isDark);

  // Subtle top-left glass specular bloom + bead micro-grain
  float sheen = exp(-dot(uv - vec2(0.18, 0.14), uv - vec2(0.18, 0.14)) * 4.6);
  col += mix(vec3(1.0), u_accent, 0.18) * (sheen * (isDark > 0.5 ? 0.055 : 0.08));
  col += (hash21(floor(d * 1.4)) - 0.5) * 0.011;

  // Fine chamfered outer bevel: bright top-left specular rim, subtle bottom-right shadow
  col += vec3(1.0) * max(0.0, ndl) * bev * (isDark > 0.5 ? 0.28 : 0.34);
  col *= 1.0 - max(0.0, -ndl) * bev * 0.38;
  // Whisper-thin inner rim hairline
  float rimLine = 1.0 - smoothstep(0.6, 0.6 + aa, abs(sd + 0.9));
  col = mix(col, mix(u_inkCol, u_accent, 0.18), rimLine * (isDark > 0.5 ? 0.16 : 0.12));

  float a = mask * (isDark > 0.5 ? 0.91 : 0.93) * u_opacity;
  fragColor = vec4(clamp(col, 0.0, 1.0) * a, a);
}
)";
    if (!m_cardProg.valid()) m_cardProg.create(kCardVert, kCardFrag, "np_card");
    if (!m_cardProg.valid()) return;
    glUseProgram(m_cardProg.id());
    glUniform2f(m_cardProg.uniform("u_surface"), ctx.w, ctx.h);
    glUniform2f(m_cardProg.uniform("u_offset"), m_ox, m_oy);
    glUniform1f(m_cardProg.uniform("u_scale"), m_k);
    glUniform4f(m_cardProg.uniform("u_rect"), p.plate.x, p.plate.y, p.plate.w, p.plate.h);
    glUniform1f(m_cardProg.uniform("u_radius"), p.radius);
    glUniform3f(m_cardProg.uniform("u_surfCol"), m_paint.surface.r, m_paint.surface.g, m_paint.surface.b);
    glUniform3f(m_cardProg.uniform("u_inkCol"), m_paint.ink.r, m_paint.ink.g, m_paint.ink.b);
    glUniform3f(m_cardProg.uniform("u_accent"), m_accent.r, m_accent.g, m_accent.b);
    glUniform1f(m_cardProg.uniform("u_opacity"), m_paint.op);
    glUniform1i(m_cardProg.uniform("u_mode"), mode);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    drawUnitQuad();
    glDisable(GL_BLEND);
  };

  m_activeTheme = resolveActiveTheme(m_cfg.theme);
  const float themeX = p.plate.w > 0 ? m_ox + p.plate.x * m_k : 0.0F;
  const float themeY = p.plate.w > 0 ? m_oy + p.plate.y * m_k : 0.0F;
  const float themeW = p.plate.w > 0 ? p.plate.w * m_k : ctx.w;
  const float themeH = p.plate.w > 0 ? p.plate.h * m_k : ctx.h;
  const float themeTime = (m_activeTheme && (m_activeTheme->nowPlaying.animated || m_activeTheme->surface.animated))
                              ? static_cast<float>(m_paint.now)
                              : 0.0F;
  bool drewThemeBg = false;
  if (m_activeTheme) {
    m_themeColors = m_activeTheme->palette.resolve(m_noct);
    m_paint.surface = m_themeColors.surface;
    drewThemeBg = m_themeRender.drawSurfaceBackdrop(
        *m_activeTheme, &m_activeTheme->nowPlaying.frame, m_activeTheme->nowPlaying.shader,
        themeX, themeY, themeW, themeH, ctx.w, ctx.h, m_themeColors, themeTime, m_paint.op);
  }

  const bool useCardShader =
      !drewThemeBg && m_cfg.layout != "cyber" && m_cfg.layout != "cassette" && !p.coverPlate &&
      (m_cfg.plate == "glass" || m_cfg.plate == "cover");
  if (useCardShader && !(m_cfg.plate == "cover" && s.present && m_art.tex)) {
    drawCardShader(0);
  }

  Canvas& c = m_canvas;
  c.begin(ctx.w, ctx.h, ctx.scale, ctx.text);
  c.setTransform(m_k, m_ox, m_oy);

  // ── the plate ──
  if (m_cfg.layout == "cyber")
    drawCyberChrome(c, p, s);  // the console's own chrome: plate, scanlines, neon
  else if (m_cfg.layout == "cassette")
    drawCassetteChrome(c, p, s);  // retro translucent cassette shell & spinning reels
  else if (p.coverPlate) {
    // the artwork is the card; a smooth single-pass dithered veil at its foot keeps the track readable
    if (s.present && m_art.tex) {
      c.image(m_art.tex, m_art.w, m_art.h, p.plate.x, p.plate.y, p.plate.w, p.plate.h, p.radius, m_paint.op);
    } else {
      c.roundRect(p.plate.x, p.plate.y, p.plate.w, p.plate.h, p.radius, tint(m_paint.surface.mix(m_accent, 0.10F), 0.92F));
      const float cy = p.plate.y + (p.text.h > 0 ? (p.text.y - p.plate.y) / 2 : p.plate.h / 2);
      noteGlyph(c, p.plate.x + p.plate.w / 2, cy, 44, tint(m_paint.dim, 0.7F));
    }
    drawCardShader(1);
    c.begin(ctx.w, ctx.h, ctx.scale, ctx.text);
    c.setTransform(m_k, m_ox, m_oy);
  } else if (m_cfg.plate == "cover" && s.present && m_art.tex) {
    // the sleeve, blurred, under our crafted beveled smoked-glass shader
    c.image(m_art.tex, m_art.w, m_art.h, p.plate.x, p.plate.y, p.plate.w, p.plate.h, p.radius, 0.55F * m_paint.op, 28);
    drawCardShader(0);
    c.begin(ctx.w, ctx.h, ctx.scale, ctx.text);
    c.setTransform(m_k, m_ox, m_oy);
  }

  const bool seekable = s.present && !s.radio() && s.lengthUs > 0;
  layoutTargets(p, seekable);

  // corner button: opens the music app
  if (p.open.w > 0) {
    const float cx = p.open.x + p.open.w / 2, cy = p.open.y + p.open.h / 2;
    if (m_hover == "open") c.circle(cx, cy, p.open.w / 2, tint(m_paint.ink, 0.12F));
    noteGlyph(c, cx, cy, 14, tint(m_paint.ink, m_hover.empty() ? 0.5F : 1.0F));
  }

  auto finishTheme = [&]() {
    if (m_activeTheme) {
      m_themeRender.drawSurfaceForeground(*m_activeTheme, m_activeTheme->nowPlaying.overlayShader,
                                          themeX, themeY, themeW, themeH, ctx.w, ctx.h,
                                          m_themeColors, themeTime, m_paint.op);
    }
  };

  if (!s.present) {
    m_textScrolls = false;
    const float cy = p.h / 2 - 14;
    c.circle(p.w / 2 + 1.2F, cy + 2.0F, 31, Color{0, 0, 0, 0.36F * m_paint.op});
    c.circle(p.w / 2, cy, 30, tint(m_paint.ink, 0.065F), 1.2F, tint(m_paint.ink, 0.18F));
    noteGlyph(c, p.w / 2, cy, 30, tint(m_paint.ink, 0.80F));
    const TextStyle ts{.family = FONT, .size = 14, .weight = 500};
    const std::string msg = m_paint.es ? "No suena nada" : "Nothing playing";
    auto z = measure(msg, ts);
    c.text(msg, ts, (p.w - z.w) / 2, cy + 40, tint(m_paint.ink, 0.84F));
    finishTheme();
    return;
  }

  if (m_cfg.layout == "text") {
    drawTrackOnly(c, s, p);
    finishTheme();
    return;
  }
  drawSleeve(c, s, p);
  drawSide(c, s, p);
  drawText(c, s, p);
  drawRail(c, s, p);
  drawTransport(c, s, p);
  finishTheme();
  m_wasPlaying = s.playing;
}

void NowPlayingWidget::drawCassetteChrome(Canvas& c, const Places& p, const MediaState& s) {
  const float W = p.w;
  const float lx = 20, ly = 15, lw = W - 40;

  // "SIDE A" technical badge on the upper right of the label (AAA contrast on dark recessed pill)
  const TextStyle badgeSt{.family = MONO, .size = 10, .weight = 700, .letterSpacing = 1.4F};
  const std::string side = "SIDE A";
  const auto bsz = measure(side, badgeSt);
  const float bx = lx + lw - bsz.w - 18, by = ly + 17;
  const Color badgeFg = m_accent.mix(Color{0.96F, 0.94F, 0.92F, 1.0F}, 0.35F);
  c.roundRect(bx - 7, by - 3.5F, bsz.w + 14, bsz.h + 7, 5, Color{0.075F, 0.072F, 0.095F, 0.92F * m_paint.op}, 1.0F,
              tint(m_accent, 0.58F));
  c.text(side, badgeSt, bx, by, tint(badgeFg));

  // Precision index ticks inside the recessed tape window
  const float wx = 54, wy = 90, ww = W - 108, wh = 60;
  const float cy = wy + wh * 0.5F;
  const float cxL = wx + 56, cxR = wx + ww - 56;
  for (int i = 0; i < 9; ++i) {
    const float tx = cxL + 26 + (cxR - cxL - 52) * static_cast<float>(i) / 8.0F;
    const bool maj = (i % 2) == 0;
    const float th = maj ? 5.5F : 3.0F;
    c.segment(tx, cy - th, tx, cy + th, maj ? 1.25F : 0.9F,
              tint(m_paint.ink, i == 4 ? 0.62F : (maj ? 0.36F : 0.20F)), false);
  }

  // Twin spinning magnetic tape reels inside the recessed window
  const float frac = (s.present && !s.radio() && s.lengthUs > 0)
                         ? std::clamp(static_cast<float>(s.positionSec(m_paint.now) / (s.lengthUs / 1e6)), 0.0F, 1.0F)
                         : 0.35F;
  auto drawReel = [&](float cx, float tapeFill, float spin) {
    const float tapeR = 17.5F + 10.5F * tapeFill;
    // Magnetic tape spool shadow + wound dark oxide pack + subtle concentric sheen
    c.circle(cx + 1.2F, cy + 1.8F, tapeR + 0.8F, Color{0, 0, 0, 0.50F * m_paint.op});
    c.circle(cx, cy, tapeR, Color{0.105F, 0.088F, 0.098F, 0.98F * m_paint.op}, 1.0F, tint(m_accent, 0.30F));
    if (tapeR > 21.0F) c.circle(cx, cy, tapeR - 3.5F, kClear, 0.8F, Color{1, 1, 1, 0.08F * m_paint.op});
    // Machined metallic white/ivory hub ring with shadow & rim
    c.circle(cx + 0.8F, cy + 1.0F, 14.2F, Color{0, 0, 0, 0.45F * m_paint.op});
    c.circle(cx, cy, 14.0F, tint(Color{0.88F, 0.87F, 0.90F, 1.0F}, 0.94F), 1.0F, Color{1, 1, 1, 0.45F * m_paint.op});
    c.circle(cx, cy, 10.6F, Color{0.055F, 0.054F, 0.072F, 0.98F * m_paint.op});
    // 6 precision hub drive teeth rotating with m_spin
    for (int k = 0; k < 6; ++k) {
      const float a = spin + static_cast<float>(k) * (6.2831853F / 6.0F);
      const float x1 = cx + std::cos(a) * 6.4F, y1 = cy + std::sin(a) * 6.4F;
      const float x2 = cx + std::cos(a) * 11.2F, y2 = cy + std::sin(a) * 11.2F;
      c.segment(x1, y1, x2, y2, 2.3F, tint(Color{0.92F, 0.91F, 0.94F, 1.0F}, 0.94F), false);
    }
    // Center metallic spindle pin with top-left glint
    c.circle(cx, cy, 4.4F, Color{0.14F, 0.14F, 0.17F, 0.98F * m_paint.op}, 1.1F, tint(m_accent, 0.62F));
    c.circle(cx - 1.1F, cy - 1.1F, 1.2F, Color{1, 1, 1, 0.48F * m_paint.op});
  };
  const float spin = static_cast<float>(m_spin);
  c.clip(wx + 2, wy + 2, ww - 4, wh - 4);
  drawReel(cxL, 1.0F - frac, spin);
  drawReel(cxR, frac, spin);
  // Crisp diagonal smoked-acrylic reflection passing OVER the spinning reels
  c.segment(wx + 34, wy + wh + 6, wx + 92, wy - 6, 16.0F, Color{0.92F, 0.95F, 1.0F, 0.075F * m_paint.op}, false);
  c.segment(wx + 60, wy + wh + 6, wx + 118, wy - 6, 5.5F, Color{0.95F, 0.98F, 1.0F, 0.055F * m_paint.op}, false);
  c.segment(wx + ww - 94, wy + wh + 6, wx + ww - 36, wy - 6, 9.0F, Color{0.92F, 0.95F, 1.0F, 0.045F * m_paint.op}, false);
  c.clip();
}

void NowPlayingWidget::drawCyberChrome(Canvas& c, const Places& p, const MediaState& s) {
  const Color cyan = tint(kCyan), mag = tint(kMag);
  // the plate: a dark card to put the neon against
  c.roundRect(p.plate.x, p.plate.y, p.plate.w, p.plate.h, p.radius, tint(kChrome, 0.94F));
  // scanlines: CRT bands across the card
  for (float y = p.plate.y + 3.5F; y < p.plate.y + p.plate.h - 2.5F; y += 5)
    c.roundRect(p.plate.x + 1, y, p.plate.w - 2, 1.5F, 0, Color{0, 0, 0, 0.11F * m_paint.op});
  // a bloom under the sleeve, and only under the sleeve: with no song there
  // is nothing drawn over it, so the bloom would stand as a plain colour
  if (p.cover.w > 0 && s.present)
    c.roundRect(p.cover.x - 3, p.cover.y - 3, p.cover.w + 6, p.cover.h + 6, p.coverRadius + 2, withAlpha(mag, 0.28F));
  // the music as a data stream along the foot: the shared spectrum's bands;
  // in silence a still row of stubs keeps the edge honest
  if (m_cfg.showViz) {
    const int n = static_cast<int>(m_viz.size());
    const float x0 = 16, x1 = p.w - 16, pitch = (x1 - x0) / n, barW = std::max(2.0F, pitch * 0.5F);
    const float base = p.h - 6;
    for (int i = 0; i < n; ++i) {
      const float hgt = std::max(1.6F, m_viz[static_cast<size_t>(i)] * 11);
      c.roundRect(x0 + i * pitch + (pitch - barW) / 2, base - hgt, barW, hgt, 0, withAlpha(cyan, 0.85F));
    }
  }
  // corner brackets: a soft glow under a hot core
  const float arm = 16, inset = 5;
  auto bracket = [&](float x, float y, float dx, float dy) {
    c.segment(x, y, x + dx * arm, y, 3.2F, withAlpha(cyan, 0.34F), false);
    c.segment(x, y, x + dx * arm, y, 1.4F, cyan, false);
    c.segment(x, y, x, y + dy * arm, 3.2F, withAlpha(cyan, 0.34F), false);
    c.segment(x, y, x, y + dy * arm, 1.4F, cyan, false);
  };
  bracket(inset, inset, 1, 1);
  bracket(p.w - inset, inset, -1, 1);
  bracket(inset, p.h - inset, 1, -1);
  bracket(p.w - inset, p.h - inset, -1, -1);
  // seams: a magenta datum on the left edge, meter ticks down the right
  c.segment(0, p.h * 0.22F, 10, p.h * 0.22F, 2, withAlpha(mag, 0.8F), false);
  c.segment(0, p.h * 0.22F + 5, 5, p.h * 0.22F + 5, 1.4F, withAlpha(mag, 0.5F), false);
  for (int i = 0; i < 6; ++i) {
    const float y = p.h - 30 - i * 7, len = i % 2 ? 3.5F : 6.5F;
    c.segment(p.w, y, p.w - len, y, 1.6F, withAlpha(mag, 0.55F), false);
  }
}

}  // namespace undershell

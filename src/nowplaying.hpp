// SPDX-License-Identifier: GPL-3.0-or-later
// Ryoku's now-playing sheet (modules/desktop/music): the sleeve leads, this
// song's lyrics run beside it under the line being sung (or a live spectrum
// when there are none), and the track, its clock, a wavy seek rail and the
// three transport moves close it out. The card wears the sleeve's colour.
#pragma once

#include "canvas.hpp"
#include "themes.hpp"
#include "video.hpp"
#include "widget.hpp"

#include <string>
#include <utility>
#include <unordered_map>
#include <vector>

namespace undershell {

struct MediaState;

struct NowPlayingConfig {
  std::string layout = "sheet";  // sheet vinyl tile poster strip portrait cyber text
  std::string plate = "cover";   // cover glass none
  std::string theme;             // local theme id ("" = global, "none" = native)
  bool showLyrics = true;
  // the pieces, each of which can be left out
  bool showCover = true, showArtist = true, showTime = true, showRail = true;
  bool showTransport = true, showOpen = true, showPulse = true, showViz = true;
  std::string viz = "bars";      // bars wave (when there are no lyrics)
  // a cover of one's own: a GIF, a video or a picture, instead of the song's
  // artwork ("always") or only when the song brings none ("missing"); it moves
  // only while the music plays ("playing") or all the time ("always")
  std::string coverFile, coverFileUse = "always", coverFileMotion = "playing";
  std::string musicApp = "spotify";
  std::string accentSource = "album";  // album theme
  std::string ink = "on_surface";
  double opacity = 1.0;
  int fps = 30;
  std::string coverShape = "rounded";
  std::string railStyle = "wave";  // wave line dots bars ring
  // the track's type: a scale on the design's size, and a font of your own
  // ("" keeps the one the card was drawn with)
  double titleSize = 1, artistSize = 1, timeSize = 1;
  std::string titleFont, artistFont, timeFont;
  std::string lyricsStyle = "plain";   // plain | focus (the sung line set well apart)
  // the text layout: only the track, as large as the box allows
  std::string textForm = "stacked";    // stacked | line ("Title · Artist")
  std::string textAlign = "left";      // left | center | right
  std::string textValign = "center";   // top | center | bottom
  std::string textOverflow = "fit";    // fit | clip | marquee | bounce | slide | wave
  double textScrollSpeed = 1.0;        // 0.2 .. 3.0

  static NowPlayingConfig fromTable(const toml::table& t);
};

// The size a card is drawn at, so a new widget starts at its own shape. It
// follows the pieces the options leave on, so a card closes up around them.
void nowPlayingDesignSize(const std::string& layout, float& w, float& h);
void nowPlayingDesignSize(const toml::table& options, float& w, float& h);

class NowPlayingWidget final : public WidgetImpl {
public:
  ~NowPlayingWidget() override;
  void configure(const WidgetConfig& cfg, const NoctaliaState& noct) override;
  void configure(const NowPlayingConfig& cfg, const NoctaliaState& noct);
  void tick(const TickContext& ctx) override;
  void draw(const DrawContext& ctx) override;
  [[nodiscard]] bool animating(const TickContext& ctx) const override;
  [[nodiscard]] int fps() const override { return m_cfg.layout == "text" && m_textScrolls ? std::max(m_cfg.fps, 60) : m_cfg.fps; }
  [[nodiscard]] Color accent() const override { return m_accent; }
  [[nodiscard]] std::vector<Rect> inputRects() const override;
  bool onPointer(const PointerEvent& ev) override;
  [[nodiscard]] const char* cursor() const override { return m_hover.empty() ? "default" : "pointer"; }
  [[nodiscard]] bool wantsMedia() const override { return true; }
  [[nodiscard]] bool wantsLyrics() const override { return m_cfg.showLyrics; }
  // the design size of the layout in use
  [[nodiscard]] std::pair<float, float> designSize() const;

  static constexpr float kW = 560, kH = 302;  // Ryoku's design size

private:
  struct Target {
    std::string id;
    Rect r;  // design units
  };
  Canvas::Size measure(const std::string& text, const TextStyle& st);

  // Where each piece of the card goes, for the layout in use: the drawing and
  // the hit targets both read it. A rect of no width is a piece this layout
  // does not have.
  struct Places {
    float w = 560, h = 302;   // the design size this layout is drawn at
    Rect plate;               // the card itself
    float radius = 22;
    Rect cover;               // the sleeve
    float coverRadius = 10;
    Rect side;                // lyrics, or the spectrum when there are none
    Rect text;                // title and artist
    int align = 0;            // 0 left, 1 centre, 2 right
    Rect rail;                // the seek rail
    Rect time;                // the clock, when it does not follow the text
    Rect open;                // the corner button
    float prevX = 0, playX = 0, nextX = 0, ctrlY = 0;
    float playR = 19, sideR = 15;
    bool clock = true;        // the elapsed / total stamp
    bool coverPlate = false;  // the sleeve is the card itself
    float record = 0;         // > 0: the sleeve is a record of this radius
  };
  [[nodiscard]] Places places() const;
  [[nodiscard]] float textBandHeight() const;
  [[nodiscard]] TextStyle titleStyle() const;
  [[nodiscard]] TextStyle artistStyle() const;
  [[nodiscard]] TextStyle clockStyle() const;
  void layoutTargets(const Places& p, bool seekable);
  [[nodiscard]] Color tint(Color col, float a = 1) const;
  void drawSleeve(Canvas& c, const MediaState& s, const Places& p);
  void drawRecord(Canvas& c, const MediaState& s, const Places& p);
  void drawSide(Canvas& c, const MediaState& s, const Places& p);
  void drawText(Canvas& c, const MediaState& s, const Places& p);
  void drawRail(Canvas& c, const MediaState& s, const Places& p);
  void drawTransport(Canvas& c, const MediaState& s, const Places& p);
  void drawTrackOnly(Canvas& c, const MediaState& s, const Places& p);
  // The cyber layout's chrome: a near-black plate with scanlines, the music
  // as a thin data stream along the foot, neon corner brackets and seams.
  // Called from the plate stage, so "Nothing playing" is drawn over it too.
  void drawCyberChrome(Canvas& c, const Places& p, const MediaState& s);
  // The cassette layout's chrome: translucent shell, top label band, corner
  // screws, and twin tape reels that spin while playing and transfer tape.
  void drawCassetteChrome(Canvas& c, const Places& p, const MediaState& s);
  // what every piece draws with, for the frame in hand
  struct Paint {
    Color ink, dim, surface;
    float op = 1;
    double now = 0;
    bool es = false;
  };
  Paint m_paint;

  NowPlayingConfig m_cfg;
  NoctaliaState m_noct;
  Color m_ink, m_accent, m_theme;
  Canvas m_canvas;
  ThemeRenderer m_themeRender;
  ResolvedThemeColors m_themeColors{};
  const ThemeSpec* m_activeTheme = nullptr;
  Program m_cassetteProg;
  Program m_cardProg;
  Program m_vinylProg;
  MediaService* m_media = nullptr;
  std::vector<Target> m_targets;
  std::string m_hover;
  float m_k = 1, m_ox = 0, m_oy = 0;   // design → surface
  float m_boxW = 420, m_boxH = 120;   // the widget's box: the text layout is drawn at it
  double m_now = 0;
  float m_glide = 0;                  // lyric column offset, eased
  int m_lyricIndex = -1;
  std::vector<float> m_viz;           // 40 eased bands
  std::unordered_map<std::string, Canvas::Size> m_measures;
  bool m_wasPlaying = false;
  bool m_textScrolls = false;
  std::string m_scrollTrack;
  double m_scrollStart = 0;
  // the cover's Material shape and its morph (a spring) between songs
  std::vector<float> m_shapeFrom, m_shapeTo, m_shapeNow;
  double m_morph = 1, m_morphVel = 0;
  std::string m_shapeTrack, m_shapeName;
  void setCoverShape(const std::string& name, bool animate);
  double m_spin = 0;  // the record's turn, radians
  // the cover of one's own (cover_file), decoded on its own thread at the
  // size the sleeve is drawn, and the artwork this frame draws with
  std::unique_ptr<VideoSource> m_coverSrc;
  std::string m_coverPath;
  double m_coverLast = -1;
  struct Art {
    GLuint tex = 0;
    int w = 0, h = 0;
  };
  Art m_art;
  Art artFor(const MediaState& s, const Places& p, float scale);
  [[nodiscard]] bool coverMoves() const;
  [[nodiscard]] double nextWakeup(double now) const override;
};

}  // namespace undershell

// SPDX-License-Identifier: GPL-3.0-or-later
// The media feed every music widget reads: the active player from Noctalia's
// MPRIS aggregator (dev.noctalia.Mpris, over sd-bus) or, without Noctalia,
// from the MPRIS players themselves (KDE, GNOME, …), the cover (downloaded
// and decoded off-thread), the album accent (Ryoku's ArtColor.accentOf) and
// synced lyrics from LRCLIB, cached on disk.
#pragma once

#include "common.hpp"
#include "jobs.hpp"

#include <GLES3/gl3.h>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct sd_bus;
struct sd_bus_slot;
struct sd_bus_message;

namespace undershell {

struct LyricLine {
  int ms = 0;
  std::string text;
  // enhanced LRC: when each word starts (ms, and its byte offset in text);
  // empty for plain synced lines
  std::vector<std::pair<int, int>> words;
};

struct MediaState {
  bool present = false;
  std::string title, artist, album, identity, desktopEntry, artUrl, trackKey;
  std::string url;  // the track itself (xesam:url): a local file may have its .lrc beside it
  bool playing = false;
  int64_t lengthUs = 0;
  int64_t positionUs = 0;
  double positionAt = 0;  // steady seconds when positionUs was sampled
  bool canNext = false, canPrev = false, canToggle = false, canSeek = false;

  // cover (GL texture uploaded lazily on the main thread)
  GLuint cover = 0;
  int coverW = 0, coverH = 0;
  bool hasAccent = false;
  Color accent;
  // the cover's own colour scheme (the roles Noctalia's palette has: primary,
  // secondary, tertiary, surface…), for widgets whose colours follow the
  // album; empty until worked out, and only worked out when one asks
  std::map<std::string, Color> palette;

  enum class Lyrics { None, Searching, Synced, Plain } lyrics = Lyrics::None;
  std::vector<LyricLine> lines;
  std::string plain;

  [[nodiscard]] bool radio() const { return lengthUs <= 0; }
  // position now, extrapolated from the last sample while playing
  [[nodiscard]] double positionSec(double now) const;
};

// exposed for tests
std::vector<LyricLine> parseLrc(const std::string& text);
// Cleans multi-artist ("A/B") and parenthetical/edition suffixes ("Song (feat. X) - Mix") for LRCLIB fallback search
std::pair<std::string, std::string> cleanLyricsQuery(const std::string& artist, const std::string& title);
// The lyrics file beside a local track ("song.flac" -> "song.lrc"), or "" when
// the track is not a local file
std::string lrcBeside(const std::string& trackUrl);
// The file an MPRIS art url points at, or "" when it is not a local one.
std::string artPath(const std::string& url);
// What tells one cover from another: the url and, for a local file, the file
// as it is right now.
std::string artKey(const std::string& url);
// Whether cover bytes decode the way the service decodes them (a picture in
// one of the formats a cover comes in, of a sane size), and its size
bool coverDecodes(const std::string& bytes, int& w, int& h);
// A cover's colour scheme (palette roles), from the picture at `file`
// (`noctalia theme`, in `scheme` and dark or light) or else from its accent;
// empty when neither gives one. Runs commands: a worker's job.
std::map<std::string, Color> coverScheme(const std::string& file, bool dark, const std::string& scheme, bool hasAccent, Color accent);
// Ryoku's ArtColor.accentOf over RGBA pixels (w x h); false = no vivid colour
bool accentOfPixels(const uint8_t* rgba, int w, int h, Color& out);
// The accent of a wallpaper (Noctalia/Matugen M3 accent, falling back to
// Ryoku's ArtColor.accentOf over a 48 px decode): false = no vivid colour in
// it. One decode per path, cached. It runs `noctalia theme` (or matugen):
// never on the main loop, which uses cachedWallpaperAccent.
bool wallpaperAccent(const std::string& path, Color& out, const std::string& scheme = "", bool dark = true);
// What wallpaperAccent already worked out, without running anything. When it
// has not been worked out yet, `known` is false and the request is kept for
// takeWantedAccents(), so the main loop can have it computed off its thread.
bool cachedWallpaperAccent(const std::string& path, Color& out, bool& known, const std::string& scheme = "", bool dark = true);
struct AccentRequest {
  std::string path, scheme;
  bool dark = true;
};
std::vector<AccentRequest> takeWantedAccents();

class MediaService {
public:
  explicit MediaService(Jobs& jobs);
  ~MediaService();

  // Connects to the session bus; call once. Returns false without a bus.
  bool start();
  [[nodiscard]] int fd() const;
  void dispatch();             // when fd() is readable
  void poll(double now);       // periodic refresh (position, missed signals)
  [[nodiscard]] int pollTimeoutMs(double now) const;

  void setWanted(bool wanted, bool lyrics);  // no widget → no polling
  // some widget takes its colours from the cover: work out the cover's scheme
  // (Matugen M3 through `noctalia theme`, in the theme's scheme and mode)
  void setPaletteWanted(bool wanted, bool dark, const std::string& scheme);
  [[nodiscard]] const MediaState& state() const { return m_state; }
  [[nodiscard]] uint64_t generation() const { return m_generation; }  // bumps on any change
  void uploadPending();  // GL: turns a decoded cover into a texture

  void setStateForTest(MediaState s) {
    m_state = std::move(s);
    ++m_generation;
  }

  void toggle();
  void next();
  void previous();
  void seek(double seconds);

  // internals used by the sd-bus callbacks
  void onPlayerReply(sd_bus_message* m);
  void requestRefresh();
  void onAggregator(bool present);
  void onPlayerNames(sd_bus_message* m, uint64_t scan);
  void onPlayerProps(sd_bus_message* m, uint64_t scan, const std::string& name, bool root);

private:
  void call(const char* method, const char* sig = nullptr, int64_t arg = 0);
  void apply(MediaState s, const std::string& busName, const std::string& trackId);
  void clearPlayer();
  // without the aggregator: the MPRIS players on the bus, the one playing first
  void enterDirect();
  void scanPlayers();
  void finishScan();
  void callPlayer(const char* method, const char* sig = nullptr, const void* a = nullptr, const void* b = nullptr);

  void onTrackChanged();
  void syncCover();
  void fetchCover(const std::string& url, const std::string& key);
  void fetchLyrics();

  Jobs& m_jobs;
  sd_bus* m_bus = nullptr;
  sd_bus_slot* m_matchSlot = nullptr;
  MediaState m_state;
  uint64_t m_generation = 0;
  bool m_wanted = false, m_wantLyrics = false;
  bool m_wantPalette = false, m_paletteDark = true;
  std::string m_paletteScheme;
  bool m_inFlight = false;
  double m_nextPoll = 0;
  std::string m_coverFor, m_lyricsFor;  // m_coverFor: the cover key, not the url
  // decoded cover waiting for upload
  std::vector<uint8_t> m_pendingRgba;
  int m_pendingW = 0, m_pendingH = 0;
  std::string m_pendingKey;
  // direct MPRIS (no Noctalia)
  struct Player {
    MediaState s;
    std::string trackId;
    bool props = false;
  };
  bool m_direct = false;
  sd_bus_slot* m_ownerSlot = nullptr;   // NameOwnerChanged: players and the aggregator coming and going
  sd_bus_slot* m_aggSlot = nullptr;
  sd_bus_slot* m_propsSlot = nullptr;   // PropertiesChanged / Seeked on any player
  sd_bus_slot* m_seekSlot = nullptr;
  uint64_t m_scan = 0;                  // the scan replies belong to
  int m_scanPending = 0;
  std::map<std::string, Player> m_players;  // this scan's
  std::map<std::string, std::pair<std::string, std::string>> m_idents;  // bus → identity, desktop entry
  std::map<std::string, double> m_lastPlaying;  // bus → when it was last seen playing
  std::string m_activeBus, m_activeTrack;
};

}  // namespace undershell

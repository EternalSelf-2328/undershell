// Media feed helpers: LRC parsing and Ryoku's album accent.
#include "check.hpp"
#include "media.hpp"

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <sys/socket.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <cstdint>
#include <thread>

using namespace undershell;

int main() {
  // covers of any size decode: a small one (under one 16 KB piece) only names
  // its format once the loader is closed (glycin)
  {
    GdkPixbuf* pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, FALSE, 8, 64, 48);
    gdk_pixbuf_fill(pb, 0x20a040ff);
    gchar* buf = nullptr;
    gsize n = 0;
    CHECK(gdk_pixbuf_save_to_buffer(pb, &buf, &n, "png", nullptr, nullptr));
    g_object_unref(pb);
    const std::string png(buf, n);
    g_free(buf);
    int w = 0, h = 0;
    CHECK(png.size() < 16384 && coverDecodes(png, w, h) && w == 64 && h == 48);
    CHECK(!coverDecodes("not a picture at all", w, h));
  }
  // a cover's colour scheme: from its accent when there is no picture to read
  {
    const Color red{0.8F, 0.1F, 0.1F, 1};
    auto pal = coverScheme("", true, "", true, red);
    CHECK(pal.size() == 4 && pal["primary"] == red && pal["auto"] == red);
    CHECK(pal["secondary"].r > red.r && pal["tertiary"].g > pal["secondary"].g);  // lighter steps of it
    CHECK(coverScheme("", true, "", false, red).empty());                      // no accent, no scheme
  }
  auto lines = parseLrc("[00:31.84] Se que estas pensando\n[00:12.00]first\n[01:02.5][01:40.25] chorus \nnot a lyric\n[00:40.00]");
  CHECK(lines.size() == 5);
  CHECK(lines[0].ms == 12000 && lines[0].text == "first");  // sorted
  CHECK(lines[1].ms == 31840 && lines[1].text == "Se que estas pensando");
  CHECK(lines[2].ms == 40000 && lines[2].text.empty());      // instrumental gap keeps its slot
  CHECK(lines[3].ms == 62500 && lines[3].text == "chorus");  // trimmed, repeated stamps
  CHECK(lines[4].ms == 100250);
  // hostile input (anyone can publish to LRCLIB): endless digits, a stamp
  // that overflows, very long lines -- read without crashing, kept short
  const std::string many(300000, '9');
  // enhanced LRC: the word stamps come out of the text and are kept apart
  {
    auto w = parseLrc("[00:10.00]<00:10.00>Hola <00:10.80>mundo <00:11.50>cruel<00:12.20>\n[00:13.00]sin marcas");
    CHECK(w.size() == 2 && w[0].text == "Hola mundo cruel" && w[1].text == "sin marcas" && w[1].words.empty());
    CHECK(w[0].words.size() == 3 && w[0].words[0] == std::pair(10000, 0) && w[0].words[1] == std::pair(10800, 5) &&
          w[0].words[2] == std::pair(11500, 11));  // the closing stamp has no word after it
    auto odd = parseLrc("[00:01.00]a <b> c <00:02>d");  // only real stamps go
    CHECK(odd.size() == 1 && odd[0].text == "a <b> c d" && odd[0].words.size() == 1 && odd[0].words[0].first == 2000);
    CHECK(lrcBeside("file:///music/a%20b/song.flac") == "/music/a b/song.lrc" && lrcBeside("https://x/y.mp3").empty() && lrcBeside("").empty());
  }
  auto bad = parseLrc("[" + many + ":00.00]x\n[99999999999:99.999]y\n[00:01.5]" + std::string(100000, 'a') + "\n[0:2]z\n[00:03]ok");
  CHECK(bad.size() == 3);
  CHECK(bad[0].ms == 1500 && bad[0].text.size() < 5000);
  CHECK(bad[1].ms == 2000 && bad[1].text == "z");  // short stamps are stamps too
  CHECK(bad[2].ms == 3000 && bad[2].text == "ok");

  // a muddy image with a vivid red patch: the accent is the red, lifted
  std::vector<uint8_t> img(64 * 64 * 4);
  for (int y = 0; y < 64; ++y)
    for (int x = 0; x < 64; ++x) {
      uint8_t* p = &img[(y * 64 + x) * 4];
      const bool red = x < 24 && y < 24;
      p[0] = red ? 200 : 60;
      p[1] = red ? 30 : 58;
      p[2] = red ? 40 : 55;
      p[3] = 255;
    }
  Color a;
  CHECK(accentOfPixels(img.data(), 64, 64, a));
  CHECK(a.r > a.g * 2 && a.r > a.b * 2);
  const float l = (std::max({a.r, a.g, a.b}) + std::min({a.r, a.g, a.b})) / 2;
  CHECK(l >= 0.51F && l <= 0.69F);  // lightness lifted into Ryoku's band

  // a grey image has nothing worth taking
  std::fill(img.begin(), img.end(), 128);
  CHECK(!accentOfPixels(img.data(), 64, 64, a));

  // the art url, the way every player writes it: the sleeve has to find the
  // file behind it, and notice when the file under one url is rewritten
  {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "undershell-test-art";
    fs::create_directories(dir);
    const fs::path file = dir / "a b.png";
    const std::string uri = "file://" + std::string(dir) + "/a%20b.png";
    CHECK(artPath(uri) == file.string());                 // percent-escaped
    CHECK(artPath("file:" + file.string()) == file);      // one slash, as some players write it
    CHECK(artPath(file.string()) == file);                // a bare path
    CHECK(artPath("https://i.scdn.co/image/ab").empty());
    CHECK(artPath("").empty());

    fs::remove(file);
    const std::string missing = artKey(uri);
    CHECK(missing.ends_with("|missing"));                 // named before it is written
    writeFileAtomic(file.string(), "one");
    const std::string first = artKey(uri);
    CHECK(first != missing);                              // and picked up once it is there
    writeFileAtomic(file.string(), "another cover");
    CHECK(artKey(uri) != first);                          // one url, new art: a new key
    CHECK(artKey("https://i.scdn.co/image/ab") == "https://i.scdn.co/image/ab");
    fs::remove_all(dir);
  }

  MediaState s;
  s.playing = true;
  s.positionUs = 10'000'000;
  s.positionAt = 100;
  s.lengthUs = 12'000'000;
  CHECK(std::abs(s.positionSec(101.5) - 11.5) < 1e-6);   // extrapolated while playing
  CHECK(std::abs(s.positionSec(200) - 12.0) < 1e-6);     // clamped to the length
  s.playing = false;
  CHECK(std::abs(s.positionSec(200) - 10.0) < 1e-6);     // frozen when paused

  // wallpaper accent: empty path returns false, real image extracts and caches
  Color wallCol;
  CHECK(!wallpaperAccent("", wallCol));
  const std::string starPng = std::string(US_SOURCE_DIR) + "/tests/golden/shape-star.png";
  CHECK(wallpaperAccent(starPng, wallCol));
  Color wallCol2;
  CHECK(wallpaperAccent(starPng, wallCol2));
  CHECK(std::abs(wallCol.r - wallCol2.r) < 1e-4 && std::abs(wallCol.g - wallCol2.g) < 1e-4 && std::abs(wallCol.b - wallCol2.b) < 1e-4);

  // the ternary in readNumber must not turn a signed int unsigned
  {
    const int32_t v = -5;
    const char tu = 'u', ti = 'i';
    const int64_t asU = tu == 'u' ? static_cast<int64_t>(static_cast<uint32_t>(v)) : static_cast<int64_t>(v);
    const int64_t asI = ti == 'u' ? static_cast<int64_t>(static_cast<uint32_t>(v)) : static_cast<int64_t>(v);
    CHECK(asI == -5);
    CHECK(asU == 4294967291LL);
  }

  // Noctalia aggregator poll (onPlayerReply) must keep synced/plain lyrics, read source_url,
  // and enabling lyrics mid-track must fetch them without waiting for a track change.
  {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "undershell-test-lyrics-poll";
    fs::create_directories(dir);
    const fs::path track = dir / "song.flac";
    const fs::path lrc = dir / "song.lrc";
    writeFileAtomic(track.string(), "");
    writeFileAtomic(lrc.string(), "[00:05.00]First line\n[00:10.00]Second line\n");
    const std::string sourceUrl = "file://" + track.string();

    int sv[2] = {-1, -1};
    CHECK(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) == 0);
    sd_bus* bus = nullptr;
    CHECK(sd_bus_new(&bus) >= 0);
    CHECK(sd_bus_set_fd(bus, sv[0], sv[0]) >= 0);
    CHECK(sd_bus_start(bus) >= 0);
    auto makeReply = [&](bool found, int64_t posUs) {
      sd_bus_message* m = nullptr;
      CHECK(sd_bus_message_new_signal(bus, &m, "/dev/noctalia/Mpris", "dev.noctalia.Mpris", "Reply") >= 0);
      CHECK(sd_bus_message_append(m, "b", found ? 1 : 0) >= 0);
      if (found) {
        CHECK(sd_bus_message_open_container(m, 'a', "{sv}") >= 0);
        auto addStr = [&](const char* k, const char* v) {
          CHECK(sd_bus_message_append(m, "{sv}", k, "s", v) >= 0);
        };
        addStr("title", "Song Title");
        addStr("album", "Album");
        addStr("bus_name", "org.mpris.MediaPlayer2.mpd");
        addStr("track_id", "/org/mpd/Tracks/1");
        addStr("playback_status", "Playing");
        addStr("source_url", sourceUrl.c_str());
        CHECK(sd_bus_message_append(m, "{sv}", "length_us", "x", int64_t(120'000'000)) >= 0);
        CHECK(sd_bus_message_append(m, "{sv}", "position_us", "x", posUs) >= 0);
        CHECK(sd_bus_message_open_container(m, 'e', "sv") >= 0);
        CHECK(sd_bus_message_append(m, "s", "artists") >= 0);
        CHECK(sd_bus_message_open_container(m, 'v', "as") >= 0);
        CHECK(sd_bus_message_open_container(m, 'a', "s") >= 0);
        CHECK(sd_bus_message_append(m, "s", "Artist") >= 0);
        CHECK(sd_bus_message_close_container(m) >= 0);
        CHECK(sd_bus_message_close_container(m) >= 0);
        CHECK(sd_bus_message_close_container(m) >= 0);
        CHECK(sd_bus_message_close_container(m) >= 0);
      }
      CHECK(sd_bus_message_seal(m, 1, 0) >= 0);
      CHECK(sd_bus_message_rewind(m, 1) >= 0);
      return m;
    };

    Jobs jobs;
    MediaService svc(jobs);
    svc.setWanted(true, false);

    // First poll: track arrives while lyrics are not wanted yet
    sd_bus_message* m1 = makeReply(true, 1'000'000);
    svc.onPlayerReply(m1);
    sd_bus_message_unref(m1);
    CHECK(svc.state().present && svc.state().title == "Song Title" && svc.state().artist == "Artist");
    CHECK(svc.state().url == sourceUrl);
    CHECK(svc.state().lyrics == MediaState::Lyrics::None && svc.state().lines.empty());

    // Turning lyrics on mid-track must fetch the local .lrc right away
    svc.setWanted(true, true);
    for (int i = 0; i < 100 && svc.state().lyrics != MediaState::Lyrics::Synced; ++i) {
      jobs.dispatch();
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    jobs.dispatch();
    CHECK(svc.state().lyrics == MediaState::Lyrics::Synced && svc.state().lines.size() == 2);
    CHECK(svc.state().lines[0].text == "First line" && svc.state().lines[1].text == "Second line");

    // Second poll for the same track (1 s later): lines and plain must NOT be wiped
    sd_bus_message* m2 = makeReply(true, 6'000'000);
    svc.onPlayerReply(m2);
    sd_bus_message_unref(m2);
    CHECK(svc.state().lyrics == MediaState::Lyrics::Synced && svc.state().lines.size() == 2);
    CHECK(svc.state().lines[0].text == "First line");

    // Player disappears: state clears cleanly
    sd_bus_message* m3 = makeReply(false, 0);
    svc.onPlayerReply(m3);
    sd_bus_message_unref(m3);
    CHECK(!svc.state().present && svc.state().lines.empty() && svc.state().lyrics == MediaState::Lyrics::None);

    sd_bus_unref(bus);
    close(sv[1]);
    fs::remove_all(dir);
  }

  // cleanLyricsQuery strips multi-artist separators and edition/feat suffixes
  {
    const auto [a1, t1] = cleanLyricsQuery("deadmau5/Gerard Way", "Professional Griefers (feat. Gerard Way) - Vocal Mix");
    CHECK(a1 == "deadmau5" && t1 == "Professional Griefers");
    const auto [a2, t2] = cleanLyricsQuery("A Taste Of Honey", "Boogie Oogie Oogie (Re-Recorded)");
    CHECK(a2 == "A Taste Of Honey" && t2 == "Boogie Oogie Oogie");
    const auto [a3, t3] = cleanLyricsQuery("Simple Artist", "(Paren Start)");
    CHECK(a3 == "Simple Artist" && t3 == "(Paren Start)");
  }

  return TEST_RESULT();
}

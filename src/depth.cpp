// SPDX-License-Identifier: GPL-3.0-or-later
#include "depth.hpp"

#include "depthfield.hpp"
#include "jobs.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <fstream>
#include <glib.h>
#include <set>
#include <sys/stat.h>

namespace undershell {

namespace fs = std::filesystem;

std::string DepthMasks::sha256Of(const std::string& path) {
  struct stat sb{};
  if (stat(path.c_str(), &sb) != 0) return {};
  auto& e = m_hashes[path];
  if (!e.sha.empty() && e.mtime == sb.st_mtime && e.size == sb.st_size) return e.sha;
  std::ifstream f(path, std::ios::binary);
  if (!f) return {};
  GChecksum* ck = g_checksum_new(G_CHECKSUM_SHA256);
  std::vector<char> buf(1 << 16);
  while (f) {
    f.read(buf.data(), static_cast<std::streamsize>(buf.size()));
    if (f.gcount() > 0) g_checksum_update(ck, reinterpret_cast<const guchar*>(buf.data()), f.gcount());
  }
  e.sha = g_checksum_get_string(ck);
  g_checksum_free(ck);
  e.mtime = sb.st_mtime;
  e.size = sb.st_size;
  return e.sha;
}

bool DepthMasks::update(const NoctaliaState& st, const std::vector<std::string>& outputs) {
  bool changed = false;
  for (const auto& out : outputs) {
    const std::string wall = m_enabled ? st.wallpaperFor(out) : std::string{};
    const std::string sha = wall.empty() ? std::string() : sha256Of(wall);
    const std::string npy = sha.empty() ? std::string() : findDepthNpy(sha);
    const std::string usvd = sha.empty() ? std::string() : findDepthUsvd(sha);
    // a map rewritten in place (a new model) is a new map: key it by time and
    // size too, so the finished file is read again
    std::string key;
    if (!npy.empty()) {
      std::error_code ec;
      const auto t = fs::last_write_time(npy, ec).time_since_epoch().count();
      key = std::format("{}@{}:{}", npy, t, fs::file_size(npy, ec));
    }
    std::string vkey;
    if (!usvd.empty()) {
      std::error_code ec;
      const auto t = fs::last_write_time(usvd, ec).time_since_epoch().count();
      vkey = std::format("{}@{}:{}", usvd, t, fs::file_size(usvd, ec));
    }
    auto& slot = m_masks[out];
    const auto same = [&](const DepthMask& d) { return d.wallpaper == wall && d.fieldKey == key && d.videoTrackKey == vkey; };
    if (!slot || !same(*slot)) {
      // another output with this very depth (the same wallpaper on both
      // monitors): share it rather than decode and refine it twice
      std::shared_ptr<DepthMask> twin;
      if (!wall.empty())
        for (auto& [o, d] : m_masks)
          if (o != out && d && same(*d)) twin = d;
      if (twin) {
        if (slot && slot.use_count() == 1) m_retired.push_back(slot);
        slot = twin;
        changed = true;
        continue;
      }
      // its own from here (it was shared, the other output keeps that one);
      // one of its own is updated in place below
      if (!slot || slot.use_count() > 1) slot = std::make_shared<DepthMask>();
    }
    auto& m = *slot;
    if (m.fieldKey != key) {
      // a new depth map: refine it against the image off the main thread
      m.fieldNpy = npy;
      m.fieldKey = key;
      m.fieldPixels.clear();
      m.fieldStale = m.field != 0;
      m.fxMask.clear();  // the old wallpaper's: the new one's come with its field
      m.fxMaskUpload = true;
      m.fxMaskUsedStale = true;
      changed = true;
      if (!npy.empty() && m_jobs) {
        const std::string sha = sha256Of(wall);
        const std::string editsPath = m_editsDir.empty() ? std::string() : m_editsDir + "/" + sha + ".usde";
        const std::string masksPath = m_masksDir.empty() ? std::string() : m_masksDir + "/" + sha + ".usfm";
        m_jobs->run([this, out, wall, npy, key, sha, editsPath, masksPath]() -> Jobs::Done {
          DepthField raw, refined;
          std::vector<float> guide;
          std::vector<std::uint8_t> colour;
          int iw = 0, ih = 0;
          const bool ok = loadNpyF32(npy, raw) && refineDepth(wall, raw, refined, &iw, &ih, &guide, &colour);
          DepthEdits edits;
          bool hasEdits = false;
          std::vector<std::uint16_t> half;
          if (ok) {
            guide = boxMean(guide, refined.w, refined.h, 6);  // hatching, ink lines and grain average out
            if (!editsPath.empty() && loadDepthEdits(editsPath, edits) && edits.w == refined.w && edits.h == refined.h)
              hasEdits = !edits.empty();
            else
              edits.reset(refined.w, refined.h);
            std::vector<float> applied = refined.v;
            if (hasEdits)
              for (size_t i = 0; i < applied.size(); ++i) applied[i] = editedDepth(applied[i], edits.target[i], edits.cover[i]);
            half = toHalf(applied);
          }
          std::vector<std::uint8_t> masks;
          if (ok && !masksPath.empty() && !loadEffectMasks(masksPath, refined.w, refined.h, masks)) masks.clear();
          return [this, out, npy, key, ok, iw, ih, sha, hasEdits, refined = std::move(refined), guide = std::move(guide),
                  edits = std::move(edits), half = std::move(half), colour = std::move(colour), masks = std::move(masks)]() mutable {
            auto found = m_masks.find(out);
            if (found == m_masks.end() || !found->second || found->second->fieldKey != key) return;  // superseded
            DepthMask* it = found->second.get();
            if (!ok) {  // a broken map or an unreadable wallpaper
              US_WARN("could not refine the depth map {}", fs::path(npy).filename().string());
              return;
            }
            const int fw = refined.w, fh = refined.h;
            it->fieldPixels = std::move(half);
            it->fieldW = fw;
            it->fieldH = fh;
            it->imageW = iw;
            it->imageH = ih;
            it->sha = sha;
            it->base = std::move(refined);
            it->guide = std::move(guide);
            it->edits = std::move(edits);
            it->hasEdits = hasEdits;
            it->colour = std::move(colour);
            it->wallStale = it->wallTexture != 0;
            it->fxMask = std::move(masks);
            it->fxMaskUpload = true;
            it->fxMaskUsedStale = true;
            US_INFO("depth field for {}: {}x{}", out, fw, fh);
            if (m_fieldReady) m_fieldReady();
          };
        });
      }
    }
    if (m.videoTrackKey != vkey) {
      m.videoTrackPath = usvd;
      m.videoTrackKey = vkey;
      m.videoTrack = {};
      m.videoStale = m.videoTex != 0;
      m.videoDirty = false;
      m.videoOrigin = 0;
      m.videoLastTick = 0;
      m.videoFrame = static_cast<size_t>(-1);
      changed = true;
      if (!usvd.empty() && m_jobs) {
        m_jobs->run([this, out, usvd, vkey, sha]() -> Jobs::Done {
          VideoDepthTrack track;
          const bool ok = loadVideoDepth(usvd, track);
          return [this, out, usvd, vkey, sha, ok, track = std::move(track)]() mutable {
            auto found = m_masks.find(out);
            if (found == m_masks.end() || !found->second || found->second->videoTrackKey != vkey) return;
            DepthMask* it = found->second.get();
            if (!ok) {
              US_WARN("could not load dynamic video depth track {}", fs::path(usvd).filename().string());
              return;
            }
            it->videoTrack = std::move(track);
            if (it->imageW <= 0 || it->imageH <= 0) {
              it->imageW = it->videoTrack.origW;
              it->imageH = it->videoTrack.origH;
            }
            if (it->sha.empty()) it->sha = sha;
            it->videoOrigin = 0;
            it->videoLastTick = 0;
            it->videoFrame = 0;
            it->videoDirty = true;
            US_INFO("dynamic video depth for {}: {} frames ({}x{}, {:.1f} s)", out, it->videoTrack.frames.size(), it->videoTrack.w,
                    it->videoTrack.h, it->videoTrack.duration);
            if (m_fieldReady) m_fieldReady();
          };
        });
      }
    }
    if (m.wallpaper == wall) continue;
    changed = true;
    m.wallpaper = wall;
    if (!wall.empty() && npy.empty()) US_INFO("depth for {}: waiting for the map of {}", out, fs::path(wall).filename().string());
  }
  return changed;
}

void DepthMasks::freeRetired() {
  for (auto& r : m_retired) {
    if (r.use_count() > 1) continue;  // taken back by an output
    if (r->field) glDeleteTextures(1, &r->field);
    if (r->videoTex) glDeleteTextures(1, &r->videoTex);
    if (r->wallTexture) glDeleteTextures(1, &r->wallTexture);
    if (r->fxMaskTex) glDeleteTextures(1, &r->fxMaskTex);
  }
  m_retired.clear();
}

const DepthMask* DepthMasks::get(const std::string& output) {
  if (!m_retired.empty()) freeRetired();
  auto it = m_masks.find(output);
  if (it == m_masks.end() || !it->second) return nullptr;
  auto& m = *it->second;
  if (m.fieldStale) {
    if (m.field) glDeleteTextures(1, &m.field);
    m.field = 0;
    m.fieldStale = false;
  }
  if (!m.fieldPixels.empty()) {
    if (!m.field) glGenTextures(1, &m.field);
    glBindTexture(GL_TEXTURE_2D, m.field);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R16F, m.fieldW, m.fieldH, 0, GL_RED, GL_HALF_FLOAT, m.fieldPixels.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    m.fieldPixels.clear();
    m.fieldPixels.shrink_to_fit();
  }
  if (m.videoStale) {
    if (m.videoTex) glDeleteTextures(1, &m.videoTex);
    m.videoTex = 0;
    m.videoTexW = m.videoTexH = 0;
    m.videoStale = false;
  }
  if (m.videoDirty && m.videoTrack.valid()) {
    const size_t idx = std::min(m.videoFrame, m.videoTrack.frames.size() - 1);
    const auto& px = m.videoTrack.frames[idx].pixels;
    if (!m.videoTex) {
      glGenTextures(1, &m.videoTex);
      m.videoTexW = m.videoTexH = 0;
    }
    glBindTexture(GL_TEXTURE_2D, m.videoTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (m.videoTexW != m.videoTrack.w || m.videoTexH != m.videoTrack.h) {
      glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, m.videoTrack.w, m.videoTrack.h, 0, GL_RED, GL_UNSIGNED_BYTE, px.data());
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
      m.videoTexW = m.videoTrack.w;
      m.videoTexH = m.videoTrack.h;
    } else {
      glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, m.videoTrack.w, m.videoTrack.h, GL_RED, GL_UNSIGNED_BYTE, px.data());
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    m.videoDirty = false;
  }
  return m.activeField() ? &m : nullptr;
}

bool DepthMasks::advanceVideo(double nowSec, const std::map<std::string, bool>& pausedOutputs, std::vector<std::string>& dirtyOutputs) {
  bool any = false;
  std::set<const DepthMask*> done;
  for (auto& [out, ptr] : m_masks) {
    if (!ptr || !ptr->videoTrack.valid() || ptr->videoTrack.frames.size() <= 1) continue;
    DepthMask& m = *ptr;
    if (!done.insert(&m).second) continue;
    // Shared mask across outputs: paused only if every output showing it is paused
    bool paused = true;
    for (const auto& [o2, p2] : m_masks) {
      if (p2.get() != &m) continue;
      auto pit = pausedOutputs.find(o2);
      if (pit == pausedOutputs.end() || !pit->second) {
        paused = false;
        break;
      }
    }
    if (m.videoLastTick <= 0) {
      m.videoOrigin = nowSec;
      m.videoLastTick = nowSec;
    } else if (paused) {
      m.videoOrigin += std::max(0.0, nowSec - m.videoLastTick);
      m.videoLastTick = nowSec;
      continue;
    } else {
      m.videoLastTick = nowSec;
    }
    const size_t idx = m.videoTrack.frameIndexAt(nowSec - m.videoOrigin);
    if (idx != m.videoFrame) {
      m.videoFrame = idx;
      m.videoDirty = true;
      any = true;
      for (const auto& [o2, p2] : m_masks)
        if (p2.get() == &m) dirtyOutputs.push_back(o2);
    }
  }
  return any;
}

double DepthMasks::nextVideoWakeup(double nowSec, const std::map<std::string, bool>& pausedOutputs) const {
  double soonest = 1e18;
  for (const auto& [out, ptr] : m_masks) {
    if (!ptr || !ptr->videoTrack.valid() || ptr->videoTrack.frames.size() <= 1) continue;
    auto pit = pausedOutputs.find(out);
    if (pit != pausedOutputs.end() && pit->second) continue;
    const DepthMask& m = *ptr;
    const double dur = m.videoTrack.duration > 0.01F ? static_cast<double>(m.videoTrack.duration) : 1.0;
    const double elapsed = m.videoLastTick > 0 ? std::fmod(std::max(0.0, nowSec - m.videoOrigin), dur) : 0.0;
    const size_t cur = m.videoTrack.frameIndexAt(elapsed);
    double dt = 0;
    if (cur + 1 < m.videoTrack.frames.size())
      dt = static_cast<double>(m.videoTrack.frames[cur + 1].pts) - elapsed;
    else
      dt = dur - elapsed;
    soonest = std::min(soonest, nowSec + std::max(0.016, dt));
  }
  return soonest;
}

bool DepthMasks::hasVideoTrack(const std::string& output) const {
  auto it = m_masks.find(output);
  return it != m_masks.end() && it->second && it->second->videoTrack.valid();
}

std::string DepthMasks::videoTrackInfo(const std::string& output) const {
  auto it = m_masks.find(output);
  if (it == m_masks.end() || !it->second || !it->second->videoTrack.valid()) return {};
  const auto& t = it->second->videoTrack;
  const double fps = t.duration > 0.01F ? static_cast<double>(t.frames.size()) / static_cast<double>(t.duration) : 0.0;
  return std::format("{} frames ({}x{}, {:.1f} fps)", t.frames.size(), t.w, t.h, fps);
}

DepthMask* DepthMasks::paintable(const std::string& output) {
  auto it = m_masks.find(output);
  if (it == m_masks.end() || !it->second || !it->second->field || it->second->base.v.empty()) return nullptr;
  return it->second.get();
}

GLuint DepthMasks::wallpaperTexture(DepthMask& m) {
  if (m.wallStale && m.wallTexture) {
    glDeleteTextures(1, &m.wallTexture);
    m.wallTexture = 0;
  }
  m.wallStale = false;
  if (!m.wallTexture && !m.colour.empty()) {
    glGenTextures(1, &m.wallTexture);
    glBindTexture(GL_TEXTURE_2D, m.wallTexture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m.fieldW, m.fieldH, 0, GL_RGBA, GL_UNSIGNED_BYTE, m.colour.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
  }
  return m.wallTexture;
}

void DepthMasks::uploadRect(DepthMask& m, PixelBox box, const std::vector<float>* stroke, DepthTool tool, float value,
                            const std::vector<float>* perPixel) {
  box.clip(m.fieldW, m.fieldH);
  if (box.empty() || !m.field) return;
  const int bw = box.x1 - box.x0, bh = box.y1 - box.y0;
  std::vector<float> vals(static_cast<size_t>(bw) * bh);
  DepthEdits preview;  // the stroke merged over a copy of just this box
  if (stroke) {
    preview.w = bw;
    preview.h = bh;
    preview.target.resize(vals.size());
    preview.cover.resize(vals.size());
  }
  std::vector<float> sub(stroke ? vals.size() : 0), subTarget(stroke && perPixel ? vals.size() : 0);
  for (int y = 0; y < bh; ++y)
    for (int x = 0; x < bw; ++x) {
      const size_t src = static_cast<size_t>(y + box.y0) * m.fieldW + (x + box.x0), dst = static_cast<size_t>(y) * bw + x;
      if (stroke) {
        preview.target[dst] = m.edits.target[src];
        preview.cover[dst] = m.edits.cover[src];
        sub[dst] = (*stroke)[src];
        if (perPixel) subTarget[dst] = (*perPixel)[src];
      }
    }
  if (stroke) mergeStroke(preview, sub, tool, value, {0, 0, bw, bh}, perPixel ? &subTarget : nullptr);
  for (int y = 0; y < bh; ++y)
    for (int x = 0; x < bw; ++x) {
      const size_t src = static_cast<size_t>(y + box.y0) * m.fieldW + (x + box.x0), dst = static_cast<size_t>(y) * bw + x;
      const std::uint8_t t = stroke ? preview.target[dst] : m.edits.target[src];
      const std::uint8_t c = stroke ? preview.cover[dst] : m.edits.cover[src];
      vals[dst] = editedDepth(m.base.v[src], t, c);
    }
  const auto half = toHalf(vals);
  glBindTexture(GL_TEXTURE_2D, m.field);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
  glTexSubImage2D(GL_TEXTURE_2D, 0, box.x0, box.y0, bw, bh, GL_RED, GL_HALF_FLOAT, half.data());
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
}

bool DepthMasks::saveEdits(DepthMask& m) {
  m.hasEdits = !m.edits.empty();
  if (m_editsDir.empty() || m.sha.empty()) return false;
  const std::string path = m_editsDir + "/" + m.sha + ".usde";
  if (!m.hasEdits) {
    std::error_code ec;
    fs::remove(path, ec);
    return true;
  }
  return saveDepthEdits(path, m.edits);
}

GLuint DepthMasks::effectMasks(const std::string& output) {
  auto it = m_masks.find(output);
  if (it == m_masks.end() || !it->second) return 0;
  DepthMask& m = *it->second;
  const bool want = !m.fxMask.empty() && m.fieldW > 0 && m.fxMask.size() == static_cast<size_t>(m.fieldW) * m.fieldH * 4;
  if (m.fxMaskUpload || !want) {
    if (m.fxMaskTex) glDeleteTextures(1, &m.fxMaskTex);
    m.fxMaskTex = 0;
  }
  if (!want) return 0;
  if (!m.fxMaskTex) {
    glGenTextures(1, &m.fxMaskTex);
    glBindTexture(GL_TEXTURE_2D, m.fxMaskTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m.fieldW, m.fieldH, 0, GL_RGBA, GL_UNSIGNED_BYTE, m.fxMask.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
  }
  m.fxMaskUpload = false;
  return m.fxMaskTex;
}

int paintedChannels(const std::vector<std::uint8_t>& mask) {
  int used = 0;
  for (size_t i = 0; i + 3 < mask.size() && used != 15; i += 4)
    for (int c = 0; c < 4; ++c)
      if (mask[i + static_cast<size_t>(c)]) used |= 1 << c;
  return used;
}

int DepthMasks::effectMasksUsed(const std::string& output) {
  auto it = m_masks.find(output);
  if (it == m_masks.end() || !it->second) return 0;
  DepthMask& m = *it->second;
  if (m.fxMaskUsedStale) {  // only after a stroke or a new wallpaper: a scan of ~2 MB
    m.fxMaskUsed = paintedChannels(m.fxMask);
    m.fxMaskUsedStale = false;
  }
  return m.fxMaskUsed;
}

void DepthMasks::uploadMaskRect(DepthMask& m, PixelBox box) {
  m.fxMaskUsedStale = true;  // a stroke, an undo or a clear changed what is painted
  box.clip(m.fieldW, m.fieldH);
  if (box.empty() || !m.fxMaskTex || m.fxMaskUpload) return;  // a full upload is due anyway
  glBindTexture(GL_TEXTURE_2D, m.fxMaskTex);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, m.fieldW);
  glTexSubImage2D(GL_TEXTURE_2D, 0, box.x0, box.y0, box.x1 - box.x0, box.y1 - box.y0, GL_RGBA, GL_UNSIGNED_BYTE,
                  m.fxMask.data() + (static_cast<size_t>(box.y0) * m.fieldW + box.x0) * 4);
  glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

bool DepthMasks::saveMasks(DepthMask& m) {
  if (m_masksDir.empty() || m.sha.empty()) return false;
  return saveEffectMasks(m_masksDir + "/" + m.sha + ".usfm", m.fieldW, m.fieldH, m.fxMask);
}

void DepthMasks::releaseGl() {
  freeRetired();
  for (auto& [k, m] : m_masks) {
    if (!m) continue;
    if (m->field) glDeleteTextures(1, &m->field);  // a shared one is zeroed on its first visit
    if (m->videoTex) glDeleteTextures(1, &m->videoTex);
    if (m->wallTexture) glDeleteTextures(1, &m->wallTexture);
    if (m->fxMaskTex) glDeleteTextures(1, &m->fxMaskTex);
    m->field = m->videoTex = m->wallTexture = m->fxMaskTex = 0;
    m->videoTexW = m->videoTexH = 0;
    if (m->videoTrack.valid()) m->videoDirty = true;
    m->fxMaskUpload = true;
  }
}

}  // namespace undershell

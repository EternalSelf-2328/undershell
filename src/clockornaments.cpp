// SPDX-License-Identifier: GPL-3.0-or-later
#include "clockornaments.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace undershell {

namespace {

constexpr float PI = std::numbers::pi_v<float>;

Color withAlpha(Color c, float a) {
  c.a *= a;
  return c;
}

int detailLevel(const std::string& d) {
  if (d == "minimal") return 0;
  if (d == "ornate") return 2;
  return 1;  // balanced
}

void pushSeg(std::vector<ClockWidget::Item>& out, float x1, float y1, float x2, float y2,
             float w, Color c, bool round = true) {
  ClockWidget::Item it;
  it.kind = ClockWidget::Item::Segment;
  it.x = x1;
  it.y = y1;
  it.x2 = x2;
  it.y2 = y2;
  it.w = w;
  it.color = c;
  it.roundCap = round;
  out.push_back(it);
}

void pushRect(std::vector<ClockWidget::Item>& out, float x, float y, float w, float h, float r,
              Color fill, float strokeW = 0, Color stroke = {}) {
  ClockWidget::Item it;
  it.kind = ClockWidget::Item::Rect;
  it.x = x;
  it.y = y;
  it.w = w;
  it.h = h;
  it.r = r;
  it.color = fill;
  it.strokeW = strokeW;
  it.stroke = stroke;
  out.push_back(it);
}

void pushCircle(std::vector<ClockWidget::Item>& out, float cx, float cy, float r,
                Color fill, float strokeW = 0, Color stroke = {}) {
  ClockWidget::Item it;
  it.kind = ClockWidget::Item::Circle;
  it.x = cx;
  it.y = cy;
  it.r = r;
  it.color = fill;
  it.strokeW = strokeW;
  it.stroke = stroke;
  out.push_back(it);
}

void pushArc(std::vector<ClockWidget::Item>& out, float cx, float cy, float r, float w,
             float a0, float a1, Color c, bool round = true) {
  ClockWidget::Item it;
  it.kind = ClockWidget::Item::Arc;
  it.x = cx;
  it.y = cy;
  it.r = r;
  it.w = w;
  it.a0 = a0;
  it.a1 = a1;
  it.color = c;
  it.roundCap = round;
  out.push_back(it);
}

void pushDiamond(std::vector<ClockWidget::Item>& out, float cx, float cy, float rx, float ry,
                 float sw, Color c) {
  clock_art::polyline(out, {{cx, cy - ry}, {cx + rx, cy}, {cx, cy + ry}, {cx - rx, cy}}, sw, c, true, false);
}

}  // namespace

const std::vector<std::string>& culturalClockStyles() {
  static const std::vector<std::string> s = {"chinese", "japanese", "korean", "medieval",
                                             "islamic", "egyptian", "greek",  "roman"};
  return s;
}

bool isCulturalClockFace(const std::string& face) {
  for (const auto& s : culturalClockStyles())
    if (s == face) return true;
  return false;
}

namespace clock_art {

void polyline(std::vector<ClockWidget::Item>& out, const std::vector<std::pair<float, float>>& pts,
              float width, Color c, bool closed, bool roundCap) {
  if (pts.size() < 2) return;
  for (size_t i = 1; i < pts.size(); ++i)
    pushSeg(out, pts[i - 1].first, pts[i - 1].second, pts[i].first, pts[i].second, width, c, roundCap);
  if (closed && pts.size() >= 3)
    pushSeg(out, pts.back().first, pts.back().second, pts.front().first, pts.front().second, width, c, roundCap);
}

void rubElHizb(std::vector<ClockWidget::Item>& out, float cx, float cy, float r, float sw, Color c,
               bool withInnerCircle, Color innerC) {
  // Square 1 (axis-aligned)
  const float h = r * 0.70710678F;
  polyline(out, {{cx - h, cy - h}, {cx + h, cy - h}, {cx + h, cy + h}, {cx - h, cy + h}}, sw, c, true, false);
  // Square 2 (rotated 45 deg)
  polyline(out, {{cx, cy - r}, {cx + r, cy}, {cx, cy + r}, {cx - r, cy}}, sw, c, true, false);
  if (withInnerCircle) {
    pushCircle(out, cx, cy, r * 0.34F, Color{0, 0, 0, 0}, sw * 0.9F, innerC);
    pushCircle(out, cx, cy, r * 0.12F, innerC);
  }
}

void wingedSun(std::vector<ClockWidget::Item>& out, float cx, float cy, float spanW, float discR,
               Color accent, Color ink, int detailLvl) {
  const float sw = std::max(1.6F, discR * 0.22F);
  const float halfSpan = spanW * 0.5F;
  // Central solar disc + halo
  pushCircle(out, cx, cy, discR, accent);
  if (detailLvl >= 1) pushCircle(out, cx, cy, discR * 1.38F, Color{0, 0, 0, 0}, sw * 0.85F, withAlpha(ink, 0.8F));
  // Layered swept wings on left and right
  const int rows = detailLvl == 0 ? 1 : detailLvl == 1 ? 3 : 4;
  for (int side : {-1, 1}) {
    const float sx = static_cast<float>(side);
    for (int r = 0; r < rows; ++r) {
      const float frac = static_cast<float>(r) / std::max(1, rows);
      const float x0 = cx + sx * (discR * 1.45F);
      const float y0 = cy - discR * 0.28F + frac * discR * 0.95F;
      const float reach = halfSpan * (1.0F - frac * 0.20F);
      const float x1 = cx + sx * reach;
      const float y1 = y0 - discR * (0.24F - frac * 0.16F);
      const Color wc = r == 0 ? accent : withAlpha(ink, 0.82F - frac * 0.18F);
      pushSeg(out, x0, y0, x1, y1, sw * (r == 0 ? 1.15F : 0.85F), wc, true);
      // Downward feather tips in balanced/ornate
      if (detailLvl >= 1 && r == rows - 1) {
        const int feathers = detailLvl == 2 ? 7 : 4;
        for (int f = 1; f <= feathers; ++f) {
          const float t = static_cast<float>(f) / (feathers + 1);
          const float fx = x0 + (x1 - x0) * t;
          const float fy = y0 + (y1 - y0) * t;
          pushSeg(out, fx, fy, fx + sx * discR * 0.22F, fy + discR * 0.42F, sw * 0.65F, withAlpha(ink, 0.65F), true);
        }
      }
    }
    // Uraeus (curved cobra arc) flanking the disc in ornate mode
    if (detailLvl >= 2) {
      pushArc(out, cx + sx * discR * 1.55F, cy + discR * 0.35F, discR * 0.55F, sw * 0.75F,
              side < 0 ? PI * 0.75F : -PI * 0.25F, side < 0 ? PI * 1.55F : PI * 0.55F, accent, true);
    }
  }
}

void greekMeander(std::vector<ClockWidget::Item>& out, float x0, float x1, float y, float h,
                  float sw, Color c) {
  const float len = x1 - x0;
  if (len < h * 1.5F) {
    pushSeg(out, x0, y, x1, y, sw, c, false);
    return;
  }
  const float cell = h * 1.35F;
  const int count = std::max(1, static_cast<int>(std::floor(len / cell)));
  const float totalW = count * cell;
  const float startX = x0 + (len - totalW) * 0.5F;
  const float top = y - h * 0.5F;
  const float bot = y + h * 0.5F;
  const float midY = y;
  for (int i = 0; i < count; ++i) {
    const float cx = startX + i * cell;
    // Classic interlocking Greek key cell
    polyline(out,
             {{cx, bot},
              {cx, top},
              {cx + cell * 0.78F, top},
              {cx + cell * 0.78F, bot - h * 0.26F},
              {cx + cell * 0.32F, bot - h * 0.26F},
              {cx + cell * 0.32F, midY - h * 0.08F},
              {cx + cell * 0.54F, midY - h * 0.08F}},
             sw, c, false, false);
    pushSeg(out, cx + cell * 0.54F, bot, cx + cell, bot, sw, c, false);
  }
}

void laurelArc(std::vector<ClockWidget::Item>& out, float cx, float cy, float rx, float ry,
               float aStart, float aEnd, int leaves, float sw, Color stemC, Color leafC, int detailLvl) {
  const int segs = std::max(8, leaves * 2);
  std::vector<std::pair<float, float>> stem;
  stem.reserve(segs + 1);
  for (int i = 0; i <= segs; ++i) {
    const float t = static_cast<float>(i) / segs;
    const float a = aStart + (aEnd - aStart) * t;
    stem.push_back({cx + std::sin(a) * rx, cy - std::cos(a) * ry});
  }
  polyline(out, stem, sw, stemC, false, true);
  const float leafLen = std::min(rx, ry) * (detailLvl >= 2 ? 0.135F : 0.115F);
  for (int i = 1; i < leaves; ++i) {
    const float t = static_cast<float>(i) / leaves;
    const float a = aStart + (aEnd - aStart) * t;
    const float px = cx + std::sin(a) * rx;
    const float py = cy - std::cos(a) * ry;
    // Tangent along arc
    float tx = std::cos(a) * rx;
    float ty = std::sin(a) * ry;
    const float tl = std::hypot(tx, ty);
    if (tl > 1e-4F) {
      tx /= tl;
      ty /= tl;
    }
    const float dir = (aEnd > aStart) ? 1.0F : -1.0F;
    tx *= dir;
    ty *= dir;
    // Normal
    const float nx = -ty, ny = tx;
    const float scale = 0.72F + 0.38F * std::sin(t * PI);
    const float L = leafLen * scale;
    // Paired outward & inward laurel leaves
    pushSeg(out, px, py, px + (tx * 0.65F + nx * 0.76F) * L, py + (ty * 0.65F + ny * 0.76F) * L, sw * 1.25F, leafC, true);
    pushSeg(out, px, py, px + (tx * 0.65F - nx * 0.76F) * L, py + (ty * 0.65F - ny * 0.76F) * L, sw * 1.25F, leafC, true);
    if (detailLvl >= 2 && i % 2 == 0) {
      pushCircle(out, px + (tx * 0.85F + nx * 0.35F) * L * 0.85F, py + (ty * 0.85F + ny * 0.35F) * L * 0.85F,
                 sw * 0.75F, stemC);
    }
  }
}

void toriiCrown(std::vector<ClockWidget::Item>& out, float cx, float y0, float spanW, float h,
                float sw, Color ink, Color accent, int detailLvl) {
  const float half = spanW * 0.5F;
  const float tipLift = h * 0.28F;
  // Upper kasagi lintel with gently upturned eaves
  polyline(out,
           {{cx - half, y0},
            {cx - half * 0.82F, y0 + tipLift},
            {cx + half * 0.82F, y0 + tipLift},
            {cx + half, y0}},
           sw * 1.55F, accent, false, true);
  // Secondary shimaki under-beam in balanced/ornate
  if (detailLvl >= 1) {
    pushSeg(out, cx - half * 0.84F, y0 + tipLift + sw * 1.45F, cx + half * 0.84F, y0 + tipLift + sw * 1.45F,
            sw * 0.9F, withAlpha(ink, 0.85F), false);
  }
  // Lower nuki tie-beam
  const float nukiY = y0 + h * 0.78F;
  pushSeg(out, cx - half * 0.88F, nukiY, cx + half * 0.88F, nukiY, sw * 1.1F, ink, false);
  // Central strut (gakuzuka)
  pushSeg(out, cx, y0 + tipLift, cx, nukiY, sw * 1.25F, accent, false);
  // Twin pillar stubs
  const float px = half * 0.66F;
  pushSeg(out, cx - px, y0 + tipLift, cx - px, y0 + h, sw * 1.2F, ink, false);
  pushSeg(out, cx + px, y0 + tipLift, cx + px, y0 + h, sw * 1.2F, ink, false);
  if (detailLvl >= 2) {
    // Wedge blocks (kusabi) on nuki
    pushRect(out, cx - px - sw * 1.1F, nukiY - sw * 1.2F, sw * 2.2F, sw * 2.4F, 0.5F, accent);
    pushRect(out, cx + px - sw * 1.1F, nukiY - sw * 1.2F, sw * 2.2F, sw * 2.4F, 0.5F, accent);
  }
}

void taegeuk(std::vector<ClockWidget::Item>& out, float cx, float cy, float r, float sw,
             Color ink, Color accent) {
  pushCircle(out, cx, cy, r, Color{0, 0, 0, 0}, sw, withAlpha(ink, 0.85F));
  // Upper-right accent swirl and lower-left ink swirl
  pushArc(out, cx, cy, r * 0.68F, sw * 1.25F, -PI * 0.42F, PI * 0.45F, accent, true);
  pushArc(out, cx, cy, r * 0.68F, sw * 1.25F, PI * 0.58F, PI * 1.45F, withAlpha(ink, 0.85F), true);
  // S-curve inner arcs
  pushArc(out, cx - r * 0.34F, cy, r * 0.34F, sw * 0.95F, -PI * 0.5F, PI * 0.5F, accent, true);
  pushArc(out, cx + r * 0.34F, cy, r * 0.34F, sw * 0.95F, PI * 0.5F, PI * 1.5F, withAlpha(ink, 0.85F), true);
  pushCircle(out, cx - r * 0.34F, cy, r * 0.14F, withAlpha(ink, 0.85F));
  pushCircle(out, cx + r * 0.34F, cy, r * 0.14F, accent);
}

void chineseCorner(std::vector<ClockWidget::Item>& out, float x, float y, float dx, float dy,
                   float size, float sw, Color c, int detailLvl) {
  // Outer stepped L-bracket
  polyline(out,
           {{x + dx * size, y},
            {x, y},
            {x, y + dy * size}},
           sw, c, false, false);
  // Inner stepped key (huiwen)
  const float s1 = size * 0.56F;
  const float s2 = size * 0.28F;
  if (detailLvl >= 1) {
    polyline(out,
             {{x + dx * size, y + dy * s2},
              {x + dx * s2, y + dy * s2},
              {x + dx * s2, y + dy * size}},
             sw * 0.85F, c, false, false);
  }
  if (detailLvl >= 2) {
    polyline(out,
             {{x + dx * s1, y + dy * s1},
              {x + dx * s1, y + dy * s2},
              {x + dx * s2, y + dy * s2},
              {x + dx * s2, y + dy * s1},
              {x + dx * (s1 * 0.72F), y + dy * s1}},
             sw * 0.75F, c, false, false);
  }
}

void gothicArch(std::vector<ClockWidget::Item>& out, float x0, float x1, float baseY, float apexY,
                float sw, Color c) {
  const float W = x1 - x0;
  const float H = baseY - apexY;
  if (W <= 1 || H <= 1) return;
  const float cx = (x0 + x1) * 0.5F;
  // True pointed Gothic ogive: each side curves sharply into a distinct apex
  const int steps = 14;
  std::vector<std::pair<float, float>> leftPts, rightPts;
  leftPts.reserve(steps + 1);
  rightPts.reserve(steps + 1);
  for (int i = 0; i <= steps; ++i) {
    const float t = static_cast<float>(i) / steps;
    // Two-center ogive curve: starts vertical at baseY, converges at ~55 deg at apex
    const float lx = x0 + (cx - x0) * (1.0F - std::pow(1.0F - t, 1.55F));
    const float rx = x1 - (x1 - cx) * (1.0F - std::pow(1.0F - t, 1.55F));
    const float y = baseY - H * std::sin(t * (PI * 0.5F));
    leftPts.push_back({lx, y});
    rightPts.push_back({rx, y});
  }
  polyline(out, leftPts, sw, c, false, true);
  polyline(out, rightPts, sw, c, false, true);
}

void roseWindow(std::vector<ClockWidget::Item>& out, float cx, float cy, float r, float sw,
                Color ink, Color accent, int detailLvl) {
  pushCircle(out, cx, cy, r, Color{0, 0, 0, 0}, sw, ink);
  pushCircle(out, cx, cy, r * 0.34F, Color{0, 0, 0, 0}, sw * 0.85F, accent);
  pushCircle(out, cx, cy, r * 0.14F, accent);
  const int spokes = detailLvl >= 2 ? 8 : 4;
  for (int i = 0; i < spokes; ++i) {
    const float a = i * (2 * PI / spokes);
    const float dx = std::sin(a), dy = -std::cos(a);
    pushSeg(out, cx + dx * r * 0.34F, cy + dy * r * 0.34F, cx + dx * r * 0.96F, cy + dy * r * 0.96F,
            sw * 0.72F, withAlpha(ink, 0.82F), false);
    if (detailLvl >= 2) {
      pushCircle(out, cx + dx * r * 0.68F, cy + dy * r * 0.68F, r * 0.14F, Color{0, 0, 0, 0}, sw * 0.6F,
                 withAlpha(accent, 0.85F));
    }
  }
}

}  // namespace clock_art

// ── Cultural ornaments around any ClockWidget::Scene ────────────────────────

void applyClockOrnament(ClockWidget::Scene& sc, const std::string& style, const std::string& detail,
                        Color ink, Color accent) {
  if (style.empty() || style == "none" || sc.w <= 0 || sc.h <= 0) return;
  if (!isCulturalClockFace(style)) return;

  const int lvl = detailLevel(detail);
  const float minDim = std::min(sc.w, sc.h);
  const float u = std::clamp(minDim * 0.095F, 10.0F, 34.0F);
  const float sw = std::clamp(u * 0.12F, 1.5F, 3.8F);

  // Per-style generous margins so ornaments never crowd the clock text
  float padX = u * (lvl == 0 ? 1.35F : lvl == 1 ? 2.1F : 2.75F);
  float padTop = u * (lvl == 0 ? 1.35F : lvl == 1 ? 2.2F : 2.95F);
  float padBot = u * (lvl == 0 ? 1.25F : lvl == 1 ? 1.9F : 2.55F);

  if (style == "japanese" || style == "medieval" || style == "egyptian" || style == "greek") {
    padTop += u * (lvl == 0 ? 0.55F : lvl == 1 ? 1.15F : 1.55F);
  }
  if (style == "roman") {
    padX += u * (lvl == 0 ? 0.45F : lvl == 1 ? 0.95F : 1.3F);
  }

  // Shift original scene items inside the new ornamental bounds
  for (auto& it : sc.items) {
    it.x += padX;
    it.y += padTop;
    if (it.kind == ClockWidget::Item::Segment) {
      it.x2 += padX;
      it.y2 += padTop;
    }
  }
  const float W = sc.w + 2 * padX;
  const float H = sc.h + padTop + padBot;
  sc.w = W;
  sc.h = H;

  std::vector<ClockWidget::Item> art;
  const Color inkSoft = withAlpha(ink, 0.72F);
  const Color inkFaint = withAlpha(ink, 0.38F);
  const Color accSoft = withAlpha(accent, 0.85F);
  const float m = sw * 1.5F;
  const float cx = W * 0.5F, cy = H * 0.5F;

  if (style == "chinese") {
    const float cs = u * (lvl == 0 ? 1.0F : lvl == 1 ? 1.45F : 1.85F);
    // 4 stepped cloud-key corners
    clock_art::chineseCorner(art, m, m, 1, 1, cs, sw * 1.15F, accent, lvl);
    clock_art::chineseCorner(art, W - m, m, -1, 1, cs, sw * 1.15F, accent, lvl);
    clock_art::chineseCorner(art, m, H - m, 1, -1, cs, sw * 1.15F, accent, lvl);
    clock_art::chineseCorner(art, W - m, H - m, -1, -1, cs, sw * 1.15F, accent, lvl);

    // Connecting perimeter bars
    const float inset = m + cs;
    if (W - 2 * inset > u * 0.5F) {
      pushSeg(art, inset, m, W - inset, m, sw * 0.85F, inkSoft, false);
      pushSeg(art, inset, H - m, W - inset, H - m, sw * 0.85F, inkSoft, false);
    }
    if (H - 2 * inset > u * 0.5F) {
      pushSeg(art, m, inset, m, H - inset, sw * 0.85F, inkSoft, false);
      pushSeg(art, W - m, inset, W - m, H - inset, sw * 0.85F, inkSoft, false);
    }

    // Center diamond knot at top & bottom
    pushDiamond(art, cx, m, u * 0.42F, u * 0.24F, sw, accent);
    pushDiamond(art, cx, H - m, u * 0.42F, u * 0.24F, sw, accent);

    if (lvl >= 1) {
      // Inner lattice border
      const float inM = m + u * 0.52F;
      pushRect(art, inM, inM, W - 2 * inM, H - 2 * inM, 2.0F, Color{0, 0, 0, 0}, sw * 0.7F, inkFaint);
      // Iconic red/accent imperial seal square on top-right inner corner
      const float seal = u * 0.62F;
      pushRect(art, W - inM - seal - u * 0.22F, inM + u * 0.22F, seal, seal, 2.0F, withAlpha(accent, 0.22F), sw * 0.9F, accent);
      pushSeg(art, W - inM - seal * 0.75F - u * 0.22F, inM + u * 0.22F + seal * 0.5F,
              W - inM - seal * 0.25F - u * 0.22F, inM + u * 0.22F + seal * 0.5F, sw * 0.7F, accent, false);
      pushSeg(art, W - inM - seal * 0.5F - u * 0.22F, inM + u * 0.22F + seal * 0.25F,
              W - inM - seal * 0.5F - u * 0.22F, inM + u * 0.22F + seal * 0.75F, sw * 0.7F, accent, false);
    }
    if (lvl >= 2) {
      // Twin cloud scrolls flanking top & bottom diamonds + side lattice rungs
      for (float sy : {m + u * 0.52F, H - m - u * 0.52F}) {
        pushArc(art, cx - u * 0.95F, sy, u * 0.34F, sw * 0.8F, -PI * 0.5F, PI * 0.5F, accSoft, true);
        pushArc(art, cx + u * 0.95F, sy, u * 0.34F, sw * 0.8F, -PI * 0.5F, PI * 0.5F, accSoft, true);
      }
      for (float sx : {m + u * 0.26F, W - m - u * 0.26F}) {
        pushDiamond(art, sx, cy, u * 0.22F, u * 0.42F, sw * 0.85F, accent);
      }
    }
  } else if (style == "japanese") {
    const float crownH = u * (lvl == 0 ? 1.05F : lvl == 1 ? 1.65F : 2.0F);
    const float spanW = std::min(W - 2 * m, W * 0.84F);
    clock_art::toriiCrown(art, cx, m, spanW, crownH, sw, inkSoft, accent, lvl);

    // Side shoji frame lines
    const float px = spanW * 0.33F;
    const float sideTop = m + crownH;
    const float sideBot = H - m - u * (lvl == 2 ? 0.65F : 0.25F);
    if (lvl >= 1) {
      pushSeg(art, cx - px, sideTop, cx - px, sideBot, sw * 0.95F, inkFaint, false);
      pushSeg(art, cx + px, sideTop, cx + px, sideBot, sw * 0.95F, inkFaint, false);
      // Shoji corner crossbars
      const float g = u * 0.65F;
      pushSeg(art, m + u * 0.3F, sideBot, W - m - u * 0.3F, sideBot, sw * 0.9F, inkSoft, false);
      pushSeg(art, m + u * 0.3F, sideBot - g, m + u * 0.3F + g, sideBot - g, sw * 0.7F, inkFaint, false);
      pushSeg(art, W - m - u * 0.3F - g, sideBot - g, W - m - u * 0.3F, sideBot - g, sw * 0.7F, inkFaint, false);
    } else {
      // Minimal bottom horizon line + rising sun dot
      pushSeg(art, cx - spanW * 0.36F, H - m - u * 0.2F, cx + spanW * 0.36F, H - m - u * 0.2F, sw * 0.8F, inkSoft, true);
      pushCircle(art, cx, H - m - u * 0.2F, sw * 1.4F, accent);
    }
    if (lvl >= 1) {
      // Rising sun / full moon accent medallion below torii center
      pushCircle(art, cx, m + crownH * 0.52F, u * 0.28F, withAlpha(accent, 0.26F), sw * 0.85F, accent);
    }
    if (lvl >= 2) {
      // Seigaiha-inspired concentric wave arcs along the bottom border
      const float wr = u * 0.55F;
      const int n = std::max(3, static_cast<int>((W - 2 * u) / (wr * 1.7F)));
      const float total = n * wr * 1.7F;
      const float sx = cx - total * 0.5F + wr * 0.85F;
      const float wy = H - m;
      for (int i = 0; i < n; ++i) {
        const float wx = sx + i * wr * 1.7F;
        pushArc(art, wx, wy, wr, sw * 0.75F, -PI * 0.48F, PI * 0.48F, inkFaint, false);
        pushArc(art, wx, wy, wr * 0.56F, sw * 0.65F, -PI * 0.48F, PI * 0.48F, withAlpha(accent, 0.55F), false);
      }
    }
  } else if (style == "korean") {
    // Hanok wooden lattice (changsal) outer frame
    const float inset = m + u * 0.35F;
    pushRect(art, inset, inset, W - 2 * inset, H - 2 * inset, 2.0F, Color{0, 0, 0, 0}, sw * 1.1F, inkSoft);
    // Corner hanok cross-joints (extending slightly past corners like wooden joinery)
    const float ext = u * 0.36F;
    const float box = u * (lvl == 0 ? 0.75F : 1.1F);
    for (int sx : {-1, 1}) {
      for (int sy : {-1, 1}) {
        const float kx = sx < 0 ? inset : W - inset;
        const float ky = sy < 0 ? inset : H - inset;
        pushSeg(art, kx - sx * ext, ky, kx + sx * box, ky, sw * 1.15F, accent, false);
        pushSeg(art, kx, ky - sy * ext, kx, ky + sy * box, sw * 1.15F, accent, false);
        if (lvl >= 1) {
          // Inner changsal lattice corner square
          const float ix = kx + sx * box * 0.55F;
          const float iy = ky + sy * box * 0.55F;
          pushSeg(art, kx, iy, ix, iy, sw * 0.75F, inkFaint, false);
          pushSeg(art, ix, ky, ix, iy, sw * 0.75F, inkFaint, false);
        }
      }
    }
    if (lvl >= 1) {
      // Taegeuk emblem at top center
      clock_art::taegeuk(art, cx, inset, u * 0.52F, sw * 0.85F, inkSoft, accent);
      // Bottom balance bar
      pushSeg(art, cx - u * 1.2F, H - inset, cx + u * 1.2F, H - inset, sw * 1.4F, accent, true);
    }
    if (lvl >= 2) {
      // Dancheong inner border + trigram-style triple dashes (gwae) on left & right
      const float in2 = inset + u * 0.45F;
      pushRect(art, in2, in2, W - 2 * in2, H - 2 * in2, 1.5F, Color{0, 0, 0, 0}, sw * 0.75F, withAlpha(accent, 0.55F));
      for (int side : {-1, 1}) {
        const float gx = side < 0 ? inset + u * 0.22F : W - inset - u * 0.22F;
        for (int k = -1; k <= 1; ++k) {
          const float gy = cy + k * u * 0.32F;
          pushSeg(art, gx - u * 0.14F, gy, gx + u * 0.14F, gy, sw * 0.9F, accent, false);
        }
      }
    }
  } else if (style == "medieval") {
    const float archBase = m + u * (lvl == 0 ? 1.1F : lvl == 1 ? 1.9F : 2.35F);
    const float sideX0 = m + u * 0.35F, sideX1 = W - m - u * 0.35F;
    // Pointed gothic ogive arch at top
    clock_art::gothicArch(art, sideX0, sideX1, archBase, m, sw * 1.25F, accent);
    if (lvl >= 1) {
      clock_art::gothicArch(art, sideX0 + u * 0.32F, sideX1 - u * 0.32F, archBase + u * 0.15F, m + u * 0.42F,
                            sw * 0.8F, inkSoft);
    }
    // Vertical gothic lance pillars
    const float botY = H - m - u * 0.35F;
    pushSeg(art, sideX0, archBase, sideX0, botY, sw * 1.05F, inkSoft, false);
    pushSeg(art, sideX1, archBase, sideX1, botY, sw * 1.05F, inkSoft, false);
    // Bottom gothic bar + central diamond finial
    pushSeg(art, sideX0, botY, sideX1, botY, sw * 1.05F, inkSoft, false);
    pushDiamond(art, cx, botY, u * 0.42F, u * 0.28F, sw, accent);
    // Apex spire diamond
    pushDiamond(art, cx, m + u * 0.2F, u * 0.24F, u * 0.38F, sw, accent);
    if (lvl >= 1) {
      // Corner rivets / spear finials
      for (float sx : {sideX0, sideX1}) {
        pushDiamond(art, sx, archBase, u * 0.2F, u * 0.28F, sw * 0.85F, accent);
        pushCircle(art, sx, botY, sw * 1.4F, accent);
      }
    }
    if (lvl >= 2) {
      // Rose-window rosette inside top arch + double side lancet lines
      clock_art::roseWindow(art, cx, m + (archBase - m) * 0.56F, u * 0.58F, sw * 0.78F, inkSoft, accent, lvl);
      pushSeg(art, sideX0 + u * 0.32F, archBase, sideX0 + u * 0.32F, botY - u * 0.28F, sw * 0.65F, inkFaint, false);
      pushSeg(art, sideX1 - u * 0.32F, archBase, sideX1 - u * 0.32F, botY - u * 0.28F, sw * 0.65F, inkFaint, false);
      pushSeg(art, sideX0 + u * 0.32F, botY - u * 0.28F, sideX1 - u * 0.32F, botY - u * 0.28F, sw * 0.65F, inkFaint, false);
    }
  } else if (style == "islamic") {
    const float inset = m + u * 0.55F;
    const float starR = u * (lvl == 0 ? 0.52F : lvl == 1 ? 0.68F : 0.78F);
    // Top & bottom central rub el hizb (8-pointed star)
    clock_art::rubElHizb(art, cx, inset, starR, sw * 0.9F, accent, lvl >= 1, inkSoft);
    clock_art::rubElHizb(art, cx, H - inset, starR, sw * 0.9F, accent, lvl >= 1, inkSoft);

    // Connecting frame segments avoiding the stars
    pushSeg(art, inset + starR, inset, cx - starR * 1.25F, inset, sw * 0.9F, inkSoft, false);
    pushSeg(art, cx + starR * 1.25F, inset, W - inset - starR, inset, sw * 0.9F, inkSoft, false);
    pushSeg(art, inset + starR, H - inset, cx - starR * 1.25F, H - inset, sw * 0.9F, inkSoft, false);
    pushSeg(art, cx + starR * 1.25F, H - inset, W - inset - starR, H - inset, sw * 0.9F, inkSoft, false);
    pushSeg(art, inset, inset + starR, inset, H - inset - starR, sw * 0.9F, inkSoft, false);
    pushSeg(art, W - inset, inset + starR, W - inset, H - inset - starR, sw * 0.9F, inkSoft, false);

    if (lvl >= 1) {
      // 4 corner rub el hizb stars
      for (float sx : {inset, W - inset})
        for (float sy : {inset, H - inset})
          clock_art::rubElHizb(art, sx, sy, starR * 0.78F, sw * 0.8F, accSoft, lvl >= 2, inkSoft);
    } else {
      // Minimal corner arcs
      for (float sx : {inset, W - inset})
        for (float sy : {inset, H - inset})
          pushCircle(art, sx, sy, starR * 0.35F, Color{0, 0, 0, 0}, sw * 0.85F, accent);
    }
    if (lvl >= 2) {
      // Inner filigree frame + side diamond chain
      const float in2 = inset + u * 0.5F;
      pushRect(art, in2, in2, W - 2 * in2, H - 2 * in2, 4.0F, Color{0, 0, 0, 0}, sw * 0.7F, inkFaint);
      for (float sx : {inset, W - inset}) {
        pushDiamond(art, sx, cy, u * 0.24F, u * 0.44F, sw * 0.8F, accent);
        pushCircle(art, sx, cy - u * 0.85F, sw * 1.1F, inkSoft);
        pushCircle(art, sx, cy + u * 0.85F, sw * 1.1F, inkSoft);
      }
    }
  } else if (style == "egyptian") {
    // Winged solar disc (Behdety) at top
    const float sunY = m + u * (lvl == 0 ? 0.65F : 0.95F);
    const float wingSpan = std::min(W - 2 * m, W * 0.82F);
    clock_art::wingedSun(art, cx, sunY, wingSpan, u * (lvl == 0 ? 0.36F : 0.46F), accent, inkSoft, lvl);

    // Temple entablature bar & stepped base plinth
    const float topBarY = sunY + u * (lvl == 0 ? 0.55F : 0.88F);
    const float botY = H - m - u * 0.25F;
    const float colX0 = m + u * 0.55F, colX1 = W - m - u * 0.55F;
    pushSeg(art, colX0 - u * 0.25F, topBarY, colX1 + u * 0.25F, topBarY, sw * 1.25F, inkSoft, false);
    pushSeg(art, colX0 - u * 0.35F, botY, colX1 + u * 0.35F, botY, sw * 1.35F, inkSoft, false);

    if (lvl >= 1) {
      // Flared lotus columns on left & right
      for (float sx : {colX0, colX1}) {
        pushSeg(art, sx, topBarY + u * 0.32F, sx, botY - u * 0.15F, sw * 1.35F, inkSoft, false);
        // Lotus capital flare
        clock_art::polyline(art,
                            {{sx - u * 0.34F, topBarY + u * 0.06F},
                             {sx - u * 0.16F, topBarY + u * 0.36F},
                             {sx + u * 0.16F, topBarY + u * 0.36F},
                             {sx + u * 0.34F, topBarY + u * 0.06F}},
                            sw * 0.95F, accent, true, false);
        // Column base block
        pushRect(art, sx - u * 0.28F, botY - u * 0.22F, u * 0.56F, u * 0.22F, 0, Color{0, 0, 0, 0}, sw * 0.85F, accent);
      }
      // Stepped inner plinth bar
      pushSeg(art, colX0, botY - u * 0.35F, colX1, botY - u * 0.35F, sw * 0.75F, inkFaint, false);
    }
    if (lvl >= 2) {
      // Decorative frieze ticks along top bar & small ankh at bottom center
      const int ticks = std::max(5, static_cast<int>((colX1 - colX0) / (u * 0.55F)));
      for (int i = 0; i <= ticks; ++i) {
        const float tx = colX0 + (colX1 - colX0) * (static_cast<float>(i) / ticks);
        pushSeg(art, tx, topBarY, tx, topBarY + u * 0.24F, sw * 0.75F, i % 2 == 0 ? accent : inkFaint, false);
      }
      // Subtle ankh at bottom center
      const float ay = botY - u * 0.16F;
      pushCircle(art, cx, ay - u * 0.26F, u * 0.16F, Color{0, 0, 0, 0}, sw * 0.85F, accent);
      pushSeg(art, cx, ay - u * 0.10F, cx, ay + u * 0.24F, sw * 0.85F, accent, false);
      pushSeg(art, cx - u * 0.22F, ay, cx + u * 0.22F, ay, sw * 0.85F, accent, false);
    }
  } else if (style == "greek") {
    const float pedH = u * (lvl == 0 ? 0.9F : lvl == 1 ? 1.45F : 1.8F);
    const float entY = m + pedH;
    const float botY = H - m - u * 0.28F;
    const float x0 = m + u * 0.35F, x1 = W - m - u * 0.35F;

    // Classical triangular pediment
    clock_art::polyline(art, {{x0, entY}, {cx, m}, {x1, entY}}, sw * 1.25F, inkSoft, true, false);
    pushCircle(art, cx, m + pedH * 0.58F, u * 0.22F, accent);

    if (lvl >= 1) {
      // Repeating Greek key meander under pediment and at bottom
      const float mh = u * 0.44F;
      clock_art::greekMeander(art, x0 + u * 0.4F, x1 - u * 0.4F, entY + mh * 0.72F, mh, sw * 0.78F, accent);
      clock_art::greekMeander(art, x0 + u * 0.4F, x1 - u * 0.4F, botY - mh * 0.55F, mh, sw * 0.78F, accent);

      // Doric columns on left & right
      const float colTop = entY + mh * 1.35F;
      const float colBot = botY - mh * 1.15F;
      for (float sx : {x0 + u * 0.36F, x1 - u * 0.36F}) {
        pushSeg(art, sx, colTop, sx, colBot, sw * 1.3F, inkSoft, false);
        // Abacus capital & base
        pushSeg(art, sx - u * 0.3F, colTop, sx + u * 0.3F, colTop, sw * 1.15F, inkSoft, false);
        pushSeg(art, sx - u * 0.3F, colBot, sx + u * 0.3F, colBot, sw * 1.15F, inkSoft, false);
        if (lvl >= 2) {
          // Column fluting lines
          pushSeg(art, sx - u * 0.16F, colTop + sw, sx - u * 0.16F, colBot - sw, sw * 0.6F, inkFaint, false);
          pushSeg(art, sx + u * 0.16F, colTop + sw, sx + u * 0.16F, colBot - sw, sw * 0.6F, inkFaint, false);
        }
      }
    } else {
      // Minimal bottom classical rule
      pushSeg(art, x0, botY, x1, botY, sw * 1.0F, inkSoft, false);
    }
    if (lvl >= 2) {
      // Inner pediment triangle & stepped stylobate base
      clock_art::polyline(art, {{x0 + u * 0.9F, entY - sw * 1.5F}, {cx, m + u * 0.42F}, {x1 - u * 0.9F, entY - sw * 1.5F}},
                          sw * 0.7F, inkFaint, true, false);
      pushSeg(art, x0 - u * 0.2F, botY + sw * 1.4F, x1 + u * 0.2F, botY + sw * 1.4F, sw * 1.1F, inkSoft, false);
    }
  } else if (style == "roman") {
    // Imperial laurel wreath embracing left & right sides
    const float rx = W * 0.46F;
    const float ry = H * 0.44F;
    const int leaves = lvl == 0 ? 6 : lvl == 1 ? 9 : 12;
    // Left wreath arc (from ~7 o'clock up to ~11 o'clock)
    clock_art::laurelArc(art, cx, cy, rx, ry, PI * 1.12F, PI * 1.88F, leaves, sw * 0.95F, inkSoft, accent, lvl);
    // Right wreath arc (from ~5 o'clock up to ~1 o'clock)
    clock_art::laurelArc(art, cx, cy, rx, ry, PI * 0.88F, PI * 0.12F, leaves, sw * 0.95F, inkSoft, accent, lvl);

    // Top keystone / imperial medallion & bottom tie
    pushDiamond(art, cx, m + u * 0.35F, u * 0.42F, u * 0.28F, sw, accent);
    pushCircle(art, cx, H - m - u * 0.35F, u * 0.22F, accent);

    if (lvl >= 1) {
      // Triumphal arch top bar + imperial double rules
      pushSeg(art, cx - W * 0.26F, m + u * 0.35F, cx - u * 0.65F, m + u * 0.35F, sw * 0.9F, inkSoft, true);
      pushSeg(art, cx + u * 0.65F, m + u * 0.35F, cx + W * 0.26F, m + u * 0.35F, sw * 0.9F, inkSoft, true);
      // Bottom ribbon tails under the wreath tie
      pushSeg(art, cx, H - m - u * 0.35F, cx - u * 0.85F, H - m - u * 0.05F, sw * 0.95F, accSoft, true);
      pushSeg(art, cx, H - m - u * 0.35F, cx + u * 0.85F, H - m - u * 0.05F, sw * 0.95F, accSoft, true);
    }
    if (lvl >= 2) {
      // Subtle inner marble ring/frame
      const float inM = m + u * 1.15F;
      pushRect(art, inM, inM * 0.72F, W - 2 * inM, H - 2 * inM * 0.72F, u * 0.45F, Color{0, 0, 0, 0}, sw * 0.7F, inkFaint);
      // Crown rosette
      pushCircle(art, cx, m + u * 0.35F, u * 0.12F, inkSoft);
    }
  }

  // Insert ornaments behind the clock items so text always stays crisp on top
  sc.items.insert(sc.items.begin(), std::make_move_iterator(art.begin()), std::make_move_iterator(art.end()));
}

}  // namespace undershell

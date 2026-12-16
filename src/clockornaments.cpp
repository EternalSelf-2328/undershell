// SPDX-License-Identifier: GPL-3.0-or-later
#include "clockornaments.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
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
  // Subtle dark geometric medallion backing so the star pops on any wallpaper
  pushCircle(out, cx, cy, r * 0.92F, Color{0.05F, 0.05F, 0.08F, 0.36F});
  // Outer 8-pointed star (axis-aligned + 45 deg rotated squares)
  const float h = r * 0.70710678F;
  polyline(out, {{cx - h, cy - h}, {cx + h, cy - h}, {cx + h, cy + h}, {cx - h, cy + h}}, sw, c, true, false);
  polyline(out, {{cx, cy - r}, {cx + r, cy}, {cx, cy + r}, {cx - r, cy}}, sw, c, true, false);
  // Inner interlaced star for authentic zellige geometry
  const float ri = r * 0.80F, hi = ri * 0.70710678F;
  const Color cIn = withAlpha(c, 0.52F);
  polyline(out, {{cx - hi, cy - hi}, {cx + hi, cy - hi}, {cx + hi, cy + hi}, {cx - hi, cy + hi}}, sw * 0.65F, cIn, true, false);
  polyline(out, {{cx, cy - ri}, {cx + ri, cy}, {cx, cy + ri}, {cx - ri, cy}}, sw * 0.65F, cIn, true, false);
  if (withInnerCircle) {
    pushCircle(out, cx, cy, r * 0.38F, withAlpha(c, 0.14F), sw * 0.9F, innerC);
    // 8 delicate radial rosette petals
    for (int i = 0; i < 8; ++i) {
      const float a = static_cast<float>(i) * (PI / 4.0F);
      pushSeg(out, cx + std::sin(a) * r * 0.14F, cy - std::cos(a) * r * 0.14F,
              cx + std::sin(a) * r * 0.36F, cy - std::cos(a) * r * 0.36F, sw * 0.6F, withAlpha(innerC, 0.72F), true);
    }
    pushCircle(out, cx, cy, r * 0.13F, innerC);
  }
}

void wingedSun(std::vector<ClockWidget::Item>& out, float cx, float cy, float spanW, float discR,
               Color accent, Color ink, int detailLvl) {
  const float sw = std::max(2.0F, discR * 0.24F);
  const float halfSpan = spanW * 0.5F;
  const Color shadowC{0.0F, 0.0F, 0.0F, 0.42F};
  const Color gold = accent.mix(Color{0.88F, 0.78F, 0.52F, 1.0F}, 0.45F);
  const Color bronzeDark{0.18F, 0.14F, 0.10F, 0.96F};
  const Color hiRim{0.98F, 0.94F, 0.84F, 0.72F};

  // Sculpted layered falcon wings (3-4 tiers with dark backing, modulated primary pinions & sunlit upper ridge)
  const int tiers = detailLvl == 0 ? 2 : detailLvl == 1 ? 3 : 4;
  for (int side : {-1, 1}) {
    const float sx = static_cast<float>(side);
    for (int tr = tiers - 1; tr >= 0; --tr) {
      const float frac = static_cast<float>(tr) / std::max(1, tiers - 1);
      const float reach = halfSpan * (1.0F - frac * 0.22F);
      const float baseX = cx + sx * (discR * 1.18F);
      const float baseY = cy - discR * 0.28F + frac * discR * 0.84F;
      std::vector<std::pair<float, float>> arcPts, shPts;
      const int segs = 10;
      for (int s = 0; s <= segs; ++s) {
        const float u = static_cast<float>(s) / segs;
        const float x = baseX + sx * (reach - discR * 1.18F) * u;
        const float arch = -std::sin(u * PI * 0.78F) * discR * (0.44F - frac * 0.16F) +
                           u * u * discR * (0.14F + frac * 0.22F);
        arcPts.push_back({x, baseY + arch});
        shPts.push_back({x + 1.4F, baseY + arch + 2.2F});
      }
      // Sculpted dark feather backing + metallic gold/ivory plumage ridge
      polyline(out, shPts, sw * (tr == 0 ? 1.85F : 1.35F), shadowC, false, true);
      polyline(out, arcPts, sw * (tr == 0 ? 1.75F : 1.25F), bronzeDark, false, true);
      const Color wc = tr == 0 ? gold : (tr == 1 ? withAlpha(ink, 0.88F) : withAlpha(gold, 0.76F));
      polyline(out, arcPts, sw * (tr == 0 ? 1.15F : 0.75F), wc, false, true);
      if (tr == 0) {
        std::vector<std::pair<float, float>> hiPts = arcPts;
        for (auto& pt : hiPts) pt.second -= sw * 0.38F;
        polyline(out, hiPts, sw * 0.34F, hiRim, false, true);
      }
      // Tapered overlapping feather blades along lower tiers
      if (detailLvl >= 1 && tr >= 1) {
        const int feathers = detailLvl == 2 ? 10 : 7;
        for (int f = 1; f <= feathers; ++f) {
          const float u = static_cast<float>(f) / (feathers + 1);
          const float fx = baseX + sx * (reach - discR * 1.18F) * u;
          const float arch = -std::sin(u * PI * 0.78F) * discR * (0.44F - frac * 0.16F) +
                             u * u * discR * (0.14F + frac * 0.22F);
          const float fy = baseY + arch;
          const float flen = discR * (0.38F + 0.26F * u) * (1.0F - frac * 0.18F);
          const float ex = fx + sx * flen * 0.42F, ey = fy + flen;
          pushSeg(out, fx + 1.0F, fy + 1.5F, ex + 1.0F, ey + 1.5F, sw * 0.95F, shadowC, true);
          pushSeg(out, fx, fy, ex, ey, sw * 0.85F, bronzeDark, true);
          pushSeg(out, fx, fy, fx + sx * flen * 0.34F, fy + flen * 0.82F, sw * 0.42F,
                  tr == 1 ? withAlpha(gold, 0.82F) : withAlpha(ink, 0.70F), true);
        }
      }
    }
    // Royal Uraeus (twin cobras flanking the solar disc with sculpted hoods)
    if (detailLvl >= 1) {
      const float ux = cx + sx * discR * 1.38F, uy = cy + discR * 0.22F;
      pushArc(out, ux + 1.0F, uy + 1.5F, discR * 0.56F, sw * 1.15F,
              side < 0 ? PI * 0.76F : -PI * 0.24F, side < 0 ? PI * 1.58F : PI * 0.58F, shadowC, true);
      pushArc(out, ux, uy, discR * 0.56F, sw * 1.05F,
              side < 0 ? PI * 0.76F : -PI * 0.24F, side < 0 ? PI * 1.58F : PI * 0.58F, gold, true);
      pushCircle(out, cx + sx * discR * 1.24F, cy - discR * 0.24F, sw * 0.95F, bronzeDark, 1.0F, gold);
      pushCircle(out, cx + sx * discR * 1.24F - 0.5F, cy - discR * 0.28F, sw * 0.35F, hiRim);
    }
  }
  // Central solar bezel ring (3D sphere cabochon can also be layered under/over)
  pushCircle(out, cx + 1.5F, cy + 2.2F, discR + 1.8F, shadowC);
  pushCircle(out, cx, cy, discR * 1.42F, withAlpha(gold, 0.16F));
  pushCircle(out, cx, cy, discR, accent.mix(gold, 0.55F), sw * 0.65F, gold);
  pushCircle(out, cx - discR * 0.26F, cy - discR * 0.26F, discR * 0.34F, withAlpha(hiRim, 0.55F));
}

void greekMeander(std::vector<ClockWidget::Item>& out, float x0, float x1, float y, float h,
                  float sw, Color c) {
  const float len = x1 - x0;
  if (len < h * 1.5F) {
    pushSeg(out, x0, y, x1, y, sw, c, false);
    return;
  }
  // Framing frieze rails top & bottom for solid architectural weight
  const float railOff = h * 0.68F;
  pushSeg(out, x0, y - railOff, x1, y - railOff, sw * 0.65F, withAlpha(c, 0.55F), false);
  pushSeg(out, x0, y + railOff, x1, y + railOff, sw * 0.65F, withAlpha(c, 0.55F), false);

  const float cell = h * 1.38F;
  const int count = std::max(1, static_cast<int>(std::floor(len / cell)));
  const float totalW = count * cell;
  const float startX = x0 + (len - totalW) * 0.5F;
  const float top = y - h * 0.46F;
  const float bot = y + h * 0.46F;
  const float midY = y;
  for (int i = 0; i < count; ++i) {
    const float cx = startX + i * cell;
    // Classic interlocking Greek key cell
    polyline(out,
             {{cx, bot},
              {cx, top},
              {cx + cell * 0.78F, top},
              {cx + cell * 0.78F, bot - h * 0.24F},
              {cx + cell * 0.32F, bot - h * 0.24F},
              {cx + cell * 0.32F, midY - h * 0.06F},
              {cx + cell * 0.54F, midY - h * 0.06F}},
             sw, c, false, false);
    pushSeg(out, cx + cell * 0.54F, bot, cx + cell, bot, sw, c, false);
  }
}

void laurelArc(std::vector<ClockWidget::Item>& out, float cx, float cy, float rx, float ry,
               float aStart, float aEnd, int leaves, float sw, Color stemC, Color leafC, int detailLvl) {
  const int segs = std::max(14, leaves * 2);
  std::vector<std::pair<float, float>> stem, stemSh;
  stem.reserve(segs + 1);
  stemSh.reserve(segs + 1);
  for (int i = 0; i <= segs; ++i) {
    const float t = static_cast<float>(i) / segs;
    const float a = aStart + (aEnd - aStart) * t;
    const float px = cx + std::sin(a) * rx, py = cy - std::cos(a) * ry;
    stem.push_back({px, py});
    stemSh.push_back({px + 1.5F, py + 2.0F});
  }
  const Color shadowC{0.0F, 0.0F, 0.0F, 0.42F};
  const Color bronzeDark{0.17F, 0.14F, 0.10F, 0.96F};
  const Color gold = leafC.mix(Color{0.88F, 0.78F, 0.54F, 1.0F}, 0.50F);
  const Color hiVein = stemC.mix(Color{0.98F, 0.95F, 0.86F, 1.0F}, 0.72F);

  // Sculpted dark bronze branch with shadow & sunlit edge
  polyline(out, stemSh, sw * 1.35F, shadowC, false, true);
  polyline(out, stem, sw * 1.25F, bronzeDark, false, true);
  polyline(out, stem, sw * 0.60F, withAlpha(gold, 0.88F), false, true);

  const float leafLen = std::min(rx, ry) * (detailLvl >= 2 ? 0.175F : 0.155F);
  for (int i = 1; i < leaves; ++i) {
    const float t = static_cast<float>(i) / leaves;
    const float a = aStart + (aEnd - aStart) * t;
    const float px = cx + std::sin(a) * rx;
    const float py = cy - std::cos(a) * ry;
    float tx = std::cos(a) * rx, ty = std::sin(a) * ry;
    const float tl = std::hypot(tx, ty);
    if (tl > 1e-4F) tx /= tl, ty /= tl;
    const float dir = (aEnd > aStart) ? 1.0F : -1.0F;
    tx *= dir;
    ty *= dir;
    const float nx = -ty, ny = tx;
    const float scale = 0.76F + 0.38F * std::sin(t * PI);
    const float L = leafLen * scale;
    // Sculpted overlapping almond laurel leaves: cast shadow + bronze body + bright upper blade + fine central vein
    for (float sgn : {-1.0F, 1.0F}) {
      const float ux = tx * 0.78F + nx * 0.62F * sgn;
      const float uy = ty * 0.78F + ny * 0.62F * sgn;
      const float bx = px + ux * L * 0.18F, by = py + uy * L * 0.18F;
      const float m1x = px + ux * L * 0.44F, m1y = py + uy * L * 0.44F;
      const float m2x = px + ux * L * 0.68F, m2y = py + uy * L * 0.68F;
      const float tipX = px + ux * L, tipY = py + uy * L;
      // Drop shadow down-right
      pushSeg(out, bx + 1.4F, by + 2.0F, m2x + 1.4F, m2y + 2.0F, sw * 2.15F, shadowC, true);
      // Dark carved bronze leaf silhouette (tapered from stem to belly to sharp tip)
      pushSeg(out, bx, by, m2x, m2y, sw * 2.05F, bronzeDark, true);
      pushSeg(out, m2x, m2y, tipX, tipY, sw * 0.95F, bronzeDark, true);
      // Sunlit gilt leaf blade (slightly brighter on top-left facing leaves)
      const float lit = std::clamp(0.62F - ux * 0.25F - uy * 0.25F, 0.38F, 1.0F);
      const Color bladeC = bronzeDark.mix(gold, lit);
      pushSeg(out, bx, by, m2x, m2y, sw * 1.48F, bladeC, true);
      pushSeg(out, m2x, m2y, tipX, tipY, sw * 0.56F, bladeC, true);
      // Crisp sunlit midrib vein
      pushSeg(out, bx, by, m1x + ux * L * 0.34F, m1y + uy * L * 0.34F, sw * 0.38F, hiVein, true);
    }
    // Sculpted laurel berries with specular highlight dot
    if (detailLvl >= 1 && i % 2 == 0) {
      const float brx = px + (tx * 0.88F + nx * 0.24F) * L * 0.82F;
      const float bry = py + (ty * 0.88F + ny * 0.24F) * L * 0.82F;
      pushCircle(out, brx + 1.0F, bry + 1.4F, sw * 1.15F, shadowC);
      pushCircle(out, brx, bry, sw * 1.10F, bronzeDark, 0.9F, gold);
      pushCircle(out, brx - sw * 0.28F, bry - sw * 0.28F, sw * 0.38F, hiVein);
    }
  }
}

void toriiCrown(std::vector<ClockWidget::Item>& out, float cx, float y0, float spanW, float h,
                float sw, Color ink, Color accent, int detailLvl) {
  const float half = spanW * 0.5F;
  const float tipLift = h * 0.30F;
  // Curved upper kasagi lintel with authentic sori upward sweep at both eaves
  std::vector<std::pair<float, float>> kasagi;
  const int kSegs = 12;
  for (int i = 0; i <= kSegs; ++i) {
    const float u = static_cast<float>(i) / kSegs * 2.0F - 1.0F;  // -1..1
    const float x = cx + u * half;
    const float lift = std::pow(std::abs(u), 2.4F) * tipLift;
    kasagi.push_back({x, y0 + tipLift - lift});
  }
  // Thick black/ink cap + crimson/accent kasagi beam underneath
  polyline(out, kasagi, sw * 1.9F, accent, false, true);
  std::vector<std::pair<float, float>> shimaki = kasagi;
  for (auto& pt : shimaki) pt.second += sw * 1.55F;
  polyline(out, shimaki, sw * 1.05F, withAlpha(ink, 0.90F), false, true);

  // Lower nuki tie-beam extending past the pillars
  const float nukiY = y0 + h * 0.76F;
  pushSeg(out, cx - half * 0.84F, nukiY, cx + half * 0.84F, nukiY, sw * 1.25F, accent, false);
  // Central gakuzuka tablet plaque between kasagi and nuki
  const float tabW = std::max(14.0F, sw * 4.5F), tabH = (nukiY - (y0 + tipLift)) * 0.86F;
  pushRect(out, cx - tabW * 0.5F, y0 + tipLift + 2, tabW, tabH, 1.5F, Color{0.06F, 0.06F, 0.08F, 0.85F},
           sw * 0.7F, accent);
  pushSeg(out, cx, y0 + tipLift + 5, cx, y0 + tipLift + tabH - 3, sw * 0.65F, withAlpha(ink, 0.8F), true);

  // Twin hashira pillars with kusabi wedges and plinth bases
  const float px = half * 0.64F;
  for (float sgn : {-1.0F, 1.0F}) {
    const float x = cx + sgn * px;
    pushSeg(out, x, y0 + tipLift + sw * 0.8F, x, y0 + h, sw * 1.55F, ink, false);
    if (detailLvl >= 1) {
      pushRect(out, x - sw * 1.3F, nukiY - sw * 1.3F, sw * 2.6F, sw * 2.6F, 0.5F, accent);
      pushRect(out, x - sw * 1.5F, y0 + h - sw * 1.4F, sw * 3.0F, sw * 1.8F, 0.5F, withAlpha(ink, 0.85F));
    }
  }
}

void taegeuk(std::vector<ClockWidget::Item>& out, float cx, float cy, float r, float sw,
             Color ink, Color accent) {
  // Authentic filled Taegeuk disc: dual interlocking Yang (accent) & Yin (ink) halves
  pushCircle(out, cx, cy, r, Color{0.06F, 0.06F, 0.09F, 0.90F}, sw * 0.95F, withAlpha(ink, 0.88F));
  // Thick sweeping semicircles forming the upper Yang and lower Yin bodies
  pushArc(out, cx, cy, r * 0.50F, r * 0.92F, -PI * 0.50F, PI * 0.50F, withAlpha(accent, 0.92F), false);
  pushArc(out, cx, cy, r * 0.50F, r * 0.92F, PI * 0.50F, PI * 1.50F, withAlpha(ink, 0.82F), false);
  // Interlocking S-curve lobes
  pushCircle(out, cx - r * 0.45F, cy, r * 0.45F, withAlpha(accent, 0.92F));
  pushCircle(out, cx + r * 0.45F, cy, r * 0.45F, withAlpha(ink, 0.82F));
  // Clean outer ring crispness
  pushCircle(out, cx, cy, r, Color{0, 0, 0, 0}, sw * 0.85F, withAlpha(ink, 0.92F));
}

void chineseCorner(std::vector<ClockWidget::Item>& out, float x, float y, float dx, float dy,
                   float size, float sw, Color c, int detailLvl) {
  // Subtle lacquered corner inlay backing
  const float s1 = size * 0.56F;
  const float s2 = size * 0.28F;
  pushRect(out, dx > 0 ? x : x - s1, dy > 0 ? y : y - s1, s1, s1, 1.5F, withAlpha(c, 0.14F));
  // Outer stepped L-bracket (bold imperial frame)
  polyline(out,
           {{x + dx * size, y},
            {x, y},
            {x, y + dy * size}},
           sw * 1.15F, c, false, false);
  // Inner stepped huiwen (cloud-key fret)
  if (detailLvl >= 1) {
    polyline(out,
             {{x + dx * size, y + dy * s2},
              {x + dx * s2, y + dy * s2},
              {x + dx * s2, y + dy * size}},
             sw * 0.88F, c, false, false);
    pushRect(out, dx > 0 ? x + s2 * 0.25F : x - s2 * 0.75F, dy > 0 ? y + s2 * 0.25F : y - s2 * 0.75F,
             s2 * 0.5F, s2 * 0.5F, 0.5F, c);
  }
  if (detailLvl >= 2) {
    polyline(out,
             {{x + dx * s1, y + dy * s1},
              {x + dx * s1, y + dy * s2},
              {x + dx * s2, y + dy * s2},
              {x + dx * s2, y + dy * s1},
              {x + dx * (s1 * 0.72F), y + dy * s1}},
             sw * 0.78F, c, false, false);
  }
}

void gothicArch(std::vector<ClockWidget::Item>& out, float x0, float x1, float baseY, float apexY,
                float sw, Color c) {
  const float W = x1 - x0;
  const float H = baseY - apexY;
  if (W <= 1 || H <= 1) return;
  const float cx = (x0 + x1) * 0.5F;
  const int steps = 16;
  std::vector<std::pair<float, float>> leftPts, rightPts;
  leftPts.reserve(steps + 1);
  rightPts.reserve(steps + 1);
  for (int i = 0; i <= steps; ++i) {
    const float t = static_cast<float>(i) / steps;
    const float lx = x0 + (cx - x0) * (1.0F - std::pow(1.0F - t, 1.55F));
    const float rx = x1 - (x1 - cx) * (1.0F - std::pow(1.0F - t, 1.55F));
    const float y = baseY - H * std::sin(t * (PI * 0.5F));
    leftPts.push_back({lx, y});
    rightPts.push_back({rx, y});
  }
  // Subtle glow molding behind the arch + crisp ogive rib
  polyline(out, leftPts, sw * 1.9F, withAlpha(c, 0.20F), false, true);
  polyline(out, rightPts, sw * 1.9F, withAlpha(c, 0.20F), false, true);
  polyline(out, leftPts, sw, c, false, true);
  polyline(out, rightPts, sw, c, false, true);
  // Crown finial cross/fleuron at the apex
  pushSeg(out, cx, apexY - sw * 3.8F, cx, apexY + sw * 0.8F, sw * 0.9F, c, true);
  pushSeg(out, cx - sw * 2.2F, apexY - sw * 2.2F, cx + sw * 2.2F, apexY - sw * 2.2F, sw * 0.8F, c, true);
}

void roseWindow(std::vector<ClockWidget::Item>& out, float cx, float cy, float r, float sw,
                Color ink, Color accent, int detailLvl) {
  // Stained-glass dark backing disc with luminous accent tint
  pushCircle(out, cx, cy, r, Color{0.05F, 0.05F, 0.09F, 0.76F}, sw * 1.15F, ink);
  pushCircle(out, cx, cy, r * 0.86F, withAlpha(accent, 0.14F), sw * 0.75F, withAlpha(accent, 0.72F));
  pushCircle(out, cx, cy, r * 0.32F, withAlpha(accent, 0.24F), sw * 0.85F, accent);
  pushCircle(out, cx, cy, r * 0.13F, ink);
  const int spokes = detailLvl >= 1 ? 8 : 4;
  for (int i = 0; i < spokes; ++i) {
    const float a = static_cast<float>(i) * (2.0F * PI / spokes);
    const float dx = std::sin(a), dy = -std::cos(a);
    pushSeg(out, cx + dx * r * 0.32F, cy + dy * r * 0.32F, cx + dx * r * 0.94F, cy + dy * r * 0.94F,
            sw * 0.75F, withAlpha(ink, 0.85F), false);
    // Quatrefoil / petal circles between spokes
    pushCircle(out, cx + dx * r * 0.64F, cy + dy * r * 0.64F, r * 0.14F, withAlpha(accent, 0.22F), sw * 0.65F,
               withAlpha(accent, 0.92F));
  }
}

}  // namespace clock_art

// ── Cultural ornaments around any ClockWidget::Scene ────────────────────────

namespace {

// Draws a compact Korean trigram (3 parallel bars; `brokenMask` bit i = 1 -> split bar)
void pushTrigram(std::vector<ClockWidget::Item>& out, float cx, float cy, float w, float gap,
                 float sw, Color c, int brokenMask) {
  const float hw = w * 0.5F;
  const float split = w * 0.14F;
  for (int i = 0; i < 3; ++i) {
    const float y = cy + (i - 1) * gap;
    if ((brokenMask >> i) & 1) {
      pushSeg(out, cx - hw, y, cx - split, y, sw, c, false);
      pushSeg(out, cx + split, y, cx + hw, y, sw, c, false);
    } else {
      pushSeg(out, cx - hw, y, cx + hw, y, sw, c, false);
    }
  }
}

// Draws a compact Egyptian lotus bud pointing along (dx, dy)
void pushLotus(std::vector<ClockWidget::Item>& out, float x, float y, float dx, float dy,
               float sz, float sw, Color ink, Color accent) {
  const float len = std::hypot(dx, dy);
  const float ux = len > 1e-4F ? dx / len : 0.0F;
  const float uy = len > 1e-4F ? dy / len : -1.0F;
  const float px = -uy, py = ux;
  // Central petal
  pushSeg(out, x, y, x + ux * sz, y + uy * sz, sw * 1.1F, accent, true);
  // Left & right flared petals
  pushSeg(out, x, y, x + (ux * 0.78F + px * 0.55F) * sz * 0.9F, y + (uy * 0.78F + py * 0.55F) * sz * 0.9F, sw * 0.9F, ink, true);
  pushSeg(out, x, y, x + (ux * 0.78F - px * 0.55F) * sz * 0.9F, y + (uy * 0.78F - py * 0.55F) * sz * 0.9F, sw * 0.9F, ink, true);
  // Base calyx bar
  pushSeg(out, x - px * sz * 0.28F, y - py * sz * 0.28F, x + px * sz * 0.28F, y + py * sz * 0.28F, sw * 0.95F, accent, true);
}

// Draws a compact Egyptian Ankh centered at (cx, cy) with height h
void pushAnkh(std::vector<ClockWidget::Item>& out, float cx, float cy, float h, float sw, Color c) {
  const float loopR = h * 0.22F;
  pushCircle(out, cx, cy - h * 0.28F, loopR, Color{0, 0, 0, 0}, sw, c);
  pushSeg(out, cx, cy - h * 0.06F, cx, cy + h * 0.48F, sw, c, true);
  pushSeg(out, cx - h * 0.34F, cy + h * 0.06F, cx + h * 0.34F, cy + h * 0.06F, sw, c, true);
}

// Draws a compact Greek key L-corner at (x, y) pointing inward by (dx, dy)
void pushGreekCorner(std::vector<ClockWidget::Item>& out, float x, float y, float dx, float dy,
                     float sz, float sw, Color c, int lvl) {
  clock_art::polyline(out,
                      {{x + dx * sz, y},
                       {x, y},
                       {x, y + dy * sz}},
                      sw * 1.05F, c, false, false);
  const float a = sz * 0.36F, b = sz * 0.68F;
  if (lvl >= 1) {
    clock_art::polyline(out,
                        {{x + dx * sz, y + dy * a},
                         {x + dx * a, y + dy * a},
                         {x + dx * a, y + dy * sz}},
                        sw * 0.85F, c, false, false);
  }
  if (lvl >= 2) {
    clock_art::polyline(out,
                        {{x + dx * b, y + dy * a},
                         {x + dx * b, y + dy * b},
                         {x + dx * a, y + dy * b}},
                        sw * 0.75F, c, false, false);
  }
}

// Draws a compact horizontal laurel spray centered at (cx, cy) spanning spanW
void pushLaurelSpray(std::vector<ClockWidget::Item>& out, float cx, float cy, float spanW, float h,
                     float sw, Color stemC, Color leafC, int lvl, bool archUp) {
  const float half = spanW * 0.5F;
  const int pairs = lvl == 0 ? 3 : lvl == 1 ? 5 : 7;
  const float dirY = archUp ? -1.0F : 1.0F;
  // Central medallion / keystone
  if (archUp) pushDiamond(out, cx, cy + dirY * h * 0.25F, h * 0.45F, h * 0.36F, sw, leafC);
  else pushCircle(out, cx, cy, h * 0.26F, leafC);
  for (int side : {-1, 1}) {
    const float sx = static_cast<float>(side);
    std::vector<std::pair<float, float>> stem;
    for (int i = 0; i <= pairs; ++i) {
      const float t = static_cast<float>(i) / pairs;
      const float px = cx + sx * (h * 0.45F + t * (half - h * 0.45F));
      const float py = cy + dirY * std::sin(t * PI * 0.72F) * h * 0.32F;
      stem.push_back({px, py});
    }
    clock_art::polyline(out, stem, sw * 0.85F, stemC, false, true);
    for (int i = 1; i <= pairs; ++i) {
      const float t = static_cast<float>(i) / pairs;
      const float px = stem[i].first;
      const float py = stem[i].second;
      const float L = h * (0.48F - t * 0.14F);
      pushSeg(out, px, py, px + sx * L * 0.65F, py - L * 0.65F, sw * 1.1F, leafC, true);
      pushSeg(out, px, py, px + sx * L * 0.65F, py + L * 0.65F, sw * 1.1F, leafC, true);
    }
  }
}

// Draws a compact Chinese knot + cloud scrolls centered at (cx, cy)
void pushChineseMotif(std::vector<ClockWidget::Item>& out, float cx, float cy, float spanW, float h,
                      float sw, Color ink, Color accent, int lvl) {
  const float half = spanW * 0.5F;
  // Central pan-chang diamond knot
  pushDiamond(out, cx, cy, h * 0.75F, h * 0.42F, sw * 1.05F, accent);
  if (lvl >= 1) pushDiamond(out, cx, cy, h * 0.36F, h * 0.20F, sw * 0.8F, ink);
  // Flanking horizontal bars + cloud curls
  const float gap = h * 0.95F;
  if (half > gap + h * 0.4F) {
    for (int side : {-1, 1}) {
      const float sx = static_cast<float>(side);
      const float x0 = cx + sx * gap;
      const float x1 = cx + sx * half;
      pushSeg(out, x0, cy, x1, cy, sw * 0.9F, ink, false);
      // Stepped huiwen end hook
      pushSeg(out, x1, cy, x1, cy - h * 0.28F, sw * 0.85F, accent, false);
      pushSeg(out, x1, cy - h * 0.28F, x1 - sx * h * 0.28F, cy - h * 0.28F, sw * 0.85F, accent, false);
      if (lvl >= 1) {
        // Cloud scroll arc
        pushArc(out, x0 + sx * h * 0.45F, cy, h * 0.32F, sw * 0.8F, -PI * 0.5F, PI * 0.5F, accent, true);
      }
      if (lvl >= 2) {
        pushArc(out, x0 + sx * h * 1.15F, cy, h * 0.26F, sw * 0.72F, PI * 0.5F, PI * 1.5F, ink, true);
      }
    }
  }
}

// Draws a compact Islamic rub el hizb + crescent/filigree centered at (cx, cy)
void pushIslamicMotif(std::vector<ClockWidget::Item>& out, float cx, float cy, float spanW, float h,
                      float sw, Color ink, Color accent, int lvl, bool isTop) {
  const float r = h * (lvl == 0 ? 0.42F : lvl == 1 ? 0.54F : 0.62F);
  clock_art::rubElHizb(out, cx, cy, r, sw * 0.9F, accent, lvl >= 1, ink);
  const float half = spanW * 0.5F;
  const float gap = r * 1.45F;
  if (half > gap + h * 0.35F) {
    for (int side : {-1, 1}) {
      const float sx = static_cast<float>(side);
      const float x0 = cx + sx * gap;
      const float x1 = cx + sx * half;
      pushSeg(out, x0, cy, x1, cy, sw * 0.85F, ink, true);
      pushDiamond(out, x1, cy, h * 0.22F, h * 0.22F, sw * 0.8F, accent);
      if (lvl >= 1) {
        const float mid = (x0 + x1) * 0.5F;
        pushDiamond(out, mid, cy, h * 0.26F, h * 0.18F, sw * 0.78F, accent);
      }
      if (lvl >= 2) {
        // Delicate crescent arc flanking the central star
        const float cr = h * 0.30F;
        pushArc(out, cx + sx * (r + cr * 0.9F), cy, cr, sw * 0.78F,
                side < 0 ? (isTop ? PI * 0.2F : PI * 0.9F) : (isTop ? -PI * 0.9F : -PI * 0.2F),
                side < 0 ? (isTop ? PI * 1.1F : PI * 1.8F) : (isTop ? 0.0F : PI * 0.7F), accent, true);
      }
    }
  }
}

void drawCornersOrnament(std::vector<ClockWidget::Item>& art, const std::string& style, int lvl,
                         float W, float H, float u, float sw, Color ink, Color accent) {
  const Color inkSoft = withAlpha(ink, 0.76F);
  const Color inkFaint = withAlpha(ink, 0.42F);
  const float m = sw * 1.6F;
  const float cs = u * (lvl == 0 ? 0.95F : lvl == 1 ? 1.35F : 1.7F);

  if (style == "chinese") {
    clock_art::chineseCorner(art, m, m, 1, 1, cs, sw * 1.15F, accent, lvl);
    clock_art::chineseCorner(art, W - m, m, -1, 1, cs, sw * 1.15F, accent, lvl);
    clock_art::chineseCorner(art, m, H - m, 1, -1, cs, sw * 1.15F, accent, lvl);
    clock_art::chineseCorner(art, W - m, H - m, -1, -1, cs, sw * 1.15F, accent, lvl);
    if (lvl >= 1) {
      // Iconic small red/accent imperial seal tucked near top-right corner
      const float s = u * 0.56F;
      const float sx = W - m - cs * 0.35F - s, sy = m + cs * 0.32F;
      pushRect(art, sx, sy, s, s, 1.8F, withAlpha(accent, 0.24F), sw * 0.85F, accent);
      pushSeg(art, sx + s * 0.25F, sy + s * 0.5F, sx + s * 0.75F, sy + s * 0.5F, sw * 0.65F, accent, false);
      pushSeg(art, sx + s * 0.5F, sy + s * 0.25F, sx + s * 0.5F, sy + s * 0.75F, sw * 0.65F, accent, false);
    }
  } else if (style == "japanese") {
    // Shoji corner brackets + delicate seigaiha corner fan arcs
    for (int sx : {-1, 1}) {
      for (int sy : {-1, 1}) {
        const float kx = sx < 0 ? m : W - m;
        const float ky = sy < 0 ? m : H - m;
        const float dx = static_cast<float>(-sx), dy = static_cast<float>(-sy);
        clock_art::polyline(art, {{kx + dx * cs, ky}, {kx, ky}, {kx, ky + dy * cs}}, sw * 1.05F, inkSoft, false, false);
        // Corner quarter-wave arc (seigaiha fan)
        const float a0 = (sx < 0 && sy < 0) ? PI * 0.5F : (sx > 0 && sy < 0) ? PI : (sx > 0 && sy > 0) ? PI * 1.5F : 0.0F;
        pushArc(art, kx, ky, cs * 0.55F, sw * 0.85F, a0, a0 + PI * 0.5F, accent, false);
        if (lvl >= 1) pushArc(art, kx, ky, cs * 0.32F, sw * 0.7F, a0, a0 + PI * 0.5F, inkFaint, false);
        if (lvl >= 2) pushCircle(art, kx + dx * cs * 0.2F, ky + dy * cs * 0.2F, sw * 1.1F, accent);
      }
    }
  } else if (style == "korean") {
    // Hanok extended joinery corners + the 4 iconic Taegeukgi trigrams (geon, ri, gam, gon)
    const int masks[4] = {0b000, 0b010, 0b101, 0b111};
    int idx = 0;
    const float ext = u * 0.28F;
    for (int sy : {-1, 1}) {
      for (int sx : {-1, 1}) {
        const float kx = sx < 0 ? m + ext : W - m - ext;
        const float ky = sy < 0 ? m + ext : H - m - ext;
        const float dx = static_cast<float>(-sx), dy = static_cast<float>(-sy);
        pushSeg(art, kx - dx * ext, ky, kx + dx * cs * 0.9F, ky, sw * 1.1F, accent, false);
        pushSeg(art, kx, ky - dy * ext, kx, ky + dy * cs * 0.9F, sw * 1.1F, accent, false);
        if (lvl >= 1) {
          pushTrigram(art, kx + dx * cs * 0.48F, ky + dy * cs * 0.48F, u * 0.56F, u * 0.18F,
                      sw * 0.85F, lvl >= 2 ? accent : inkSoft, masks[idx]);
        }
        ++idx;
      }
    }
  } else if (style == "medieval") {
    // Gothic spear-point heraldic corners with diamonds & rivets
    for (int sx : {-1, 1}) {
      for (int sy : {-1, 1}) {
        const float kx = sx < 0 ? m : W - m;
        const float ky = sy < 0 ? m : H - m;
        const float dx = static_cast<float>(-sx), dy = static_cast<float>(-sy);
        clock_art::polyline(art, {{kx + dx * cs, ky}, {kx, ky}, {kx, ky + dy * cs}}, sw * 1.15F, inkSoft, false, false);
        pushDiamond(art, kx + dx * u * 0.22F, ky + dy * u * 0.22F, u * 0.22F, u * 0.22F, sw * 0.9F, accent);
        if (lvl >= 1) {
          // Spear tips at bracket ends
          pushDiamond(art, kx + dx * cs, ky, u * 0.18F, u * 0.12F, sw * 0.75F, accent);
          pushDiamond(art, kx, ky + dy * cs, u * 0.12F, u * 0.18F, sw * 0.75F, accent);
        }
        if (lvl >= 2) {
          pushSeg(art, kx + dx * cs * 0.55F, ky + dy * u * 0.24F, kx + dx * u * 0.24F, ky + dy * cs * 0.55F,
                  sw * 0.75F, inkFaint, true);
        }
      }
    }
  } else if (style == "islamic") {
    // Iconic 8-pointed rub el hizb stars at all 4 corners
    const float sr = u * (lvl == 0 ? 0.48F : lvl == 1 ? 0.62F : 0.74F);
    const float inset = m + sr;
    for (float sx : {inset, W - inset}) {
      for (float sy : {inset, H - inset}) {
        clock_art::rubElHizb(art, sx, sy, sr, sw * 0.85F, accent, lvl >= 1, inkSoft);
        if (lvl >= 2) {
          const float dx = sx < W * 0.5F ? 1.0F : -1.0F;
          const float dy = sy < H * 0.5F ? 1.0F : -1.0F;
          pushSeg(art, sx + dx * sr * 1.15F, sy, sx + dx * sr * 1.75F, sy, sw * 0.75F, inkFaint, true);
          pushSeg(art, sx, sy + dy * sr * 1.15F, sx, sy + dy * sr * 1.75F, sw * 0.75F, inkFaint, true);
        }
      }
    }
  } else if (style == "egyptian") {
    // Stylized lotus buds blooming inward from stepped temple corners
    for (int sx : {-1, 1}) {
      for (int sy : {-1, 1}) {
        const float kx = sx < 0 ? m : W - m;
        const float ky = sy < 0 ? m : H - m;
        const float dx = static_cast<float>(-sx), dy = static_cast<float>(-sy);
        clock_art::polyline(art, {{kx + dx * cs * 0.85F, ky}, {kx, ky}, {kx, ky + dy * cs * 0.85F}},
                            sw * 1.15F, inkSoft, false, false);
        pushLotus(art, kx + dx * u * 0.18F, ky + dy * u * 0.18F, dx, dy, u * (lvl == 0 ? 0.55F : 0.75F),
                  sw * 0.9F, inkSoft, accent);
        if (lvl >= 2) {
          pushCircle(art, kx + dx * cs * 0.85F, ky, sw * 1.1F, accent);
          pushCircle(art, kx, ky + dy * cs * 0.85F, sw * 1.1F, accent);
        }
      }
    }
  } else if (style == "greek") {
    // Crisp Greek key L-corners
    pushGreekCorner(art, m, m, 1, 1, cs, sw, accent, lvl);
    pushGreekCorner(art, W - m, m, -1, 1, cs, sw, accent, lvl);
    pushGreekCorner(art, m, H - m, 1, -1, cs, sw, accent, lvl);
    pushGreekCorner(art, W - m, H - m, -1, -1, cs, sw, accent, lvl);
  } else if (style == "roman") {
    // Curved laurel sprigs gently embracing the 4 corners
    const float r = cs * 0.95F;
    const int leaves = lvl == 0 ? 3 : lvl == 1 ? 4 : 5;
    clock_art::laurelArc(art, m + r, m + r, r, r, PI * 1.52F, PI * 1.98F, leaves, sw * 0.85F, inkSoft, accent, lvl);
    clock_art::laurelArc(art, W - m - r, m + r, r, r, PI * 0.48F, PI * 0.02F, leaves, sw * 0.85F, inkSoft, accent, lvl);
    clock_art::laurelArc(art, m + r, H - m - r, r, r, PI * 1.48F, PI * 1.02F, leaves, sw * 0.85F, inkSoft, accent, lvl);
    clock_art::laurelArc(art, W - m - r, H - m - r, r, r, PI * 0.52F, PI * 0.98F, leaves, sw * 0.85F, inkSoft, accent, lvl);
  }
}

void drawTopOrBottomOrnament(std::vector<ClockWidget::Item>& art, const std::string& style, int lvl,
                             float W, float yCenter, float bandH, float u, float sw,
                             Color ink, Color accent, bool isTop) {
  const Color inkSoft = withAlpha(ink, 0.78F);
  const Color inkFaint = withAlpha(ink, 0.42F);
  const float cx = W * 0.5F;
  const float spanW = std::min(W * 0.76F, std::max(u * 5.2F, W - u * 1.6F));

  if (style == "chinese") {
    pushChineseMotif(art, cx, yCenter, spanW, bandH * 0.72F, sw, inkSoft, accent, lvl);
  } else if (style == "japanese") {
    if (isTop) {
      const float th = bandH * 0.82F;
      clock_art::toriiCrown(art, cx, yCenter - th * 0.5F, std::min(spanW, u * 6.5F), th, sw * 0.95F, inkSoft, accent, lvl);
      if (lvl >= 1) pushCircle(art, cx, yCenter + th * 0.04F, u * 0.24F, withAlpha(accent, 0.26F), sw * 0.8F, accent);
    } else {
      // Seigaiha waves centered below
      const int n = lvl == 0 ? 3 : lvl == 1 ? 5 : 7;
      const float wr = u * 0.48F;
      const float step = wr * 1.65F;
      const float sx = cx - (n - 1) * step * 0.5F;
      const float wy = yCenter + wr * 0.42F;
      for (int i = 0; i < n; ++i) {
        pushArc(art, sx + i * step, wy, wr, sw * 0.85F, -PI * 0.46F, PI * 0.46F, inkSoft, false);
        if (lvl >= 1) pushArc(art, sx + i * step, wy, wr * 0.56F, sw * 0.7F, -PI * 0.46F, PI * 0.46F, accent, false);
      }
    }
  } else if (style == "korean") {
    if (isTop) {
      const float r = u * (lvl == 0 ? 0.46F : lvl == 1 ? 0.58F : 0.66F);
      clock_art::taegeuk(art, cx, yCenter, r, sw * 0.85F, inkSoft, accent);
      if (lvl >= 1) {
        pushTrigram(art, cx - r * 2.1F, yCenter, u * 0.64F, u * 0.19F, sw * 0.85F, accent, 0b000);
        pushTrigram(art, cx + r * 2.1F, yCenter, u * 0.64F, u * 0.19F, sw * 0.85F, accent, 0b111);
      }
      if (lvl >= 2 && spanW * 0.5F > r * 3.0F + sw) {
        pushSeg(art, cx - spanW * 0.5F, yCenter, cx - r * 3.0F, yCenter, sw * 0.8F, inkFaint, true);
        pushSeg(art, cx + r * 3.0F, yCenter, cx + spanW * 0.5F, yCenter, sw * 0.8F, inkFaint, true);
      }
    } else {
      // Balanced hanok eave bar + flanking trigrams
      const float hw = spanW * 0.42F;
      pushSeg(art, cx - hw, yCenter, cx + hw, yCenter, sw * 1.05F, inkSoft, true);
      pushSeg(art, cx - hw * 0.35F, yCenter, cx + hw * 0.35F, yCenter, sw * 1.45F, accent, true);
      // Upturned cheoma eave tips
      pushSeg(art, cx - hw, yCenter, cx - hw - u * 0.32F, yCenter - u * 0.24F, sw * 1.0F, accent, true);
      pushSeg(art, cx + hw, yCenter, cx + hw + u * 0.32F, yCenter - u * 0.24F, sw * 1.0F, accent, true);
      if (lvl >= 1) {
        pushTrigram(art, cx - hw * 0.68F, yCenter - u * 0.02F, u * 0.48F, u * 0.16F, sw * 0.75F, inkSoft, 0b010);
        pushTrigram(art, cx + hw * 0.68F, yCenter - u * 0.02F, u * 0.48F, u * 0.16F, sw * 0.75F, inkSoft, 0b101);
      }
    }
  } else if (style == "medieval") {
    if (isTop) {
      const float r = u * (lvl == 0 ? 0.46F : lvl == 1 ? 0.60F : 0.70F);
      clock_art::roseWindow(art, cx, yCenter, r, sw * 0.82F, inkSoft, accent, lvl);
      // Flanking gothic lance shafts with diamond tips
      const float hw = spanW * 0.48F;
      if (hw > r * 1.8F) {
        for (int side : {-1, 1}) {
          const float sx = static_cast<float>(side);
          pushSeg(art, cx + sx * (r * 1.35F), yCenter, cx + sx * hw, yCenter, sw * 0.9F, inkSoft, false);
          pushDiamond(art, cx + sx * hw, yCenter, u * 0.24F, u * 0.16F, sw * 0.85F, accent);
        }
      }
    } else {
      // Medieval manuscript heraldic divider
      pushDiamond(art, cx, yCenter, u * 0.46F, u * 0.30F, sw * 1.05F, accent);
      const float hw = spanW * 0.44F;
      pushSeg(art, cx - hw, yCenter, cx - u * 0.56F, yCenter, sw * 0.95F, inkSoft, true);
      pushSeg(art, cx + u * 0.56F, yCenter, cx + hw, yCenter, sw * 0.95F, inkSoft, true);
      if (lvl >= 1) {
        pushCircle(art, cx, yCenter, u * 0.11F, accent);
        pushDiamond(art, cx - hw, yCenter, u * 0.20F, u * 0.14F, sw * 0.8F, accent);
        pushDiamond(art, cx + hw, yCenter, u * 0.20F, u * 0.14F, sw * 0.8F, accent);
      }
    }
  } else if (style == "islamic") {
    pushIslamicMotif(art, cx, yCenter, spanW, bandH * 0.78F, sw, inkSoft, accent, lvl, isTop);
  } else if (style == "egyptian") {
    if (isTop) {
      clock_art::wingedSun(art, cx, yCenter, spanW, u * (lvl == 0 ? 0.34F : 0.44F), accent, inkSoft, lvl);
    } else {
      // Iconic Ankh flanked by stepped temple bars & lotus buds
      pushAnkh(art, cx, yCenter, bandH * 0.72F, sw * 0.95F, accent);
      const float hw = spanW * 0.44F;
      pushSeg(art, cx - hw, yCenter, cx - u * 0.62F, yCenter, sw * 1.0F, inkSoft, false);
      pushSeg(art, cx + u * 0.62F, yCenter, cx + hw, yCenter, sw * 1.0F, inkSoft, false);
      if (lvl >= 1) {
        pushLotus(art, cx - hw, yCenter, -1, 0, u * 0.55F, sw * 0.85F, inkSoft, accent);
        pushLotus(art, cx + hw, yCenter, 1, 0, u * 0.55F, sw * 0.85F, inkSoft, accent);
      }
    }
  } else if (style == "greek") {
    if (isTop) {
      const float pedH = bandH * (lvl == 0 ? 0.65F : 0.52F);
      const float entY = yCenter + (lvl >= 1 ? 0.0F : pedH * 0.45F);
      const float hw = std::min(spanW * 0.5F, u * 6.5F);
      clock_art::polyline(art, {{cx - hw, entY}, {cx, entY - pedH}, {cx + hw, entY}}, sw * 1.1F, inkSoft, true, false);
      pushCircle(art, cx, entY - pedH * 0.42F, u * 0.20F, accent);
      if (lvl >= 1) {
        clock_art::greekMeander(art, cx - hw * 0.92F, cx + hw * 0.92F, entY + u * 0.36F, u * 0.38F, sw * 0.75F, accent);
      }
    } else {
      const float mh = u * (lvl == 0 ? 0.34F : 0.44F);
      clock_art::greekMeander(art, cx - spanW * 0.48F, cx + spanW * 0.48F, yCenter, mh, sw * 0.82F, accent);
      if (lvl >= 2) {
        pushSeg(art, cx - spanW * 0.5F, yCenter + mh * 0.72F, cx + spanW * 0.5F, yCenter + mh * 0.72F,
                sw * 0.8F, inkFaint, false);
      }
    }
  } else if (style == "roman") {
    pushLaurelSpray(art, cx, yCenter, spanW, bandH * 0.68F, sw, inkSoft, accent, lvl, isTop);
  }
}

}  // namespace

void applyClockOrnament(ClockWidget::Scene& sc, const std::string& style, const std::string& detail,
                        Color ink, Color accent, const std::string& layout,
                        float scale, float thickness) {
  if (style.empty() || style == "none" || sc.w <= 0 || sc.h <= 0 || sc.items.empty()) return;
  if (!isCulturalClockFace(style)) return;

  // Trim any internal empty padding of the underlying face (e.g. goodnight's fixed
  // W0/H0 card when rules or elements are hidden) so ornaments sit tightly and
  // symmetrically around the actual visible clock content.
  float minX = std::numeric_limits<float>::max();
  float minY = std::numeric_limits<float>::max();
  float maxX = std::numeric_limits<float>::lowest();
  float maxY = std::numeric_limits<float>::lowest();
  for (const auto& it : sc.items) {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    switch (it.kind) {
      case ClockWidget::Item::Text: {
        if (it.text.empty()) continue;
        // Measure digits as '8' so seconds ticking (01 vs 08) never jitters the ornament frame width
        std::string sample = it.text;
        for (char& ch : sample)
          if (ch >= '0' && ch <= '9') ch = '8';
        const TextRenderer::Ink ti = TextRenderer::measureInk(sample, it.style);
        const float cy = it.y + ti.boxH * 0.5F;
        const float ta = cy + (it.y + ti.y - cy) * it.sy;
        const float tb = cy + (it.y + ti.y + ti.h - cy) * it.sy;
        x0 = it.x + ti.x;
        x1 = it.x + ti.x + ti.w;
        y0 = std::min(ta, tb);
        y1 = std::max(ta, tb);
        break;
      }
      case ClockWidget::Item::Rect: {
        const float hs = it.strokeW * 0.5F;
        x0 = it.x - hs;
        y0 = it.y - hs;
        x1 = it.x + it.w + hs;
        y1 = it.y + it.h + hs;
        break;
      }
      case ClockWidget::Item::Circle: {
        const float r = it.r + it.strokeW * 0.5F;
        x0 = it.x - r;
        y0 = it.y - r;
        x1 = it.x + r;
        y1 = it.y + r;
        break;
      }
      case ClockWidget::Item::Segment: {
        const float hw = it.w * 0.5F;
        x0 = std::min(it.x, it.x2) - hw;
        y0 = std::min(it.y, it.y2) - hw;
        x1 = std::max(it.x, it.x2) + hw;
        y1 = std::max(it.y, it.y2) + hw;
        break;
      }
      case ClockWidget::Item::Arc: {
        const float r = it.r + it.w * 0.5F;
        x0 = it.x - r;
        y0 = it.y - r;
        x1 = it.x + r;
        y1 = it.y + r;
        break;
      }
    }
    minX = std::min(minX, x0);
    minY = std::min(minY, y0);
    maxX = std::max(maxX, x1);
    maxY = std::max(maxY, y1);
  }
  if (maxX > minX && maxY > minY) {
    for (auto& it : sc.items) {
      it.x -= minX;
      it.y -= minY;
      if (it.kind == ClockWidget::Item::Segment) {
        it.x2 -= minX;
        it.y2 -= minY;
      }
    }
    sc.w = maxX - minX;
    sc.h = maxY - minY;
  }

  const int lvl = detailLevel(detail);
  const float minDim = std::min(sc.w, sc.h);
  const float scaleClamped = std::clamp(scale, 0.5F, 2.5F);
  const float thickClamped = std::clamp(thickness, 0.5F, 2.5F);
  const float u = std::clamp(minDim * 0.095F, 10.0F, 34.0F) * scaleClamped;
  const float sw = std::clamp(std::clamp(minDim * 0.095F, 10.0F, 34.0F) * 0.12F, 1.5F, 3.8F) * thickClamped;

  if (layout == "corners" || layout == "top_bottom" || layout == "top" || layout == "bottom") {
    const bool isCorners = (layout == "corners");
    const bool hasTop = (layout == "top" || layout == "top_bottom");
    const bool hasBot = (layout == "bottom" || layout == "top_bottom");
    const float padX = isCorners ? u * (lvl == 0 ? 1.05F : lvl == 1 ? 1.45F : 1.85F) : u * 0.45F;
    const float topBand = u * (lvl == 0 ? 1.35F : lvl == 1 ? 1.95F : 2.35F);
    const float botBand = u * (lvl == 0 ? 1.25F : lvl == 1 ? 1.75F : 2.15F);
    const float padTop = isCorners ? u * (lvl == 0 ? 0.95F : lvl == 1 ? 1.30F : 1.65F) : (hasTop ? topBand + u * 0.35F : u * 0.2F);
    const float padBot = isCorners ? u * (lvl == 0 ? 0.95F : lvl == 1 ? 1.30F : 1.65F) : (hasBot ? botBand + u * 0.35F : u * 0.2F);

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
    if (isCorners) {
      drawCornersOrnament(art, style, lvl, W, H, u, sw, ink, accent);
    } else {
      if (hasTop) drawTopOrBottomOrnament(art, style, lvl, W, topBand * 0.52F, topBand, u, sw, ink, accent, true);
      if (hasBot) drawTopOrBottomOrnament(art, style, lvl, W, H - botBand * 0.52F, botBand, u, sw, ink, accent, false);
    }
    sc.items.insert(sc.items.begin(), std::make_move_iterator(art.begin()), std::make_move_iterator(art.end()));
    return;
  }

  // Default: full ornamental frame ("frame")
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

  // Subtle culturally-tinted translucent architectural backing behind full frames
  // so every cultural frame reads with real depth on bright or busy wallpapers.
  Color backing{0.055F, 0.055F, 0.072F, 0.64F};
  if (style == "chinese") backing = Color{0.080F, 0.042F, 0.048F, 0.68F};
  else if (style == "japanese") backing = Color{0.052F, 0.054F, 0.072F, 0.66F};
  else if (style == "korean") backing = Color{0.052F, 0.058F, 0.078F, 0.66F};
  else if (style == "medieval") backing = Color{0.050F, 0.046F, 0.080F, 0.68F};
  else if (style == "islamic") backing = Color{0.045F, 0.055F, 0.088F, 0.68F};
  else if (style == "egyptian") backing = Color{0.072F, 0.058F, 0.044F, 0.68F};
  else if (style == "greek") backing = Color{0.056F, 0.058F, 0.070F, 0.66F};
  else if (style == "roman") backing = Color{0.055F, 0.050F, 0.068F, 0.66F};
  if (style == "roman") {
    const float rxIn = m + u * 0.85F, ryIn = m + u * 0.50F;
    pushRect(art, rxIn, ryIn, W - 2 * rxIn, H - 2 * ryIn, (H - 2 * ryIn) * 0.36F, backing, sw * 0.6F, withAlpha(accent, 0.25F));
  } else if (style == "japanese") {
    const float topStart = m + u * (lvl == 0 ? 1.10F : lvl == 1 ? 1.45F : 1.75F) * 0.72F;
    pushRect(art, m + u * 0.65F, topStart, W - 2 * (m + u * 0.65F), H - m - topStart, 6.0F, backing);
  } else if (style == "egyptian") {
    const float topY = m + u * (lvl == 0 ? 1.05F : lvl == 1 ? 1.45F : 1.85F);
    pushRect(art, m + u * 0.40F, topY, W - 2 * (m + u * 0.40F), H - m - topY, 3.0F, backing);
  } else if (style != "medieval" && style != "greek") {
    pushRect(art, m + 2, m + 2, W - 2 * (m + 2), H - 2 * (m + 2), style == "chinese" || style == "korean" ? 4.0F : 10.0F,
             backing);
  } else if (style == "greek") {
    const float entY = m + u * (lvl == 0 ? 1.15F : lvl == 1 ? 1.55F : 1.85F);
    pushRect(art, m + u * 0.45F, entY, W - 2 * (m + u * 0.45F), H - m - entY - u * 0.1F, 2.0F, backing);
  } else if (style == "medieval") {
    const float archBase = m + u * (lvl == 0 ? 1.4F : lvl == 1 ? 2.1F : 2.6F);
    pushRect(art, m + u * 0.35F, archBase, W - 2 * (m + u * 0.35F), H - m - archBase, 3.0F, backing);
  }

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
        const float dx = static_cast<float>(-sx), dy = static_cast<float>(-sy);
        pushSeg(art, kx - dx * ext, ky, kx + dx * box, ky, sw * 1.15F, accent, false);
        pushSeg(art, kx, ky - dy * ext, kx, ky + dy * box, sw * 1.15F, accent, false);
        if (lvl >= 1) {
          // Inner changsal lattice corner square
          const float ix = kx + dx * box * 0.55F;
          const float iy = ky + dy * box * 0.55F;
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

  // Expand scene bounds if any ornament extends past [0, sc.w] x [0, sc.h] (e.g. high ornament_scale)
  float bx0 = 0.0F, by0 = 0.0F, bx1 = sc.w, by1 = sc.h;
  for (const auto& it : sc.items) {
    switch (it.kind) {
      case ClockWidget::Item::Text: break;
      case ClockWidget::Item::Rect: {
        const float hs = it.strokeW * 0.5F;
        bx0 = std::min(bx0, it.x - hs);
        by0 = std::min(by0, it.y - hs);
        bx1 = std::max(bx1, it.x + it.w + hs);
        by1 = std::max(by1, it.y + it.h + hs);
        break;
      }
      case ClockWidget::Item::Circle: {
        const float r = it.r + it.strokeW * 0.5F;
        bx0 = std::min(bx0, it.x - r);
        by0 = std::min(by0, it.y - r);
        bx1 = std::max(bx1, it.x + r);
        by1 = std::max(by1, it.y + r);
        break;
      }
      case ClockWidget::Item::Segment: {
        const float hw = it.w * 0.5F;
        bx0 = std::min(bx0, std::min(it.x, it.x2) - hw);
        by0 = std::min(by0, std::min(it.y, it.y2) - hw);
        bx1 = std::max(bx1, std::max(it.x, it.x2) + hw);
        by1 = std::max(by1, std::max(it.y, it.y2) + hw);
        break;
      }
      case ClockWidget::Item::Arc: {
        const float r = it.r + it.w * 0.5F;
        bx0 = std::min(bx0, it.x - r);
        by0 = std::min(by0, it.y - r);
        bx1 = std::max(bx1, it.x + r);
        by1 = std::max(by1, it.y + r);
        break;
      }
    }
  }
  if (bx0 < 0.0F || by0 < 0.0F || bx1 > sc.w || by1 > sc.h) {
    if (bx0 < 0.0F || by0 < 0.0F) {
      for (auto& it : sc.items) {
        it.x -= bx0;
        it.y -= by0;
        if (it.kind == ClockWidget::Item::Segment) {
          it.x2 -= bx0;
          it.y2 -= by0;
        }
      }
    }
    sc.w = bx1 - bx0;
    sc.h = by1 - by0;
  }
}

}  // namespace undershell

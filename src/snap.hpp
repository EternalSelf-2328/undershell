// SPDX-License-Identifier: GPL-3.0-or-later
// Pure editor geometry (unit-tested in tests/test_editor.cpp).
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace undershell {

// Finds the closest (edge, target) pair within `threshold`. On success sets
// `delta` (to add to the edges) and `guide` (the target line) and returns true.
inline bool snapAxis(const std::vector<double>& edges, const std::vector<double>& targets, double threshold,
                     double& delta, double& guide) {
  double bestAbs = threshold + 1;
  for (double e : edges)
    for (double t : targets)
      if (std::abs(t - e) < bestAbs) {
        bestAbs = std::abs(t - e);
        delta = t - e;
        guide = t;
      }
  return bestAbs <= threshold;
}

// Keeps a box on an output: it may hang off an edge, but a quarter of it (at
// least 48 px) stays visible; sizes are bounded to [48|32, 2x output].
inline void clampBox(int& x, int& y, int& w, int& h, int outW, int outH) {
  w = std::clamp(w, 48, std::max(48, outW * 2));
  h = std::clamp(h, 32, std::max(32, outH * 2));
  const int keepX = std::min(w, std::max(48, w / 4));
  const int keepY = std::min(h, std::max(48, h / 4));
  x = std::clamp(x, keepX - w, outW - keepX);
  y = std::clamp(y, keepY - h, outH - keepY);
}

inline int snapToGrid(int v, int grid) {
  grid = std::max(1, grid);
  return static_cast<int>(std::lround(static_cast<double>(v) / grid)) * grid;
}

struct LabelPos {
  float x = 0;
  float y = 0;
};

struct LabelAvoid {
  float x = 0, y = 0, w = 0, h = 0;
};

// Places a widget's editor label pill outside [bx, by, bw, bh] so it does not
// cover the widget while positioning it. Tries above (clearing `topClearance`
// for the rotation knob when selected), then below, then right, then left.
// Avoids `avoid` (the toolbar) first; if no side clears both screen bounds and
// `avoid`, retries outside the widget ignoring `avoid` before falling back
// inside the box. Returns the text origin (pill extends by padX/padY).
inline LabelPos placeWidgetLabel(float bx, float by, float bw, float bh, float textW, float textH, float screenW,
                                 float screenH, float topClearance = 0.0F, LabelAvoid avoid = {}, float padX = 10.0F,
                                 float padY = 5.0F, float gap = 8.0F) {
  constexpr float kMargin = 8.0F;
  constexpr float kAvoidPad = 6.0F;
  const float pillW = textW + 2.0F * padX;
  const float pillH = textH + 2.0F * padY;
  const float minTextX = kMargin + padX;
  const float maxTextX = std::max(minTextX, screenW - kMargin - padX - textW);
  const float minTextY = kMargin + padY;
  const float maxTextY = std::max(minTextY, screenH - kMargin - padY - textH);

  auto fits = [&](float px, float py, bool checkAvoid) {
    if (px < kMargin || py < kMargin || px + pillW > screenW - kMargin || py + pillH > screenH - kMargin) return false;
    if (checkAvoid && avoid.w > 0 && avoid.h > 0) {
      const float ax0 = avoid.x - kAvoidPad, ay0 = avoid.y - kAvoidPad;
      const float ax1 = avoid.x + avoid.w + kAvoidPad, ay1 = avoid.y + avoid.h + kAvoidPad;
      if (px < ax1 && ax0 < px + pillW && py < ay1 && ay0 < py + pillH) return false;
    }
    return true;
  };

  const float horizTextX = std::clamp(bx + padX, minTextX, maxTextX);
  const float horizPillX = horizTextX - padX;
  const float sideTextY = std::clamp(by + padY, minTextY, maxTextY);
  const float sidePillY = sideTextY - padY;

  const float candidates[4][2] = {
      {horizPillX, by - topClearance - gap - pillH},  // above (clearing knob)
      {horizPillX, by + bh + gap},                    // below
      {bx + bw + gap, sidePillY},                     // right
      {bx - gap - pillW, sidePillY},                  // left
  };

  for (bool checkAvoid : {true, false}) {
    if (!checkAvoid && (avoid.w <= 0 || avoid.h <= 0)) break;
    for (const auto& c : candidates) {
      if (fits(c[0], c[1], checkAvoid)) return {c[0] + padX, c[1] + padY};
    }
  }

  return {horizTextX, std::clamp(by + 10.0F, minTextY, maxTextY)};
}

}  // namespace undershell

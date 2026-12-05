// SPDX-License-Identifier: GPL-3.0-or-later
// Vector cultural ornaments and dedicated cultural clock faces built purely
// from ClockWidget::Scene SDF primitives (zero textures, razor-sharp at any scale).
#pragma once

#include "clock.hpp"

#include <string>
#include <vector>

namespace undershell {

// Returns true if `face` is one of the 8 dedicated cultural clock faces.
bool isCulturalClockFace(const std::string& face);

// All 8 cultural style identifiers (shared between `ornament` and cultural faces).
const std::vector<std::string>& culturalClockStyles();

// Wraps an existing clock Scene with a cultural ornamental frame or compact accent motifs.
// Does nothing when `style` is empty or "none".
// `layout`: "frame", "corners", "top_bottom", "top", "bottom".
// `detail`: "minimal", "balanced", "ornate".
// `scale`: scales motif/padding size (default 1.0).
// `thickness`: scales stroke width (default 1.0).
void applyClockOrnament(ClockWidget::Scene& sc, const std::string& style, const std::string& detail,
                        Color ink, Color accent, const std::string& layout = "frame",
                        float scale = 1.0F, float thickness = 1.0F);

// Helper geometry primitives used by both ornaments and dedicated cultural faces.
namespace clock_art {

// Adds a polyline of segments to `out`.
void polyline(std::vector<ClockWidget::Item>& out, const std::vector<std::pair<float, float>>& pts,
              float width, Color c, bool closed = false, bool roundCap = true);

// Adds an 8-pointed star (rub el hizb: two concentric rotated squares).
void rubElHizb(std::vector<ClockWidget::Item>& out, float cx, float cy, float r, float sw, Color c,
               bool withInnerCircle = false, Color innerC = {});

// Adds a stylized winged solar disc (Egyptian Behdety) centered at (cx, cy).
void wingedSun(std::vector<ClockWidget::Item>& out, float cx, float cy, float spanW, float discR,
               Color accent, Color ink, int detailLvl);

// Adds a repeating Greek key (meander) horizontal strip from x0 to x1 at y.
void greekMeander(std::vector<ClockWidget::Item>& out, float x0, float x1, float y, float h,
                  float sw, Color c);

// Adds a stylized laurel wreath arc on the left or right side (side = -1 left, +1 right).
void laurelArc(std::vector<ClockWidget::Item>& out, float cx, float cy, float rx, float ry,
               float aStart, float aEnd, int leaves, float sw, Color stemC, Color leafC, int detailLvl);

// Adds a stylized Japanese torii crown centered at cx, top at y0, spanning spanW.
void toriiCrown(std::vector<ClockWidget::Item>& out, float cx, float y0, float spanW, float h,
                float sw, Color ink, Color accent, int detailLvl);

// Adds a stylized Korean taegeuk emblem (dual interlocking arcs + ring) at (cx, cy).
void taegeuk(std::vector<ClockWidget::Item>& out, float cx, float cy, float r, float sw,
             Color ink, Color accent);

// Adds a Chinese stepped cloud-key corner (huiwen) at corner (x, y) pointing inward by (dx, dy).
void chineseCorner(std::vector<ClockWidget::Item>& out, float x, float y, float dx, float dy,
                   float size, float sw, Color c, int detailLvl);

// Adds a Gothic pointed arch (two intersecting circular arcs) spanning [x0..x1] from baseY up to apexY.
void gothicArch(std::vector<ClockWidget::Item>& out, float x0, float x1, float baseY, float apexY,
                float sw, Color c);

// Adds a Gothic rose-window rosette at (cx, cy) with radius r.
void roseWindow(std::vector<ClockWidget::Item>& out, float cx, float cy, float r, float sw,
                Color ink, Color accent, int detailLvl);

}  // namespace clock_art

}  // namespace undershell

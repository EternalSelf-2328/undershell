// SPDX-License-Identifier: GPL-3.0-or-later
// Graphical in-app guide: what's new, toolbar anatomy, capabilities with
// lightweight SDF vector illustrations, honest limitations, and pro tips.
// Zero redraw cost in idle; bilingual (es/en); adapts to low-height screens.
#include "app.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <linux/input-event-codes.h>
#include <string>
#include <vector>

namespace undershell {
namespace {

constexpr int kGuideTabs = 5;
constexpr float kHeadH = 56.0F;
constexpr float kFootH = 44.0F;
constexpr float kPad = 18.0F;
constexpr float kCardGap = 12.0F;

Color withA(Color c, float a) { return {c.r, c.g, c.b, a}; }

Color mixC(Color a, Color b, float t) {
  return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

float textHeight(const std::string& text, const TextStyle& st) {
  const auto ink = TextRenderer::measureInk(text, st);
  return std::max(st.size * 1.25F, ink.boxH);
}

// Small crisp vector icons for the guide sidebar and toolbar legend
void drawGuideIcon(Canvas& cv, const std::string& name, float cx, float cy, Color col) {
  const float w = 1.6F;
  if (name == "sparkle") {
    // 4-point star
    cv.segment(cx, cy - 6.5F, cx, cy + 6.5F, 1.7F, col);
    cv.segment(cx - 6.5F, cy, cx + 6.5F, cy, 1.7F, col);
    cv.segment(cx - 3.5F, cy - 3.5F, cx + 3.5F, cy + 3.5F, 1.2F, withA(col, col.a * 0.75F));
    cv.segment(cx + 3.5F, cy - 3.5F, cx - 3.5F, cy + 3.5F, 1.2F, withA(col, col.a * 0.75F));
    cv.circle(cx, cy, 2.0F, col);
  } else if (name == "compass") {
    cv.circle(cx, cy, 6.5F, Color{0, 0, 0, 0}, w, col);
    cv.triangle(cx, cy - 4.2F, cx + 2.4F, cy + 0.6F, cx - 2.4F, cy + 0.6F, col);
    cv.triangle(cx, cy + 4.2F, cx + 2.0F, cy + 0.6F, cx - 2.0F, cy + 0.6F, withA(col, col.a * 0.45F));
  } else if (name == "palette") {
    cv.circle(cx, cy, 6.5F, Color{0, 0, 0, 0}, w, col);
    cv.circle(cx - 2.4F, cy - 1.6F, 1.3F, col);
    cv.circle(cx + 2.2F, cy - 2.0F, 1.3F, col);
    cv.circle(cx - 1.8F, cy + 2.4F, 1.3F, col);
    cv.circle(cx + 2.4F, cy + 1.8F, 1.6F, col);
  } else if (name == "limit") {
    cv.segment(cx, cy - 6.2F, cx + 6.5F, cy + 5.2F, w, col);
    cv.segment(cx + 6.5F, cy + 5.2F, cx - 6.5F, cy + 5.2F, w, col);
    cv.segment(cx - 6.5F, cy + 5.2F, cx, cy - 6.2F, w, col);
    cv.segment(cx, cy - 2.0F, cx, cy + 1.4F, 1.6F, col);
    cv.circle(cx, cy + 3.5F, 1.0F, col);
  } else if (name == "bulb") {
    cv.arc(cx, cy - 1.5F, 4.6F, w, -2.2F, 2.2F, col, true);
    cv.segment(cx - 2.2F, cy + 3.8F, cx + 2.2F, cy + 3.8F, 1.5F, col);
    cv.segment(cx - 1.5F, cy + 6.0F, cx + 1.5F, cy + 6.0F, 1.5F, col);
  } else if (name == "info") {
    cv.circle(cx, cy, 6.8F, Color{0, 0, 0, 0}, w, col);
    cv.circle(cx, cy - 3.0F, 1.1F, col);
    cv.segment(cx, cy - 0.5F, cx, cy + 3.8F, 1.7F, col);
  } else if (name == "gear") {
    for (int k = 0; k < 8; ++k) {
      const float a = static_cast<float>(k) * 0.7854F, ca = std::cos(a), sa = std::sin(a);
      cv.segment(cx + ca * 4.2F, cy + sa * 4.2F, cx + ca * 6.8F, cy + sa * 6.8F, 2.4F, col, false);
    }
    cv.circle(cx, cy, 4.8F, Color{0, 0, 0, 0}, 2.0F, col);
  } else if (name == "plus") {
    cv.segment(cx - 5.5F, cy, cx + 5.5F, cy, 1.9F, col);
    cv.segment(cx, cy - 5.5F, cx, cy + 5.5F, 1.9F, col);
  } else if (name == "undo") {
    cv.arc(cx, cy + 1, 5.0F, w, 0.0F, 3.1416F, col, true);
    cv.triangle(cx - 5.0F - 2.8F, cy - 4, cx - 5.0F + 2.8F, cy - 4, cx - 5.0F, cy + 1, col);
  } else if (name == "magnet") {
    cv.arc(cx, cy, 4.8F, 2.4F, 1.5708F, 4.7124F, col, false);
    cv.segment(cx - 4.8F, cy, cx - 4.8F, cy - 4.8F, 2.4F, col, false);
    cv.segment(cx + 4.8F, cy, cx + 4.8F, cy - 4.8F, 2.4F, col, false);
  } else if (name == "grid") {
    for (int i = -1; i <= 1; ++i) {
      cv.segment(cx - 5.5F, cy + i * 3.6F, cx + 5.5F, cy + i * 3.6F, 1.2F, col, false);
      cv.segment(cx + i * 3.6F, cy - 5.5F, cx + i * 3.6F, cy + 5.5F, 1.2F, col, false);
    }
  } else if (name == "eye") {
    cv.arc(cx, cy + 3.2F, 7.2F, 1.5F, -0.95F, 0.95F, col, true);
    cv.arc(cx, cy - 3.2F, 7.2F, 1.5F, 2.19F, 4.09F, col, true);
    cv.circle(cx, cy, 2.2F, col);
  } else if (name == "scene") {
    cv.roundRect(cx - 6.0F, cy - 4.5F, 12.0F, 9.0F, 2.0F, Color{0, 0, 0, 0}, 1.5F, col);
    cv.triangle(cx - 1.5F, cy - 2.4F, cx + 3.0F, cy, cx - 1.5F, cy + 2.4F, col);
  } else if (name == "image") {
    cv.roundRect(cx - 6.0F, cy - 4.8F, 12.0F, 9.6F, 2.0F, Color{0, 0, 0, 0}, 1.5F, col);
    cv.circle(cx - 2.4F, cy - 1.8F, 1.3F, col);
    cv.triangle(cx - 4.8F, cy + 3.8F, cx - 0.4F, cy - 0.6F, cx + 3.0F, cy + 3.8F, withA(col, col.a * 0.75F));
    cv.triangle(cx + 0.2F, cy + 3.8F, cx + 2.8F, cy + 0.8F, cx + 5.0F, cy + 3.8F, col);
  } else if (name == "layers") {
    cv.segment(cx - 5.8F, cy - 2.5F, cx, cy - 5.4F, 1.5F, col);
    cv.segment(cx, cy - 5.4F, cx + 5.8F, cy - 2.5F, 1.5F, col);
    cv.segment(cx - 5.8F, cy + 0.8F, cx, cy + 3.6F, 1.5F, col);
    cv.segment(cx, cy + 3.6F, cx + 5.8F, cy + 0.8F, 1.5F, col);
    cv.segment(cx - 5.8F, cy + 3.6F, cx, cy + 6.4F, 1.3F, withA(col, col.a * 0.65F));
    cv.segment(cx, cy + 6.4F, cx + 5.8F, cy + 3.6F, 1.3F, withA(col, col.a * 0.65F));
  } else if (name == "brush") {
    cv.segment(cx - 4.5F, cy + 4.5F, cx + 4.2F, cy - 4.2F, 2.0F, col);
    cv.circle(cx - 4.5F, cy + 4.5F, 2.2F, col);
  } else if (name == "close") {
    cv.segment(cx - 4.5F, cy - 4.5F, cx + 4.5F, cy + 4.5F, 1.8F, col);
    cv.segment(cx + 4.5F, cy - 4.5F, cx - 4.5F, cy + 4.5F, 1.8F, col);
  }
}

// Mini SDF vector illustrations for visual cards (zero textures, crisp at any HiDPI scale)
void drawArt(Canvas& cv, const std::string& art, const Rect& r, Color accent, Color ink, Color dim) {
  const Color bg = withA(accent, 0.10F);
  const Color soft = withA(accent, 0.24F);
  const Color strong = withA(accent, 0.88F);
  cv.roundRect(r.x, r.y, r.w, r.h, 9, bg, 1, withA(accent, 0.22F));
  const float cx = r.x + r.w / 2, cy = r.y + r.h / 2;

  if (art == "video_depth") {
    // Background video frame + spectrum bars behind a foreground mountain silhouette + play badge
    const float fx = r.x + 14, fy = r.y + 10, fw = r.w - 28, fh = r.h - 20;
    cv.roundRect(fx, fy, fw, fh, 6, Color{0.03F, 0.04F, 0.06F, 0.65F}, 1, withA(ink, 0.16F));
    // Glowing widget bars tucked behind the foreground hill
    const float bars[] = {16, 26, 34, 28, 38, 22, 30, 18, 24};
    for (int i = 0; i < 9; ++i) {
      const float bx = fx + 16 + i * ((fw - 32) / 9.0F);
      const float bh = bars[i] * (fh / 56.0F);
      cv.roundRect(bx, fy + fh - bh - 4, 5.0F, bh, 2.5F, strong);
    }
    // Foreground depth silhouette (occluding the lower part of the bars)
    cv.triangle(fx + 2, fy + fh - 1, fx + fw * 0.34F, fy + fh * 0.28F, fx + fw * 0.66F, fy + fh - 1, Color{0.07F, 0.08F, 0.11F, 0.96F});
    cv.triangle(fx + fw * 0.42F, fy + fh - 1, fx + fw * 0.74F, fy + fh * 0.38F, fx + fw - 2, fy + fh - 1, Color{0.09F, 0.10F, 0.14F, 0.98F});
    // Subtle play indicator in top-left corner
    cv.circle(fx + 14, fy + 13, 8, withA(accent, 0.28F), 1, strong);
    cv.triangle(fx + 12, fy + 9.5F, fx + 18, fy + 13, fx + 12, fy + 16.5F, ink);
  } else if (art == "clock_ornament") {
    // Ornamental framed clock face
    const float bw = std::min(r.w - 36, 132.0F), bh = r.h - 20;
    const float bx = cx - bw / 2, by = cy - bh / 2;
    cv.roundRect(bx, by, bw, bh, 10, Color{0.03F, 0.04F, 0.06F, 0.60F}, 1.4F, strong);
    cv.roundRect(bx + 4, by + 4, bw - 8, bh - 8, 7, Color{0, 0, 0, 0}, 1.0F, withA(accent, 0.40F));
    // Ornamental corner dots/arcs
    for (float sx : {-1.0F, 1.0F})
      for (float sy : {-1.0F, 1.0F}) {
        cv.circle(cx + sx * (bw / 2 - 9), cy + sy * (bh / 2 - 9), 2.4F, strong);
      }
    // Analog/cultural dial centre
    cv.circle(cx, cy, std::min(bh * 0.33F, 16.0F), Color{0, 0, 0, 0}, 1.6F, ink);
    cv.segment(cx, cy, cx, cy - 9.0F, 1.8F, ink);
    cv.segment(cx, cy, cx + 7.5F, cy + 2.5F, 1.6F, strong);
    cv.circle(cx, cy, 2.0F, strong);
  } else if (art == "depth_brush") {
    // Clock circle partially behind a depth silhouette + brush stroke
    cv.circle(cx - 10, cy - 2, 16, Color{0, 0, 0, 0}, 2.0F, strong);
    cv.segment(cx - 10, cy - 2, cx - 10, cy - 11, 1.8F, ink);
    cv.segment(cx - 10, cy - 2, cx - 3, cy + 2, 1.6F, ink);
    cv.circle(cx + 12, cy + 12, 18, Color{0.07F, 0.08F, 0.11F, 0.95F}, 1.4F, withA(accent, 0.65F));
    cv.segment(cx + 22, cy - 12, cx + 8, cy + 2, 2.2F, ink);
    cv.circle(cx + 7, cy + 3, 2.6F, strong);
  } else if (art == "scenes") {
    // Three miniature desktop scenes connected
    for (int i = -1; i <= 1; ++i) {
      const float sx = cx + i * 44.0F - 17.0F, sy = cy - 12.0F;
      const bool active = i == 0;
      cv.roundRect(sx, sy, 34, 24, 5, active ? soft : Color{0.04F, 0.05F, 0.07F, 0.6F}, 1.2F, active ? strong : withA(ink, 0.25F));
      cv.roundRect(sx + 5, sy + 6, 12, 4, 2, active ? ink : dim);
      cv.roundRect(sx + 5, sy + 13, 20, 4, 2, active ? strong : withA(ink, 0.25F));
    }
  } else if (art == "audio") {
    // Spectrum bars + live sine wave
    cv.wave(r.x + 14, r.x + r.w - 14, cy + 2, 10.0F, 48.0F, 0.5F, 1.8F, withA(accent, 0.55F));
    const float h[] = {10, 22, 30, 18, 28, 34, 20, 14};
    for (int i = 0; i < 8; ++i) {
      const float bx = cx - 42 + i * 11.5F;
      cv.roundRect(bx, cy + 16 - h[i], 5.5F, h[i], 2.7F, i % 2 == 0 ? strong : withA(ink, 0.85F));
    }
  } else if (art == "pets") {
    // Stylized companion silhouette + speech bubble
    cv.circle(cx - 14, cy + 4, 11, soft, 1.5F, strong);
    cv.triangle(cx - 23, cy - 3, cx - 21, cy - 13, cx - 14, cy - 6, strong);
    cv.triangle(cx - 5, cy - 3, cx - 7, cy - 13, cx - 14, cy - 6, strong);
    cv.circle(cx - 18, cy + 2, 1.6F, ink);
    cv.circle(cx - 10, cy + 2, 1.6F, ink);
    cv.roundRect(cx + 4, cy - 13, 30, 18, 7, Color{0.04F, 0.05F, 0.07F, 0.72F}, 1.2F, withA(ink, 0.35F));
    cv.circle(cx + 13, cy - 4, 1.8F, strong);
    cv.circle(cx + 19, cy - 4, 1.8F, strong);
    cv.circle(cx + 25, cy - 4, 1.8F, strong);
  } else if (art == "shapes") {
    // Material pill, circle, triangle, and text lines
    cv.roundRect(cx - 46, cy - 12, 24, 24, 7, soft, 1.4F, strong);
    cv.circle(cx - 6, cy, 12, withA(ink, 0.14F), 1.4F, ink);
    cv.roundRect(cx + 16, cy - 10, 32, 6, 3, strong);
    cv.roundRect(cx + 16, cy, 24, 5, 2.5F, withA(ink, 0.55F));
    cv.roundRect(cx + 16, cy + 8, 28, 4, 2.0F, withA(ink, 0.32F));
  } else if (art == "palette") {
    // Overlapping color swatches showing dynamic palette
    const Color sw[] = {
        mixC(accent, Color{0.95F, 0.45F, 0.55F, 1}, 0.45F),
        accent,
        mixC(accent, Color{0.35F, 0.85F, 0.70F, 1}, 0.50F),
        ink,
    };
    for (int i = 0; i < 4; ++i) {
      cv.circle(cx - 27 + i * 18.0F, cy, 12.5F, sw[i], 1.5F, Color{0.05F, 0.05F, 0.07F, 0.9F});
    }
  }
}

struct GuideCardItem {
  const char* badgeEn;
  const char* badgeEs;
  const char* titleEn;
  const char* titleEs;
  const char* bodyEn;
  const char* bodyEs;
  const char* art;  // optional illustration key
};

}  // namespace

void App::openGuide(int tab) {
  if (tab >= 0 && tab < kGuideTabs) m_guideTab = tab;
  m_guideOpen = true;
  m_guideScroll = 0;
  m_helpOpen = m_galleryOpen = m_savesOpen = m_wallsOpen = false;
  m_fontPickFor.clear();
  closeColorPick();
  if (m_guideSeenVersion != US_VERSION) {
    m_guideSeenVersion = US_VERSION;
    savePanelPlaces();
  }
  markEditDirty();
}

bool App::guideKey(uint32_t key) {
  if (!m_guideOpen) return false;
  if (key == KEY_ESC) {
    m_guideOpen = false;
    markEditDirty();
    return true;
  }
  if (key == KEY_UP || key == KEY_I) {
    m_guideScroll = std::max(0.0F, m_guideScroll - 48.0F);
    markEditDirty();
    return true;
  }
  if (key == KEY_DOWN || key == KEY_K) {
    m_guideScroll += 48.0F;
    markEditDirty();
    return true;
  }
  if (key == KEY_PAGEUP) {
    m_guideScroll = std::max(0.0F, m_guideScroll - 220.0F);
    markEditDirty();
    return true;
  }
  if (key == KEY_PAGEDOWN) {
    m_guideScroll += 220.0F;
    markEditDirty();
    return true;
  }
  if (key == KEY_LEFT || key == KEY_J) {
    m_guideTab = (m_guideTab + kGuideTabs - 1) % kGuideTabs;
    m_guideScroll = 0;
    markEditDirty();
    return true;
  }
  if (key == KEY_RIGHT || key == KEY_L) {
    m_guideTab = (m_guideTab + 1) % kGuideTabs;
    m_guideScroll = 0;
    markEditDirty();
    return true;
  }
  if (key >= KEY_1 && key <= KEY_5) {
    m_guideTab = static_cast<int>(key - KEY_1);
    m_guideScroll = 0;
    markEditDirty();
    return true;
  }
  return false;
}

void App::layoutGuide(float W, float H) {
  if (!m_guideOpen) return;
  const float availW = std::max(320.0F, m_areaRight - m_areaLeft);
  const float availH = std::max(280.0F, m_areaBottom - m_areaTop);
  const float gw = std::min(780.0F, std::max(320.0F, availW - 16.0F));
  const float gh = std::min(560.0F, std::max(280.0F, availH - 12.0F));
  const float gx = std::round(std::clamp(m_areaLeft + (availW - gw) / 2.0F, 8.0F, std::max(8.0F, W - gw - 8.0F)));
  const float gy = std::round(std::clamp(m_areaTop + (availH - gh) / 2.0F, 8.0F, std::max(8.0F, H - gh - 8.0F)));
  const Rect card{gx, gy, gw, gh};
  m_ui.push_back({UiControl::Panel, card, -1, "guide"});

  const float sideW = gw < 580.0F ? 148.0F : 186.0F;
  // Sidebar navigation tabs
  for (int i = 0; i < kGuideTabs; ++i) {
    m_ui.push_back({UiControl::GuideTab, {gx + 10, gy + 64 + i * 42.0F, sideW - 20, 36}, i, std::to_string(i)});
  }
  // Quick jump to Settings & Shortcuts at the bottom of the sidebar
  m_ui.push_back({UiControl::GuideOpenHelp, {gx + 10, gy + gh - 46, sideW - 20, 34}, -1, "open-help"});
  // Close button at top-right of the guide
  m_ui.push_back({UiControl::GuideClose, {gx + gw - 42, gy + 13, 30, 30}, -1, "close"});
  // Footer Prev / Next tour buttons
  const float navY = gy + gh - 36;
  m_ui.push_back({UiControl::GuideNav, {gx + gw - 188, navY, 82, 26}, -1, "prev"});
  m_ui.push_back({UiControl::GuideNav, {gx + gw - 98, navY, 82, 26}, 1, "next"});

  // Scrollbar for the right content viewport
  const float viewH = std::max(100.0F, gh - kHeadH - kFootH);
  const float maxScroll = std::max(0.0F, m_guideContentH - viewH);
  m_guideScroll = std::clamp(m_guideScroll, 0.0F, maxScroll);
  if (m_guideContentH > viewH + 1.0F) {
    addScrollBar("guide", {gx + gw - 10, gy + kHeadH + 6, 5, viewH - 12}, m_guideContentH, viewH, m_guideScroll);
  }
}

void App::drawGuide(Canvas& cv, const EditSurface& e, Color plate, Color raised, Color line, Color ink, Color dim,
                    Color accent, Color onAccent, bool es) {
  if (!m_guideOpen) return;
  const UiControl* panelCtl = nullptr;
  for (const UiControl& c : m_ui)
    if (c.type == UiControl::Panel && c.value == "guide") panelCtl = &c;
  if (!panelCtl) return;

  const Rect P = panelCtl->r;
  const float sideW = P.w < 580.0F ? 148.0F : 186.0F;
  auto hovered = [&](const UiControl& c) {
    if (!m_pointerEdit || m_pointerEdit->output != e.output) return false;
    return m_uiHover >= 0 && m_uiHover < static_cast<int>(m_ui.size()) && &m_ui[static_cast<size_t>(m_uiHover)] == &c;
  };
  auto measure = [&](const std::string& t, const TextStyle& st) {
    float w = 0, h = 0, b = 0;
    TextRenderer::measure(t, st, w, h, b);
    return std::pair<float, float>{w, h};
  };

  // Typography tokens
  const TextStyle brandS{.family = "Space Grotesk", .size = 15, .weight = 700};
  const TextStyle titleS{.family = "Space Grotesk", .size = 18, .weight = 700};
  const TextStyle subS{.family = "Space Grotesk", .size = 12.5F, .weight = 500};
  const TextStyle tabS{.family = "Space Grotesk", .size = 13, .weight = 600};
  const TextStyle cardTitleS{.family = "Space Grotesk", .size = 13.2F, .weight = 700, .maxWidth = 240, .maxLines = 3};
  const TextStyle bodyS{.family = "Space Grotesk", .size = 12.2F, .weight = 400, .maxWidth = 240, .maxLines = 12};
  const TextStyle badgeS{.family = "Space Grotesk", .size = 10.5F, .weight = 700};
  const TextStyle monoS{.family = "JetBrains Mono", .size = 11, .weight = 700};

  const Color amber{0.96F, 0.72F, 0.28F, 1.0F};
  const Color mint{0.35F, 0.85F, 0.62F, 1.0F};

  // Main glass plate with soft drop shadow
  cv.roundRect(P.x, P.y + 4, P.w, P.h, 18, Color{0, 0, 0, 0.34F});
  cv.roundRect(P.x, P.y, P.w, P.h, 18, plate, 1, line);
  // Subtle tinted left sidebar surface
  cv.roundRect(P.x + 1, P.y + 1, sideW - 1, P.h - 2, 17, withA(ink, 0.028F));
  cv.segment(P.x + sideW, P.y + 12, P.x + sideW, P.y + P.h - 12, 1, line, false);

  // Sidebar header: brand + version pill
  cv.circle(P.x + 26, P.y + 30, 12, withA(accent, 0.20F), 1, withA(accent, 0.55F));
  drawGuideIcon(cv, "info", P.x + 26, P.y + 30, accent);
  cv.text("Undershell", brandS, P.x + 44, P.y + 18, ink);
  const std::string ver = std::string("v") + US_VERSION;
  cv.text(ver, badgeS, P.x + 44, P.y + 37, dim);

  // Sidebar tab buttons
  struct TabMeta {
    const char* icon;
    const char* en;
    const char* es;
    const char* headEn;
    const char* headEs;
    const char* subEn;
    const char* subEs;
  };
  static const TabMeta kTabs[kGuideTabs] = {
      {"sparkle", "What's new", "Novedades", "What's new in Undershell", "Novedades en Undershell",
       "Recent improvements to depth, clocks, particles, and editor ergonomics.",
       "Mejoras recientes en profundidad, relojes, partículas y ergonomía del editor."},
      {"compass", "How it works", "Cómo se usa", "Quick workflow & toolbar", "Recorrido rápido y barra",
       "Four steps to build a layout, plus what every toolbar icon does.",
       "Cuatro pasos para armar tu escritorio y qué hace cada botón de la barra."},
      {"palette", "What to create", "Qué crear", "What is possible now", "Qué es posible hacer ahora",
       "Key capabilities you can combine on any monitor and resolution.",
       "Funciones que puedes combinar libremente en cualquier monitor y resolución."},
      {"limit", "Limitations", "Límites", "Current limitations & notes", "Limitaciones actuales y avisos",
       "Honest details about what depends on the engine, privacy, or your compositor.",
       "Detalles claros sobre qué depende del motor, la privacidad o tu compositor."},
      {"bulb", "Pro tips", "Trucos", "Tips for a smooth workflow", "Trucos para editar más rápido",
       "Small gestures and shortcuts that make the editor feel effortless.",
       "Gestos y atajos poco obvios que hacen mucho más cómoda la edición."},
  };

  for (const UiControl& c : m_ui) {
    if (c.type == UiControl::GuideTab) {
      const bool active = c.prop == m_guideTab;
      const bool hot = hovered(c);
      const Color bg = active ? withA(accent, 0.20F) : (hot ? raised : Color{0, 0, 0, 0});
      const Color border = active ? withA(accent, 0.55F) : Color{0, 0, 0, 0};
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 10, bg, active ? 1.0F : 0.0F, border);
      if (active) cv.roundRect(c.r.x + 2, c.r.y + 8, 3, c.r.h - 16, 1.5F, accent);
      const auto& tm = kTabs[std::clamp(c.prop, 0, kGuideTabs - 1)];
      drawGuideIcon(cv, tm.icon, c.r.x + 20, c.r.y + c.r.h / 2, active ? accent : dim);
      cv.text(es ? tm.es : tm.en, tabS, c.r.x + 36, c.r.y + 9, active ? ink : dim);
    } else if (c.type == UiControl::GuideOpenHelp) {
      const bool hot = hovered(c);
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 10, hot ? withA(ink, 0.12F) : raised, 1, line);
      drawGuideIcon(cv, "gear", c.r.x + 18, c.r.y + c.r.h / 2, hot ? accent : dim);
      cv.text(es ? "Ajustes y atajos" : "Settings & keys", subS, c.r.x + 34, c.r.y + 9, ink);
    } else if (c.type == UiControl::GuideClose) {
      const bool hot = hovered(c);
      cv.circle(c.r.x + c.r.w / 2, c.r.y + c.r.h / 2, c.r.w / 2, hot ? withA(ink, 0.14F) : raised);
      drawGuideIcon(cv, "close", c.r.x + c.r.w / 2, c.r.y + c.r.h / 2, hot ? ink : dim);
    } else if (c.type == UiControl::GuideNav) {
      const bool hot = hovered(c);
      const bool isNext = c.prop > 0;
      const Color bg = isNext ? (hot ? accent : withA(accent, 0.85F)) : (hot ? withA(ink, 0.14F) : raised);
      cv.roundRect(c.r.x, c.r.y, c.r.w, c.r.h, 13, bg, isNext ? 0 : 1, isNext ? Color{0, 0, 0, 0} : line);
      const std::string lbl = isNext ? (es ? "Siguiente →" : "Next →") : (es ? "← Anterior" : "← Prev");
      auto [tw, th] = measure(lbl, subS);
      cv.text(lbl, subS, c.r.x + (c.r.w - tw) / 2, c.r.y + c.r.h / 2 - th / 2, isNext ? onAccent : ink);
    }
  }

  // Right pane header
  const float rx = P.x + sideW + kPad;
  const float rw = P.w - sideW - 2 * kPad - 8;  // leave room for scrollbar
  const auto& activeMeta = kTabs[std::clamp(m_guideTab, 0, kGuideTabs - 1)];
  TextStyle headTitleS = titleS;
  headTitleS.maxWidth = std::max(120.0F, rw - 38.0F);
  TextStyle headSubS = subS;
  headSubS.maxWidth = std::max(120.0F, rw - 38.0F);
  cv.text(es ? activeMeta.headEs : activeMeta.headEn, headTitleS, rx, P.y + 11, ink);
  cv.text(es ? activeMeta.subEs : activeMeta.subEn, headSubS, rx, P.y + 34, dim);
  cv.segment(P.x + sideW + 12, P.y + kHeadH, P.x + P.w - 14, P.y + kHeadH, 1, line, false);

  // Right pane footer
  const float footY = P.y + P.h - kFootH;
  cv.segment(P.x + sideW + 12, footY, P.x + P.w - 14, footY, 1, line, false);
  const std::string pageStr = std::to_string(m_guideTab + 1) + " / " + std::to_string(kGuideTabs) +
                              (es ? "  ·  Esc cierra · ← → cambia sección" : "  ·  Esc closes · ← → switch section");
  cv.text(pageStr, badgeS, rx, footY + 15, dim);

  // Scrollable content viewport
  const float viewY = P.y + kHeadH + 1;
  const float viewH = std::max(80.0F, P.h - kHeadH - kFootH - 2);
  cv.clip(P.x + sideW + 1, viewY, P.w - sideW - 2, viewH);

  float y = viewY + 14 - m_guideScroll;
  const float startY = y;

  const bool twoCol = rw >= 430.0F;
  const float colW = twoCol ? (rw - kCardGap) / 2.0F : rw;

  auto drawCard = [&](float x, float cy, float w, const GuideCardItem& item, Color badgeCol, float artH) -> float {
    TextStyle ts = cardTitleS;
    ts.maxWidth = std::max(80.0F, w - 28.0F);
    TextStyle bs = bodyS;
    bs.maxWidth = std::max(80.0F, w - 28.0F);
    const std::string title = es ? item.titleEs : item.titleEn;
    const std::string body = es ? item.bodyEs : item.bodyEn;
    const std::string badge = es ? item.badgeEs : item.badgeEn;
    const float th = textHeight(title, ts);
    const float bh = textHeight(body, bs);
    const float topArt = (item.art && *item.art && artH > 0) ? (artH + 10) : 0;
    const float badgeH = !badge.empty() ? 22.0F : 0.0F;
    const float totalH = 12 + topArt + badgeH + th + 6 + bh + 14;

    cv.roundRect(x, cy, w, totalH, 12, raised, 1, line);
    float yy = cy + 12;
    if (topArt > 0) {
      drawArt(cv, item.art, {x + 12, yy, w - 24, artH}, accent, ink, dim);
      yy += artH + 10;
    }
    if (!badge.empty()) {
      auto [bw, bth] = measure(badge, badgeS);
      cv.roundRect(x + 12, yy, bw + 14, 18, 9, withA(badgeCol, 0.18F), 1, withA(badgeCol, 0.45F));
      cv.text(badge, badgeS, x + 19, yy + 9 - bth / 2, badgeCol);
      yy += badgeH;
    }
    cv.text(title, ts, x + 12, yy, ink);
    yy += th + 6;
    cv.text(body, bs, x + 12, yy, dim);
    return totalH;
  };

  auto drawGrid = [&](const std::vector<GuideCardItem>& items, Color badgeCol, float artH) {
    if (!twoCol) {
      for (const auto& it : items) {
        y += drawCard(rx, y, rw, it, badgeCol, artH) + kCardGap;
      }
      return;
    }
    for (size_t i = 0; i < items.size(); i += 2) {
      // Measure both cards in the pair so they align neatly
      auto calcH = [&](const GuideCardItem& it) {
        TextStyle ts = cardTitleS;
        ts.maxWidth = std::max(80.0F, colW - 28.0F);
        TextStyle bs = bodyS;
        bs.maxWidth = std::max(80.0F, colW - 28.0F);
        const float th = textHeight(es ? it.titleEs : it.titleEn, ts);
        const float bh = textHeight(es ? it.bodyEs : it.bodyEn, bs);
        const float topArt = (it.art && *it.art && artH > 0) ? (artH + 10) : 0;
        const float badgeH = *(es ? it.badgeEs : it.badgeEn) ? 22.0F : 0.0F;
        return 12 + topArt + badgeH + th + 6 + bh + 14;
      };
      const float hL = calcH(items[i]);
      const float hR = (i + 1 < items.size()) ? calcH(items[i + 1]) : 0.0F;
      const float rowH = std::max(hL, hR);
      auto drawAligned = [&](float x, const GuideCardItem& item) {
        TextStyle ts = cardTitleS;
        ts.maxWidth = std::max(80.0F, colW - 28.0F);
        TextStyle bs = bodyS;
        bs.maxWidth = std::max(80.0F, colW - 28.0F);
        const std::string title = es ? item.titleEs : item.titleEn;
        const std::string body = es ? item.bodyEs : item.bodyEn;
        const std::string badge = es ? item.badgeEs : item.badgeEn;
        const float th = textHeight(title, ts);
        const float topArt = (item.art && *item.art && artH > 0) ? (artH + 10) : 0;
        cv.roundRect(x, y, colW, rowH, 12, raised, 1, line);
        float yy = y + 12;
        if (topArt > 0) {
          drawArt(cv, item.art, {x + 12, yy, colW - 24, artH}, accent, ink, dim);
          yy += artH + 10;
        }
        if (!badge.empty()) {
          auto [bw, bth] = measure(badge, badgeS);
          cv.roundRect(x + 12, yy, bw + 14, 18, 9, withA(badgeCol, 0.18F), 1, withA(badgeCol, 0.45F));
          cv.text(badge, badgeS, x + 19, yy + 9 - bth / 2, badgeCol);
          yy += 22;
        }
        cv.text(title, ts, x + 12, yy, ink);
        yy += th + 6;
        cv.text(body, bs, x + 12, yy, dim);
      };
      drawAligned(rx, items[i]);
      if (i + 1 < items.size()) drawAligned(rx + colW + kCardGap, items[i + 1]);
      y += rowH + kCardGap;
    }
  };

  if (m_guideTab == 0) {
    // ── TAB 0: WHAT'S NEW ──
    const std::vector<GuideCardItem> heroes = {
        {"NEW · VIDEO", "NUEVO · VIDEO", "Depth on video wallpapers", "Profundidad en fondos de video",
         "Automatic reference depth activates by default (0 playback cost, brush ready), plus on-demand dynamic per-frame depth (.usvd) from the inspector.",
         "La profundidad de referencia se activa sola por defecto (0 costo al reproducir, pincel listo) y puedes generar profundidad dinámica (.usvd) desde el inspector.",
         "video_depth"},
        {"NEW · CLOCKS", "NUEVO · RELOJES", "8 cultural clocks & ornaments", "8 relojes culturales y marcos",
         "New typographic faces inspired by classic scripts, paired with adjustable ornamental frames, custom colors, thickness, and compact layouts.",
         "Caras nuevas inspiradas en escrituras clásicas, con marcos ornamentales ajustables en color, tamaño, grosor y diseños compactos.",
         "clock_ornament"},
    };
    drawGrid(heroes, mint, 66.0F);

    const std::vector<GuideCardItem> more = {
        {"PREVIEW", "VISTA LIMPIA", "Clean preview (Space)", "Vista limpia con Espacio",
         "Hold Space or click the eye icon to hide all panels and borders while checking your composition.",
         "Mantén Espacio o pulsa el icono del ojo para ocultar toda la interfaz y revisar tu escritorio sin estorbos.",
         ""},
        {"EDITOR", "EDITOR", "Smoother ergonomics", "Ergonomía mejorada",
         "Resizable panels, foldable inspector sections, box selection on empty space, alignment tools, and exact number fields.",
         "Paneles redimensionables, secciones plegables, selección por caja en espacio vacío, alineación y medidas exactas.",
         ""},
        {"PARTICLES", "PARTÍCULAS", "Extra particle layers", "Capas extra de partículas",
         "Add standalone transparent particle layers (leaves, feathers, stars, confetti) and tint them freely.",
         "Añade capas transparentes de partículas (hojas, plumas, estrellas, confeti) con color propio e independientes del filtro.",
         ""},
        {"PERFORMANCE", "FLUIDEZ", "60 fps scroll & worker", "Fluidez a 60 fps",
         "Long song titles scroll smoothly at 60 fps, and depth generation runs in a dedicated worker without freezing the editor.",
         "Los títulos largos de música se desplazan a 60 fps y el cálculo de profundidad corre en segundo plano sin trabar el editor.",
         ""},
    };
    drawGrid(more, accent, 0.0F);

  } else if (m_guideTab == 1) {
    // ── TAB 1: HOW IT WORKS & TOOLBAR ANATOMY ──
    // 4-step workflow banner
    const float stepH = 66.0F;
    cv.roundRect(rx, y, rw, stepH, 12, withA(accent, 0.08F), 1, withA(accent, 0.25F));
    struct Step {
      const char* n;
      const char* en;
      const char* es;
    };
    static const Step steps[] = {
        {"1", "Add (+)", "Añadir (+)"},
        {"2", "Place & layer", "Ubicar y capa"},
        {"3", "Tune style", "Ajustar estilo"},
        {"4", "Save scene", "Guardar escena"},
    };
    const float sw = (rw - 24) / 4.0F;
    for (int i = 0; i < 4; ++i) {
      const float sx = rx + 12 + i * sw + sw / 2;
      cv.circle(sx, y + 23, 11, accent);
      auto [nw, nh] = measure(steps[i].n, monoS);
      cv.text(steps[i].n, monoS, sx - nw / 2, y + 23 - nh / 2, onAccent);
      if (i < 3) cv.segment(sx + 15, y + 23, sx + sw - 15, y + 23, 1.4F, withA(accent, 0.45F));
      const std::string sl = es ? steps[i].es : steps[i].en;
      auto [lw, lh] = measure(sl, badgeS);
      cv.text(sl, badgeS, sx - lw / 2, y + 41, ink);
    }
    y += stepH + kCardGap + 2;

    cv.text(es ? "Qué hace cada botón de la barra" : "What each toolbar button does", cardTitleS, rx, y, ink);
    y += 24;

    struct ToolDesc {
      const char* icon;
      const char* nameEn;
      const char* nameEs;
      const char* descEn;
      const char* descEs;
    };
    static const ToolDesc tools[] = {
        {"plus", "Add widget", "Añadir widget", "Opens the widget gallery: clocks, visualizers, pets, text, and more.",
         "Abre la galería de widgets: relojes, visualizadores, mascotas, texto y más."},
        {"undo", "Undo / Redo", "Deshacer / Rehacer", "Step back or forward through moves, edits, and deletions.",
         "Retrocede o repite movimientos, cambios de estilo y eliminaciones."},
        {"magnet", "Magnet", "Imán", "Snaps edges and centers to nearby widgets and screen lines.",
         "Alinea bordes y centros automáticamente con otros widgets y guías."},
        {"grid", "Grid", "Rejilla", "Shows the placement grid and snaps movement to even steps.",
         "Muestra la cuadrícula y ajusta el movimiento a pasos regulares."},
        {"eye", "Clean preview", "Vista limpia", "Hides all editor chrome so you see the real desktop (or hold Space).",
         "Oculta toda la interfaz para ver el escritorio real (o mantén Espacio)."},
        {"scene", "Scenes", "Escenas", "Manage saved layouts, automatic rules, and import/export bundles.",
         "Administra perfiles guardados, reglas automáticas e importa/exporta paquetes."},
        {"image", "Wallpapers", "Fondos", "Switch static wallpapers, videos, or Workshop scenes from inside the editor.",
         "Cambia fondos de imagen, video o escenas de Workshop sin salir del editor."},
        {"layers", "Layers", "Capas", "Reorder stacking, group widgets, hide or lock items safely.",
         "Cambia el orden de apilado, agrupa widgets, ocúltalos o bloquéalos."},
        {"brush", "Depth brush", "Pincel de profundidad", "Paint or erase foreground areas so widgets tuck cleanly behind subjects.",
         "Pinta o borra zonas de primer plano para ocultar widgets tras el fondo."},
        {"gear", "Settings & keys", "Ajustes y atajos", "Full keyboard shortcut sheet, performance profile, and language.",
         "Tabla completa de atajos, perfil de rendimiento e idioma de la interfaz."},
    };
    for (size_t i = 0; i < std::size(tools); i += (twoCol ? 2 : 1)) {
      const float cardW = twoCol ? colW : rw;
      auto calcToolH = [&](const ToolDesc& td) {
        TextStyle ts = tabS;
        ts.maxWidth = std::max(80.0F, cardW - 58.0F);
        ts.maxLines = 2;
        TextStyle ds = bodyS;
        ds.size = 11.6F;
        ds.maxWidth = std::max(80.0F, cardW - 58.0F);
        ds.maxLines = 6;
        const float th = textHeight(es ? td.nameEs : td.nameEn, ts);
        const float dh = textHeight(es ? td.descEs : td.descEn, ds);
        return std::max(58.0F, 10.0F + th + 4.0F + dh + 11.0F);
      };
      const float hL = calcToolH(tools[i]);
      const float hR = (twoCol && i + 1 < std::size(tools)) ? calcToolH(tools[i + 1]) : 0.0F;
      const float rowH = std::max(hL, hR);
      auto drawTool = [&](float x, float w, const ToolDesc& td) {
        TextStyle ts = tabS;
        ts.maxWidth = std::max(80.0F, w - 58.0F);
        ts.maxLines = 2;
        TextStyle ds = bodyS;
        ds.size = 11.6F;
        ds.maxWidth = std::max(80.0F, w - 58.0F);
        ds.maxLines = 6;
        const std::string name = es ? td.nameEs : td.nameEn;
        const float th = textHeight(name, ts);
        cv.roundRect(x, y, w, rowH, 10, raised, 1, line);
        cv.circle(x + 22, y + rowH / 2, 14, withA(accent, 0.14F), 1, withA(accent, 0.35F));
        drawGuideIcon(cv, td.icon, x + 22, y + rowH / 2, accent);
        cv.text(name, ts, x + 44, y + 10, ink);
        cv.text(es ? td.descEs : td.descEn, ds, x + 44, y + 10 + th + 4, dim);
      };
      if (twoCol) {
        drawTool(rx, colW, tools[i]);
        if (i + 1 < std::size(tools)) drawTool(rx + colW + kCardGap, colW, tools[i + 1]);
      } else {
        drawTool(rx, rw, tools[i]);
      }
      y += rowH + 9;
    }

  } else if (m_guideTab == 2) {
    // ── TAB 2: WHAT YOU CAN CREATE ──
    const std::vector<GuideCardItem> caps = {
        {"", "", "Depth behind subjects", "Widgets tras el fondo",
         "Tuck clocks, text, or visualizers behind people and objects in photos or videos, and refine edges with the depth brush.",
         "Coloca relojes, texto o visualizadores detrás de personas u objetos en fotos y videos, y afina los bordes con el pincel.",
         "depth_brush"},
        {"", "", "Automatic scenes", "Escenas automáticas",
         "Switch entire layouts by time of day, active app, or workspace, and share complete setups as portable bundles.",
         "Cambia toda tu composición según la hora, la app activa o el escritorio, y comparte diseños completos en paquetes.",
         "scenes"},
        {"", "", "32+ audio visualizers", "32+ visualizadores y audio",
         "Reactive bars, halos, fire, waves, plus stereo level meters and spectrograms driven live by PipeWire.",
         "Barras, halos, fuego, ondas e instrumentos estéreo (nivel, onda y espectrograma) conectados en vivo a PipeWire.",
         "audio"},
        {"", "", "36 pets & dioramas", "36 mascotas y dioramas",
         "Chibi and pixel companions that react to notifications, battery, and breaks, alongside photographic dioramas.",
         "Compañeros en estilo chibi o pixel que reaccionan a notificaciones y batería, además de dioramas fotográficos.",
         "pets"},
        {"", "", "Shapes, text & clone", "Formas, texto y clonado",
         "39 Material shapes, wallpaper texture cloning, synced lyrics, editable notes, calendars, and local data widgets.",
         "39 formas, clonado de textura del fondo, letras sincronizadas, notas editables, calendario y widgets de datos locales.",
         "shapes"},
        {"", "", "Live Noctalia palette", "Paleta viva de Noctalia",
         "Colors adapt automatically to your current wallpaper (including video frames) or stay custom per widget.",
         "Los colores se adaptan solos a tu fondo actual (incluidos los videos) o puedes fijar una paleta propia por widget.",
         "palette"},
    };
    drawGrid(caps, accent, 52.0F);

  } else if (m_guideTab == 3) {
    // ── TAB 3: CURRENT LIMITATIONS ──
    const std::vector<GuideCardItem> limits = {
        {"WALLPAPER ENGINE", "WALLPAPER ENGINE", "No depth on WE scenes", "Profundidad bloqueada en escenas WE",
         "Depth masks and the brush only work on static images and video wallpapers; Wallpaper Engine scenes disable depth automatically.",
         "Las máscaras de profundidad y el pincel solo funcionan en imágenes y videos; las escenas de Wallpaper Engine la desactivan.",
         ""},
        {"ON DEMAND", "BAJO DEMANDA", "Dynamic video depth (.usvd)", "Profundidad dinámica en video",
         "Static reference depth is automatic with 0 playback cost. Per-frame dynamic depth (~0.75 s/frame) is generated on demand and can be canceled anytime.",
         "La referencia estática es automática y sin costo al reproducir. La dinámica por cuadro (~0,75 s/cuadro) se genera bajo demanda y es cancelable.",
         ""},
        {"BACKGROUND ONLY", "SOLO FONDO", "Reflection effect scope", "Alcance del efecto Reflejo",
         "Mirror/water reflection samples the wallpaper image above its top edge; it does not reflect open windows, videos, or other widgets.",
         "El reflejo de espejo o agua toma la imagen del fondo sobre su borde superior; no refleja ventanas abiertas, videos ni otros widgets.",
         ""},
        {"PRIVACY", "PRIVACIDAD", "Manual weather location", "Ubicación manual en Clima",
         "Undershell never geolocates you. Type your city in the Weather inspector to fetch forecasts from Open-Meteo.",
         "Undershell nunca rastrea tu ubicación. Escribe tu ciudad manualmente en el inspector de Clima (usa Open-Meteo).",
         ""},
        {"COMPOSITOR", "COMPOSITOR", "Blur behind transparent windows", "Ventanas transparentes y desenfoque",
         "If widgets seem invisible behind translucent windows, the compositor is blurring a cached wallpaper layer rather than the widget layer.",
         "Si los widgets no se ven tras una ventana translúcida, el compositor está desenfocando solo la capa del fondo, no es un fallo de Undershell.",
         ""},
        {"GPU BUDGET", "RENDIMIENTO GPU", "Heavy shaders on integrated GPUs", "Efectos pesados en GPU integrada",
         "Stacked blurs, large shadows, and dense particles cost GPU time. Open Settings (gear) and pick Auto or Eco if your laptop warms up.",
         "Varios desenfoques apilados o muchas partículas consumen GPU. En Ajustes (engrane), elige Auto o Eco si buscas menos consumo.",
         ""},
    };
    drawGrid(limits, amber, 0.0F);

  } else if (m_guideTab == 4) {
    // ── TAB 4: PRO TIPS ──
    struct TipRow {
      const char* keyEn;
      const char* keyEs;
      const char* titleEn;
      const char* titleEs;
      const char* descEn;
      const char* descEs;
    };
    static const TipRow tips[] = {
        {"Wheel", "Rueda", "Scroll directly on inspector rows", "Ajusta valores con la rueda",
         "Hover any number or style row in the inspector and scroll to nudge values or cycle options without clicking.",
         "Coloca el cursor sobre cualquier número o estilo del inspector y gira la rueda para cambiarlo al instante."},
        {"Grip drag", "Arrastrar barra", "Dock the toolbar vertically", "Barra vertical en un borde",
         "Drag the toolbar's grip dots to the left or right edge to stand it up vertically; double-click the grip to reset it.",
         "Arrastra los puntos de la barra hacia el borde izquierdo o derecho para volverla vertical; doble clic la devuelve a automática."},
        {"Hold Space", "Mantener Espacio", "Instant clean preview", "Vista limpia instantánea",
         "Hold Space anytime while editing to hide every panel and outline; release to return right where you were.",
         "Mantén Espacio en cualquier momento para ocultar paneles y marcos; suéltala para seguir editando de inmediato."},
        {"Double click", "Doble clic", "Edit one widget inside a group", "Edita un miembro del grupo",
         "Double-click any grouped widget to select and adjust just that piece without ungrouping the rest.",
         "Haz doble clic sobre un widget agrupado para moverlo o cambiarlo sin deshacer el grupo."},
        {"Box drag", "Caja de selección", "Select and align several widgets", "Alinea varios widgets a la vez",
         "Drag a selection box on empty desktop space (or Shift+click) to move, align, or group multiple widgets together.",
         "Arrastra una caja en un espacio libre (o usa Shift + clic) para mover, alinear o agrupar varios widgets juntos."},
        {"IJKL / ←→", "IJKL / ←→", "Navigate this guide with keyboard", "Navega esta guía con teclado",
         "Use ←/→ (or J/L) and 1–5 to switch tabs, ↑/↓ (or I/K) to scroll, and Esc to close.",
         "Usa ←/→ (o J/L) y las teclas 1–5 para cambiar de sección, ↑/↓ (o I/K) para desplazar y Esc para cerrar."},
    };
    float uniformPillW = 96.0F;
    for (const auto& t : tips) {
      auto [kw, kh] = measure(es ? t.keyEs : t.keyEn, monoS);
      uniformPillW = std::max(uniformPillW, kw + 22.0F);
    }
    uniformPillW = std::min(uniformPillW, rw * 0.34F);
    for (const auto& t : tips) {
      const std::string k = es ? t.keyEs : t.keyEn;
      const std::string ttl = es ? t.titleEs : t.titleEn;
      const std::string dsc = es ? t.descEs : t.descEn;
      auto [kw, kh] = measure(k, monoS);
      const float textW = std::max(120.0F, rw - uniformPillW - 38.0F);
      TextStyle ts = tabS;
      ts.maxWidth = textW;
      ts.maxLines = 2;
      TextStyle ds = bodyS;
      ds.maxWidth = textW;
      ds.maxLines = 8;
      const float th = textHeight(ttl, ts);
      const float dh = textHeight(dsc, ds);
      const float rowH = std::max(54.0F, 11.0F + th + 4.0F + dh + 11.0F);

      cv.roundRect(rx, y, rw, rowH, 11, raised, 1, line);
      cv.roundRect(rx + 12, y + (rowH - 26) / 2, uniformPillW, 26, 7, withA(accent, 0.16F), 1, withA(accent, 0.42F));
      cv.text(k, monoS, rx + 12 + (uniformPillW - kw) / 2, y + rowH / 2 - kh / 2, accent);
      cv.text(ttl, ts, rx + uniformPillW + 24, y + 11, ink);
      cv.text(dsc, ds, rx + uniformPillW + 24, y + 11 + th + 4, dim);
      y += rowH + 9;
    }
  }

  const float newContentH = 14.0F + (y - startY) + 18.0F;
  if (std::abs(newContentH - m_guideContentH) > 1.0F) {
    m_guideContentH = newContentH;
    markEditDirty();
  }

  // Subtle top/bottom scroll cues so clipped cards clearly read as scrollable
  const float maxScroll = std::max(0.0F, m_guideContentH - viewH);
  if (m_guideScroll > 2.0F) {
    cv.roundRect(P.x + sideW + 2, viewY, P.w - sideW - 14, 6, 0, withA(plate, 0.65F));
  }
  if (maxScroll > 2.0F && m_guideScroll < maxScroll - 4.0F) {
    cv.roundRect(P.x + sideW + 2, viewY + viewH - 18, P.w - sideW - 14, 18, 0, withA(plate, 0.72F));
    const float mx = P.x + sideW + (P.w - sideW) / 2.0F;
    const float my = viewY + viewH - 9.0F;
    cv.roundRect(mx - 18, my - 6, 36, 12, 6, withA(plate, 0.92F), 1, withA(accent, 0.45F));
    cv.triangle(mx - 4.5F, my - 2.0F, mx + 4.5F, my - 2.0F, mx, my + 3.0F, accent);
  }
  cv.clip();
}

}  // namespace undershell

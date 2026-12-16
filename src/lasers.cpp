// SPDX-License-Identifier: GPL-3.0-or-later
// Concert lasers: sweeping volumetric-feel light beams driven by the spectrum
// and kicks, drawn as tapered glowing strokes so only pixels near a beam cost
// GPU time on the Intel HD 520.
//   fan   - symmetrical beams fanning out from top-centre
//   cross - dual corner emitters sweeping in counter-phase across the stage
//   stage - three overhead emitters pulsing and fanning with the groove
#include "looks.hpp"

#include "perf.hpp"
#include "widget.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace undershell {

namespace {

class Lasers final : public StrokeLook {
public:
  void configure(const toml::table& t, const NoctaliaState& noct) override {
    const std::string mode = t["lasers_mode"].value_or(std::string("cross"));
    m_mode = mode == "fan" ? 0 : mode == "stage" ? 2 : 1;
    const std::string colors = t["lasers_colors"].value_or(std::string("theme"));
    m_colors = colors == "neon" ? 1 : colors == "concert" ? 2 : 0;
    m_primary = noct.color("primary", Color::fromHex("#66d9ff"));
    m_secondary = noct.color("tertiary", noct.color("secondary", Color::fromHex("#ff55b8")));
    m_beams = static_cast<int>(std::clamp<int64_t>(t["lasers_beams"].value_or(int64_t{8}), 4, 16));
    m_speed = std::clamp(t["lasers_speed"].value_or(1.0), 0.2, 3.0);
    m_width = std::clamp(t["lasers_width"].value_or(1.0), 0.5, 2.5);
    m_hits = std::clamp(t["halo_hits"].value_or(0.7), 0.0, 1.0);
    m_preview = t["lasers_preview"].value_or(-1.0);
    if (m_preview >= 0) {
      m_time = m_preview;
      m_energy = 0.72;
      m_flash = 0.65;
      m_live = true;
    }
  }

  void tick(const Beat& b) override {
    if (m_preview >= 0) return;
    const double dt = b.dt;
    m_live = b.live;
    m_bands = b.bands;
    const double target = b.live ? std::clamp(b.energy * 1.45, 0.0, 1.0) : 0.14;
    m_energy += (target - m_energy) * std::min(1.0, dt * 4.0);
    m_flash *= std::exp(-dt * 4.5);
    if (b.kick) {
      const double k = std::clamp(b.strength, 0.3, 1.0) * m_hits / 0.7;
      m_flash = std::max(m_flash, k);
      m_sweepDir = m_sweepDir * -1.0;
      m_kickPhase += 0.35 * k;
    }
    m_time += dt * m_speed * (0.45 + 1.15 * m_energy + 0.8 * m_flash);
  }

  void draw(const DrawContext& ctx, float opacity) override {
    const float W = ctx.w, H = ctx.h;
    const float ui = std::clamp(std::min(W, H) / 360.0F, 0.55F, 2.0F) * static_cast<float>(m_width);
    const int total = m_preview >= 0 ? m_beams : std::max(4, static_cast<int>(std::lround(m_beams * std::max(0.5F, perfKnobs().particles))));
    const float len = std::hypot(W, H) * 1.08F;
    const float t = static_cast<float>(m_time + m_kickPhase);
    const float en = static_cast<float>(m_energy);
    const float fl = static_cast<float>(m_flash);

    auto bandAt = [&](float u) {
      if (!m_bands || m_bands->empty()) return 0.45F + 0.35F * std::sin(u * 5.0F + t * 2.0F);
      const size_t i = std::min(m_bands->size() - 1, static_cast<size_t>(std::clamp(u, 0.0F, 0.99F) * static_cast<float>(m_bands->size()) * 0.75F));
      return std::clamp((*m_bands)[i], 0.0F, 1.0F);
    };

    m_bankA.clear();
    m_bankB.clear();

    auto emitBank = [&](std::vector<Stroke>& dst, float ox, float oy, int count, float centerAngle, float spread, float phase, float dir) {
      // Emitter hotspot dot
      dst.push_back({ox, oy, ox, oy, (3.2F + 2.4F * fl) * ui, 0.95F});
      for (int i = 0; i < count; ++i) {
        const float u = count > 1 ? static_cast<float>(i) / static_cast<float>(count - 1) : 0.5F;
        const float centered = u * 2.0F - 1.0F;
        const float b = bandAt(u);
        const float sweep = std::sin(t * 0.85F + phase + centered * 0.65F) * 0.24F * dir;
        const float ang = centerAngle + centered * spread * (0.78F + 0.28F * en + 0.16F * fl) + sweep;
        const float ex = ox + std::cos(ang) * len;
        const float ey = oy + std::sin(ang) * len;
        const float intensity = std::clamp(0.32F + 0.52F * b + 0.42F * fl + 0.18F * en, 0.22F, 1.15F);
        const float w0 = (0.75F + 0.65F * b) * ui;
        const float w1 = (3.4F + 5.2F * b + 3.0F * fl) * ui;
        dst.push_back({ox, oy, ex, ey, w0, intensity, w1});
      }
    };

    constexpr float kPi = std::numbers::pi_v<float>;
    if (m_mode == 0) {  // fan: one overhead bank split into alternating colours
      const int half = std::max(2, total / 2);
      emitBank(m_bankA, W * 0.5F, H * 0.03F, half, kPi * 0.5F, 0.92F, 0.0F, 1.0F);
      emitBank(m_bankB, W * 0.5F, H * 0.03F, total - half, kPi * 0.5F, 0.72F, 1.6F, -1.0F);
    } else if (m_mode == 1) {  // cross: two upper corners sweeping across each other
      const int half = std::max(2, total / 2);
      emitBank(m_bankA, W * 0.06F, H * 0.04F, half, kPi * 0.30F, 0.42F, 0.0F, 1.0F);
      emitBank(m_bankB, W * 0.94F, H * 0.04F, total - half, kPi * 0.70F, 0.42F, 1.3F, -1.0F);
    } else {  // stage: three overhead fixtures
      const int side = std::max(2, total / 3);
      const int mid = std::max(2, total - 2 * side);
      emitBank(m_bankA, W * 0.18F, H * 0.03F, side, kPi * 0.42F, 0.38F, 0.0F, 1.0F);
      emitBank(m_bankB, W * 0.50F, H * 0.03F, mid, kPi * 0.50F, 0.52F, 1.1F, -1.0F);
      emitBank(m_bankA, W * 0.82F, H * 0.03F, side, kPi * 0.58F, 0.38F, 2.2F, 1.0F);
    }

    Color colA, colB;
    if (m_colors == 1) {  // neon
      colA = Color{0.18F, 0.92F, 1.0F, 1};
      colB = Color{1.0F, 0.24F, 0.72F, 1};
    } else if (m_colors == 2) {  // concert
      colA = Color{0.20F, 1.0F, 0.48F, 1};
      colB = Color{0.25F, 0.55F, 1.0F, 1};
    } else {  // theme
      colA = m_primary;
      colB = m_secondary;
    }

    StrokeRenderer::Look look;
    look.mode = StrokeRenderer::Mode::Light;
    look.glow = 12.0F * ui;
    look.opacity = opacity;
    setColours(look, lighter(colA, 0.78F), colA);
    m_renderer.draw(m_bankA, W, H, look);
    setColours(look, lighter(colB, 0.78F), colB);
    m_renderer.draw(m_bankB, W, H, look);
  }

  [[nodiscard]] bool visible() const override { return true; }
  [[nodiscard]] bool moving() const override { return m_preview < 0; }
  [[nodiscard]] double idleFrame() const override { return 1.0 / 24; }

private:
  int m_mode = 1, m_colors = 0, m_beams = 8;
  double m_speed = 1.0, m_width = 1.0, m_hits = 0.7, m_preview = -1.0;
  double m_time = 0.0, m_energy = 0.14, m_flash = 0.0, m_kickPhase = 0.0, m_sweepDir = 1.0;
  bool m_live = false;
  Color m_primary, m_secondary;
  const std::vector<float>* m_bands = nullptr;
  std::vector<Stroke> m_bankA, m_bankB;
  StrokeRenderer m_renderer;
};

}  // namespace

std::unique_ptr<StrokeLook> makeLasers() { return std::make_unique<Lasers>(); }

}  // namespace undershell

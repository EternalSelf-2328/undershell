// SPDX-License-Identifier: GPL-3.0-or-later
// Reactive bubbles: rising translucent soap/water bubbles with specular crescent
// highlights that pulse with their frequency band and pop into expanding rings
// on strong beats. Drawn with Canvas SDF circles & arcs (very cheap on HD 520).
#include "looks.hpp"

#include "canvas.hpp"
#include "perf.hpp"
#include "widget.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace undershell {

namespace {

Color withA(Color c, float a) {
  c.a *= a;
  return c;
}

class Bubbles final : public StrokeLook {
public:
  void configure(const toml::table& t, const NoctaliaState& noct) override {
    const std::string colors = t["bubbles_colors"].value_or(std::string("theme"));
    m_colors = colors == "ocean" ? 1 : colors == "neon" ? 2 : 0;
    m_primary = noct.color("primary", Color::fromHex("#70d6ff"));
    m_secondary = noct.color("tertiary", noct.color("secondary", Color::fromHex("#ff8fab")));
    const int count = static_cast<int>(std::clamp<int64_t>(t["bubbles_count"].value_or(int64_t{36}), 12, 80));
    m_size = std::clamp(t["bubbles_size"].value_or(1.0), 0.5, 2.0);
    m_speed = std::clamp(t["bubbles_speed"].value_or(1.0), 0.2, 3.0);
    m_hits = std::clamp(t["halo_hits"].value_or(0.7), 0.0, 1.0);
    m_preview = t["bubbles_preview"].value_or(-1.0);
    m_count = count;
    const int want = m_preview >= 0 ? count : std::max(10, static_cast<int>(std::lround(count * perfKnobs().particles)));
    if (want != m_seeded) seed(want);
    if (m_preview >= 0) {
      m_time = m_preview;
      m_energy = 0.65;
      m_flash = 0.55;
      m_pops.clear();
      m_pops.push_back({0.32F, 0.42F, 26.0F, 0.55F, 0});
      m_pops.push_back({0.70F, 0.36F, 22.0F, 0.40F, 1});
    }
  }

  void tick(const Beat& b) override {
    if (m_preview >= 0) return;
    if (const int want = std::max(10, static_cast<int>(std::lround(m_count * perfKnobs().particles))); want != m_seeded) seed(want);
    const double dt = b.dt;
    m_time += dt;
    m_live = b.live;
    m_bands = b.bands;
    const double target = b.live ? std::clamp(b.energy * 1.4, 0.0, 1.0) : 0.12;
    m_energy += (target - m_energy) * std::min(1.0, dt * 3.5);
    m_flash *= std::exp(-dt * 4.5);

    const float vScale = static_cast<float>(m_speed * (0.07 + 0.14 * m_energy + 0.12 * m_flash) * dt);
    for (auto& p : m_bubbles) {
      p.y -= p.vy * vScale;
      if (p.y < -0.12F) {
        p.y = 1.12F;
        p.x = m_rng.range(0.06F, 0.94F);
      }
    }

    if (b.kick && !m_bubbles.empty()) {
      const double k = std::clamp(b.strength, 0.3, 1.0) * m_hits / 0.7;
      m_flash = std::max(m_flash, k);
      if (k > 0.45 && m_pops.size() < 8) {
        const size_t pick = static_cast<size_t>(m_rng.next() * static_cast<float>(m_bubbles.size())) % m_bubbles.size();
        auto& pb = m_bubbles[pick];
        if (pb.y > 0.12F && pb.y < 0.88F) {
          m_pops.push_back({pb.x, pb.y, pb.r, 1.0F, pb.tone});
          pb.y = 1.12F;
          pb.x = m_rng.range(0.06F, 0.94F);
        }
      }
    }
    for (auto& pop : m_pops) pop.life -= static_cast<float>(dt) / 0.55F;
    std::erase_if(m_pops, [](const Pop& p) { return p.life <= 0.0F; });
  }

  void draw(const DrawContext& ctx, float opacity) override {
    const float W = ctx.w, H = ctx.h;
    const float ui = std::clamp(std::min(W, H) / 300.0F, 0.55F, 2.0F) * static_cast<float>(m_size);
    const float t = static_cast<float>(m_time);

    Color colA, colB;
    if (m_colors == 1) {  // ocean
      colA = Color{0.35F, 0.85F, 1.0F, 1};
      colB = Color{0.58F, 0.96F, 0.88F, 1};
    } else if (m_colors == 2) {  // neon
      colA = Color{0.25F, 0.94F, 1.0F, 1};
      colB = Color{1.0F, 0.38F, 0.82F, 1};
    } else {  // theme
      colA = m_primary;
      colB = m_secondary;
    }

    auto bandAt = [&](float u) {
      if (!m_bands || m_bands->empty()) return 0.35F + 0.25F * std::sin(u * 6.0F + t * 1.8F);
      const size_t i = std::min(m_bands->size() - 1, static_cast<size_t>(std::clamp(u, 0.0F, 0.99F) * static_cast<float>(m_bands->size()) * 0.8F));
      return std::clamp((*m_bands)[i], 0.0F, 1.0F);
    };

    Canvas& c = m_canvas;
    c.begin(W, H, ctx.scale, nullptr);

    for (const auto& b : m_bubbles) {
      const float wobble = std::sin(t * (1.2F + b.vy * 0.9F) + b.phase) * 0.024F;
      const float bx = (b.x + wobble) * W;
      const float by = b.y * H;
      const float lv = bandAt(b.band);
      const float r = b.r * ui * (1.0F + 0.32F * lv + 0.18F * static_cast<float>(m_flash));
      if (by + r < -4 || by - r > H + 4) continue;
      const Color base = b.tone == 0 ? colA : colB;
      // Soft ambient glow + translucent bubble shell + crisp specular rim
      c.circle(bx, by, r * 1.18F, withA(base, (0.05F + 0.07F * lv) * opacity));
      c.circle(bx, by, r, withA(base, (0.10F + 0.12F * lv) * opacity), std::max(1.2F, r * 0.09F),
               withA(lighter(base, 0.45F), (0.58F + 0.32F * lv) * opacity));
      // Specular crescent highlight on upper-left arc (canvas angles: 0 = 12 o'clock, clockwise)
      c.arc(bx, by, r * 0.70F, std::max(1.1F, r * 0.12F), 5.15F, 5.95F, Color{1, 1, 1, (0.58F + 0.25F * lv) * opacity}, true);
      // Tiny lower-right counter-reflection dot
      c.circle(bx + r * 0.36F, by + r * 0.38F, std::max(1.2F, r * 0.10F), withA(lighter(base, 0.75F), 0.45F * opacity));
    }

    // Popping burst rings & droplets
    for (const auto& p : m_pops) {
      const float age = 1.0F - p.life;
      const float px = p.x * W, py = p.y * H;
      const float rr = p.r * ui * (1.1F + age * 1.45F);
      const Color base = p.tone == 0 ? colA : colB;
      c.circle(px, py, rr, Color{0, 0, 0, 0}, std::max(1.2F, 2.6F * p.life * ui), withA(lighter(base, 0.5F), p.life * 0.85F * opacity));
      for (int k = 0; k < 6; ++k) {
        const float a = static_cast<float>(k) * (6.2831853F / 6.0F) + age * 0.5F;
        const float dx = px + std::cos(a) * rr * 1.15F;
        const float dy = py + std::sin(a) * rr * 1.15F;
        c.circle(dx, dy, std::max(1.2F, 2.8F * p.life * ui), withA(Color{1, 1, 1, 1}, p.life * 0.85F * opacity));
      }
    }
  }

  [[nodiscard]] bool visible() const override { return true; }
  [[nodiscard]] bool moving() const override { return m_preview < 0; }
  [[nodiscard]] double idleFrame() const override { return 1.0 / 24; }

private:
  struct Bubble {
    float x = 0.5F, y = 0.5F, r = 14.0F, vy = 1.0F, phase = 0.0F, band = 0.0F;
    int tone = 0;
  };
  struct Pop {
    float x = 0.5F, y = 0.5F, r = 18.0F, life = 1.0F;
    int tone = 0;
  };
  void seed(int count) {
    m_seeded = count;
    BoltRandom r(4242);
    m_bubbles.assign(static_cast<size_t>(count), {});
    for (size_t i = 0; i < m_bubbles.size(); ++i) {
      auto& b = m_bubbles[i];
      b.x = r.range(0.07F, 0.93F);
      b.y = r.range(0.04F, 0.96F);
      const float k = r.next();
      b.r = 7.0F + 22.0F * k * k;
      b.vy = 0.55F + 1.1F * (1.0F - k * 0.55F);
      b.phase = r.range(0.0F, 6.2831853F);
      b.band = r.next();
      b.tone = (i % 3 == 0) ? 1 : 0;
    }
  }

  int m_colors = 0, m_count = 36, m_seeded = 0;
  double m_size = 1.0, m_speed = 1.0, m_hits = 0.7, m_preview = -1.0;
  double m_time = 0.0, m_energy = 0.12, m_flash = 0.0;
  bool m_live = false;
  Color m_primary, m_secondary;
  const std::vector<float>* m_bands = nullptr;
  std::vector<Bubble> m_bubbles;
  std::vector<Pop> m_pops;
  BoltRandom m_rng{777};
  Canvas m_canvas;
};

}  // namespace

std::unique_ptr<StrokeLook> makeBubbles() { return std::make_unique<Bubbles>(); }

}  // namespace undershell

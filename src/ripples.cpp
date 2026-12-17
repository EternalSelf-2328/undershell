// SPDX-License-Identifier: GPL-3.0-or-later
// Ripples on water: every kick drops a drop that opens concentric rings,
// slowing as they spread and fading; smaller drops fall between kicks with
// the music. Default water mode renders analytically in a single GLES 3.00
// shader pass with sunlit wave crests, cool refraction troughs, and zero
// polygonal aliasing on Intel HD 520. Manga mode keeps crisp ink strokes.
#include "looks.hpp"

#include "gl.hpp"
#include "widget.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

namespace undershell {

namespace {

constexpr double kLife = 1.8;

constexpr const char* kRipplesVert = R"(#version 300 es
precision highp float;
const vec2 kPos[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
out vec2 v_uv;
void main() {
  vec2 p = kPos[gl_VertexID];
  v_uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
  gl_Position = vec4(p, 0.0, 1.0);
}
)";

constexpr const char* kRipplesFrag = R"(#version 300 es
precision highp float;

in vec2 v_uv;
out vec4 fragColor;

uniform vec2 u_surface;
uniform float u_ui;
uniform float u_squash;
uniform int u_rings;
uniform int u_dropCount;
uniform vec4 u_drops[10];   // xy = center px, z = maxR px, w = strength
uniform float u_ages[10];
uniform vec3 u_tint;
uniform float u_opacity;

vec4 over(vec4 top, vec4 bot) {
  return vec4(top.rgb + bot.rgb * (1.0 - top.a), top.a + bot.a * (1.0 - top.a));
}

void main() {
  vec2 px = v_uv * u_surface;
  float squash = max(0.1, u_squash);
  vec2 lightDir = normalize(vec2(-0.45, -0.89));

  vec3 troughCol = mix(u_tint * 0.34, vec3(0.08, 0.20, 0.34), 0.52);
  vec3 crestBase = mix(u_tint, vec3(0.92, 0.98, 1.0), 0.45);
  vec3 specWhite = vec3(0.97, 0.995, 1.0);

  vec4 outCol = vec4(0.0);

  for (int i = 0; i < 10; ++i) {
    if (i >= u_dropCount) break;
    float age = u_ages[i];
    if (age < 0.0) continue;

    vec2 c = u_drops[i].xy;
    float R = u_drops[i].z;
    float s = u_drops[i].w;

    // Elliptical water-plane coordinates (perspective-foreshortened)
    vec2 q = vec2(px.x - c.x, (px.y - c.y) / squash);
    float dist = length(q);
    if (dist > R + 16.0 * u_ui) continue;

    vec2 nDir = q / max(dist, 1e-4);
    // Perspective Fresnel catch-light: near rim (bottom, nDir.y > 0) catches sky light,
    // plus subtle directional top-left specular glints
    float nearLit = 0.56 + 0.44 * max(0.0, nDir.y);
    float specAng = pow(max(0.0, dot(nDir, vec2(-0.38, 0.92))), 6.0) * 0.55
                  + pow(max(0.0, dot(nDir, lightDir)), 5.0) * 0.32;

    float lifeFade = pow(max(0.0, 1.0 - age / 1.8), 1.5);

    for (int k = 0; k < 4; ++k) {
      if (k >= u_rings) break;
      float t = age - 0.13 * float(k);
      if (t <= 0.0) continue;

      float rk = R * (1.0 - exp(-t / 0.6));
      float I = s * lifeFade * pow(0.84, float(k)) * min(1.0, t / 0.05);
      if (I < 0.015 || rk < 1.0) continue;

      // Wave width gently widens as the ripple spreads and relaxes
      float waveW = (1.65 + 1.35 * (rk / max(R, 1.0))) * u_ui;
      float dr = dist - rk;

      // Subtle trailing water trough shadow (adds depth & legibility on light wallpapers)
      float trough = exp(-pow((dr + waveW * 1.15) / (waveW * 1.45), 2.0));
      float troughA = clamp(trough * I * 0.44, 0.0, 0.62);
      if (troughA > 0.004) {
        outCol = over(vec4(troughCol * troughA, troughA), outCol);
      }

      // Crisp sunlit water wave crest with shimmering near-side specular glint
      float crest = exp(-pow(dr / waveW, 2.0));
      float sharpRidge = exp(-pow(dr / max(0.75, waveW * 0.38), 2.0));
      vec3 cCol = mix(crestBase, specWhite, clamp(sharpRidge * 0.72 + specAng * 0.65, 0.0, 1.0));
      float crestA = clamp((crest * 0.74 + sharpRidge * 0.52 + sharpRidge * specAng * 0.35) * I * nearLit, 0.0, 0.96);
      if (crestA > 0.004) {
        outCol = over(vec4(cCol * crestA, crestA), outCol);
      }
    }

    // Impact crown droplet at the centre right when the drop hits
    if (age < 0.14) {
      float sp = 1.0 - age / 0.14;
      float dCen = length(px - c);
      float spR = (2.4 + 3.6 * s) * u_ui * sp;
      float spM = 1.0 - smoothstep(spR * 0.4, spR + 1.0, dCen);
      float spA = clamp(spM * sp * s * 0.92, 0.0, 1.0);
      if (spA > 0.004) {
        outCol = over(vec4(specWhite * spA, spA), outCol);
      }
    }
  }

  outCol *= u_opacity;
  if (outCol.a < 0.002) discard;
  fragColor = outCol;
}
)";

class Ripples final : public StrokeLook {
public:
  void configure(const toml::table& t, const NoctaliaState& noct) override {
    m_manga = t["ripple_style"].value_or(std::string("flash")) == "manga";
    m_themed = t["ripple_colors"].value_or(std::string("water")) == "theme";
    m_flatten = std::clamp(t["ripple_flatten"].value_or(0.6), 0.0, 0.9);
    m_rings = static_cast<int>(std::clamp<int64_t>(t["ripple_rings"].value_or(int64_t{3}), 1, 4));
    m_amount = std::clamp(t["ripple_amount"].value_or(0.3), 0.0, 1.0);
    m_size = std::clamp(t["ripple_size"].value_or(0.6), 0.2, 1.0);
    m_hits = std::clamp(t["halo_hits"].value_or(0.7), 0.0, 1.0);
    m_theme = noct.color("primary");
    m_preview = t["ripple_preview"].value_or(-1.0);
    if (m_preview >= 0) {
      for (Drop& d : m_drops) d.age = -1;
      m_drops[0] = {0.5F, 0.5F, m_preview, 1.0};
    }
  }

  void tick(const Beat& b) override {
    if (m_preview >= 0) return;
    m_live = b.live;
    for (Drop& d : m_drops)
      if (d.age >= 0 && (d.age += b.dt) > kLife) d.age = -1;
    if (b.kick) drop(std::clamp(b.strength * std::clamp(m_hits / 0.7, 0.3, 1.45), 0.3, 1.0));
    m_rain += b.dt * m_amount * (b.live ? 1 + 3 * b.energy : 0.5);
    while (m_rain >= 1) {
      m_rain -= 1;
      drop(0.3 + 0.15 * m_rng.next());
    }
  }

  void draw(const DrawContext& ctx, float opacity) override {
    const float W = ctx.w, H = ctx.h;
    const float ui = std::clamp(std::min(W, H) / 250.0F, 0.7F, 2.2F);
    const float squash = 1 - static_cast<float>(m_flatten);
    const float maxR = static_cast<float>(m_size) * std::min(W / 2, H / 2 / squash);

    // Default water mode: single-pass analytic GLES 3.00 water-surface wave shader
    if (!m_manga) {
      std::array<float, 40> dropVec{};
      std::array<float, 10> ageVec{};
      int count = 0;
      for (const Drop& d : m_drops) {
        if (d.age < 0 || count >= 10) continue;
        const float s = static_cast<float>(d.strength);
        const float R = maxR * std::sqrt(s);
        const float cx = std::clamp(d.x * W, std::min(W / 2, R), std::max(W / 2, W - R));
        const float cy = std::clamp(d.y * H, std::min(H / 2, R * squash), std::max(H / 2, H - R * squash));
        dropVec[count * 4 + 0] = cx;
        dropVec[count * 4 + 1] = cy;
        dropVec[count * 4 + 2] = R;
        dropVec[count * 4 + 3] = s;
        ageVec[count] = static_cast<float>(d.age);
        ++count;
      }
      if (count == 0) return;

      if (!m_prog.valid()) m_prog.create(kRipplesVert, kRipplesFrag, "water_ripples");
      if (!m_prog.valid()) return;

      const Color tint = m_themed ? m_theme : Color{0.38F, 0.74F, 0.96F, 1.0F};
      glUseProgram(m_prog.id());
      glUniform2f(m_prog.uniform("u_surface"), W, H);
      glUniform1f(m_prog.uniform("u_ui"), ui);
      glUniform1f(m_prog.uniform("u_squash"), squash);
      glUniform1i(m_prog.uniform("u_rings"), m_rings);
      glUniform1i(m_prog.uniform("u_dropCount"), count);
      glUniform4fv(m_prog.uniform("u_drops"), 10, dropVec.data());
      glUniform1fv(m_prog.uniform("u_ages"), 10, ageVec.data());
      glUniform3f(m_prog.uniform("u_tint"), tint.r, tint.g, tint.b);
      glUniform1f(m_prog.uniform("u_opacity"), opacity);

      glEnable(GL_BLEND);
      glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
      drawUnitQuad();
      glDisable(GL_BLEND);
      return;
    }

    // Manga ink style: crisp bold ink strokes
    m_strokes.clear();
    for (const Drop& d : m_drops) {
      if (d.age < 0) continue;
      const float s = static_cast<float>(d.strength), R = maxR * std::sqrt(s);
      const float cx = std::clamp(d.x * W, std::min(W / 2, R), std::max(W / 2, W - R));
      const float cy = std::clamp(d.y * H, std::min(H / 2, R * squash), std::max(H / 2, H - R * squash));
      for (int k = 0; k < m_rings; ++k) {
        const double t = d.age - 0.13 * k;
        if (t <= 0) continue;
        const float r = R * static_cast<float>(1 - std::exp(-t / 0.6));
        const float I = s * static_cast<float>(std::pow(std::max(0.0, 1 - d.age / kLife), 1.6) * std::pow(0.82, k) *
                                               std::min(1.0, t / 0.05));
        if (I < 0.02F || r < 1) continue;
        const int n = std::clamp(static_cast<int>(r / 3), 24, 72);
        for (int i = 0; i < n; ++i) {
          const float a0 = 2 * std::numbers::pi_v<float> * i / n, a1 = 2 * std::numbers::pi_v<float> * (i + 1) / n;
          const float lit = 0.55F + 0.45F * std::max(0.0F, std::sin((a0 + a1) / 2));
          const float v = I * lit > 0.06F ? 0.35F + 0.8F * I * lit : 0.0F;
          m_strokes.push_back({cx + std::cos(a0) * r, cy + std::sin(a0) * r * squash, cx + std::cos(a1) * r,
                               cy + std::sin(a1) * r * squash, 2.0F * ui, v});
        }
      }
      if (d.age < 0.12) {
        const float k = static_cast<float>(1 - d.age / 0.12);
        m_strokes.push_back({cx, cy, cx, cy, (2 + 4 * s) * ui * k, s});
      }
    }
    StrokeRenderer::Look look;
    look.mode = StrokeRenderer::Mode::Ink;
    look.glow = 5 * ui;
    look.ink = 1.2F * ui;
    look.opacity = opacity;
    if (m_themed) setColours(look, lighter(m_theme, 0.75F), m_theme);
    else setColours(look, Color{0.92F, 0.97F, 1, 1}, Color{0.45F, 0.75F, 0.95F, 1});
    m_renderer.draw(m_strokes, W, H, look);
  }

  [[nodiscard]] bool visible() const override { return alive(); }
  [[nodiscard]] bool moving() const override { return alive(); }
  [[nodiscard]] double idleFrame() const override { return m_amount > 0 ? 0.25 : 1e18; }

private:
  struct Drop {
    float x = 0.5F, y = 0.5F;
    double age = -1, strength = 0;
  };
  [[nodiscard]] bool alive() const {
    for (const Drop& d : m_drops)
      if (d.age >= 0) return true;
    return false;
  }
  void drop(double strength) {
    size_t slot = 0;
    for (size_t i = 0; i < m_drops.size(); ++i) {
      if (m_drops[i].age < 0) {
        slot = i;
        break;
      }
      if (m_drops[i].age > m_drops[slot].age) slot = i;
    }
    m_drops[slot] = {0.12F + 0.76F * m_rng.next(), 0.15F + 0.7F * m_rng.next(), 0, strength};
  }

  bool m_manga = false, m_themed = false, m_live = false;
  double m_flatten = 0.6, m_amount = 0.3, m_size = 0.6, m_hits = 0.7, m_preview = -1, m_rain = 0;
  int m_rings = 3;
  Color m_theme;
  BoltRandom m_rng{77};
  std::array<Drop, 10> m_drops{};
  std::vector<Stroke> m_strokes;
  StrokeRenderer m_renderer;
  Program m_prog;
};

}  // namespace

std::unique_ptr<StrokeLook> makeRipples() { return std::make_unique<Ripples>(); }

}  // namespace undershell

// SPDX-License-Identifier: GPL-3.0-or-later
// Concert lasers: single-pass GLSL ES 3.00 volumetric light cones with distance
// attenuation, 2-octave atmospheric haze, anamorphic emitter lens flares, and
// filmic highlight compression so crossing beams bloom cleanly on Intel HD 520.
//   fan   - symmetrical beams fanning out from top-centre
//   cross - dual corner emitters sweeping in counter-phase across the stage
//   stage - three overhead emitters pulsing and fanning with the groove
#include "looks.hpp"

#include "gl.hpp"
#include "perf.hpp"
#include "widget.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <vector>

namespace undershell {

namespace {

constexpr const char* kLasersVert = R"(#version 300 es
precision highp float;
const vec2 kPos[3] = vec2[](vec2(-1.0, -1.0), vec2(3.0, -1.0), vec2(-1.0, 3.0));
out vec2 v_uv;
void main() {
  vec2 p = kPos[gl_VertexID];
  v_uv = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
  gl_Position = vec4(p, 0.0, 1.0);
}
)";

constexpr const char* kLasersFrag = R"(#version 300 es
precision highp float;

in vec2 v_uv;
out vec4 fragColor;

uniform vec2 u_surface;
uniform float u_time;
uniform float u_opacity;
uniform float u_energy;
uniform float u_flash;
uniform vec3 u_colA;
uniform vec3 u_colB;
uniform int u_beamCount;
uniform vec4 u_beams[16];     // xy = origin px, zw = unit direction
uniform vec4 u_beamP[16];     // x = w0, y = w1, z = intensity, w = bank (0 or 1)
uniform int u_emitCount;
uniform vec4 u_emitters[3];   // xy = origin px, z = power, w = bank (0 or 1)

float hash21(vec2 p) {
  p = fract(p * vec2(127.1, 311.7));
  p += dot(p, p + 34.23);
  return fract(p.x * p.y);
}

float vnoise(vec2 p) {
  vec2 i = floor(p);
  vec2 f = fract(p);
  vec2 u = f * f * (3.0 - 2.0 * f);
  return mix(mix(hash21(i), hash21(i + vec2(1.0, 0.0)), u.x),
             mix(hash21(i + vec2(0.0, 1.0)), hash21(i + vec2(1.0, 1.0)), u.x), u.y);
}

// Lightweight 2-octave FBM for drifting concert smoke/haze (cheap on HD 520)
float hazeFbm(vec2 p) {
  float v = 0.0;
  v += 0.65 * vnoise(p);
  v += 0.35 * vnoise(p * 2.13 + vec2(7.3, -4.1));
  return v;
}

void main() {
  vec2 px = v_uv * u_surface;
  float maxLen = length(u_surface) * 1.05;
  float ui = clamp(min(u_surface.x, u_surface.y) / 300.0, 0.55, 2.0);

  // Subtle atmospheric haze field illuminated only where laser cones pass through
  float haze = 0.62 + 0.58 * hazeFbm(px * (0.011 / ui) + vec2(u_time * 0.24, -u_time * 0.16));
  float fineDust = 0.85 + 0.30 * vnoise(px * (0.036 / ui) - vec2(u_time * 0.35, u_time * 0.18));

  vec3 acc = vec3(0.0);

  // 1. Volumetric laser cones with distance expansion & attenuation
  for (int i = 0; i < 16; ++i) {
    if (i >= u_beamCount) break;
    vec2 orig = u_beams[i].xy;
    vec2 dir = u_beams[i].zw;
    vec2 rel = px - orig;
    float t = dot(rel, dir);
    if (t < -6.0) continue;

    float perp = abs(rel.x * (-dir.y) + rel.y * dir.x);
    float tf = clamp(max(0.0, t) / maxLen, 0.0, 1.0);
    float w0 = u_beamP[i].x;
    float w1 = u_beamP[i].y;
    float inten = u_beamP[i].z;
    vec3 bCol = mix(u_colA, u_colB, u_beamP[i].w);

    // Cone expands smoothly with distance
    float halfW = mix(w0, w1, pow(tf, 0.88));
    // Physical distance attenuation (brightest near projector, softens across room)
    float atten = exp(-tf * 1.45) * smoothstep(-4.0, 10.0, t);

    // Sharp incandescent laser core + wide volumetric haze sheath
    float coreW = max(1.1, halfW * 0.22);
    float core = exp(-pow(perp / coreW, 2.0)) * 0.92;
    float sheath = exp(-perp / max(2.8, halfW * 1.55)) * (0.34 * haze);
    float wideScatter = exp(-perp / max(8.0, halfW * 3.8)) * (0.095 * haze * fineDust);

    vec3 beamLight = bCol * ((sheath + wideScatter) * inten * atten)
                   + mix(bCol, vec3(1.0, 0.99, 0.98), 0.58) * (core * inten * atten);
    acc += beamLight;
  }

  // 2. Projector emitter lens flares (incandescent core + anamorphic horizontal streak + bloom)
  for (int e = 0; e < 3; ++e) {
    if (e >= u_emitCount) break;
    vec2 em = u_emitters[e].xy;
    float pwr = u_emitters[e].z;
    vec3 eCol = mix(u_colA, u_colB, u_emitters[e].w);
    vec2 d = (px - em) / ui;
    float dist = length(d);

    float bulb = exp(-dist * 0.28) * 1.35;
    float halo = exp(-dist * 0.055) * (0.32 + 0.22 * u_flash) * haze;
    // Crisp anamorphic horizontal lens-flare streak
    float anam = exp(-abs(d.y) * 0.55) * exp(-abs(d.x) * 0.022) * (0.65 + 0.45 * u_flash);
    // Subtle diagonal starburst rays
    float diag1 = exp(-abs(d.x * 0.707 - d.y * 0.707) * 0.65) * exp(-dist * 0.065) * 0.24;
    float diag2 = exp(-abs(d.x * 0.707 + d.y * 0.707) * 0.65) * exp(-dist * 0.065) * 0.24;

    acc += mix(eCol, vec3(1.0), 0.78) * (bulb * pwr)
         + eCol * ((halo + diag1 + diag2) * pwr)
         + mix(eCol, vec3(1.0, 0.98, 1.0), 0.52) * (anam * pwr);
  }

  // 3. Soft filmic highlight compression so crossing beams glow cleanly to white-hot cores
  vec3 col = acc / (1.0 + acc * 0.48);
  // Subtle warm-white lift at high-energy beam intersections & emitter cores
  float accPeak = max(acc.r, max(acc.g, acc.b));
  col = mix(col, vec3(1.0, 0.99, 0.98), smoothstep(0.95, 1.75, accPeak) * 0.48);

  // True emissive premultiplied alpha: RGB carries the exact emitted radiance `col`
  // (never squared by alpha, never turns muddy grey over light backgrounds!)
  float peak = max(col.r, max(col.g, col.b));
  float alpha = clamp(peak, 0.0, 1.0) * u_opacity;
  if (alpha < 0.002) discard;
  fragColor = vec4(clamp(col, 0.0, 1.0) * u_opacity, alpha);
}
)";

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
    const int total = std::min(16, m_preview >= 0 ? m_beams
                                                  : std::max(4, static_cast<int>(std::lround(m_beams * std::max(0.5F, perfKnobs().particles)))));
    const float t = static_cast<float>(m_time + m_kickPhase);
    const float en = static_cast<float>(m_energy);
    const float fl = static_cast<float>(m_flash);

    auto bandAt = [&](float u) {
      if (!m_bands || m_bands->empty()) return 0.45F + 0.35F * std::sin(u * 5.0F + t * 2.0F);
      const size_t i = std::min(m_bands->size() - 1, static_cast<size_t>(std::clamp(u, 0.0F, 0.99F) * static_cast<float>(m_bands->size()) * 0.75F));
      return std::clamp((*m_bands)[i], 0.0F, 1.0F);
    };

    std::array<float, 64> beamData{};
    std::array<float, 64> beamParams{};
    std::array<float, 12> emitData{};
    int beamCount = 0;
    int emitCount = 0;

    auto addEmitter = [&](float ox, float oy, float bank) {
      if (emitCount >= 3) return;
      emitData[emitCount * 4 + 0] = ox;
      emitData[emitCount * 4 + 1] = oy;
      emitData[emitCount * 4 + 2] = 0.85F + 0.45F * fl + 0.25F * en;
      emitData[emitCount * 4 + 3] = bank;
      ++emitCount;
    };

    auto emitBank = [&](float bank, float ox, float oy, int count, float centerAngle, float spread, float phase, float dir) {
      addEmitter(ox, oy, bank);
      for (int i = 0; i < count && beamCount < 16; ++i) {
        const float u = count > 1 ? static_cast<float>(i) / static_cast<float>(count - 1) : 0.5F;
        const float centered = u * 2.0F - 1.0F;
        const float b = bandAt(u);
        const float sweep = std::sin(t * 0.85F + phase + centered * 0.65F) * 0.24F * dir;
        const float ang = centerAngle + centered * spread * (0.78F + 0.28F * en + 0.16F * fl) + sweep;
        const float intensity = std::clamp(0.42F + 0.56F * b + 0.44F * fl + 0.20F * en, 0.28F, 1.35F);
        const float w0 = (1.6F + 1.0F * b) * ui;
        const float w1 = (11.0F + 14.0F * b + 6.5F * fl) * ui;
        beamData[beamCount * 4 + 0] = ox;
        beamData[beamCount * 4 + 1] = oy;
        beamData[beamCount * 4 + 2] = std::cos(ang);
        beamData[beamCount * 4 + 3] = std::sin(ang);
        beamParams[beamCount * 4 + 0] = w0;
        beamParams[beamCount * 4 + 1] = w1;
        beamParams[beamCount * 4 + 2] = intensity;
        beamParams[beamCount * 4 + 3] = bank;
        ++beamCount;
      }
    };

    constexpr float kPi = std::numbers::pi_v<float>;
    if (m_mode == 0) {  // fan: one overhead bank split into alternating colours
      const int half = std::max(2, total / 2);
      emitBank(0.0F, W * 0.5F, H * 0.04F, half, kPi * 0.5F, 0.92F, 0.0F, 1.0F);
      emitBank(1.0F, W * 0.5F, H * 0.04F, total - half, kPi * 0.5F, 0.72F, 1.6F, -1.0F);
    } else if (m_mode == 1) {  // cross: two upper corners sweeping across each other
      const int half = std::max(2, total / 2);
      emitBank(0.0F, W * 0.06F, H * 0.05F, half, kPi * 0.30F, 0.42F, 0.0F, 1.0F);
      emitBank(1.0F, W * 0.94F, H * 0.05F, total - half, kPi * 0.70F, 0.42F, 1.3F, -1.0F);
    } else {  // stage: three overhead fixtures
      const int side = std::max(2, total / 3);
      const int mid = std::max(2, total - 2 * side);
      emitBank(0.0F, W * 0.18F, H * 0.04F, side, kPi * 0.42F, 0.38F, 0.0F, 1.0F);
      emitBank(1.0F, W * 0.50F, H * 0.04F, mid, kPi * 0.50F, 0.52F, 1.1F, -1.0F);
      emitBank(0.0F, W * 0.82F, H * 0.04F, side, kPi * 0.58F, 0.38F, 2.2F, 1.0F);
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

    if (!m_prog.valid()) m_prog.create(kLasersVert, kLasersFrag, "concert_lasers");
    if (!m_prog.valid()) return;

    glUseProgram(m_prog.id());
    glUniform2f(m_prog.uniform("u_surface"), W, H);
    glUniform1f(m_prog.uniform("u_time"), t);
    glUniform1f(m_prog.uniform("u_opacity"), opacity);
    glUniform1f(m_prog.uniform("u_energy"), en);
    glUniform1f(m_prog.uniform("u_flash"), fl);
    glUniform3f(m_prog.uniform("u_colA"), colA.r, colA.g, colA.b);
    glUniform3f(m_prog.uniform("u_colB"), colB.r, colB.g, colB.b);
    glUniform1i(m_prog.uniform("u_beamCount"), beamCount);
    glUniform4fv(m_prog.uniform("u_beams"), 16, beamData.data());
    glUniform4fv(m_prog.uniform("u_beamP"), 16, beamParams.data());
    glUniform1i(m_prog.uniform("u_emitCount"), emitCount);
    glUniform4fv(m_prog.uniform("u_emitters"), 3, emitData.data());

    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    drawUnitQuad();
    glDisable(GL_BLEND);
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
  Program m_prog;
};

}  // namespace

std::unique_ptr<StrokeLook> makeLasers() { return std::make_unique<Lasers>(); }

}  // namespace undershell

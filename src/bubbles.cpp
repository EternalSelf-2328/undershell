// SPDX-License-Identifier: GPL-3.0-or-later
// Reactive soap/water bubbles rendered in a single batched GLES 3.00 pass:
// analytical 3D sphere normals, Schlick Fresnel rim, physical thin-film
// interference (iridescence), refracted base caustic, and crisp dual specular
// reflections. Zero empty-pixel overdraw for 60 fps on Intel HD 520.
#include "looks.hpp"

#include "gl.hpp"
#include "perf.hpp"
#include "widget.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

namespace undershell {

namespace {

constexpr const char* kBubblesVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_local;
layout(location = 2) in vec4 a_params;  // x=radiusPx, y=phase, z=pulse, w=kind(<=0 bubble, >0 pop life)
layout(location = 3) in vec3 a_tint;

uniform vec2 u_surface;

out vec2 v_local;
out vec4 v_params;
out vec3 v_tint;

void main() {
  vec2 ndc = (a_pos / u_surface) * 2.0 - 1.0;
  ndc.y = -ndc.y;
  gl_Position = vec4(ndc, 0.0, 1.0);
  v_local = a_local;
  v_params = a_params;
  v_tint = a_tint;
}
)";

constexpr const char* kBubblesFrag = R"(#version 300 es
precision highp float;

in vec2 v_local;
in vec4 v_params;
in vec3 v_tint;

uniform float u_time;
uniform float u_opacity;

out vec4 fragColor;

// Physical cosine spectral interference approximating thin-film soap iridescence
vec3 thinFilmPalette(float opd) {
  // Phase offsets corresponding to R (~650 nm), G (~530 nm), B (~460 nm)
  vec3 phase = 6.2831853 * (opd * 0.56 + vec3(0.00, 0.31, 0.64));
  return clamp(vec3(0.54, 0.52, 0.56) + vec3(0.46, 0.48, 0.44) * cos(phase), 0.0, 1.0);
}

void main() {
  float radPx = max(v_params.x, 4.0);
  float phase = v_params.y;
  float pulse = v_params.z;
  float kind = v_params.w;
  float aa = 1.4 / radPx;

  // ── Expanding iridescent pop ring & refracted mist droplets ──
  if (kind > 0.0) {
    float life = clamp(kind, 0.0, 1.0);
    float age = 1.0 - life;
    vec2 p = v_local;
    float r = length(p);
    float ang = atan(p.y, p.x);

    // Delicate modulated film shockwave ring (seamless 360-deg periodicity)
    float ringR = 0.85;
    float thickness = (0.026 + 0.014 * sin(ang * 5.0 + phase)) * life;
    float ring = 1.0 - smoothstep(thickness, thickness + aa * 1.5, abs(r - ringR));

    // 7 sparkling mist droplets radiating outward
    float seg = 6.2831853 / 7.0;
    float id = floor((ang + 3.14159265) / seg);
    float ca = (id + 0.5) * seg - 3.14159265 + 0.14 * sin(id * 2.7 + phase);
    float dr = ringR + 0.08 + 0.15 * age + 0.04 * sin(id * 4.1);
    vec2 dc = vec2(cos(ca), sin(ca)) * dr;
    float dropR = (0.048 + 0.018 * sin(id * 3.3)) * life;
    float dDrop = length(p - dc);
    float drops = 1.0 - smoothstep(dropR * 0.35, dropR + aa, dDrop);

    float periodicOpd = 1.15 + 0.52 * sin(ang + phase) + 0.34 * cos(ang * 2.0 - phase) + age * 0.85;
    vec3 irid = thinFilmPalette(periodicOpd);
    vec3 col = mix(v_tint, irid, 0.72);
    col = mix(col, vec3(1.0, 0.99, 1.0), 0.38 * ring + 0.78 * drops);
    float alpha = clamp((ring * 0.58 + drops * 0.86) * life * u_opacity, 0.0, 1.0);
    if (alpha < 0.002) discard;
    fragColor = vec4(col * alpha, alpha);
    return;
  }

  // ── Real soap/water bubble with 3D optics ──
  vec2 p = v_local;
  float ang = atan(p.y, p.x);
  // Subtle organic surface-tension breathing driven gently by audio
  float wobble = 1.0 + 0.022 * (0.35 + pulse * 0.85) * sin(2.0 * ang + phase + u_time * 1.4)
                     + 0.011 * (0.35 + pulse * 0.65) * cos(3.0 * ang - phase * 0.7 - u_time * 1.1);
  vec2 ps = p / wobble;
  float r2 = dot(ps, ps);
  float r = sqrt(r2);

  // Restrained outer luminous halo just outside the glass rim
  float outerHalo = exp(-max(0.0, r - 1.0) * 16.0) * (0.06 + 0.05 * pulse) * (1.0 - smoothstep(1.04, 1.20, r));

  // Crisp anti-aliased sphere mask
  float sphereMask = 1.0 - smoothstep(1.0 - aa, 1.0 + aa, r);
  if (sphereMask <= 0.001 && outerHalo <= 0.002) discard;

  // Analytical 3D sphere normal
  float z = sqrt(max(0.0, 1.0 - min(r2, 1.0)));
  vec3 N = vec3(ps.x, ps.y, z);
  vec3 V = vec3(0.0, 0.0, 1.0);
  float ndv = clamp(z, 0.0, 1.0);
  vec2 pDir = ps / max(r, 1e-4);

  // Coherent top-left key light + subtle lower-right secondary bounce
  vec3 L1 = normalize(vec3(-0.54, -0.58, 0.61));
  vec3 H1 = normalize(L1 + V);
  vec3 L2 = normalize(vec3(0.48, 0.56, 0.68));
  vec3 H2 = normalize(L2 + V);

  // 1. Physical Schlick Fresnel rim (crystal-clear center -> luminous taut membrane at grazing angle)
  float fresnel = 0.015 + 0.985 * pow(1.0 - ndv, 3.8);
  float rimSharp = pow(1.0 - ndv, 7.5);

  // 2. Physical thin-film interference (gravity drainage + slow organic soap-film swirl)
  float swirl = sin(N.x * 3.1 + N.y * 2.3 + phase + u_time * 0.42) * 0.54
              + cos(N.x * 4.5 - N.y * 3.6 - phase * 0.65 + u_time * 0.28) * 0.28;
  float filmThickness = 1.28 + 0.42 * N.y + swirl;
  float opd = filmThickness * (0.40 + 0.60 * ndv);
  vec3 irid = thinFilmPalette(opd);
  // Vivid jewel-like soap iridescence harmonized with theme/ocean/neon palette
  vec3 filmCol = mix(v_tint, irid, 0.74);

  // 3. Soft internal caustic refracted through the lower-right base of the bubble
  vec2 cDir = normalize(vec2(0.48, 0.68));
  float cAlign = max(0.0, dot(pDir, cDir));
  float cBand = exp(-pow((r - 0.76) * 5.2, 2.0));
  float caustic = pow(cAlign, 2.6) * cBand * (0.85 + 0.35 * pulse);
  vec3 causticCol = mix(filmCol, vec3(0.96, 0.99, 1.0), 0.42);

  // 4. Studio curved window reflection (upper-left) + crisp pinpoint glint + lower-right counter-glint
  vec2 wDir = normalize(vec2(-0.58, -0.58));
  float wAlign = max(0.0, dot(pDir, wDir));
  // Curved elongated softbox window hugging the upper-left sphere curvature
  float winArc = smoothstep(0.74, 0.94, wAlign) * exp(-pow((r - 0.64) * 8.2, 2.0)) * 0.92;
  // Crisp pinpoint specular star slightly offset inside the window
  float specPin = pow(max(0.0, dot(N, H1)), 260.0) * 1.15;
  // Secondary delicate lower-right counter-glint
  float spec2 = pow(max(0.0, dot(N, H2)), 110.0) * 0.36;
  float totalSpec = winArc + specPin + spec2;

  // 5. Fine refractive rim contour ONLY at the outer grazing edge (keeps center crystal-clear on light backdrops)
  vec3 rimTint = mix(filmCol * 0.55, vec3(0.24, 0.32, 0.48), 0.32);
  float rimContour = smoothstep(0.86, 0.985, r) * (1.0 - smoothstep(0.98, 1.0 + aa, r));

  // Porter-Duff premultiplied compositing of independent optical layers so speculars
  // and caustics NEVER darken or turn grey over white/light wallpapers!
  vec3 bodyCol = mix(filmCol * (0.88 + 0.24 * pulse), rimTint, rimContour * 0.45);
  bodyCol = clamp(bodyCol / (1.0 + bodyCol * 0.16), 0.0, 1.0);
  float bodyA = clamp(0.014 + 0.68 * fresnel + 0.24 * rimSharp + 0.22 * rimContour, 0.0, 0.92);
  vec4 layer = vec4(bodyCol * bodyA, bodyA);

  // Layer 2: Soft internal refracted caustic at the base
  float causA = clamp(caustic * 0.62, 0.0, 0.78);
  vec4 causLayer = vec4(clamp(causticCol, 0.0, 1.0) * causA, causA);
  layer = vec4(causLayer.rgb + layer.rgb * (1.0 - causLayer.a), causLayer.a + layer.a * (1.0 - causLayer.a));

  // Layer 3: Pure white studio specular reflections (curved window + pinpoint + counter-glint)
  float specA = clamp(winArc * 0.88 + specPin * 0.95 + spec2 * 0.52, 0.0, 0.98);
  vec4 specLayer = vec4(vec3(1.0, 0.995, 0.99) * specA, specA);
  layer = vec4(specLayer.rgb + layer.rgb * (1.0 - specLayer.a), specLayer.a + layer.a * (1.0 - specLayer.a));

  // Combine crisp sphere mask with restrained iridescent outer halo
  vec3 haloCol = mix(v_tint, irid, 0.55);
  vec4 haloLayer = vec4(haloCol * outerHalo, outerHalo);
  vec4 spherePremul = layer * sphereMask;
  vec4 finalPremul = vec4(spherePremul.rgb + haloLayer.rgb * (1.0 - spherePremul.a),
                          spherePremul.a + haloLayer.a * (1.0 - spherePremul.a));

  fragColor = finalPremul * u_opacity;
}
)";

class Bubbles final : public StrokeLook {
public:
  ~Bubbles() override {
    if (m_vbo) glDeleteBuffers(1, &m_vbo);
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
  }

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
      m_energy = 0.62;
      m_flash = 0.45;
      m_pops.clear();
      m_pops.push_back({0.32F, 0.42F, 26.0F, 0.58F, 0});
      m_pops.push_back({0.70F, 0.36F, 22.0F, 0.44F, 1});
    }
  }

  void tick(const Beat& b) override {
    if (m_preview >= 0) return;
    if (const int want = std::max(10, static_cast<int>(std::lround(m_count * perfKnobs().particles))); want != m_seeded) seed(want);
    const double dt = b.dt;
    m_time += dt;
    m_live = b.live;
    m_bands = b.bands;
    const double target = b.live ? std::clamp(b.energy * 1.25, 0.0, 1.0) : 0.14;
    // Smooth, unhurried audio envelope for organic floating without jitter
    m_energy += (target - m_energy) * std::min(1.0, dt * 2.6);
    m_flash *= std::exp(-dt * 3.4);

    const float vScale = static_cast<float>(m_speed * (0.065 + 0.11 * m_energy + 0.08 * m_flash) * dt);
    for (auto& p : m_bubbles) {
      p.y -= p.vy * vScale;
      if (p.y < -0.14F) {
        p.y = 1.14F;
        p.x = m_rng.range(0.06F, 0.94F);
      }
    }

    if (b.kick && !m_bubbles.empty()) {
      const double k = std::clamp(b.strength, 0.3, 1.0) * m_hits / 0.7;
      m_flash = std::max(m_flash, k * 0.85);
      if (k > 0.48 && m_pops.size() < 8) {
        const size_t pick = static_cast<size_t>(m_rng.next() * static_cast<float>(m_bubbles.size())) % m_bubbles.size();
        auto& pb = m_bubbles[pick];
        if (pb.y > 0.12F && pb.y < 0.88F) {
          m_pops.push_back({pb.x, pb.y, pb.r, 1.0F, pb.tone});
          pb.y = 1.14F;
          pb.x = m_rng.range(0.06F, 0.94F);
        }
      }
    }
    for (auto& pop : m_pops) pop.life -= static_cast<float>(dt) / 0.62F;
    std::erase_if(m_pops, [](const Pop& p) { return p.life <= 0.0F; });
  }

  void draw(const DrawContext& ctx, float opacity) override {
    const float W = ctx.w, H = ctx.h;
    const float ui = std::clamp(std::min(W, H) / 300.0F, 0.55F, 2.0F) * static_cast<float>(m_size);
    const float t = static_cast<float>(m_time);

    Color colA, colB;
    if (m_colors == 1) {  // ocean
      colA = Color{0.30F, 0.82F, 1.0F, 1};
      colB = Color{0.48F, 0.94F, 0.86F, 1};
    } else if (m_colors == 2) {  // neon
      colA = Color{0.22F, 0.92F, 1.0F, 1};
      colB = Color{1.0F, 0.36F, 0.80F, 1};
    } else {  // theme
      colA = m_primary;
      colB = m_secondary;
    }

    auto bandAt = [&](float u) {
      if (!m_bands || m_bands->empty()) return 0.32F + 0.20F * std::sin(u * 5.2F + t * 1.4F);
      const size_t i = std::min(m_bands->size() - 1, static_cast<size_t>(std::clamp(u, 0.0F, 0.99F) * static_cast<float>(m_bands->size()) * 0.8F));
      return std::clamp((*m_bands)[i], 0.0F, 1.0F);
    };

    m_verts.clear();
    m_verts.reserve((m_bubbles.size() + m_pops.size()) * 6);

    auto emitQuad = [&](float cx, float cy, float radPx, float padScale, float phase, float pulse, float kind, Color tint) {
      const float half = radPx * padScale;
      const float x0 = cx - half, x1 = cx + half;
      const float y0 = cy - half, y1 = cy + half;
      const float L = padScale;
      const Vert tl{x0, y0, -L, -L, radPx, phase, pulse, kind, tint.r, tint.g, tint.b};
      const Vert tr{x1, y0, +L, -L, radPx, phase, pulse, kind, tint.r, tint.g, tint.b};
      const Vert bl{x0, y1, -L, +L, radPx, phase, pulse, kind, tint.r, tint.g, tint.b};
      const Vert br{x1, y1, +L, +L, radPx, phase, pulse, kind, tint.r, tint.g, tint.b};
      m_verts.push_back(tl);
      m_verts.push_back(tr);
      m_verts.push_back(bl);
      m_verts.push_back(tr);
      m_verts.push_back(br);
      m_verts.push_back(bl);
    };

    // Draw bubbles sorted back-to-front by radius (smaller = farther, larger = closer)
    for (const auto& b : m_bubbles) {
      const float sway = std::sin(t * (0.95F + b.vy * 0.65F) + b.phase) * 0.022F +
                         std::cos(t * 0.45F + b.phase * 1.7F) * 0.008F;
      const float bx = (b.x + sway) * W;
      const float by = b.y * H;
      const float lv = bandAt(b.band);
      const float pulse = std::clamp(0.45F * lv + 0.35F * static_cast<float>(m_flash), 0.0F, 1.0F);
      const float r = b.r * ui * (1.0F + 0.18F * lv + 0.10F * static_cast<float>(m_flash));
      if (by + r * 1.25F < -2.0F || by - r * 1.25F > H + 2.0F) continue;
      const Color base = b.tone == 0 ? colA : colB;
      emitQuad(bx, by, r, 1.24F, b.phase, pulse, -1.0F, base);
    }

    // Draw expanding iridescent pop rings & droplets in the same pass
    for (const auto& p : m_pops) {
      const float age = 1.0F - p.life;
      const float px = p.x * W, py = p.y * H;
      const float rr = p.r * ui * (1.05F + age * 1.35F);
      const Color base = p.tone == 0 ? colA : colB;
      emitQuad(px, py, rr, 1.26F, p.x * 13.0F + p.y * 7.0F, static_cast<float>(m_energy), p.life, base);
    }

    if (m_verts.empty()) return;

    if (!m_prog.valid()) m_prog.create(kBubblesVert, kBubblesFrag, "bubbles_irid");
    if (!m_vao) {
      glGenVertexArrays(1, &m_vao);
      glGenBuffers(1, &m_vbo);
      glBindVertexArray(m_vao);
      glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
      glEnableVertexAttribArray(0);
      glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vert), reinterpret_cast<void*>(offsetof(Vert, x)));
      glEnableVertexAttribArray(1);
      glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vert), reinterpret_cast<void*>(offsetof(Vert, lx)));
      glEnableVertexAttribArray(2);
      glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Vert), reinterpret_cast<void*>(offsetof(Vert, rad)));
      glEnableVertexAttribArray(3);
      glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, sizeof(Vert), reinterpret_cast<void*>(offsetof(Vert, r)));
      glBindVertexArray(0);
    }

    glUseProgram(m_prog.id());
    glUniform2f(m_prog.uniform("u_surface"), W, H);
    glUniform1f(m_prog.uniform("u_time"), t);
    glUniform1f(m_prog.uniform("u_opacity"), opacity);

    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m_verts.size() * sizeof(Vert)), m_verts.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_verts.size()));
    glBindVertexArray(0);
    glDisable(GL_BLEND);
  }

  [[nodiscard]] bool visible() const override { return true; }
  [[nodiscard]] bool moving() const override { return m_preview < 0; }
  [[nodiscard]] double idleFrame() const override { return 1.0 / 24; }

private:
  struct Vert {
    float x, y;
    float lx, ly;
    float rad, phase, pulse, kind;
    float r, g, b;
  };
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
      b.r = 7.0F + 24.0F * k * k;
      b.vy = 0.52F + 1.05F * (1.0F - k * 0.55F);
      b.phase = r.range(0.0F, 6.2831853F);
      b.band = r.next();
      b.tone = (i % 3 == 0) ? 1 : 0;
    }
    // Sort back-to-front by radius for natural depth layering
    std::sort(m_bubbles.begin(), m_bubbles.end(), [](const Bubble& a, const Bubble& b) { return a.r < b.r; });
  }

  int m_colors = 0, m_count = 36, m_seeded = 0;
  double m_size = 1.0, m_speed = 1.0, m_hits = 0.7, m_preview = -1.0;
  double m_time = 0.0, m_energy = 0.14, m_flash = 0.0;
  bool m_live = false;
  Color m_primary, m_secondary;
  const std::vector<float>* m_bands = nullptr;
  std::vector<Bubble> m_bubbles;
  std::vector<Pop> m_pops;
  BoltRandom m_rng{777};
  Program m_prog;
  GLuint m_vao = 0, m_vbo = 0;
  std::vector<Vert> m_verts;
};

}  // namespace

std::unique_ptr<StrokeLook> makeBubbles() { return std::make_unique<Bubbles>(); }

}  // namespace undershell

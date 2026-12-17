// SPDX-License-Identifier: GPL-3.0-or-later
// Fireworks: every kick bursts one, at the kick (the shell's trail is shown
// as already risen, so the burst lands on the beat). Default flash mode renders
// in a single batched GLES 3.00 pass with warm incandescent burst cores,
// thermal-ramped tapered ember trails, and diffraction star heads on HD 520.
// Manga mode preserves crisp ink strokes.
#include "looks.hpp"

#include "gl.hpp"
#include "perf.hpp"
#include "widget.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

namespace undershell {

namespace {

constexpr int kTrail = 7;             // positions kept per spark
constexpr float kTrailStep = 0.022F;  // seconds between them

constexpr const char* kFwVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;      // trail: u in [0,1] along, v in [-1,1] across; star/flash: [-1,1]^2
layout(location = 2) in vec4 a_params;  // x=kind(0=trail, 1=star, 2=flash), y=intensity, z=heat(0..1), w=extra
layout(location = 3) in vec3 a_col;

uniform vec2 u_surface;

out vec2 v_uv;
out vec4 v_params;
out vec3 v_col;

void main() {
  vec2 ndc = (a_pos / u_surface) * 2.0 - 1.0;
  ndc.y = -ndc.y;
  gl_Position = vec4(ndc, 0.0, 1.0);
  v_uv = a_uv;
  v_params = a_params;
  v_col = a_col;
}
)";

constexpr const char* kFwFrag = R"(#version 300 es
precision highp float;

in vec2 v_uv;
in vec4 v_params;
in vec3 v_col;

uniform float u_opacity;

out vec4 fragColor;

void main() {
  float kind = v_params.x;
  float inten = v_params.y;
  float heat = v_params.z;

  vec3 acc = vec3(0.0);

  if (kind < 0.5) {
    // 0 = Continuous tapered pyrotechnic ember trail (u is global 0=tail -> 1=head)
    float u = clamp(v_uv.x, 0.0, 1.0);
    float av = abs(v_uv.y);
    float core = exp(-av * av * 6.5) * (0.20 + 0.80 * u * u);
    float sheath = exp(-av * 3.0) * 0.46 * (0.12 + 0.88 * u);
    // Thermal ramp: warm amber-gold cooling tail -> vivid burst color -> incandescent tip
    vec3 coolEmber = mix(vec3(1.0, 0.46, 0.10), v_col, 0.42);
    vec3 hotTip = mix(v_col, vec3(1.0, 0.96, 0.86), 0.62);
    vec3 trailCol = mix(coolEmber, hotTip, smoothstep(0.10, 0.95, u));
    acc = trailCol * ((core * 1.25 + sheath) * inten);
  } else if (kind < 1.5) {
    // 1 = Incandescent spark star head with subtle 4-point diffraction glint
    vec2 p = v_uv;
    float r = length(p);
    if (r > 1.0) discard;
    float core = exp(-r * r * 16.0) * 1.50;
    float halo = exp(-r * 3.5) * 0.72 * (1.0 - smoothstep(0.65, 1.0, r));
    float crossGlint = (exp(-abs(p.x) * 14.0) * exp(-abs(p.y) * 3.2) +
                        exp(-abs(p.y) * 14.0) * exp(-abs(p.x) * 3.2)) * 0.36 * (1.0 - r);
    vec3 hotCore = vec3(1.0, 0.98, 0.90);
    acc = hotCore * (core * inten) + mix(v_col, hotCore, 0.18) * ((halo + crossGlint) * inten);
  } else {
    // 2 = Warm incandescent central burst flash & atmospheric smoke glow
    float r = length(v_uv);
    if (r > 1.0) discard;
    float core = exp(-r * r * 11.0) * 1.35;
    float glow = exp(-r * 3.0) * 0.55 * (1.0 - smoothstep(0.55, 1.0, r));
    acc = vec3(1.0, 0.95, 0.82) * (core * inten) + mix(v_col, vec3(1.0, 0.72, 0.36), 0.35) * (glow * inten);
  }

  // Soft filmic highlight compression & true emissive premultiplied alpha
  vec3 col = acc / (1.0 + acc * 0.45);
  float peak = max(col.r, max(col.g, col.b));
  float alpha = clamp(peak, 0.0, 1.0) * u_opacity;
  if (alpha < 0.002) discard;
  fragColor = vec4(clamp(col, 0.0, 1.0) * u_opacity, alpha);
}
)";

class Fireworks final : public StrokeLook {
public:
  ~Fireworks() override {
    if (m_vbo) glDeleteBuffers(1, &m_vbo);
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
  }

  void configure(const toml::table& t, const NoctaliaState& noct) override {
    m_kind = t["fw_kind"].value_or(std::string("mix"));
    m_manga = t["fw_style"].value_or(std::string("flash")) == "manga";
    m_themed = t["fw_colors"].value_or(std::string("classic")) == "theme";
    m_amount = std::clamp(t["fw_amount"].value_or(0.7), 0.0, 1.0);
    m_size = std::clamp(t["fw_size"].value_or(1.0), 0.3, 1.6);
    m_hits = std::clamp(t["halo_hits"].value_or(0.7), 0.0, 1.0);
    m_theme = noct.color("primary");
    m_preview = t["fw_preview"].value_or(-1.0);
    m_warmed = false;
  }

  void tick(const Beat& b) override {
    if (m_preview >= 0) return;
    step(static_cast<float>(b.dt));
    if (b.kick && b.strength >= (1 - m_amount) * 0.9) {
      const double s = std::clamp(b.strength * std::clamp(m_hits / 0.7, 0.4, 1.3), 0.3, 1.0);
      burst(s, m_rng.range(0.15F, 0.85F), m_rng.range(0.15F, 0.5F));
      if (s > 0.85 && m_amount > 0.6) burst(s * 0.8, m_rng.range(0.15F, 0.85F), m_rng.range(0.15F, 0.55F));
    }
  }

  void draw(const DrawContext& ctx, float opacity) override {
    m_W = ctx.w;
    m_H = ctx.h;
    if (m_preview >= 0 && !m_warmed) {  // one peony, this long after it burst
      m_warmed = true;
      m_bursts.clear();
      m_rng = BoltRandom(5);
      const std::string kind = m_kind;
      if (m_kind == "mix") m_kind = "peony";
      burst(1, 0.5F, 0.45F);
      m_kind = kind;
      for (float t = 0; t < m_preview; t += 1.0F / 60) step(1.0F / 60);
    }
    const float ui = std::clamp(std::min(m_W, m_H) / 300.0F, 0.7F, 2.2F);

    if (!m_manga) {
      m_verts.clear();
      auto emitQuad = [&](float x0, float y0, float x1, float y1, float hw0, float hw1, float u0, float u1, float inten, Color c) {
        const float dx = x1 - x0, dy = y1 - y0;
        const float len = std::hypot(dx, dy);
        if (len < 0.05F) return;
        const float nx = -dy / len, ny = dx / len;
        const Vert a{x0 - nx * hw0, y0 - ny * hw0, u0, -1.0F, 0.0F, inten, u0, 0.0F, c.r, c.g, c.b};
        const Vert b{x0 + nx * hw0, y0 + ny * hw0, u0, +1.0F, 0.0F, inten, u0, 0.0F, c.r, c.g, c.b};
        const Vert d{x1 - nx * hw1, y1 - ny * hw1, u1, -1.0F, 0.0F, inten, u1, 0.0F, c.r, c.g, c.b};
        const Vert e{x1 + nx * hw1, y1 + ny * hw1, u1, +1.0F, 0.0F, inten, u1, 0.0F, c.r, c.g, c.b};
        m_verts.push_back(a);
        m_verts.push_back(d);
        m_verts.push_back(b);
        m_verts.push_back(d);
        m_verts.push_back(e);
        m_verts.push_back(b);
      };
      auto emitSprite = [&](float cx, float cy, float r, float kind, float inten, Color c) {
        const Vert tl{cx - r, cy - r, -1.0F, -1.0F, kind, inten, 1.0F, 0.0F, c.r, c.g, c.b};
        const Vert tr{cx + r, cy - r, +1.0F, -1.0F, kind, inten, 1.0F, 0.0F, c.r, c.g, c.b};
        const Vert bl{cx - r, cy + r, -1.0F, +1.0F, kind, inten, 1.0F, 0.0F, c.r, c.g, c.b};
        const Vert br{cx + r, cy + r, +1.0F, +1.0F, kind, inten, 1.0F, 0.0F, c.r, c.g, c.b};
        m_verts.push_back(tl);
        m_verts.push_back(tr);
        m_verts.push_back(bl);
        m_verts.push_back(tr);
        m_verts.push_back(br);
        m_verts.push_back(bl);
      };

      for (const Burst& bu : m_bursts) {
        const float fade = std::pow(std::max(0.0F, 1.0F - bu.age / bu.life), 1.25F);
        // Warm incandescent core flash & atmospheric smoke glow at burst centre
        if (bu.age < 0.42F) {
          const float fk = std::pow(1.0F - bu.age / 0.42F, 1.6F);
          emitSprite(bu.x, bu.y, bu.radius * (0.38F + 0.28F * (1.0F - fk)), 2.0F,
                     static_cast<float>(bu.strength) * fk * 1.15F, bu.colour);
        }
        // Rising shell trail just after arrival
        if (bu.age < 0.16F) {
          const float k = 1.0F - bu.age / 0.16F;
          emitQuad(bu.x, bu.y + bu.radius * 1.35F, bu.x, bu.y, 1.0F * ui, 2.6F * ui, 0.0F, 1.0F, 0.65F * k,
                   Color{1.0F, 0.80F, 0.45F, 1.0F});
        }
        for (const Spark& s : bu.sparks) {
          float I = s.bright * fade * static_cast<float>(bu.strength);
          if (bu.age > bu.life * 0.58F) I *= 0.45F + 0.55F * (std::sin(bu.age * 70.0F + s.phase) > -0.15F ? 1.0F : 0.0F);
          if (I < 0.02F) continue;
          const int n = std::min(s.count, kTrail);
          std::array<std::pair<float, float>, kTrail + 1> pts{};
          for (int k = 0; k < n; ++k) pts[static_cast<size_t>(k)] = s.hist[static_cast<size_t>((s.head - n + k + kTrail) % kTrail)];
          pts[static_cast<size_t>(n)] = {s.x, s.y};
          for (int k = 0; k < n; ++k) {
            const float u0 = static_cast<float>(k) / static_cast<float>(n);
            const float u1 = static_cast<float>(k + 1) / static_cast<float>(n);
            const float hw0 = (0.9F + 2.1F * u0) * ui;
            const float hw1 = (0.9F + 2.1F * u1) * ui;
            emitQuad(pts[static_cast<size_t>(k)].first, pts[static_cast<size_t>(k)].second,
                     pts[static_cast<size_t>(k + 1)].first, pts[static_cast<size_t>(k + 1)].second,
                     hw0, hw1, u0, u1, I, bu.colour);
          }
          // Glowing incandescent star head at the leading tip of each spark
          emitSprite(s.x, s.y, (5.2F + 3.2F * s.bright) * ui, 1.0F, I * 1.25F, bu.colour);
        }
      }

      if (m_verts.empty()) return;
      if (!m_prog.valid()) m_prog.create(kFwVert, kFwFrag, "fireworks_batch");
      if (!m_vao) {
        glGenVertexArrays(1, &m_vao);
        glGenBuffers(1, &m_vbo);
        glBindVertexArray(m_vao);
        glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vert), reinterpret_cast<void*>(offsetof(Vert, x)));
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vert), reinterpret_cast<void*>(offsetof(Vert, u)));
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(Vert), reinterpret_cast<void*>(offsetof(Vert, kind)));
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, sizeof(Vert), reinterpret_cast<void*>(offsetof(Vert, r)));
        glBindVertexArray(0);
      }

      glUseProgram(m_prog.id());
      glUniform2f(m_prog.uniform("u_surface"), m_W, m_H);
      glUniform1f(m_prog.uniform("u_opacity"), opacity);
      glEnable(GL_BLEND);
      glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
      glBindVertexArray(m_vao);
      glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
      glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m_verts.size() * sizeof(Vert)), m_verts.data(), GL_STREAM_DRAW);
      glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_verts.size()));
      glBindVertexArray(0);
      glDisable(GL_BLEND);
      return;
    }

    // Manga ink style
    for (const Burst& bu : m_bursts) {
      m_strokes.clear();
      const float fade = std::pow(std::max(0.0F, 1 - bu.age / bu.life), 1.3F);
      if (bu.age < 0.14F) {
        const float k = 1 - bu.age / 0.14F;
        m_strokes.push_back({bu.x, bu.y + bu.radius * 1.4F, bu.x, bu.y, 0.6F * ui, 0.5F * k, 1.4F * ui});
      }
      for (const Spark& s : bu.sparks) {
        float I = s.bright * fade * static_cast<float>(bu.strength);
        if (bu.age > bu.life * 0.6F) I *= 0.4F + 0.6F * (std::sin(bu.age * 70 + s.phase) > -0.2F ? 1.0F : 0.0F);
        if (I < 0.02F) continue;
        const int n = std::min(s.count, kTrail);
        std::array<std::pair<float, float>, kTrail + 1> pts{};
        for (int k = 0; k < n; ++k) pts[static_cast<size_t>(k)] = s.hist[static_cast<size_t>((s.head - n + k + kTrail) % kTrail)];
        pts[static_cast<size_t>(n)] = {s.x, s.y};
        const int from = std::max(0, n - 2);
        for (int k = from; k < n; ++k) {
          const float a = static_cast<float>(k) / static_cast<float>(n), b = static_cast<float>(k + 1) / static_cast<float>(n);
          float v = I * (0.25F + 0.75F * b);
          v = v > 0.05F ? 0.35F + 0.8F * v : 0.0F;
          m_strokes.push_back({pts[static_cast<size_t>(k)].first, pts[static_cast<size_t>(k)].second, pts[static_cast<size_t>(k + 1)].first,
                               pts[static_cast<size_t>(k + 1)].second, (0.5F + a) * 2.24F * ui, v, (0.5F + b) * 2.24F * ui});
        }
        if (n == 0) m_strokes.push_back({s.x, s.y, s.x, s.y, 1.8F * ui, I});
      }
      StrokeRenderer::Look look;
      look.mode = StrokeRenderer::Mode::Ink;
      look.glow = 6 * ui;
      look.ink = 1.1F * ui;
      look.opacity = opacity;
      setColours(look, lighter(bu.colour, 0.65F), bu.colour);
      m_renderer.draw(m_strokes, m_W, m_H, look);
    }
  }

  [[nodiscard]] bool visible() const override { return !m_bursts.empty(); }
  [[nodiscard]] bool moving() const override { return !m_bursts.empty(); }

private:
  struct Vert {
    float x, y, u, v;
    float kind, inten, heat, extra;
    float r, g, b;
  };
  struct Spark {
    float x, y, vx, vy, bright, phase;
    std::array<std::pair<float, float>, kTrail> hist{};
    int head = 0, count = 0;
    float since = 0;
  };
  struct Burst {
    float x, y, radius, age = 0, life, drag, gravity;
    double strength;
    Color colour;
    std::vector<Spark> sparks;
  };

  void burst(double strength, float fx, float fy) {
    if (m_bursts.size() >= 8) m_bursts.erase(m_bursts.begin());
    std::string kind = m_kind;
    if (kind == "mix") {
      const float r = m_rng.next();
      kind = r < 0.5F ? "peony" : r < 0.78F ? "willow" : "ring";
    }
    Burst b;
    b.strength = strength;
    b.radius = std::min(m_W, m_H) * 0.28F * static_cast<float>(m_size) * (0.6F + 0.5F * static_cast<float>(strength));
    b.x = fx * m_W;
    b.y = fy * m_H;
    b.x = std::clamp(b.x, std::min(m_W / 2, b.radius * 1.2F), std::max(m_W / 2, m_W - b.radius * 1.2F));
    b.y = std::clamp(b.y, std::min(m_H / 2, b.radius * 1.2F), std::max(m_H / 2, m_H - b.radius * 1.6F));
    const Color classic[] = {{1, 0.34F, 0.30F, 1}, {1, 0.78F, 0.28F, 1}, {0.38F, 1, 0.54F, 1},
                             {0.38F, 0.64F, 1, 1},  {0.86F, 0.44F, 1, 1}, {1, 0.94F, 0.78F, 1}};
    const Color gold{1, 0.74F, 0.32F, 1};
    b.colour = m_themed ? lighter(m_theme, 0.2F * m_rng.next()) : kind == "willow" ? gold : classic[static_cast<int>(m_rng.next() * 6) % 6];
    const float v0 = b.radius * 2.6F;
    int n = 58;
    b.life = 1.35F;
    b.drag = 2.1F;
    b.gravity = b.radius * 1.05F;
    if (kind == "willow") {
      n = 48;
      b.life = 2.4F;
      b.drag = 1.7F;
      b.gravity = b.radius * 1.75F;
    } else if (kind == "ring") {
      n = 44;
      b.life = 1.25F;
    }
    if (m_preview < 0) n = std::max(12, static_cast<int>(std::lround(n * perfKnobs().particles)));
    const float tilt = m_rng.range(0.2F, 1.1F), turn = m_rng.range(0, 6.2831853F);
    for (int i = 0; i < n; ++i) {
      Spark s{};
      float dx, dy;
      if (kind == "ring") {
        const float a = 2 * std::numbers::pi_v<float> * i / n;
        const float rx = std::cos(a), ry = std::sin(a) * std::cos(tilt);
        dx = rx * std::cos(turn) - ry * std::sin(turn);
        dy = rx * std::sin(turn) + ry * std::cos(turn);
      } else {
        const float z = m_rng.range(-1, 1), a = m_rng.range(0, 6.2831853F), r = std::sqrt(1 - z * z);
        dx = r * std::cos(a);
        dy = r * std::sin(a);
      }
      const float v = v0 * m_rng.range(0.84F, 1.06F);
      s.x = b.x;
      s.y = b.y;
      s.vx = dx * v;
      s.vy = dy * v;
      s.bright = m_rng.range(0.72F, 1.18F);
      s.phase = m_rng.range(0, 6.2831853F);
      b.sparks.push_back(s);
    }
    m_bursts.push_back(std::move(b));
  }

  void step(float dt) {
    for (Burst& b : m_bursts) {
      b.age += dt;
      const float drag = std::exp(-b.drag * dt);
      for (Spark& s : b.sparks) {
        s.since += dt;
        if (s.since >= kTrailStep) {
          s.since = 0;
          s.hist[static_cast<size_t>(s.head)] = {s.x, s.y};
          s.head = (s.head + 1) % kTrail;
          s.count = std::min(kTrail, s.count + 1);
        }
        s.vx *= drag;
        s.vy = s.vy * drag + b.gravity * dt;
        s.x += s.vx * dt;
        s.y += s.vy * dt;
      }
    }
    std::erase_if(m_bursts, [](const Burst& b) { return b.age >= b.life; });
  }

  std::string m_kind = "mix";
  bool m_manga = false, m_themed = false, m_warmed = false;
  double m_amount = 0.7, m_size = 1, m_hits = 0.7, m_preview = -1;
  float m_W = 400, m_H = 300;
  Color m_theme;
  BoltRandom m_rng{5};
  std::vector<Burst> m_bursts;
  std::vector<Stroke> m_strokes;
  StrokeRenderer m_renderer;
  Program m_prog;
  GLuint m_vao = 0, m_vbo = 0;
  std::vector<Vert> m_verts;
};

}  // namespace

std::unique_ptr<StrokeLook> makeFireworks() { return std::make_unique<Fireworks>(); }

}  // namespace undershell

// SPDX-License-Identifier: GPL-3.0-or-later
// Rain, snow or sakura petals falling through the box: more of them with the
// music, a gust on every kick, and (rain) a far-off lightning bolt on the
// hardest. With depth on, it falls behind the wallpaper's subject.
#include "looks.hpp"

#include "gl.hpp"
#include "perf.hpp"
#include "widget.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace undershell {

namespace {

constexpr const char* kRainVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_params;  // x=kind(0=drop,1=splash), y=alpha, z=depth_or_t, w=seed

uniform vec2 u_surface;

out vec2 v_uv;
out vec4 v_params;

void main() {
  vec2 ndc = (a_pos / u_surface) * 2.0 - 1.0;
  ndc.y = -ndc.y;
  gl_Position = vec4(ndc, 0.0, 1.0);
  v_uv = a_uv;
  v_params = a_params;
}
)";

constexpr const char* kRainFrag = R"(#version 300 es
precision highp float;
in vec2 v_uv;
in vec4 v_params;

uniform vec3 u_baseCol;
uniform vec3 u_specCol;
uniform float u_opacity;

out vec4 fragColor;

void main() {
  float kind = v_params.x;
  float alphaIn = v_params.y;
  float p2 = v_params.z;
  float seed = v_params.w;

  if (kind < 0.5) {
    // Tapered raindrop streak: u in [0,1] (tail -> tip), v in [-1,1] across
    float u = v_uv.x;
    float v = v_uv.y;
    float depth = p2;  // 0.0 = far mist, 0.5 = mid, 1.0 = near foreground

    // Taper width smoothly from fine hairline tail to crisp droplet tip
    float w = mix(0.10, 0.52, pow(clamp(u, 0.0, 1.0), 0.78));
    float tipRound = 1.0 - smoothstep(0.91, 1.0, u);
    float d = abs(v);
    float body = (1.0 - smoothstep(w * 0.30, w + 0.20, d)) * tipRound;

    // Fade in along the streak so the tail dissolves softly into air
    float along = smoothstep(0.0, 0.80, u);
    float cov = body * along;

    // Crystalline specular highlight near the droplet head (top-left biased)
    float head = exp(-pow((u - 0.90) / 0.10, 2.0)) * exp(-pow((v + 0.08) / 0.36, 2.0));
    float core = exp(-pow(v / (w * 0.45 + 0.05), 2.0)) * smoothstep(0.25, 0.92, u);

    // Subtle cool depth shift: far drops softer/cooler, near drops crisper/brighter
    vec3 bodyCol = mix(u_baseCol * 0.86, u_baseCol * 1.04, depth);
    vec3 col = mix(bodyCol, u_specCol, clamp(0.32 * core + 0.80 * head, 0.0, 1.0));

    float a = clamp(cov * alphaIn * (1.0 + 0.45 * head), 0.0, 1.0) * u_opacity;
    if (a < 0.003) discard;
    fragColor = vec4(col * a, a);
    return;
  }

  // Organic ground impact splash: perspective water ring + 3 rising micro-beads
  vec2 p = v_uv;  // [-1, 1]^2, y = +0.38 is ground plane, y < +0.38 is upward
  float t = clamp(p2, 0.0, 1.0);
  float fade = (1.0 - t) * (1.0 - t);

  vec2 q = p - vec2(0.0, 0.38);
  float rx = mix(0.16, 0.84, sqrt(t));
  float ry = rx * 0.26;
  float e = length(vec2(q.x / max(rx, 0.01), q.y / max(ry, 0.01)));
  float ring = exp(-pow((e - 1.0) / 0.22, 2.0)) * fade * 0.85;

  // Brief bright impact bead at contact point
  float impact = exp(-dot(q / vec2(0.14, 0.06), q / vec2(0.14, 0.06))) * max(0.0, 1.0 - t * 3.0) * 0.78;

  // Three tiny ballistic spray droplets rising in soft arcs (no stick V lines)
  float spray = 0.0;
  float s1 = fract(seed * 13.71);
  float s2 = fract(seed * 29.37);
  for (int i = 0; i < 3; ++i) {
    float fi = float(i) - 1.0;  // -1, 0, +1
    float jitter = (i == 0 ? s1 - 0.5 : (i == 2 ? s2 - 0.5 : (s1 - s2) * 0.5));
    float dir = fi * 0.44 + jitter * 0.20;
    float vx = dir * (0.82 + 0.32 * abs(fi));
    float vy = (i == 1 ? 1.48 : 1.12) + jitter * 0.22;
    vec2 bp = vec2(vx * t, 0.36 - (vy * t - 1.35 * t * t));
    float r = mix(0.056, 0.034, t);
    vec2 dp = p - bp;
    spray += exp(-dot(dp, dp) / (r * r));
  }
  spray *= fade * 0.92;

  float cov = clamp(ring + impact + spray, 0.0, 1.0);
  vec3 col = mix(u_baseCol, u_specCol, clamp(0.42 + 0.45 * (impact + spray), 0.0, 1.0));
  float a = cov * alphaIn * u_opacity;
  if (a < 0.003) discard;
  fragColor = vec4(col * a, a);
}
)";

struct RainVertex {
  float x, y;
  float u, v;
  float kind, alpha, p2, seed;
};

class Rain final : public StrokeLook {
public:
  ~Rain() override {
    if (m_vbo) glDeleteBuffers(1, &m_vbo);
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
  }
  void configure(const toml::table& t, const NoctaliaState& noct) override {
    const std::string kind = t["rain_kind"].value_or(std::string("rain"));
    if (kind != m_kind) m_drops.clear();  // a new sky
    m_kind = kind;
    m_amount = std::clamp(t["rain_amount"].value_or(0.5), 0.0, 1.0);
    m_wind = std::clamp(t["rain_wind"].value_or(0.2), -1.0, 1.0);
    m_speed = std::clamp(t["rain_speed"].value_or(1.0), 0.3, 2.0);
    m_themed = t["rain_colors"].value_or(std::string("classic")) == "theme";
    m_lightning = t["rain_lightning"].value_or(false);
    m_hits = std::clamp(t["halo_hits"].value_or(0.7), 0.0, 1.0);
    m_theme = noct.color("primary");
    m_preview = t["rain_preview"].value_or(-1.0);
    m_warmed = false;
  }

  void tick(const Beat& b) override {
    if (m_preview < 0) step(b);
  }

  void draw(const DrawContext& ctx, float opacity) override {
    m_W = ctx.w;
    m_H = ctx.h;
    if (m_preview >= 0 && !m_warmed) warmUp();
    const float ui = std::clamp(std::min(m_W, m_H) / 300.0F, 0.8F, 2.0F);
    StrokeRenderer::Look look;
    look.opacity = opacity;
    // the far bolt first, behind the rain
    if (m_bolt >= 0) {
      m_strokes.clear();
      const double a = m_bolt;
      const float I = static_cast<float>(0.55 * (std::exp(-a / 0.05) + (a > 0.08 ? 0.7 * std::exp(-(a - 0.08) / 0.05) : 0)));
      if (I > 0.02) {
        BoltShape s;
        s.rough = 0.18F;
        s.branches = 0.6F;
        s.width = 1.2F * ui;
        s.intensity = I;
        s.depth = 5;
        s.boundX0 = 0, s.boundY0 = 0, s.boundX1 = m_W, s.boundY1 = m_H;
        lightning(m_strokes, m_boltX0 * m_W, -2, m_boltX1 * m_W, m_H * 0.75F, s, m_boltSeed);
        look.mode = StrokeRenderer::Mode::Light;
        look.glow = 10 * ui;
        setColours(look, Color{0.95F, 0.96F, 1, 1}, Color{0.55F, 0.62F, 0.85F, 1});
        m_renderer.draw(m_strokes, m_W, m_H, look);
      }
    }
    look.mode = StrokeRenderer::Mode::Flat;
    if (m_kind == "petals") {
      // three pinks, one pass each
      const Color pinks[3] = {{1.0F, 0.72F, 0.80F, 1}, {1.0F, 0.82F, 0.87F, 1}, {0.97F, 0.60F, 0.72F, 1}};
      for (int tone = 0; tone < 3; ++tone) {
        m_strokes.clear();
        for (const Drop& d : m_drops) {
          if (d.tone != tone) continue;
          const float len = d.size * ui * (0.3F + 0.9F * std::abs(std::cos(d.rot * 1.3F))) + 1;  // it tumbles
          const float dx = std::cos(d.rot) * len / 2, dy = std::sin(d.rot) * len / 2;
          m_strokes.push_back({d.x - dx, d.y - dy, d.x + dx, d.y + dy, d.size * 0.8F * ui, d.alpha, d.size * 0.55F * ui});
        }
        const Color c = m_themed ? lighter(m_theme, 0.25F * tone) : pinks[tone];
        setColours(look, c, c);
        m_renderer.draw(m_strokes, m_W, m_H, look);
      }
      return;
    }
    if (m_kind == "rain") {
      drawRainBatch(ui, opacity);
      return;
    }
    m_strokes.clear();
    if (m_kind == "snow") {
      for (const Drop& d : m_drops) m_strokes.push_back({d.x, d.y, d.x, d.y, d.size * ui, d.alpha});
    }
    const Color base = Color{1, 1, 1, 1};
    const Color c = m_themed ? lighter(m_theme, 0.6F) : base;
    setColours(look, c, c);
    m_renderer.draw(m_strokes, m_W, m_H, look);
  }

  [[nodiscard]] bool visible() const override { return !m_drops.empty() || m_bolt >= 0; }
  [[nodiscard]] bool moving() const override { return !m_drops.empty() || m_bolt >= 0 || m_live; }

private:
  struct Drop {
    float x, y, vx, vy, size, alpha, phase, rot, spin;
    int tone;
  };
  struct Splash {
    float x, age, seed;
  };

  void ensureGl() {
    if (!m_prog.valid()) m_prog.create(kRainVert, kRainFrag, "rain_batch");
    if (m_vao != 0) return;
    glGenVertexArrays(1, &m_vao);
    glGenBuffers(1, &m_vbo);
    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(RainVertex), reinterpret_cast<const void*>(offsetof(RainVertex, x)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(RainVertex), reinterpret_cast<const void*>(offsetof(RainVertex, u)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(RainVertex), reinterpret_cast<const void*>(offsetof(RainVertex, kind)));
    glBindVertexArray(0);
  }

  void pushQuad(const std::array<RainVertex, 4>& q) {
    m_verts.push_back(q[0]);
    m_verts.push_back(q[1]);
    m_verts.push_back(q[2]);
    m_verts.push_back(q[0]);
    m_verts.push_back(q[2]);
    m_verts.push_back(q[3]);
  }

  void drawRainBatch(float ui, float opacity) {
    ensureGl();
    m_verts.clear();
    m_verts.reserve((m_drops.size() + m_splashes.size()) * 6);

    // Three depth layers: far mist (0) -> mid (1) -> near foreground (2)
    static constexpr float kStreakTime[3] = {0.036F, 0.046F, 0.056F};
    for (int layer = 0; layer < 3; ++layer) {
      const float depth = static_cast<float>(layer) * 0.5F;
      const float dtS = kStreakTime[layer];
      for (const Drop& d : m_drops) {
        if (d.tone != layer) continue;
        const float x1 = d.x;
        const float y1 = d.y;
        const float x0 = x1 - d.vx * dtS;
        const float y0 = y1 - d.vy * dtS;
        const float dx = x1 - x0;
        const float dy = y1 - y0;
        const float len = std::hypot(dx, dy);
        if (len < 0.5F) continue;
        const float tx = dx / len;
        const float ty = dy / len;
        const float nx = -ty;
        const float ny = tx;
        const float halfW = d.size * ui * 1.10F + 0.80F;
        const float padEnd = 1.4F * ui;
        const float sx0 = x0 - tx * padEnd;
        const float sy0 = y0 - ty * padEnd;
        const float sx1 = x1 + tx * padEnd;
        const float sy1 = y1 + ty * padEnd;
        pushQuad({{
            {sx0 - nx * halfW, sy0 - ny * halfW, 0.0F, -1.0F, 0.0F, d.alpha, depth, 0.0F},
            {sx1 - nx * halfW, sy1 - ny * halfW, 1.0F, -1.0F, 0.0F, d.alpha, depth, 0.0F},
            {sx1 + nx * halfW, sy1 + ny * halfW, 1.0F, 1.0F, 0.0F, d.alpha, depth, 0.0F},
            {sx0 + nx * halfW, sy0 + ny * halfW, 0.0F, 1.0F, 0.0F, d.alpha, depth, 0.0F},
        }});
      }
    }

    // Organic perspective ground splashes
    const float rxMax = 13.0F * ui;
    const float ryMax = 9.5F * ui;
    const float cy = m_H - 7.5F * ui;
    for (const Splash& s : m_splashes) {
      const float t = std::clamp(s.age / 0.22F, 0.0F, 1.0F);
      const float x0 = s.x - rxMax, x1 = s.x + rxMax;
      const float y0 = cy - ryMax, y1 = cy + ryMax;
      pushQuad({{
          {x0, y0, -1.0F, -1.0F, 1.0F, 0.68F, t, s.seed},
          {x1, y0, 1.0F, -1.0F, 1.0F, 0.68F, t, s.seed},
          {x1, y1, 1.0F, 1.0F, 1.0F, 0.68F, t, s.seed},
          {x0, y1, -1.0F, 1.0F, 1.0F, 0.68F, t, s.seed},
      }});
    }

    if (m_verts.empty() || !m_prog.valid()) return;

    const Color base = Color{0.72F, 0.82F, 0.96F, 1.0F};
    const Color c = m_themed ? lighter(m_theme, 0.35F) : base;
    const Color spec = m_themed ? lighter(m_theme, 0.78F) : Color{0.95F, 0.98F, 1.0F, 1.0F};

    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(m_prog.id());
    glUniform2f(m_prog.uniform("u_surface"), m_W, m_H);
    glUniform3f(m_prog.uniform("u_baseCol"), c.r, c.g, c.b);
    glUniform3f(m_prog.uniform("u_specCol"), spec.r, spec.g, spec.b);
    glUniform1f(m_prog.uniform("u_opacity"), opacity);
    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m_verts.size() * sizeof(RainVertex)), m_verts.data(), GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(m_verts.size()));
    glBindVertexArray(0);
    glDisable(GL_BLEND);
  }

  float rnd() { return m_rng.next(); }

  Drop spawn(bool anywhere) {
    Drop d{};
    d.x = rnd() * (m_W + 80) - 40;
    d.y = anywhere ? rnd() * m_H : -rnd() * 30 - 4;
    d.phase = rnd() * 6.2831853F;
    d.rot = rnd() * 6.2831853F;
    d.spin = (rnd() < 0.5F ? -1 : 1) * (1.5F + 3 * rnd());
    d.tone = static_cast<int>(rnd() * 3) % 3;
    if (m_kind == "snow") {
      d.size = 1.8F + 3.4F * rnd() * rnd();
      d.alpha = 0.55F + 0.45F * rnd();
      d.vy = m_H * (0.07F + 0.15F * rnd()) * static_cast<float>(m_speed) * (0.6F + 0.15F * d.size);
    } else if (m_kind == "petals") {
      d.size = 4 + 3.5F * rnd();
      d.alpha = 0.85F + 0.15F * rnd();
      d.vy = m_H * (0.06F + 0.1F * rnd()) * static_cast<float>(m_speed);
    } else {
      // Depth-layered parallax: 0 = far mist, 1 = mid, 2 = near foreground
      if (d.tone == 0) {
        d.size = 0.42F + 0.18F * rnd();
        d.alpha = 0.18F + 0.12F * rnd();
        d.vy = m_H * (1.20F + 0.40F * rnd()) * static_cast<float>(m_speed);
      } else if (d.tone == 1) {
        d.size = 0.62F + 0.23F * rnd();
        d.alpha = 0.34F + 0.18F * rnd();
        d.vy = m_H * (1.75F + 0.45F * rnd()) * static_cast<float>(m_speed);
      } else {
        d.size = 0.88F + 0.32F * rnd();
        d.alpha = 0.54F + 0.22F * rnd();
        d.vy = m_H * (2.30F + 0.65F * rnd()) * static_cast<float>(m_speed);
      }
    }
    return d;
  }

  void step(const Beat& b) {
    const float dt = static_cast<float>(b.dt);
    m_live = b.live;
    m_time += b.dt;
    if (b.kick) m_gust = std::max(m_gust, b.strength * std::clamp(m_hits / 0.7, 0.0, 1.45));
    m_gust *= std::exp(-b.dt / 0.6);
    // how many: the amount, more with the music, and a burst with a gust
    // (the performance profile scales the sky; a still preview is drawn in full)
    const double cap = (m_kind == "snow" ? 220 : m_kind == "petals" ? 90 : 420) * (m_preview >= 0 ? 1.0 : perfKnobs().particles);
    const size_t want = static_cast<size_t>(cap * m_amount * (b.live ? 0.45 + 0.55 * b.energy : 0.25) + cap * 0.15 * m_gust);
    if (m_drops.empty())
      while (m_drops.size() < want) m_drops.push_back(spawn(true));  // the first fill starts mid-fall
    else
      for (int k = 0; k < 12 && m_drops.size() < want; ++k) m_drops.push_back(spawn(false));
    const float gust = static_cast<float>(m_gust), wind = static_cast<float>(m_wind);
    const float t = static_cast<float>(m_time);
    for (size_t i = 0; i < m_drops.size();) {
      Drop& d = m_drops[i];
      if (m_kind == "snow" || m_kind == "petals") {
        const float sway = m_kind == "petals" ? 0.09F : 0.05F;
        // a gust only nudges them (kicks come every half second or so; a
        // strong push would blow the whole sky out of the box)
        d.vx = m_H * (wind * 0.18F + sway * std::sin(t * (m_kind == "petals" ? 1.6F : 1.1F) + d.phase)) +
               (wind >= 0 ? 1 : -1) * gust * m_H * (m_kind == "petals" ? 0.18F : 0.1F);
        d.rot += d.spin * dt * (1 + 2 * gust);
        d.y += d.vy * (1 + 0.6F * gust) * dt;
      } else {
        d.vx = wind * d.vy * 0.35F * (1 + gust);
        d.y += d.vy * (1 + 0.4F * gust) * dt;
      }
      d.x += d.vx * dt;
      if (m_kind != "rain") {  // flakes and petals drift round the sides
        if (d.x < -40) d.x += m_W + 80;
        if (d.x > m_W + 40) d.x -= m_W + 80;
      }
      if (d.y > m_H + 6 || d.x < -60 || d.x > m_W + 60) {
        if (m_kind == "rain" && d.y > m_H && m_splashes.size() < 80 && rnd() < 0.55F)
          m_splashes.push_back({d.x, 0.0F, rnd()});
        if (m_drops.size() > want) {  // fewer now: let this one go
          d = m_drops.back();
          m_drops.pop_back();
          continue;
        }
        d = spawn(false);
      }
      ++i;
    }
    for (size_t i = 0; i < m_splashes.size();) {
      m_splashes[i].age += dt;
      if (m_splashes[i].age > 0.22F) {
        m_splashes[i] = m_splashes.back();
        m_splashes.pop_back();
      } else {
        ++i;
      }
    }
    // a far-off strike on the hardest kicks, not more than every 1.5 s
    if (m_bolt >= 0 && (m_bolt += b.dt) > 0.35) m_bolt = -1;
    if (m_lightning && m_kind == "rain" && b.kick && b.strength > 0.8 && m_time - m_boltAt > 1.5) {
      m_bolt = 0;
      m_boltAt = m_time;
      m_boltSeed = static_cast<uint32_t>(rnd() * 1e7F);
      m_boltX0 = 0.15F + 0.7F * rnd();
      m_boltX1 = std::clamp(m_boltX0 + (rnd() - 0.5F) * 0.4F, 0.05F, 0.95F);
    }
  }

  // previews and tests: three seconds of rain, a kick at the frozen moment
  void warmUp() {
    m_warmed = true;
    m_drops.clear();
    m_splashes.clear();
    m_rng = BoltRandom(99);
    const int frames = 180, kickAt = frames - static_cast<int>(m_preview * 60);
    for (int f = 0; f < frames; ++f) {
      Beat b;
      b.dt = 1.0 / 60;
      b.live = true;
      b.energy = 0.6;
      b.kick = f == kickAt;
      b.strength = 1;
      step(b);
    }
  }

  std::string m_kind = "rain";
  double m_amount = 0.5, m_wind = 0.2, m_speed = 1, m_hits = 0.7, m_preview = -1;
  bool m_themed = false, m_lightning = false, m_live = false, m_warmed = false;
  double m_time = 0, m_gust = 0, m_bolt = -1, m_boltAt = -10;
  uint32_t m_boltSeed = 1;
  float m_boltX0 = 0.5F, m_boltX1 = 0.5F;
  float m_W = 400, m_H = 300;
  Color m_theme;
  BoltRandom m_rng{2026};
  std::vector<Drop> m_drops;
  std::vector<Splash> m_splashes;
  std::vector<Stroke> m_strokes;
  std::vector<RainVertex> m_verts;
  StrokeRenderer m_renderer;
  Program m_prog;
  GLuint m_vao = 0, m_vbo = 0;
};

}  // namespace

std::unique_ptr<StrokeLook> makeRain() { return std::make_unique<Rain>(); }

}  // namespace undershell

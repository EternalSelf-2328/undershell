// SPDX-License-Identifier: GPL-3.0-or-later
#include "themes.hpp"

#include "config.hpp"

#include <cairo.h>
#include <fontconfig/fontconfig.h>
#include <toml++/toml.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace undershell {

namespace {

namespace fs = std::filesystem;

constexpr const char* kRectVertShader = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 a_pos;
uniform vec4 u_rect;     // x, y, w, h in logical px
uniform vec2 u_viewport; // surfaceW, surfaceH in logical px
uniform vec3 u_rot;      // pivotX (0..1), pivotY (0..1), angleRad (clockwise)
out vec2 v_uv;
void main() {
    v_uv = a_pos;
    vec2 pivot = u_rect.xy + u_rot.xy * u_rect.zw;
    vec2 local = (a_pos - u_rot.xy) * u_rect.zw;
    float c = cos(u_rot.z), s = sin(u_rot.z);
    vec2 px = pivot + vec2(local.x * c - local.y * s, local.x * s + local.y * c);
    vec2 ndc = (px / max(u_viewport, vec2(1.0))) * 2.0 - 1.0;
    gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
}
)";

// Single-pass sprite + atlas sub-rect + 9-slice shader (2 triangles, 1 draw call).
constexpr const char* kSpriteFragShader = R"(#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 fragColor;
uniform sampler2D u_tex;
uniform vec2 u_texSize;   // full texture size in px
uniform vec4 u_uvRect;    // sub-rect in normalized [0..1] UV: (u0, v0, du, dv)
uniform vec2 u_srcSize;   // sub-rect size in texture px
uniform vec2 u_dstSize;   // destination box size in logical px
uniform vec4 u_sliceSrc;  // [left, right, top, bottom] in texture px
uniform vec4 u_sliceDst;  // [left, right, top, bottom] in logical px (scaled & clamped)
uniform vec4 u_tint;      // rgb tint (1,1,1 = none), a = opacity
uniform float u_inset;    // 0.5 for linear (prevents atlas bleed), 0.0 for nearest

float mapAxis(float coord, float dstLen, float dstLo, float dstHi,
              float srcLen, float srcLo, float srcHi) {
    if (dstLo + dstHi <= 0.0) {
        return coord / max(dstLen, 1e-4);
    }
    float srcCoord;
    if (coord < dstLo) {
        srcCoord = (coord / max(dstLo, 1e-4)) * srcLo;
    } else if (coord > dstLen - dstHi) {
        srcCoord = (srcLen - srcHi) + ((coord - (dstLen - dstHi)) / max(dstHi, 1e-4)) * srcHi;
    } else {
        float midDst = max(dstLen - dstLo - dstHi, 1e-4);
        float midSrc = max(srcLen - srcLo - srcHi, 0.0);
        srcCoord = srcLo + ((coord - dstLo) / midDst) * midSrc;
    }
    return clamp(srcCoord / max(srcLen, 1e-4), 0.0, 1.0);
}

void main() {
    vec2 dstP = v_uv * u_dstSize;
    float lu = mapAxis(dstP.x, u_dstSize.x, u_sliceDst.x, u_sliceDst.y,
                       u_srcSize.x, u_sliceSrc.x, u_sliceSrc.y);
    float lv = mapAxis(dstP.y, u_dstSize.y, u_sliceDst.z, u_sliceDst.w,
                       u_srcSize.y, u_sliceSrc.z, u_sliceSrc.w);
    vec2 uv = u_uvRect.xy + vec2(lu, lv) * u_uvRect.zw;
    if (u_inset > 0.0) {
        vec2 pad = vec2(u_inset) / max(u_texSize, vec2(1.0));
        vec2 lo = u_uvRect.xy + pad;
        vec2 hi = u_uvRect.xy + u_uvRect.zw - pad;
        uv = clamp(uv, min(lo, hi), max(lo, hi));
    }
    vec4 tex = texture(u_tex, uv);
    // Texture is stored premultiplied RGBA; preserve premultiplication with tint & opacity
    fragColor = vec4(tex.rgb * u_tint.rgb, tex.a) * u_tint.a;
}
)";

constexpr const char* kThemeShaderPrelude = R"(#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_res;
uniform float u_time;
uniform float u_opacity;
uniform float u_energy;
uniform float u_flare;
uniform vec3 u_surface;
uniform vec3 u_on_surface;
uniform vec3 u_primary;
uniform vec3 u_secondary;
uniform vec3 u_tertiary;
uniform sampler2D u_tex0;
uniform sampler2D u_bands;
)";

uint64_t fnv1a(std::string_view s) {
  uint64_t h = 14695981039346656037ULL;
  for (unsigned char c : s) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  return h;
}

bool validThemeId(std::string_view id) {
  if (id.empty() || id.size() > 32) return false;
  for (char c : id) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

int64_t fileMtimeNs(const fs::path& p) {
  std::error_code ec;
  const auto ft = fs::last_write_time(p, ec);
  if (ec) return 0;
  return ft.time_since_epoch().count();
}

std::string readTextFile(const fs::path& p, std::string* err) {
  std::ifstream f(p, std::ios::binary);
  if (!f) {
    if (err) *err = "cannot open " + p.string();
    return {};
  }
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

ThemeFilter parseFilter(std::string_view s) {
  return s == "nearest" ? ThemeFilter::Nearest : ThemeFilter::Linear;
}

ThemeTint parseTint(std::string_view s) {
  if (s == "surface") return ThemeTint::Surface;
  if (s == "primary") return ThemeTint::Primary;
  if (s == "secondary") return ThemeTint::Secondary;
  if (s == "tertiary") return ThemeTint::Tertiary;
  return ThemeTint::None;
}

ThemePaletteMode parsePaletteMode(std::string_view s) {
  if (s == "blend") return ThemePaletteMode::Blend;
  if (s == "override") return ThemePaletteMode::Override;
  return ThemePaletteMode::Noctalia;
}

template <size_t N>
bool readIntArray(const toml::node* node, std::array<int, N>& out) {
  const auto* arr = node ? node->as_array() : nullptr;
  if (!arr || arr->size() != N) return false;
  for (size_t i = 0; i < N; ++i) {
    const auto v = (*arr)[i].value<int64_t>();
    if (!v) return false;
    out[i] = static_cast<int>(*v);
  }
  return true;
}

template <size_t N>
bool readFloatArray(const toml::node* node, std::array<float, N>& out) {
  const auto* arr = node ? node->as_array() : nullptr;
  if (!arr || arr->size() != N) return false;
  for (size_t i = 0; i < N; ++i) {
    const auto v = (*arr)[i].value<double>();
    if (!v) return false;
    out[i] = static_cast<float>(*v);
  }
  return true;
}

bool readHexColor(const toml::table& tbl, const char* key, Color& out, bool& has) {
  const auto s = tbl[key].value<std::string>();
  if (!s || s->empty()) return false;
  out = Color::fromHex(*s);
  has = true;
  return true;
}

bool validateRelPath(const std::string& themeDir, const std::string& relPath, std::string& errOut) {
  if (relPath.empty()) return true;
  if (resolveThemeAsset(themeDir, relPath, &errOut).empty()) return false;
  return true;
}

// Parses a SpriteRef either from a plain string ("sprites/foo.png") or an
// inline table ({ image = "sprites/atlas.png", rect = [x,y,w,h], slice = [...],
// slice_scale = 2.0, filter = "nearest", tint = "primary" }).
bool parseSpriteNode(const toml::node* node, const std::string& themeDir, SpriteRef& out,
                     std::string& errOut, ThemeFilter defaultFilter = ThemeFilter::Linear) {
  if (!node) return true;
  out.filter = defaultFilter;
  if (const auto s = node->value<std::string>()) {
    if (!validateRelPath(themeDir, *s, errOut)) return false;
    out.path = *s;
    return true;
  }
  if (const auto* tbl = node->as_table()) {
    const std::string img = (*tbl)["image"].value_or(std::string{});
    if (!validateRelPath(themeDir, img, errOut)) return false;
    out.path = img;
    readIntArray((*tbl)["rect"].node(), out.rect);
    readIntArray((*tbl)["slice"].node(), out.slice);
    out.sliceScale = std::clamp(static_cast<float>((*tbl)["slice_scale"].value_or(1.0)), 0.25F, 16.0F);
    if (const auto f = (*tbl)["filter"].value<std::string>()) out.filter = parseFilter(*f);
    if (const auto tn = (*tbl)["tint"].value<std::string>()) out.tint = parseTint(*tn);
    return true;
  }
  return true;
}

void readStringArray(const toml::node* node, std::vector<std::string>& out) {
  const auto* arr = node ? node->as_array() : nullptr;
  if (!arr) return;
  for (const auto& elem : *arr) {
    if (const auto s = elem.value<std::string>(); s && !s->empty()) out.push_back(*s);
  }
}

bool parseOrnamentTable(const toml::table& tbl, const std::string& themeDir, OrnamentSpec& out,
                        std::string& errOut, ThemeFilter defaultFilter) {
  if (tbl["sprite"].node()) {
    if (!parseSpriteNode(tbl["sprite"].node(), themeDir, out.sprite, errOut, defaultFilter)) return false;
  } else {
    const std::string img = tbl["image"].value_or(std::string{});
    if (!validateRelPath(themeDir, img, errOut)) return false;
    out.sprite.path = img;
    out.sprite.filter = defaultFilter;
    readIntArray(tbl["rect"].node(), out.sprite.rect);
    readIntArray(tbl["slice"].node(), out.sprite.slice);
    out.sprite.sliceScale = std::clamp(static_cast<float>(tbl["slice_scale"].value_or(1.0)), 0.25F, 16.0F);
    if (const auto f = tbl["filter"].value<std::string>()) out.sprite.filter = parseFilter(*f);
    if (const auto tn = tbl["tint"].value<std::string>()) out.sprite.tint = parseTint(*tn);
  }
  if (const auto anc = tbl["anchor"].value<std::string>(); anc && !anc->empty()) {
    out.anchor = *anc;
  } else if (const auto al = tbl["align"].value<std::string>(); al && !al->empty()) {
    out.anchor = (*al == "left") ? "top_left" : (*al == "right") ? "top_right" : "top_center";
  }
  out.scale = std::clamp(static_cast<float>(tbl["scale"].value_or(1.0)), 0.1F, 16.0F);
  std::array<float, 2> off{0.0F, 0.0F};
  if (readFloatArray(tbl["offset"].node(), off)) {
    out.offsetX = off[0];
    out.offsetY = off[1];
  } else {
    out.offsetX = static_cast<float>(tbl["offset_x"].value_or(0.0));
    out.offsetY = static_cast<float>(tbl["offset_y"].value_or(0.0));
  }
  out.angleDeg = std::clamp(static_cast<float>(tbl["angle"].value_or(0.0)), -180.0F, 180.0F);
  out.swayDeg = std::clamp(static_cast<float>(tbl["sway_deg"].value_or(0.0)), 0.0F, 45.0F);
  out.swayHz = std::clamp(static_cast<float>(tbl["sway_hz"].value_or(0.35)), 0.05F, 5.0F);
  out.bobPx = std::clamp(static_cast<float>(tbl["bob_px"].value_or(0.0)), 0.0F, 40.0F);
  out.bobHz = std::clamp(static_cast<float>(tbl["bob_hz"].value_or(0.5)), 0.05F, 5.0F);
  out.shadow = tbl["shadow"].value_or(false);
  out.shader = tbl["shader"].value_or(std::string{});
  if (!validateRelPath(themeDir, out.shader, errOut)) return false;
  return true;
}

bool parseCardBlock(const toml::table* tbl, const std::string& themeDir, ThemeCardBlock& out,
                    std::string& errOut, ThemeFilter defaultFilter) {
  if (!tbl) return true;
  out.defined = true;
  out.label = (*tbl)["label"].value_or(std::string{});
  out.labelEs = (*tbl)["label_es"].value_or(out.label);
  if (!parseSpriteNode((*tbl)["frame"].node(), themeDir, out.frame, errOut, defaultFilter))
    return false;
  readIntArray((*tbl)["frame_slice"].node(), out.frame.slice);
  if (const auto sc = (*tbl)["slice_scale"].value<double>())
    out.frame.sliceScale = std::clamp(static_cast<float>(*sc), 0.25F, 16.0F);
  out.shader = (*tbl)["shader"].value_or(std::string{});
  out.overlayShader = (*tbl)["overlay_shader"].value_or(std::string{});
  if (!validateRelPath(themeDir, out.shader, errOut)) return false;
  if (!validateRelPath(themeDir, out.overlayShader, errOut)) return false;
  out.animated = (*tbl)["animated"].value_or(false);
  return true;
}

}  // namespace

// ── Path confinement ────────────────────────────────────────────────────────

std::string resolveThemeAsset(const std::string& themeDir, const std::string& relPath,
                              std::string* errorOut) {
  auto fail = [&](std::string msg) -> std::string {
    if (errorOut) *errorOut = std::move(msg);
    return {};
  };
  if (themeDir.empty() || relPath.empty()) return fail("empty asset path");
  if (relPath[0] == '/' || relPath.find('\\') != std::string::npos) {
    return fail("asset path must be relative: " + relPath);
  }
  const fs::path rel(relPath);
  for (const auto& part : rel) {
    if (part == "..") return fail("asset path escapes theme directory: " + relPath);
  }
  std::error_code ec;
  const fs::path base = fs::weakly_canonical(fs::path(themeDir), ec);
  if (ec || base.empty()) return fail("invalid theme directory");
  const fs::path full = fs::weakly_canonical(base / rel, ec);
  if (ec || full.empty()) return fail("cannot resolve asset path: " + relPath);

  // Verify `full` is strictly inside `base` (prevents symlink escape).
  auto bi = base.begin();
  auto fi = full.begin();
  for (; bi != base.end(); ++bi, ++fi) {
    if (fi == full.end() || *bi != *fi) {
      return fail("asset symlink escapes theme directory: " + relPath);
    }
  }
  return full.string();
}

// ── Palette resolution ──────────────────────────────────────────────────────

ResolvedThemeColors ThemePalette::resolve(const NoctaliaState& base) const {
  ResolvedThemeColors r;
  r.surface = base.color("surface", Color::fromHex("#161822"));
  r.onSurface = base.color("onSurface", Color::fromHex("#e8ecf4"));
  r.primary = base.color("primary", Color::fromHex("#5ec2ff"));
  r.secondary = base.color("secondary", r.primary);
  r.tertiary = base.color("tertiary", r.primary);
  r.outline = base.color("outline", Color::fromHex("#3a4058"));

  if (mode == ThemePaletteMode::Noctalia) return r;
  const float k = mode == ThemePaletteMode::Override ? 1.0F : std::clamp(blendStrength, 0.0F, 1.0F);
  auto apply = [k](Color& dst, bool has, const Color& src) {
    if (has) dst = dst.mix(src, k);
  };
  apply(r.surface, hasSurface, surface);
  apply(r.onSurface, hasOnSurface, onSurface);
  apply(r.primary, hasPrimary, primary);
  apply(r.secondary, hasSecondary, secondary);
  apply(r.tertiary, hasTertiary, tertiary);
  apply(r.outline, hasOutline, outline);
  return r;
}

Color ThemePalette::resolveTint(ThemeTint tint, const ResolvedThemeColors& colors) const {
  switch (tint) {
    case ThemeTint::Surface: return colors.surface;
    case ThemeTint::Primary: return colors.primary;
    case ThemeTint::Secondary: return colors.secondary;
    case ThemeTint::Tertiary: return colors.tertiary;
    case ThemeTint::None:
    default: return Color{1.0F, 1.0F, 1.0F, 1.0F};
  }
}

// ── Manifest parser (theme.toml) ────────────────────────────────────────────

ThemeSpec parseThemeToml(const std::string& id, const std::string& themeDir,
                         const std::string& tomlText) {
  ThemeSpec spec;
  spec.id = id;
  spec.dir = themeDir;
  spec.file = (fs::path(themeDir) / "theme.toml").string();
  spec.name = id;
  spec.nameEs = id;
  spec.hash = fnv1a(tomlText);

  if (!validThemeId(id)) {
    spec.error = "invalid theme id: " + id;
    return spec;
  }

  toml::table root;
  try {
    root = toml::parse(tomlText);
  } catch (const toml::parse_error& ex) {
    spec.error = std::string("theme.toml parse error: ") + ex.what();
    return spec;
  }

  if (const auto* meta = root["meta"].as_table()) {
    spec.version = static_cast<int>((*meta)["version"].value_or(1));
    if (spec.version < 1 || spec.version > 1) {
      spec.error = "unsupported theme version: " + std::to_string(spec.version);
      return spec;
    }
    spec.name = (*meta)["name"].value_or(id);
    spec.nameEs = (*meta)["name_es"].value_or(spec.name);
    spec.author = (*meta)["author"].value_or(std::string{});
    spec.description = (*meta)["description"].value_or(std::string{});
  }

  if (const auto* pal = root["palette"].as_table()) {
    spec.palette.mode = parsePaletteMode((*pal)["mode"].value_or(std::string("noctalia")));
    spec.palette.blendStrength =
        std::clamp(static_cast<float>((*pal)["blend_strength"].value_or(0.65)), 0.0F, 1.0F);
    readHexColor(*pal, "surface", spec.palette.surface, spec.palette.hasSurface);
    readHexColor(*pal, "on_surface", spec.palette.onSurface, spec.palette.hasOnSurface);
    readHexColor(*pal, "primary", spec.palette.primary, spec.palette.hasPrimary);
    readHexColor(*pal, "secondary", spec.palette.secondary, spec.palette.hasSecondary);
    readHexColor(*pal, "tertiary", spec.palette.tertiary, spec.palette.hasTertiary);
    readHexColor(*pal, "outline", spec.palette.outline, spec.palette.hasOutline);
  }

  if (const auto* fnt = root["fonts"].as_table()) {
    const std::string fdir = (*fnt)["dir"].value_or(std::string{});
    if (!validateRelPath(themeDir, fdir, spec.error)) return spec;
    spec.fonts.dir = fdir;
    spec.fonts.display = (*fnt)["display"].value_or(std::string{});
    spec.fonts.ui = (*fnt)["ui"].value_or(std::string{});
    spec.fonts.mono = (*fnt)["mono"].value_or(std::string{});
  }

  ThemeFilter defaultFilter = ThemeFilter::Linear;
  if (const auto* surf = root["surface"].as_table()) {
    defaultFilter = parseFilter((*surf)["filter"].value_or(std::string("linear")));
    if ((*surf)["frame"].node()) {
      if (!parseSpriteNode((*surf)["frame"].node(), themeDir, spec.surface.frame, spec.error,
                           defaultFilter))
        return spec;
    } else {
      const std::string img = (*surf)["image"].value_or(std::string{});
      if (!validateRelPath(themeDir, img, spec.error)) return spec;
      spec.surface.frame.path = img;
      readIntArray((*surf)["rect"].node(), spec.surface.frame.rect);
      readIntArray((*surf)["slice"].node(), spec.surface.frame.slice);
      spec.surface.frame.sliceScale =
          std::clamp(static_cast<float>((*surf)["slice_scale"].value_or(1.0)), 0.25F, 16.0F);
      spec.surface.frame.filter = defaultFilter;
      spec.surface.frame.tint = parseTint((*surf)["tint"].value_or(std::string("none")));
    }
    readFloatArray((*surf)["padding"].node(), spec.surface.padding);
    spec.surface.shader = (*surf)["shader"].value_or(std::string{});
    spec.surface.overlayShader = (*surf)["overlay_shader"].value_or(std::string{});
    if (!validateRelPath(themeDir, spec.surface.shader, spec.error)) return spec;
    if (!validateRelPath(themeDir, spec.surface.overlayShader, spec.error)) return spec;
    spec.surface.animated = (*surf)["animated"].value_or(false);

    if (const auto* topOrn = (*surf)["top_ornament"].as_table()) {
      if (!parseOrnamentTable(*topOrn, themeDir, spec.surface.topOrnament, spec.error, defaultFilter))
        return spec;
    } else if (const auto* topStr = (*surf)["top_ornament"].as_string()) {
      if (!validateRelPath(themeDir, topStr->get(), spec.error)) return spec;
      spec.surface.topOrnament.sprite.path = topStr->get();
      spec.surface.topOrnament.sprite.filter = defaultFilter;
    }
    if (const auto* orns = (*surf)["ornaments"].as_array()) {
      for (const auto& elem : *orns) {
        if (const auto* ot = elem.as_table()) {
          OrnamentSpec os;
          if (!parseOrnamentTable(*ot, themeDir, os, spec.error, defaultFilter)) return spec;
          if (os.valid()) spec.surface.ornaments.push_back(std::move(os));
        }
      }
    }
  }

  if (const auto* clk = root["clock"].as_table()) {
    spec.clock.defined = true;
    spec.clock.label = (*clk)["label"].value_or(std::string{});
    spec.clock.labelEs = (*clk)["label_es"].value_or(spec.clock.label);
    if (!parseSpriteNode((*clk)["dial"].node(), themeDir, spec.clock.dial, spec.error, defaultFilter))
      return spec;
    if (!parseSpriteNode((*clk)["hour_hand"].node(), themeDir, spec.clock.hourHand, spec.error,
                         defaultFilter))
      return spec;
    if (!parseSpriteNode((*clk)["minute_hand"].node(), themeDir, spec.clock.minuteHand, spec.error,
                         defaultFilter))
      return spec;
    if (!parseSpriteNode((*clk)["second_hand"].node(), themeDir, spec.clock.secondHand, spec.error,
                         defaultFilter))
      return spec;
    readFloatArray((*clk)["pivot"].node(), spec.clock.pivot);
    spec.clock.splitBadges = (*clk)["split_badges"].value_or(false);
    spec.clock.shader = (*clk)["shader"].value_or(std::string{});
    spec.clock.overlayShader = (*clk)["overlay_shader"].value_or(std::string{});
    if (!validateRelPath(themeDir, spec.clock.shader, spec.error)) return spec;
    if (!validateRelPath(themeDir, spec.clock.overlayShader, spec.error)) return spec;
    spec.clock.animated = (*clk)["animated"].value_or(false);
  }

  if (const auto* np = root["now_playing"].as_table()) {
    spec.nowPlaying.defined = true;
    spec.nowPlaying.label = (*np)["label"].value_or(std::string{});
    spec.nowPlaying.labelEs = (*np)["label_es"].value_or(spec.nowPlaying.label);
    if (!parseSpriteNode((*np)["frame"].node(), themeDir, spec.nowPlaying.frame, spec.error,
                         defaultFilter))
      return spec;
    readIntArray((*np)["frame_slice"].node(), spec.nowPlaying.frame.slice);
    if (const auto sc = (*np)["slice_scale"].value<double>())
      spec.nowPlaying.frame.sliceScale = std::clamp(static_cast<float>(*sc), 0.25F, 16.0F);
    if (!parseSpriteNode((*np)["art_mask"].node(), themeDir, spec.nowPlaying.artMask, spec.error,
                         defaultFilter))
      return spec;
    if (!parseSpriteNode((*np)["progress_bg"].node(), themeDir, spec.nowPlaying.progressBg,
                         spec.error, defaultFilter))
      return spec;
    if (!parseSpriteNode((*np)["progress_fill"].node(), themeDir, spec.nowPlaying.progressFill,
                         spec.error, defaultFilter))
      return spec;
    std::array<int, 4> barSlice{0, 0, 0, 0};
    if (readIntArray((*np)["bar_slice"].node(), barSlice)) {
      if (!spec.nowPlaying.progressBg.isNineSlice()) spec.nowPlaying.progressBg.slice = barSlice;
      if (!spec.nowPlaying.progressFill.isNineSlice()) spec.nowPlaying.progressFill.slice = barSlice;
    }
    if (!parseSpriteNode((*np)["icon_prev"].node(), themeDir, spec.nowPlaying.iconPrev, spec.error,
                         defaultFilter))
      return spec;
    if (!parseSpriteNode((*np)["icon_play"].node(), themeDir, spec.nowPlaying.iconPlay, spec.error,
                         defaultFilter))
      return spec;
    if (!parseSpriteNode((*np)["icon_pause"].node(), themeDir, spec.nowPlaying.iconPause, spec.error,
                         defaultFilter))
      return spec;
    if (!parseSpriteNode((*np)["icon_next"].node(), themeDir, spec.nowPlaying.iconNext, spec.error,
                         defaultFilter))
      return spec;
    spec.nowPlaying.shader = (*np)["shader"].value_or(std::string{});
    spec.nowPlaying.overlayShader = (*np)["overlay_shader"].value_or(std::string{});
    if (!validateRelPath(themeDir, spec.nowPlaying.shader, spec.error)) return spec;
    if (!validateRelPath(themeDir, spec.nowPlaying.overlayShader, spec.error)) return spec;
    spec.nowPlaying.animated = (*np)["animated"].value_or(false);
  }

  if (const auto* cal = root["calendar"].as_table()) {
    spec.calendar.defined = true;
    spec.calendar.label = (*cal)["label"].value_or(std::string{});
    spec.calendar.labelEs = (*cal)["label_es"].value_or(spec.calendar.label);
    if (!parseSpriteNode((*cal)["frame"].node(), themeDir, spec.calendar.frame, spec.error,
                         defaultFilter))
      return spec;
    readIntArray((*cal)["frame_slice"].node(), spec.calendar.frame.slice);
    if (const auto sc = (*cal)["slice_scale"].value<double>())
      spec.calendar.frame.sliceScale = std::clamp(static_cast<float>(*sc), 0.25F, 16.0F);
    if (!parseSpriteNode((*cal)["today_badge"].node(), themeDir, spec.calendar.todayBadge,
                         spec.error, defaultFilter))
      return spec;
    spec.calendar.shader = (*cal)["shader"].value_or(std::string{});
    spec.calendar.overlayShader = (*cal)["overlay_shader"].value_or(std::string{});
    if (!validateRelPath(themeDir, spec.calendar.shader, spec.error)) return spec;
    if (!validateRelPath(themeDir, spec.calendar.overlayShader, spec.error)) return spec;
    spec.calendar.animated = (*cal)["animated"].value_or(false);
  }

  if (const auto* sys = root["sysmon"].as_table()) {
    spec.sysmon.defined = true;
    spec.sysmon.label = (*sys)["label"].value_or(std::string{});
    spec.sysmon.labelEs = (*sys)["label_es"].value_or(spec.sysmon.label);
    if (!parseSpriteNode((*sys)["frame"].node(), themeDir, spec.sysmon.frame, spec.error,
                         defaultFilter))
      return spec;
    readIntArray((*sys)["frame_slice"].node(), spec.sysmon.frame.slice);
    if (const auto sc = (*sys)["slice_scale"].value<double>())
      spec.sysmon.frame.sliceScale = std::clamp(static_cast<float>(*sc), 0.25F, 16.0F);
    if (!parseSpriteNode((*sys)["bar_bg"].node(), themeDir, spec.sysmon.barBg, spec.error,
                         defaultFilter))
      return spec;
    if (!parseSpriteNode((*sys)["bar_fill"].node(), themeDir, spec.sysmon.barFill, spec.error,
                         defaultFilter))
      return spec;
    if (!parseSpriteNode((*sys)["bar_fill_alt"].node(), themeDir, spec.sysmon.barFillAlt,
                         spec.error, defaultFilter))
      return spec;
    std::array<int, 4> barSlice{0, 0, 0, 0};
    if (readIntArray((*sys)["bar_slice"].node(), barSlice)) {
      if (!spec.sysmon.barBg.isNineSlice()) spec.sysmon.barBg.slice = barSlice;
      if (!spec.sysmon.barFill.isNineSlice()) spec.sysmon.barFill.slice = barSlice;
      if (!spec.sysmon.barFillAlt.isNineSlice()) spec.sysmon.barFillAlt.slice = barSlice;
    }
    spec.sysmon.splitBadges = (*sys)["split_badges"].value_or(false);
    spec.sysmon.ringShader = (*sys)["ring_shader"].value_or(std::string{});
    spec.sysmon.shader = (*sys)["shader"].value_or(std::string{});
    spec.sysmon.overlayShader = (*sys)["overlay_shader"].value_or(std::string{});
    if (!validateRelPath(themeDir, spec.sysmon.ringShader, spec.error)) return spec;
    if (!validateRelPath(themeDir, spec.sysmon.shader, spec.error)) return spec;
    if (!validateRelPath(themeDir, spec.sysmon.overlayShader, spec.error)) return spec;
    spec.sysmon.animated = (*sys)["animated"].value_or(false);
  }

  if (!parseCardBlock(root["weather"].as_table(), themeDir, spec.weather, spec.error, defaultFilter))
    return spec;
  if (!parseCardBlock(root["notes"].as_table(), themeDir, spec.notes, spec.error, defaultFilter))
    return spec;
  if (!parseCardBlock(root["activity"].as_table(), themeDir, spec.activity, spec.error,
                      defaultFilter))
    return spec;

  if (const auto* pet = root["pet"].as_table()) {
    spec.pet.defined = true;
    spec.pet.label = (*pet)["label"].value_or(std::string{});
    spec.pet.labelEs = (*pet)["label_es"].value_or(spec.pet.label);
    if ((*pet)["sprite"].node()) {
      if (!parseSpriteNode((*pet)["sprite"].node(), themeDir, spec.pet.sprite, spec.error,
                           defaultFilter))
        return spec;
    } else {
      const std::string img = (*pet)["image"].value_or(std::string{});
      if (!validateRelPath(themeDir, img, spec.error)) return spec;
      spec.pet.sprite.path = img;
      spec.pet.sprite.filter = defaultFilter;
      readIntArray((*pet)["rect"].node(), spec.pet.sprite.rect);
      if (const auto f = (*pet)["filter"].value<std::string>())
        spec.pet.sprite.filter = parseFilter(*f);
    }
    spec.pet.scale = std::clamp(static_cast<float>((*pet)["scale"].value_or(1.0)), 0.1F, 16.0F);
    spec.pet.bobPx = std::clamp(static_cast<float>((*pet)["bob_px"].value_or(6.0)), 0.0F, 40.0F);
    spec.pet.bobHz = std::clamp(static_cast<float>((*pet)["bob_hz"].value_or(0.55)), 0.05F, 5.0F);
    spec.pet.swayDeg =
        std::clamp(static_cast<float>((*pet)["sway_deg"].value_or(4.5)), 0.0F, 45.0F);
    spec.pet.swayHz = std::clamp(static_cast<float>((*pet)["sway_hz"].value_or(0.35)), 0.05F, 5.0F);
    spec.pet.pulseStrength =
        std::clamp(static_cast<float>((*pet)["pulse_strength"].value_or(0.14)), 0.0F, 0.5F);
    spec.pet.shadow = (*pet)["shadow"].value_or(true);
    spec.pet.shader = (*pet)["shader"].value_or(std::string{});
    if (!validateRelPath(themeDir, spec.pet.shader, spec.error)) return spec;
    spec.pet.animated = (*pet)["animated"].value_or(true);

    if (const auto* sp = (*pet)["speech"].as_table()) {
      spec.pet.speech.enabled = (*sp)["enabled"].value_or(true);
      spec.pet.speech.style = (*sp)["style"].value_or(std::string("pixel"));
      readHexColor(*sp, "bg", spec.pet.speech.bg, spec.pet.speech.hasBg);
      readHexColor(*sp, "border", spec.pet.speech.border, spec.pet.speech.hasBorder);
      readHexColor(*sp, "text", spec.pet.speech.text, spec.pet.speech.hasText);
      spec.pet.speech.font = (*sp)["font"].value_or(std::string{});
      spec.pet.speech.fontSize =
          std::clamp(static_cast<float>((*sp)["font_size"].value_or(13.0)), 8.0F, 36.0F);
      spec.pet.speech.interval =
          std::clamp(static_cast<float>((*sp)["interval"].value_or(28.0)), 0.0F, 600.0F);
      spec.pet.speech.duration =
          std::clamp(static_cast<float>((*sp)["duration"].value_or(6.0)), 1.0F, 60.0F);
      spec.pet.speech.typewriterCps =
          std::clamp(static_cast<float>((*sp)["typewriter_cps"].value_or(28.0)), 0.0F, 200.0F);
      readStringArray((*sp)["idle_phrases"].node(), spec.pet.speech.idlePhrases);
      readStringArray((*sp)["music_phrases"].node(), spec.pet.speech.musicPhrases);
      readStringArray((*sp)["low_battery_phrases"].node(), spec.pet.speech.lowBatteryPhrases);
      readStringArray((*sp)["high_cpu_phrases"].node(), spec.pet.speech.highCpuPhrases);
    }
  }

  if (const auto* viz = root["visualizer"].as_table()) {
    spec.visualizer.defined = true;
    spec.visualizer.label = (*viz)["label"].value_or(std::string{});
    spec.visualizer.labelEs = (*viz)["label_es"].value_or(spec.visualizer.label);
    spec.visualizer.shader = (*viz)["shader"].value_or(std::string{});
    if (!validateRelPath(themeDir, spec.visualizer.shader, spec.error)) return spec;
    if (!parseSpriteNode((*viz)["texture"].node(), themeDir, spec.visualizer.texture, spec.error,
                         defaultFilter))
      return spec;
    spec.visualizer.animated = (*viz)["animated"].value_or(true);
    spec.visualizer.idleFps =
        std::clamp(static_cast<float>((*viz)["idle_fps"].value_or(15.0)), 1.0F, 60.0F);
  }

  return spec;
}

// ── ThemeLibrary ────────────────────────────────────────────────────────────

std::string ThemeLibrary::stamp() const {
  if (m_dir.empty()) return {};
  std::error_code ec;
  if (!fs::is_directory(m_dir, ec)) return {};
  std::vector<std::string> entries;
  entries.push_back(std::to_string(fileMtimeNs(m_dir)));
  for (const auto& entry : fs::directory_iterator(m_dir, ec)) {
    if (!entry.is_directory(ec)) continue;
    const std::string id = entry.path().filename().string();
    const fs::path manifest = entry.path() / "theme.toml";
    entries.push_back(id + ":" + std::to_string(fileMtimeNs(entry.path())) + ":" +
                      std::to_string(fileMtimeNs(manifest)));
  }
  std::sort(entries.begin(), entries.end());
  std::string out;
  for (const auto& e : entries) {
    out += e;
    out += ';';
  }
  return out;
}

void ThemeLibrary::load(const std::string& userDir) {
  m_dir = userDir;
  m_all.clear();
  m_stamp = stamp();
  if (m_dir.empty()) return;

  std::error_code ec;
  if (!fs::is_directory(m_dir, ec)) return;

  std::vector<fs::path> dirs;
  for (const auto& entry : fs::directory_iterator(m_dir, ec)) {
    if (entry.is_directory(ec)) dirs.push_back(entry.path());
  }
  std::sort(dirs.begin(), dirs.end());

  for (const auto& d : dirs) {
    const std::string id = d.filename().string();
    const fs::path manifest = d / "theme.toml";
    if (!fs::is_regular_file(manifest, ec)) continue;
    std::string readErr;
    const std::string text = readTextFile(manifest, &readErr);
    if (!readErr.empty()) {
      ThemeSpec broken;
      broken.id = id;
      broken.dir = d.string();
      broken.file = manifest.string();
      broken.name = id;
      broken.nameEs = id;
      broken.error = readErr;
      m_all.push_back(std::move(broken));
      continue;
    }
    const fs::path canon = fs::weakly_canonical(d, ec);
    m_all.push_back(parseThemeToml(id, ec ? d.string() : canon.string(), text));
  }
}

bool ThemeLibrary::refresh() {
  const std::string now = stamp();
  if (now == m_stamp) return false;
  load(m_dir);
  return true;
}

const ThemeSpec* ThemeLibrary::find(const std::string& id) const {
  if (id.empty()) return nullptr;
  for (const auto& t : m_all) {
    if (t.id == id) return &t;
  }
  return nullptr;
}

const ThemeSpec* ThemeLibrary::findValid(const std::string& id) const {
  const ThemeSpec* t = find(id);
  return (t && t->ok()) ? t : nullptr;
}

void ThemeLibrary::markBroken(const std::string& id, uint64_t hash, const std::string& why) {
  m_broken[id] = {hash, why};
}

std::string ThemeLibrary::brokenWhy(const ThemeSpec& t) const {
  if (!t.ok()) return t.error;
  const auto it = m_broken.find(t.id);
  if (it != m_broken.end() && it->second.first == t.hash) return it->second.second;
  return {};
}

bool ThemeLibrary::registerFonts(const ThemeSpec& t) {
  if (!t.ok() || t.fonts.dir.empty()) return false;
  const std::string absDir = resolveThemeAsset(t.dir, t.fonts.dir);
  if (absDir.empty()) return false;
  std::error_code ec;
  if (!fs::is_directory(absDir, ec)) return false;
  const int64_t mt = fileMtimeNs(absDir);
  const auto it = m_registeredFonts.find(absDir);
  if (it != m_registeredFonts.end() && it->second == mt) return true;
  if (FcConfig* cfg = FcConfigGetCurrent()) {
    if (FcConfigAppFontAddDir(cfg, reinterpret_cast<const FcChar8*>(absDir.c_str()))) {
      m_registeredFonts[absDir] = mt;
      return true;
    }
  }
  return false;
}

std::string userThemesDir() {
  return (fs::path(Config::defaultPath()).parent_path() / "themes").string();
}

ThemeLibrary& themeLibrary() {
  static ThemeLibrary lib;
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    lib.load(userThemesDir());
  }
  return lib;
}

const ThemeSpec* resolveActiveTheme(const std::string& widgetTheme) {
  if (widgetTheme == "none") return nullptr;
  auto& lib = themeLibrary();
  lib.refresh();
  const std::string& id = widgetTheme.empty() ? lib.defaultTheme() : widgetTheme;
  if (id.empty() || id == "none") return nullptr;
  return lib.findValid(id);
}

bool themeSupportsWidget(const ThemeSpec& th, std::string_view widgetType) {
  if (!th.ok()) return false;
  if (widgetType == "visualizer") return th.visualizer.defined && !th.visualizer.shader.empty();
  if (widgetType == "pet") return th.pet.defined && th.pet.valid();
  const bool shared = !th.surface.shader.empty() || th.surface.frame.valid() ||
                      !th.surface.overlayShader.empty() || th.surface.topOrnament.valid() ||
                      !th.surface.ornaments.empty() ||
                      th.palette.mode != ThemePaletteMode::Noctalia ||
                      !th.fonts.display.empty() || !th.fonts.ui.empty() || !th.fonts.mono.empty();
  if (widgetType == "clock") return th.clock.defined || shared;
  if (widgetType == "now_playing") return th.nowPlaying.defined || shared;
  if (widgetType == "calendar") return th.calendar.defined || shared;
  if (widgetType == "system") return th.sysmon.defined || shared;
  if (widgetType == "weather") return th.weather.defined || shared;
  if (widgetType == "notes") return th.notes.defined || shared;
  if (widgetType == "activity") return th.activity.defined || shared;
  return false;
}

std::pair<std::string, std::string> themeLabelForWidget(const ThemeSpec& th,
                                                        std::string_view widgetType) {
  auto pick = [&](const std::string& lblEn, const std::string& lblEs)
      -> std::pair<std::string, std::string> {
    if (!lblEn.empty()) return {lblEn, lblEs.empty() ? lblEn : lblEs};
    return {th.name, th.nameEs.empty() ? th.name : th.nameEs};
  };
  if (widgetType == "visualizer") return pick(th.visualizer.label, th.visualizer.labelEs);
  if (widgetType == "pet") return pick(th.pet.label, th.pet.labelEs);
  if (widgetType == "clock") return pick(th.clock.label, th.clock.labelEs);
  if (widgetType == "now_playing") return pick(th.nowPlaying.label, th.nowPlaying.labelEs);
  if (widgetType == "calendar") return pick(th.calendar.label, th.calendar.labelEs);
  if (widgetType == "system") return pick(th.sysmon.label, th.sysmon.labelEs);
  if (widgetType == "weather") return pick(th.weather.label, th.weather.labelEs);
  if (widgetType == "notes") return pick(th.notes.label, th.notes.labelEs);
  if (widgetType == "activity") return pick(th.activity.label, th.activity.labelEs);
  return {th.name, th.nameEs.empty() ? th.name : th.nameEs};
}

bool themeHasBackdropFor(const ThemeSpec& th, std::string_view widgetType) {
  if (!th.ok()) return false;
  const bool baseBg = !th.surface.shader.empty() || th.surface.frame.valid();
  if (widgetType == "clock") return baseBg || !th.clock.shader.empty();
  if (widgetType == "now_playing")
    return baseBg || !th.nowPlaying.shader.empty() || th.nowPlaying.frame.valid();
  if (widgetType == "calendar")
    return baseBg || !th.calendar.shader.empty() || th.calendar.frame.valid();
  if (widgetType == "system")
    return baseBg || !th.sysmon.shader.empty() || th.sysmon.frame.valid();
  if (widgetType == "weather")
    return baseBg || !th.weather.shader.empty() || th.weather.frame.valid();
  if (widgetType == "notes") return baseBg || !th.notes.shader.empty() || th.notes.frame.valid();
  if (widgetType == "activity")
    return baseBg || !th.activity.shader.empty() || th.activity.frame.valid();
  return false;
}

// ── ThemeRenderer (GPU texture cache + single-pass 9-slice & shaders) ───────

ThemeRenderer::~ThemeRenderer() { releaseGl(); }

void ThemeRenderer::releaseGl() {
  for (auto& [_, tex] : m_textures) {
    if (tex.id) glDeleteTextures(1, &tex.id);
  }
  m_textures.clear();
  for (auto& [_, sh] : m_shaders) {
    sh.prog.destroy();
  }
  m_shaders.clear();
  if (m_bandsTex) {
    glDeleteTextures(1, &m_bandsTex);
    m_bandsTex = 0;
  }
  m_spriteProg.destroy();
}

void ThemeRenderer::uploadBands(const std::vector<float>& bands) {
  constexpr int kN = 64;
  std::array<uint8_t, kN> buf{};
  if (!bands.empty()) {
    const size_t srcN = bands.size();
    for (int i = 0; i < kN; ++i) {
      const size_t idx = std::min(srcN - 1, (static_cast<size_t>(i) * srcN) / kN);
      const float v = std::clamp(bands[idx], 0.0F, 1.0F);
      buf[static_cast<size_t>(i)] = static_cast<uint8_t>(std::lround(v * 255.0F));
    }
  }
  if (!m_bandsTex) {
    glGenTextures(1, &m_bandsTex);
    glBindTexture(GL_TEXTURE_2D, m_bandsTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, kN, 1, 0, GL_RED, GL_UNSIGNED_BYTE, buf.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  } else {
    glBindTexture(GL_TEXTURE_2D, m_bandsTex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kN, 1, GL_RED, GL_UNSIGNED_BYTE, buf.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  }
}

void ThemeRenderer::ensureSpriteProgram() {
  if (!m_spriteProg.valid()) {
    m_spriteProg.create(kRectVertShader, kSpriteFragShader, "theme-sprite");
  }
}

ThemeTexture ThemeRenderer::getTexture(const std::string& absPath, ThemeFilter filter) {
  if (absPath.empty()) return {};
  const std::string key = absPath + (filter == ThemeFilter::Nearest ? "|N" : "|L");
  const int64_t mt = fileMtimeNs(absPath);
  if (const auto it = m_textures.find(key); it != m_textures.end()) {
    if (it->second.mtime == mt && it->second.id != 0) return it->second;
    if (it->second.id) glDeleteTextures(1, &it->second.id);
    m_textures.erase(it);
  }

  cairo_surface_t* surface = cairo_image_surface_create_from_png(absPath.c_str());
  if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(surface);
    return {};
  }
  const int w = cairo_image_surface_get_width(surface);
  const int h = cairo_image_surface_get_height(surface);
  const cairo_format_t fmt = cairo_image_surface_get_format(surface);
  if (w <= 0 || h <= 0 || (fmt != CAIRO_FORMAT_ARGB32 && fmt != CAIRO_FORMAT_RGB24)) {
    cairo_surface_destroy(surface);
    return {};
  }
  cairo_surface_flush(surface);
  const unsigned char* src = cairo_image_surface_get_data(surface);
  const int stride = cairo_image_surface_get_stride(surface);

  // Convert Cairo premultiplied ARGB32 (BGRA on LE) -> premultiplied RGBA8.
  std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
  for (int y = 0; y < h; ++y) {
    const auto* row = reinterpret_cast<const uint32_t*>(src + static_cast<size_t>(y) * stride);
    uint8_t* dst = rgba.data() + static_cast<size_t>(y) * w * 4;
    for (int x = 0; x < w; ++x) {
      const uint32_t px = row[x];
      const uint8_t a = fmt == CAIRO_FORMAT_RGB24 ? 255 : static_cast<uint8_t>(px >> 24);
      dst[x * 4 + 0] = static_cast<uint8_t>((px >> 16) & 0xff);
      dst[x * 4 + 1] = static_cast<uint8_t>((px >> 8) & 0xff);
      dst[x * 4 + 2] = static_cast<uint8_t>(px & 0xff);
      dst[x * 4 + 3] = a;
    }
  }
  cairo_surface_destroy(surface);

  ThemeTexture out;
  out.w = w;
  out.h = h;
  out.filter = filter;
  out.mtime = mt;

  glGenTextures(1, &out.id);
  glBindTexture(GL_TEXTURE_2D, out.id);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  const GLint glFilter = filter == ThemeFilter::Nearest ? GL_NEAREST : GL_LINEAR;
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, glFilter);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, glFilter);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

  m_textures[key] = out;
  return out;
}

bool ThemeRenderer::drawSprite(const ThemeSpec& theme, const SpriteRef& sprite, float x, float y,
                               float w, float h, float surfaceW, float surfaceH,
                               const ResolvedThemeColors& colors, float opacity) {
  return drawRotatedSprite(theme, sprite, x, y, w, h, 0.5F, 0.5F, 0.0F, surfaceW, surfaceH, colors,
                           opacity);
}

bool ThemeRenderer::drawRotatedSprite(const ThemeSpec& theme, const SpriteRef& sprite, float x,
                                      float y, float w, float h, float pivotX, float pivotY,
                                      float angleRad, float surfaceW, float surfaceH,
                                      const ResolvedThemeColors& colors, float opacity,
                                      const Color* overrideTint) {
  if (!theme.ok() || !sprite.valid() || w <= 0.0F || h <= 0.0F || opacity <= 0.0F) return false;
  const std::string absPath = resolveThemeAsset(theme.dir, sprite.path);
  if (absPath.empty()) return false;
  const ThemeTexture tex = getTexture(absPath, sprite.filter);
  if (!tex.id || tex.w <= 0 || tex.h <= 0) return false;

  ensureSpriteProgram();
  glUseProgram(m_spriteProg.id());
  auto U = [&](const char* n) { return m_spriteProg.uniform(n); };

  // Compute sub-rect in texture pixels (clamped safely inside texture bounds).
  int rx = 0, ry = 0, rw = tex.w, rh = tex.h;
  if (sprite.hasRect()) {
    rx = std::clamp(sprite.rect[0], 0, tex.w - 1);
    ry = std::clamp(sprite.rect[1], 0, tex.h - 1);
    rw = std::clamp(sprite.rect[2], 1, tex.w - rx);
    rh = std::clamp(sprite.rect[3], 1, tex.h - ry);
  }

  // Compute 9-slice source & scaled destination borders (clamped to never overlap).
  float sL = static_cast<float>(std::max(0, sprite.slice[0]));
  float sR = static_cast<float>(std::max(0, sprite.slice[1]));
  float sT = static_cast<float>(std::max(0, sprite.slice[2]));
  float sB = static_cast<float>(std::max(0, sprite.slice[3]));
  if (sL + sR > static_cast<float>(rw)) {
    const float k = static_cast<float>(rw) / std::max(sL + sR, 1.0F);
    sL *= k;
    sR *= k;
  }
  if (sT + sB > static_cast<float>(rh)) {
    const float k = static_cast<float>(rh) / std::max(sT + sB, 1.0F);
    sT *= k;
    sB *= k;
  }
  float dL = sL * sprite.sliceScale;
  float dR = sR * sprite.sliceScale;
  float dT = sT * sprite.sliceScale;
  float dB = sB * sprite.sliceScale;
  if (dL + dR > w) {
    const float k = w / std::max(dL + dR, 1e-4F);
    dL *= k;
    dR *= k;
  }
  if (dT + dB > h) {
    const float k = h / std::max(dT + dB, 1e-4F);
    dT *= k;
    dB *= k;
  }

  const Color tint =
      overrideTint ? *overrideTint : theme.palette.resolveTint(sprite.tint, colors);

  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, tex.id);
  glUniform1i(U("u_tex"), 0);
  glUniform4f(U("u_rect"), x, y, w, h);
  glUniform2f(U("u_viewport"), surfaceW, surfaceH);
  glUniform3f(U("u_rot"), pivotX, pivotY, angleRad);
  glUniform2f(U("u_texSize"), static_cast<float>(tex.w), static_cast<float>(tex.h));
  glUniform4f(U("u_uvRect"), static_cast<float>(rx) / tex.w, static_cast<float>(ry) / tex.h,
              static_cast<float>(rw) / tex.w, static_cast<float>(rh) / tex.h);
  glUniform2f(U("u_srcSize"), static_cast<float>(rw), static_cast<float>(rh));
  glUniform2f(U("u_dstSize"), w, h);
  glUniform4f(U("u_sliceSrc"), sL, sR, sT, sB);
  glUniform4f(U("u_sliceDst"), dL, dR, dT, dB);
  glUniform4f(U("u_tint"), tint.r, tint.g, tint.b, opacity);
  glUniform1f(U("u_inset"),
              (sprite.filter == ThemeFilter::Linear && sprite.hasRect()) ? 0.5F : 0.0F);

  glEnable(GL_BLEND);
  glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  drawUnitQuad();
  glDisable(GL_BLEND);
  return true;
}

bool ThemeRenderer::drawShader(const ThemeSpec& theme, const std::string& relShaderPath,
                               const ThemeShaderUniforms& u, const SpriteRef* auxTexture) {
  if (!theme.ok() || relShaderPath.empty() || u.w <= 0.0F || u.h <= 0.0F || u.opacity <= 0.0F)
    return false;
  const std::string absPath = resolveThemeAsset(theme.dir, relShaderPath);
  if (absPath.empty()) return false;

  const int64_t mt = fileMtimeNs(absPath);
  auto& slot = m_shaders[absPath];
  if (slot.mtime != mt || (!slot.prog.valid() && !slot.failed)) {
    slot.prog.destroy();
    slot.mtime = mt;
    slot.failed = false;

    std::string readErr;
    const std::string raw = readTextFile(absPath, &readErr);
    if (!readErr.empty() || raw.empty()) {
      slot.failed = true;
      themeLibrary().markBroken(theme.id, theme.hash, readErr.empty() ? "empty shader" : readErr);
      return false;
    }
    const bool hasVersion = raw.rfind("#version", 0) == 0;
    const std::string fragSrc = hasVersion ? raw : (std::string(kThemeShaderPrelude) + "\n" + raw);
    try {
      slot.prog.create(kRectVertShader, fragSrc, relShaderPath.c_str());
    } catch (const std::exception& ex) {
      slot.failed = true;
      themeLibrary().markBroken(theme.id, theme.hash, ex.what());
      return false;
    }
  }
  if (slot.failed || !slot.prog.valid()) return false;

  glUseProgram(slot.prog.id());
  auto U = [&](const char* n) { return slot.prog.uniform(n); };
  auto set1f = [&](const char* n, float v) {
    if (GLint loc = U(n); loc >= 0) glUniform1f(loc, v);
  };
  auto set2f = [&](const char* n, float a, float b) {
    if (GLint loc = U(n); loc >= 0) glUniform2f(loc, a, b);
  };
  auto set3f = [&](const char* n, const Color& c) {
    if (GLint loc = U(n); loc >= 0) glUniform3f(loc, c.r, c.g, c.b);
  };
  auto set4f = [&](const char* n, float a, float b, float c, float d) {
    if (GLint loc = U(n); loc >= 0) glUniform4f(loc, a, b, c, d);
  };

  set4f("u_rect", u.x, u.y, u.w, u.h);
  set2f("u_viewport", u.surfaceW, u.surfaceH);
  if (GLint loc = U("u_rot"); loc >= 0) glUniform3f(loc, 0.5F, 0.5F, 0.0F);
  set2f("u_res", u.w, u.h);
  set1f("u_time", u.time);
  set1f("u_opacity", u.opacity);
  set1f("u_energy", u.energy);
  set1f("u_flare", u.flare);
  set3f("u_surface", u.colors.surface);
  set3f("u_on_surface", u.colors.onSurface);
  set3f("u_primary", u.colors.primary);
  set3f("u_secondary", u.colors.secondary);
  set3f("u_tertiary", u.colors.tertiary);

  if (auxTexture && auxTexture->valid()) {
    const std::string texPath = resolveThemeAsset(theme.dir, auxTexture->path);
    const ThemeTexture tex = getTexture(texPath, auxTexture->filter);
    if (tex.id) {
      glActiveTexture(GL_TEXTURE0);
      glBindTexture(GL_TEXTURE_2D, tex.id);
      if (GLint loc = U("u_tex0"); loc >= 0) glUniform1i(loc, 0);
    }
  }
  if (u.bands) {
    glActiveTexture(GL_TEXTURE1);
    uploadBands(*u.bands);
    if (GLint loc = U("u_bands"); loc >= 0) glUniform1i(loc, 1);
  }

  glEnable(GL_BLEND);
  glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  drawUnitQuad();
  glDisable(GL_BLEND);
  return true;
}

bool ThemeRenderer::drawSurfaceBackdrop(const ThemeSpec& theme, const SpriteRef* widgetFrame,
                                        const std::string& widgetBgShader, float x, float y, float w,
                                        float h, float surfaceW, float surfaceH,
                                        const ResolvedThemeColors& colors, float time, float opacity) {
  bool drew = false;
  const std::string& bgShader = !widgetBgShader.empty() ? widgetBgShader : theme.surface.shader;
  if (!bgShader.empty()) {
    ThemeShaderUniforms u;
    u.x = x;
    u.y = y;
    u.w = w;
    u.h = h;
    u.surfaceW = surfaceW;
    u.surfaceH = surfaceH;
    u.time = time;
    u.opacity = opacity;
    u.colors = colors;
    drew = drawShader(theme, bgShader, u) || drew;
  }
  const SpriteRef& frame = (widgetFrame && widgetFrame->valid()) ? *widgetFrame : theme.surface.frame;
  if (frame.valid()) {
    drew = drawSprite(theme, frame, x, y, w, h, surfaceW, surfaceH, colors, opacity) || drew;
  }
  return drew;
}

void ThemeRenderer::drawSurfaceForeground(const ThemeSpec& theme,
                                          const std::string& widgetOverlayShader, float x, float y,
                                          float w, float h, float surfaceW, float surfaceH,
                                          const ResolvedThemeColors& colors, float time,
                                          float opacity) {
  constexpr float kTwoPi = 6.283185307F;
  constexpr float kDegToRad = 0.0174532925F;
  auto drawOrnament = [&](const OrnamentSpec& orn, int idx) {
    if (!orn.valid()) return;
    const std::string absPath = resolveThemeAsset(theme.dir, orn.sprite.path);
    const ThemeTexture tex = getTexture(absPath, orn.sprite.filter);
    if (!tex.id || tex.w <= 0 || tex.h <= 0) return;
    const float srcW = orn.sprite.hasRect() ? static_cast<float>(orn.sprite.rect[2])
                                            : static_cast<float>(tex.w);
    const float srcH = orn.sprite.hasRect() ? static_cast<float>(orn.sprite.rect[3])
                                            : static_cast<float>(tex.h);
    const float ow = srcW * orn.scale;
    const float oh = srcH * orn.scale;

    float ox = x + (w - ow) * 0.5F;
    float oy = y;
    if (orn.anchor == "top_left") {
      ox = x;
      oy = y;
    } else if (orn.anchor == "top_right") {
      ox = x + w - ow;
      oy = y;
    } else if (orn.anchor == "bottom_left") {
      ox = x;
      oy = y + h - oh;
    } else if (orn.anchor == "bottom_center") {
      ox = x + (w - ow) * 0.5F;
      oy = y + h - oh;
    } else if (orn.anchor == "bottom_right") {
      ox = x + w - ow;
      oy = y + h - oh;
    } else if (orn.anchor == "center") {
      ox = x + (w - ow) * 0.5F;
      oy = y + (h - oh) * 0.5F;
    }
    const float phase = static_cast<float>(idx) * 1.37F;
    const float bob =
        orn.bobPx > 0.0F ? std::sin(time * kTwoPi * orn.bobHz + phase) * orn.bobPx : 0.0F;
    const float sway =
        orn.swayDeg > 0.0F ? std::sin(time * kTwoPi * orn.swayHz + phase * 0.8F) * orn.swayDeg : 0.0F;
    const float angRad = (orn.angleDeg + sway) * kDegToRad;
    const float cA = std::abs(std::cos(angRad));
    const float sA = std::abs(std::sin(angRad));
    const float padX = std::max(0.0F, (ow * cA + oh * sA - ow) * 0.5F);
    const float padY = std::max(0.0F, (ow * sA + oh * cA - oh) * 0.5F);
    const float minFx = padX + 1.0F;
    const float maxFx = std::max(minFx, surfaceW - ow - padX - (orn.shadow ? 4.0F : 1.0F));
    const float minFy = padY + 1.0F;
    const float maxFy = std::max(minFy, surfaceH - oh - padY - (orn.shadow ? 5.0F : 1.0F));
    const float fx = std::clamp(ox + orn.offsetX, minFx, maxFx);
    const float fy = std::clamp(oy + orn.offsetY + bob, minFy, maxFy);

    if (orn.shadow) {
      const Color sh{0.02F, 0.03F, 0.05F, 1.0F};
      drawRotatedSprite(theme, orn.sprite, fx + 3.0F, fy + 4.0F, ow, oh, 0.5F, 0.5F, angRad,
                        surfaceW, surfaceH, colors, opacity * 0.42F, &sh);
    }
    drawRotatedSprite(theme, orn.sprite, fx, fy, ow, oh, 0.5F, 0.5F, angRad, surfaceW, surfaceH,
                      colors, opacity);
    if (!orn.shader.empty()) {
      ThemeShaderUniforms su;
      su.x = fx;
      su.y = fy;
      su.w = ow;
      su.h = oh;
      su.surfaceW = surfaceW;
      su.surfaceH = surfaceH;
      su.time = time;
      su.opacity = opacity;
      su.colors = colors;
      drawShader(theme, orn.shader, su, &orn.sprite);
    }
  };

  drawOrnament(theme.surface.topOrnament, 0);
  int idx = 1;
  for (const auto& orn : theme.surface.ornaments) drawOrnament(orn, idx++);

  const std::string& ovShader =
      !widgetOverlayShader.empty() ? widgetOverlayShader : theme.surface.overlayShader;
  if (!ovShader.empty()) {
    ThemeShaderUniforms u;
    u.x = x;
    u.y = y;
    u.w = w;
    u.h = h;
    u.surfaceW = surfaceW;
    u.surfaceH = surfaceH;
    u.time = time;
    u.opacity = opacity;
    u.colors = colors;
    drawShader(theme, ovShader, u);
  }
}

}  // namespace undershell

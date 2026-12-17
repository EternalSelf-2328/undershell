// SPDX-License-Identifier: GPL-3.0-or-later
// A fantasy aura: tongues of light flowing out of a glowing orb, round an
// empty ring (to frame another widget), or rising from the bottom like a
// hero powering up. Domain-warped noise flowing outwards gives the flames;
// the groove makes them reach further and burn brighter, a kick flares
// them; motes of light drift up through it. Seven palettes (arcane, holy,
// frost, nature, infernal, void) or the theme's colours.
#include "looks.hpp"

#include "gl.hpp"
#include "widget.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace undershell {

namespace {

const char* kFrag = R"(#version 300 es
precision highp float;
in vec2 v_uv;
out vec4 fragColor;
uniform vec2 u_res;
uniform float u_time;
uniform int u_form;        // 0 orb, 1 ring, 2 rise
uniform float u_size;      // the orb's or the ring's radius, a share of the box
uniform float u_reach;     // how far the flames go, a share of the box
uniform float u_energy;    // the groove, 0..1
uniform float u_flare;     // a kick, fading
uniform float u_motes;     // how many sparks/embers
uniform vec3 u_dark, u_outer, u_inner, u_core;
uniform float u_opacity;
uniform sampler2D u_noise;

const mat2 kRot = mat2(0.80, 0.60, -0.60, 0.80);

float hash(vec3 p) {
    p = fract(p * 0.3183099 + 0.1);
    p *= 17.0;
    return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}

// Fast 3D value noise from 256x256 RG8 texture (1 fetch per octave)
float noise(vec3 x) {
    vec3 i = floor(x);
    vec3 f = fract(x);
    f = f * f * (3.0 - 2.0 * f);
    vec2 uv = (i.xy + vec2(37.0, 17.0) * i.z) + f.xy;
    vec2 rg = textureLod(u_noise, (uv + 0.5) / 256.0, 0.0).yx;
    return mix(rg.x, rg.y, f.z);
}

// 3-octave FBM with per-octave rotation to eliminate grid alignment
float fbm3(vec3 p) {
    float v = 0.53 * noise(p);
    p.xy = kRot * p.xy * 2.03 + vec2(1.7, 9.2);
    p.z = p.z * 2.01 + 3.1;
    v += 0.265 * noise(p);
    p.xy = kRot * p.xy * 2.02 + vec2(8.3, 2.8);
    p.z = p.z * 2.03 + 5.7;
    v += 0.1325 * noise(p);
    return v / 0.9275;
}

// 2-octave FBM for domain warping and secondary wisps
float fbm2(vec3 p) {
    float v = 0.53 * noise(p);
    p.xy = kRot * p.xy * 2.03 + vec2(1.7, 9.2);
    p.z = p.z * 2.01 + 3.1;
    v += 0.265 * noise(p);
    return v / 0.795;
}

// Sharp ridged crest for manhwa energy tongues and filaments
float ridge(float n) {
    float r = 1.0 - abs(n * 2.0 - 1.0);
    return r * r;
}

// Soft highlight compression: preserves saturated midtones while rolling off
// hot peaks smoothly toward incandescent u_core without flat white clipping
vec3 softTonemap(vec3 hdr, vec3 hotTint) {
    float lum = dot(hdr, vec3(0.2126, 0.7152, 0.0722));
    float knee = max(lum - 0.82, 0.0);
    vec3 col = hdr / (1.0 + knee * 0.75);
    float hot = smoothstep(1.15, 2.5, lum);
    col = mix(col, hotTint, hot * 0.48);
    return clamp(col, 0.0, 1.0);
}

// Ascending elongated sparks/embers with size & flicker variation
float sparkLayer(vec2 uv, float scale, float speed, float t, float density, float seed) {
    vec2 q = uv * scale;
    q.y += t * speed;
    vec2 cell = floor(q);
    vec2 f = fract(q) - 0.5;
    float h = hash(vec3(cell, seed));
    if (h >= density) return 0.0;
    vec2 off = vec2(hash(vec3(cell, seed + 1.3)), hash(vec3(cell, seed + 2.7))) - 0.5;
    float sz = 0.75 + 0.65 * hash(vec3(cell, seed + 4.1));
    off.x += sin(t * (1.8 + h * 2.4) + h * 41.0) * 0.22;
    vec2 d = (f - off * 0.52) / sz;
    // Slight lean and tapered vertical ember streak
    d.x += d.y * 0.22 * sin(t * 2.1 + h * 19.0);
    float streak = length(vec2(d.x * 3.4, d.y * 1.05));
    float tw = 0.45 + 0.55 * sin(t * (4.2 + h * 6.0) + h * 37.0);
    float coreDot = exp(-streak * streak * 210.0);
    float tail = exp(-streak * streak * 32.0) * 0.35;
    return (coreDot + tail) * (0.4 + 0.6 * tw);
}

void main() {
    vec2 px = v_uv * u_res;
    float m = max(min(u_res.x, u_res.y), 1.0);
    float t = u_time;
    float kick = u_flare;
    float groove = u_energy;
    float reach = u_reach * (0.64 + 0.48 * groove + 0.42 * kick);

    float E = 0.0;         // main stylized qi density
    float E_smoke = 0.0;   // sleek outer dark ink-smoke silhouette
    float wispField = 0.0; // detached flying tufts/shards of qi
    float filaments = 0.0; // sharp inner incandescent filaments
    float arcs = 0.0;      // high-frequency electric/qi arcs
    float coreHeat = 0.0;  // concentrated turbulent core heat
    float sparkMask = 0.0; // where sparks are allowed to appear
    float edgeFade = 1.0;

    if (u_form == 2) {
        // Rising from the bottom edge like a manhwa hero powering up
        float x = (px.x - u_res.x * 0.5) / m;
        float y = (u_res.y - px.y) / m; // height above bottom
        float halfX = 0.5 * u_res.x / m;
        float room = u_res.y / m;
        float rr = max(min(reach * 1.18, room * 0.58), 0.08);
        if (y > rr * 1.85) {
            fragColor = vec4(0.0);
            return;
        }
        float side = smoothstep(halfX, max(halfX - 0.14, 0.0), abs(x));
        float topFade = smoothstep(room, max(room - 0.18, 0.0), y);
        edgeFade = side * topFade;

        // Strong vertical stretch + sinuous horizontal domain warping for sharp flame blades
        vec2 pRise = vec2(x * 5.2, y * 1.15);
        vec3 wCoord = vec3(pRise * 0.72 - vec2(0.0, t * 1.45), t * 0.35);
        vec2 warp = vec2(
            fbm2(wCoord) - 0.5,
            fbm2(wCoord + vec3(4.3, 1.9, 2.1)) - 0.5
        );
        vec3 qMain = vec3(pRise + warp * vec2(1.85, 0.95) - vec2(0.0, t * 2.15), t * 0.42);
        float nMain = fbm3(qMain);
        float nRidge = ridge(nMain);
        float nDet = fbm2(vec3(pRise * 1.8 + warp * 2.2 - vec2(0.0, t * 2.85), t * 0.65));
        float nArc = ridge(nDet);

        float baseFall = y / rr;
        // High-contrast sharp tongues with deep valleys between them
        float tongueShape = nRidge * 0.78 + nMain * 0.42 + nDet * 0.16;
        E = (tongueShape - baseFall * 1.05 + 0.10) * edgeFade;
        E_smoke = (tongueShape * 0.96 - baseFall * 0.90 + 0.16) * edgeFade;

        // Detached upward-flying qi shards above the main flames
        wispField = (nRidge * 0.70 + nDet * 0.48 - baseFall * 0.76) * smoothstep(0.18, 0.55, baseFall) * edgeFade;

        // Concentrated incandescent base + razor-sharp flame spines
        float nearBase = exp(-baseFall * 4.2);
        coreHeat = nearBase * (0.45 + 0.55 * nRidge) * edgeFade;
        filaments = pow(nRidge, 4.2) * smoothstep(0.32, 0.76, E) * (0.75 + 0.65 * nearBase);
        arcs = pow(nArc, 6.0) * smoothstep(0.24, 0.68, E) * (0.40 + 0.65 * groove + 1.25 * kick);
        sparkMask = smoothstep(0.04, 0.38, E_smoke + 0.20 * exp(-baseFall * 1.4)) * edgeFade;
    } else {
        vec2 c = u_res * 0.5;
        vec2 p = (px - c) / (m * 0.5);
        float r = length(p);
        vec2 dir = r > 1e-4 ? p / r : vec2(0.0, -1.0);
        float R = u_size;

        vec2 halfBox = u_res / m;
        float toEdge = min(halfBox.x / max(abs(dir.x), 1e-3), halfBox.y / max(abs(dir.y), 1e-3));
        float room = max(toEdge - R, 0.08);
        // Smooth box fade well before borders so dark smoke never clips flat
        edgeFade = smoothstep(0.02, 0.22, min(halfBox.x - abs(p.x), halfBox.y - abs(p.y)));

        // Heroic upward flame bias (-dir.y > 0 is UP)
        float upBias = max(-dir.y, 0.0);
        float tall = 1.0 + 0.52 * upBias;
        float reachOut = max(min(reach * tall, room * 0.74), 0.05);
        float outDist = r - R;

        // Early out outside max smoke/spark reach
        if (outDist > reachOut * 1.55 || (u_form == 1 && -outDist > max(reach * 0.42, 0.05) * 1.7)) {
            fragColor = vec4(0.0);
            return;
        }

        // 1) Cartesian 2-octave domain warp flowing upward (+t on y moves UP toward -y)
        vec3 wCoord = vec3(p * 2.35 + vec2(0.0, t * 1.15), t * 0.36);
        vec2 warp = vec2(
            fbm2(wCoord) - 0.5,
            fbm2(wCoord + vec3(5.2, 1.3, 2.7)) - 0.5
        );

        // 2) Flow-aligned warped angle: curves tongues with a subtle swirl + upward whip,
        //    creating razor-sharp sinuous manhwa flame blades (zero rigid radial rays, zero seam!)
        float swirl = (0.34 + 0.22 * groove) * r + 0.12 * sin(t * 0.9 + r * 3.0);
        vec2 pw = p + warp * (0.24 + 0.28 * r) + vec2(0.0, 0.10 * r * r);
        float aW = atan(pw.y, pw.x) + swirl;

        // High angular frequency (distinct sharp tongues) + low radial frequency (long swept blades)
        vec3 bladeCoord = vec3(cos(aW), sin(aW), 0.0) * 2.65
                        + vec3(warp * 0.95, r * 1.05 / tall - t * 1.55);
        float nBlade = fbm3(bladeCoord);
        float nRidge = ridge(nBlade);

        // Cartesian churning turbulence for the seamless pinch-free core interior
        float cs = cos(swirl * 0.8), sn = sin(swirl * 0.8);
        vec2 sp = mat2(cs, -sn, sn, cs) * p;
        float nCore = fbm2(vec3(sp * 3.4 + warp * 1.45 + vec2(0.0, t * 1.35), t * 0.55));
        float coreBlend = smoothstep(R * 0.30, R * 0.95, r);
        float nMain = mix(nCore, nBlade, coreBlend);
        float nRidgeMix = mix(ridge(nCore), nRidge, coreBlend);

        // High-frequency detail for detached shards & electric arcs (blended cleanly from core)
        vec3 detCoord = vec3(cos(aW * 1.5), sin(aW * 1.5), 0.0) * 3.2
                      + vec3(warp * 1.65, r * 1.65 - t * 2.35);
        float nDetPolar = fbm2(detCoord);
        float nDet = mix(nCore, nDetPolar, coreBlend);
        float nArc = ridge(nDet);

        // Sharp, dramatic tongue profile (ridge-dominant for fierce manhwa flame spikes)
        float tongueVal = nRidgeMix * 0.76 + nMain * 0.38 + nDet * 0.14;

        if (u_form == 0) {
            // ORB: seamless turbulent core melting into long, sharp flame blades
            float rWarped = r - R * (0.54 + 0.24 * (nMain - 0.45) + 0.16 * (nRidgeMix - 0.35));
            float rNorm = max(rWarped, 0.0) / reachOut;

            // Tight, concentrated heart (no giant white pancake, zero center pinch!)
            float coreProximity = exp(-pow(r / max(R * 0.58, 0.04), 2.1));
            float coreChurn = 0.45 + 0.55 * nRidgeMix + 0.18 * nMain;

            E = (tongueVal + coreProximity * 0.62 - rNorm * 1.08) * edgeFade;
            // Sleek dark ink-smoke silhouette hugging the tongues closely
            E_smoke = (tongueVal * 0.96 + coreProximity * 0.50 - rNorm * 0.92 + 0.09) * edgeFade;

            // Detached flying qi tufts breaking off the outer flame tips
            wispField = (nRidge * 0.72 + nDet * 0.46 - rNorm * 0.78)
                      * smoothstep(R * 0.75, R * 1.25, r) * edgeFade;

            // Incandescent heart + sharp filaments streaming along tongue spines
            coreHeat = coreProximity * coreChurn * (0.85 + 0.35 * kick) * edgeFade;
            filaments = pow(nRidgeMix, 4.2) * smoothstep(0.30, 0.78, E) * (0.70 + 0.75 * coreProximity);

            // Sharp electric/qi arcs crackling around the core-to-tongue transition
            float arcBand = exp(-pow((r - R * 0.95) / max(reachOut * 0.55, 0.08), 2.0))
                          * smoothstep(R * 0.28, R * 0.72, r);
            arcs = pow(nArc, 5.8) * (0.25 + 0.95 * arcBand) * smoothstep(0.22, 0.62, E)
                 * (0.45 + 0.68 * groove + 1.35 * kick);
            sparkMask = smoothstep(0.02, 0.30, E_smoke + 0.12 * exp(-max(outDist, 0.0) / max(reachOut, 0.05)))
                      * smoothstep(R * 0.48, R * 1.05, r) * edgeFade;
        } else {
            // RING: raging qi ring framing an empty center
            float reachIn = max(reach * 0.34, 0.05);
            float reachHere = outDist >= 0.0 ? reachOut : reachIn;
            float d = abs(outDist);
            float dWarped = max(d - 0.04 * (nMain - 0.4), 0.0);
            float dNorm = dWarped / reachHere;

            float ringBand = exp(-pow(d / max(reachHere * 0.18, 0.02), 2.0));
            E = (tongueVal + ringBand * 0.52 - dNorm * 1.08) * edgeFade;
            E_smoke = (tongueVal * 0.96 + ringBand * 0.42 - dNorm * 0.92 + 0.08) * edgeFade;

            wispField = (nRidge * 0.72 + nDet * 0.46 - dNorm * 0.78)
                      * smoothstep(0.04, 0.18, outDist) * edgeFade;
            coreHeat = ringBand * (0.55 + 0.55 * nRidge) * (0.82 + 0.35 * kick) * edgeFade;
            filaments = pow(nRidge, 4.2) * smoothstep(0.32, 0.78, E) * (0.65 + 0.70 * ringBand);
            arcs = pow(nArc, 6.2) * (0.35 + 0.85 * ringBand) * smoothstep(0.22, 0.62, E)
                 * (0.42 + 0.68 * groove + 1.35 * kick);
            sparkMask = smoothstep(0.04, 0.38, E_smoke) * edgeFade;
        }
    }

    float boost = 0.92 + 0.28 * groove + 0.42 * kick;
    float eB = E * boost;
    float sB = E_smoke * (0.94 + 0.22 * groove + 0.28 * kick);

    // -------------------------------------------------------------------------
    // LAYER 1: Sleek dark outer smoke / ink silhouette (crisp manhwa contour
    // that reads sharply on both light and dark wallpapers without muddiness)
    // -------------------------------------------------------------------------
    float smokeBody = smoothstep(0.26, 0.44, sB);
    float wispSmoke = smoothstep(0.46, 0.60, wispField * boost) * 0.80;
    float smokeAlpha = clamp(max(smokeBody, wispSmoke) * 0.72, 0.0, 0.76);
    vec3 smokeCol = mix(u_dark, u_outer * 0.35, smoothstep(0.26, 0.54, sB));

    // -------------------------------------------------------------------------
    // LAYER 2: Vivid saturated energy body (tight cel-like stylized edges,
    // rich u_outer -> u_inner hierarchy, detached flying shards/wisps)
    // -------------------------------------------------------------------------
    float bodyMask = smoothstep(0.44, 0.52, eB);
    float wispMask = smoothstep(0.56, 0.66, wispField * boost);
    float energyMask = max(bodyMask, wispMask * 0.92);

    // Keep u_outer dominant on the outer half of every tongue for rich color depth
    float innerMix = smoothstep(0.60, 0.98, eB);
    vec3 bodyCol = mix(u_outer, u_inner, innerMix);
    // Crisp manhwa rim accent right inside the ink contour
    float rimBand = smoothstep(0.43, 0.51, eB) * (1.0 - smoothstep(0.54, 0.68, eB));
    bodyCol = mix(bodyCol, u_outer * 1.15, rimBand * 0.40);

    vec3 wispCol = mix(u_outer, u_inner, smoothstep(0.58, 0.82, wispField * boost));
    vec3 midCol = mix(wispCol, bodyCol, bodyMask);

    // -------------------------------------------------------------------------
    // LAYER 3: Incandescent inner filaments, tight turbulent heart & arcs
    // -------------------------------------------------------------------------
    float hotFil = clamp(filaments * (0.90 + 0.50 * groove + 0.85 * kick), 0.0, 1.5);
    float hotCore = clamp(coreHeat * (0.80 + 0.25 * groove + 0.40 * kick), 0.0, 1.3);
    float hotArc = clamp(arcs * 1.25, 0.0, 1.4);

    vec3 hdrEnergy = midCol * (0.92 + 0.16 * groove + 0.20 * kick);
    hdrEnergy += mix(u_inner, u_core, 0.78) * hotFil * 1.05;
    hdrEnergy += mix(u_inner, u_core, 0.72) * hotCore * 0.82;
    hdrEnergy += u_core * hotArc * 1.15;

    vec3 litEnergy = softTonemap(hdrEnergy, u_core);

    // Composite Layer 2+3 over Layer 1 (dark ink/smoke silhouette underneath)
    float energyAlpha = clamp(max(energyMask * 0.96, (hotFil * 0.65 + hotArc * 0.90) * edgeFade), 0.0, 1.0);
    vec3 premulRgb = smokeCol * smokeAlpha;
    float outAlpha = smokeAlpha;

    premulRgb = litEnergy * energyAlpha + premulRgb * (1.0 - energyAlpha);
    outAlpha = energyAlpha + outAlpha * (1.0 - energyAlpha);

    // Tight colored rim-glow just outside the energy edge (never washed fog)
    float tightGlow = smoothstep(0.24, 0.48, sB) * (1.0 - energyAlpha) * 0.18 * (0.8 + 0.4 * kick);
    premulRgb += u_outer * tightGlow;
    outAlpha = clamp(outAlpha + tightGlow * 0.30, 0.0, 1.0);

    // -------------------------------------------------------------------------
    // DETAIL OF LIFE: Ascending qi sparks / embers intensified by kicks & bass
    // -------------------------------------------------------------------------
    if (u_motes > 0.0) {
        vec2 spUV = px / m;
        float dens = clamp(u_motes * (1.35 + 0.55 * groove + 0.75 * kick), 0.0, 0.92);
        float s1 = sparkLayer(spUV, 6.2, 1.15, t, dens, 7.0);
        float s2 = sparkLayer(spUV + vec2(0.37, 0.19), 11.4, 1.80, t, dens * 0.90, 19.0);
        float spAmt = (s1 + s2 * 0.82) * sparkMask * (0.95 + 0.65 * groove + 1.25 * kick);
        if (spAmt > 0.005) {
            float spDark = clamp(spAmt * 0.70, 0.0, 0.55);
            premulRgb = mix(premulRgb, u_dark * max(outAlpha, spDark), spDark * 0.40);
            outAlpha = max(outAlpha, spDark);

            vec3 spCol = softTonemap(mix(u_inner, u_core, 0.72) * (1.15 + 0.5 * kick), u_core);
            float spA = clamp(spAmt, 0.0, 1.0);
            premulRgb = spCol * spA + premulRgb * (1.0 - spA * 0.75);
            outAlpha = clamp(spA + outAlpha * (1.0 - spA * 0.75), 0.0, 1.0);
        }
    }

    // Enforce valid premultiplied alpha (rgb <= alpha) for clean Wayland/PNG blending
    outAlpha = clamp(max(outAlpha, max(premulRgb.r, max(premulRgb.g, premulRgb.b))), 0.0, 1.0);
    fragColor = vec4(clamp(premulRgb, 0.0, outAlpha), outAlpha) * u_opacity;
}
)";

struct Palette {
  const char* name;
  Color dark, inner, outer, core;
};
const Palette kPalettes[] = {
    {"arcane", Color::fromHex("#090620"), Color::fromHex("#4fd2ff"), Color::fromHex("#7a3cff"),
     Color::fromHex("#f2f8ff")},
    {"holy", Color::fromHex("#201204"), Color::fromHex("#ffd36b"), Color::fromHex("#ff9a1f"),
     Color::fromHex("#fffbea")},
    {"frost", Color::fromHex("#061326"), Color::fromHex("#9fe8ff"), Color::fromHex("#2f7dd6"),
     Color::fromHex("#ffffff")},
    {"nature", Color::fromHex("#041b10"), Color::fromHex("#9cff8a"), Color::fromHex("#1f9e5a"),
     Color::fromHex("#f4ffe9")},
    {"infernal", Color::fromHex("#1d0405"), Color::fromHex("#ffb12a"), Color::fromHex("#d4200f"),
     Color::fromHex("#fff1c9")},
    {"void", Color::fromHex("#0c031b"), Color::fromHex("#e07bff"), Color::fromHex("#3a0f78"),
     Color::fromHex("#ffe9ff")},
};

class Aura final : public StrokeLook {
public:
  void configure(const toml::table& t, const NoctaliaState& noct) override {
    const std::string form = t["aura_form"].value_or(std::string("orb"));
    m_form = form == "ring" ? 1 : form == "rise" ? 2 : 0;
    const std::string colors = t["aura_colors"].value_or(std::string("arcane"));
    m_size = std::clamp(t["aura_size"].value_or(0.32), 0.1, 0.7);
    m_reach = std::clamp(t["aura_reach"].value_or(0.45), 0.1, 1.0);
    m_motes = std::clamp(t["aura_motes"].value_or(0.35), 0.0, 1.0);
    m_speed = std::clamp(t["aura_speed"].value_or(1.0), 0.2, 3.0);
    m_hits = std::clamp(t["halo_hits"].value_or(0.7), 0.0, 1.0);
    m_preview = t["aura_preview"].value_or(-1.0);
    if (colors == "theme") {
      // Keep primary rich & saturated (don't wash out light themes) and pair
      // with deeper tertiary/secondary for outer tongues and dark ink shadow
      const Color prim = noct.color("primary");
      const Color tert = noct.color("tertiary", noct.color("secondary", prim));
      m_inner = prim;
      m_outer = Color{tert.r * 0.78F, tert.g * 0.78F, tert.b * 0.78F, 1.0F};
      m_core = lighter(prim, 0.78F);
      const Color baseDark = noct.color("surface", Color::fromHex("#0b0c14"));
      m_dark = Color{
          std::min(1.0F, m_outer.r * 0.22F + baseDark.r * 0.10F),
          std::min(1.0F, m_outer.g * 0.22F + baseDark.g * 0.10F),
          std::min(1.0F, m_outer.b * 0.22F + baseDark.b * 0.10F),
          1.0F,
      };
    } else {
      const Palette* p = &kPalettes[0];
      for (const auto& q : kPalettes)
        if (colors == q.name) p = &q;
      m_dark = p->dark, m_inner = p->inner, m_outer = p->outer, m_core = p->core;
    }
    if (m_preview >= 0) {
      m_time = m_preview;
      m_energy = 0.55;
    }
  }

  void tick(const Beat& b) override {
    if (m_preview >= 0) return;
    // the flames flow faster with the groove
    m_time += b.dt * m_speed * (0.7 + 0.8 * m_energy);
    const double target = b.live ? std::clamp(b.energy * 1.5, 0.0, 1.0) : 0.15;
    m_energy += (target - m_energy) * std::min(1.0, b.dt * 3.0);
    m_flare *= std::exp(-b.dt * 4.0);
    if (b.kick) m_flare = std::max(m_flare, std::clamp(b.strength, 0.3, 1.0) * m_hits / 0.7);
  }

  void draw(const DrawContext& ctx, float opacity) override {
    if (!m_prog.valid()) m_prog.create(kQuadVertexShader, kFrag, "aura");
    if (!m_noise) makeNoise();
    glUseProgram(m_prog.id());
    auto U = [&](const char* n) { return m_prog.uniform(n); };
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, m_noise);
    glUniform1i(U("u_noise"), 0);
    glUniform2f(U("u_res"), ctx.w, ctx.h);
    glUniform1f(U("u_time"), static_cast<float>(std::fmod(m_time, 1000.0)));
    glUniform1i(U("u_form"), m_form);
    glUniform1f(U("u_size"), static_cast<float>(m_size));
    glUniform1f(U("u_reach"), static_cast<float>(m_reach));
    glUniform1f(U("u_energy"), static_cast<float>(m_energy));
    glUniform1f(U("u_flare"), static_cast<float>(std::min(1.0, m_flare)));
    glUniform1f(U("u_motes"), static_cast<float>(m_motes * 0.55));
    glUniform3f(U("u_dark"), m_dark.r, m_dark.g, m_dark.b);
    glUniform3f(U("u_inner"), m_inner.r, m_inner.g, m_inner.b);
    glUniform3f(U("u_outer"), m_outer.r, m_outer.g, m_outer.b);
    glUniform3f(U("u_core"), m_core.r, m_core.g, m_core.b);
    glUniform1f(U("u_opacity"), opacity);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    drawUnitQuad();
    glDisable(GL_BLEND);
  }

  [[nodiscard]] bool visible() const override { return true; }
  [[nodiscard]] bool moving() const override { return m_preview < 0; }
  // in silence it still flows, slowly: a few frames a second
  [[nodiscard]] double idleFrame() const override { return 1.0 / 20; }

  ~Aura() override {
    if (m_noise) glDeleteTextures(1, &m_noise);
  }

private:
  void makeNoise() {
    constexpr int N = 256;
    std::vector<unsigned char> r(N * N), px(N * N * 2);
    uint32_t seed = 0x9e3779b9U;
    for (auto& v : r) {
      seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
      v = static_cast<unsigned char>(seed >> 24);
    }
    for (int y = 0; y < N; ++y)
      for (int x = 0; x < N; ++x) {
        px[(y * N + x) * 2] = r[y * N + x];
        px[(y * N + x) * 2 + 1] = r[((y - 17 + N) % N) * N + (x - 37 + N) % N];
      }
    glGenTextures(1, &m_noise);
    glBindTexture(GL_TEXTURE_2D, m_noise);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG8, N, N, 0, GL_RG, GL_UNSIGNED_BYTE, px.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
  }

  int m_form = 0;
  double m_size = 0.32, m_reach = 0.45, m_motes = 0.35, m_speed = 1, m_hits = 0.7, m_preview = -1;
  double m_time = 0, m_energy = 0.15, m_flare = 0;
  Color m_dark, m_inner, m_outer, m_core;
  Program m_prog;
  GLuint m_noise = 0;
};

}  // namespace

std::unique_ptr<StrokeLook> makeAura() { return std::make_unique<Aura>(); }

}  // namespace undershell

// SPDX-License-Identifier: GPL-3.0-or-later
R"PT({
  "name": {"en": "Lanterns", "es": "Farolillos"},
  "category": "fire",
  "max": 45, "rate": 2.5, "prewarm": 14, "sprite": "glow", "blend": "add",
  "emitter": {"shape": "box", "origin": [0.5, 1.05], "size": [0.95, 0.08]},
  "init": {"lifetime": [14, 24], "size": [22, 48], "speed": [12, 26], "direction": [258, 282],
           "color": ["#ff9b3d", "#ffd27a", "#ff7733"], "alpha": [0.55, 0.9], "depth": [0.15, 0.95]},
  "operators": [
    {"type": "turbulence", "scale": 0.0025, "speed": 0.14, "strength": 10},
    {"type": "oscillate_alpha", "freq": [0.4, 0.9], "amount": 0.25},
    {"type": "fade", "in": 0.12, "out": 0.22}
  ]
})PT"

// SPDX-License-Identifier: GPL-3.0-or-later
R"PT({
  "name": {"en": "Bokeh", "es": "Orbes bokeh"},
  "category": "nature",
  "max": 36, "rate": 2.8, "prewarm": 12, "sprite": "glow", "blend": "add",
  "emitter": {"shape": "box", "origin": [0.5, 0.5], "size": [1.05, 1.05]},
  "init": {"lifetime": [9, 17], "size": [48, 128], "speed": [3, 11], "direction": [0, 360],
           "color": ["#9cc8ff", "#ffd6a5", "#e2b6ff", "#a5f3d0"], "alpha": [0.16, 0.34], "depth": [0.1, 0.95]},
  "operators": [
    {"type": "turbulence", "scale": 0.0018, "speed": 0.08, "strength": 8},
    {"type": "oscillate_alpha", "freq": [0.15, 0.45], "amount": 0.45},
    {"type": "fade", "in": 0.25, "out": 0.30}
  ]
})PT"

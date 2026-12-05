// SPDX-License-Identifier: GPL-3.0-or-later
R"PT({
  "name": {"en": "Feathers", "es": "Plumas"},
  "category": "nature",
  "max": 80, "rate": 6, "prewarm": 16, "sprite": "feather",
  "emitter": {"shape": "box", "origin": [0.55, -0.05], "size": [1.3, 0.02]},
  "init": {"lifetime": [13, 22], "size": [14, 24], "speed": [22, 46], "direction": [75, 102],
           "color": ["#f2f5fa", "#d2e0f2"], "alpha": [0.78, 0.96], "rotation": [-40, 40], "spin": [-35, 35], "depth": [0.1, 0.95]},
  "operators": [
    {"type": "oscillate_position", "freq": [0.14, 0.3], "amount": 70},
    {"type": "fade", "in": 0.05, "out": 0.12}
  ]
})PT"

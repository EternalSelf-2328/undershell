// SPDX-License-Identifier: GPL-3.0-or-later
R"PT({
  "name": {"en": "Leaves", "es": "Hojas"},
  "category": "nature",
  "max": 120, "rate": 10, "prewarm": 14, "sprite": "leaf",
  "emitter": {"shape": "box", "origin": [0.55, -0.05], "size": [1.35, 0.02]},
  "init": {"lifetime": [10, 17], "size": [12, 22], "speed": [38, 72], "direction": [72, 105],
           "color": ["#cf542a", "#ebb042"], "alpha": [0.85, 1], "rotation": [0, 360], "spin": [-110, 110], "depth": [0.1, 0.95]},
  "operators": [
    {"type": "oscillate_position", "freq": [0.18, 0.4], "amount": 52},
    {"type": "fade", "in": 0.04, "out": 0.1}
  ]
})PT"

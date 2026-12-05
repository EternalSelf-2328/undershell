// SPDX-License-Identifier: GPL-3.0-or-later
R"PT({
  "name": {"en": "Confetti", "es": "Confeti"},
  "category": "nature",
  "max": 180, "rate": 18, "prewarm": 10, "sprite": "confetti",
  "emitter": {"shape": "box", "origin": [0.55, -0.05], "size": [1.3, 0.02]},
  "init": {"lifetime": [8, 14], "size": [8, 14], "speed": [48, 92], "direction": [75, 105],
           "color": ["#ff6b8b", "#5ad2f4"], "alpha": [0.85, 1], "rotation": [0, 360], "spin": [-220, 220], "depth": [0.1, 0.95]},
  "operators": [
    {"type": "oscillate_position", "freq": [0.3, 0.65], "amount": 36},
    {"type": "fade", "in": 0.04, "out": 0.1}
  ]
})PT"

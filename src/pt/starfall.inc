// SPDX-License-Identifier: GPL-3.0-or-later
R"PT({
  "name": {"en": "Falling stars", "es": "Estrellitas"},
  "category": "nature",
  "max": 130, "rate": 12, "prewarm": 12, "sprite": "star", "blend": "add",
  "emitter": {"shape": "box", "origin": [0.55, -0.05], "size": [1.3, 0.02]},
  "init": {"lifetime": [9, 16], "size": [8, 16], "speed": [30, 62], "direction": [78, 100],
           "color": ["#ffe496", "#fff8e0"], "alpha": [0.75, 1], "rotation": [0, 90], "spin": [-45, 45], "depth": [0.1, 0.95]},
  "operators": [
    {"type": "oscillate_alpha", "freq": [0.6, 1.4], "amount": 0.65},
    {"type": "fade", "in": 0.06, "out": 0.12}
  ]
})PT"

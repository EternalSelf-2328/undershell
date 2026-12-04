// SPDX-License-Identifier: GPL-3.0-or-later
// Decoding single or sampled RGB frames from a video wallpaper (FFmpeg, when
// built with it), shared by undershell-depth and depthfield.cpp so both extract
// the exact same reference frame.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace undershell {

// Probes a video's coded dimensions and duration (seconds, 0 if unknown)
// without decoding frames. False when FFmpeg is absent or cannot open `path`.
bool probeVideoSize(const std::string& path, int& origW, int& origH, double* durationSec = nullptr);

// Decodes one representative RGB24 frame from `path`.
// - If `targetSec < 0`, picks a frame near min(1.0, duration * 0.1) to avoid
//   black fade-ins; falls back to the first decoded frame.
// - If `wantW > 0 && wantH > 0`, scales to that exact size; otherwise keeps
//   native dimensions.
bool decodeVideoFrameRgb(const std::string& path, int wantW, int wantH, double targetSec, std::vector<std::uint8_t>& rgb,
                         int& outW, int& outH, int* origW = nullptr, int* origH = nullptr, double* durationSec = nullptr);

// Streams `path` in a single pass, sampling RGB24 frames scaled to
// `(wantW, wantH)` at up to `fps` Hz (automatically lowering the rate when
// `duration * fps > maxFrames` so long videos stay bounded).
// `onFrame(ptsSec, rgb)` returns false to abort early.
bool sampleVideoFramesRgb(const std::string& path, int wantW, int wantH, double fps, int maxFrames,
                          const std::function<bool(double ptsSec, const std::vector<std::uint8_t>& rgb)>& onFrame,
                          int* origW = nullptr, int* origH = nullptr, double* durationSec = nullptr);

}  // namespace undershell

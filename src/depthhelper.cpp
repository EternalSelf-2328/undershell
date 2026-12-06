// SPDX-License-Identifier: GPL-3.0-or-later
// undershell-depth: one wallpaper's depth map, computed with Depth Anything V2
// Small (ONNX Runtime, CPU) the way Noctalia's wallpaper_depth plugin does it
// (depth_helper.py: input of 518 px on the short side in steps of 14, ImageNet
// normalisation, the output scaled to 0..1), written as the same float32 .npy
// (the plugin's maps and undershell's are interchangeable). For video
// wallpapers it also extracts a representative frame (FFmpeg) for the default
// reference map, and supports `--video` to precompute a compact dynamic depth
// track (.usvd) on demand. It runs as its own process, niced, so the model's
// memory never stays in the widgets' service.
//
//   undershell-depth <model.onnx> <wallpaper> <out.npy> [--background]
//   undershell-depth --video <model.onnx> <video> <out.usvd> [fps] [input_size]
//   undershell-depth --check      (exits 0 when it can run at all)
#include "videoframe.hpp"

#include <onnxruntime_cxx_api.h>

#include <gdk-pixbuf/gdk-pixbuf.h>
#include <sys/resource.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr int kInput = 518;       // INPUT_SIZE (still / video reference frame)
constexpr int kVideoInput = 252;  // short side for dynamic video tracks (18 * 14)
constexpr int kPatch = 14;        // MODEL_PATCH_SIZE
constexpr int kMaxVideoFrames = 360;

// inference_size(): the short side to `shortSide`, both sides to a multiple of 14
std::pair<int, int> inferenceSize(int w, int h, int shortSide = kInput) {
  const int target = std::max(kPatch * 8, (shortSide / kPatch) * kPatch);
  const double scale = std::max(static_cast<double>(target) / w, static_cast<double>(target) / h);
  const int mw = std::max(target, static_cast<int>(std::lround(w * scale / kPatch)) * kPatch);
  const int mh = std::max(target, static_cast<int>(std::lround(h * scale / kPatch)) * kPatch);
  return {mw, mh};
}

void rgbToTensor(const std::uint8_t* px, int w, int h, int stride, int nc, std::vector<float>& input) {
  const size_t plane = static_cast<size_t>(w) * static_cast<size_t>(h);
  input.resize(plane * 3);
  const float mean[3] = {0.485F, 0.456F, 0.406F}, sd[3] = {0.229F, 0.224F, 0.225F};
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const std::uint8_t* p = px + static_cast<size_t>(y) * static_cast<size_t>(stride) + static_cast<size_t>(x) * static_cast<size_t>(nc);
      for (int c = 0; c < 3; ++c)
        input[static_cast<size_t>(c) * plane + static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)] =
            (p[c] / 255.0F - mean[c]) / sd[c];
    }
}

bool writeNpy(const std::string& path, const std::vector<float>& v, int w, int h) {
  std::string header = "{'descr': '<f4', 'fortran_order': False, 'shape': (" + std::to_string(h) + ", " + std::to_string(w) + "), }";
  // magic (6) + version (2) + length (2) + header, padded with spaces to a
  // multiple of 64 and ended by a newline
  const size_t total = (10 + header.size() + 1 + 63) / 64 * 64;
  header.append(total - 10 - header.size() - 1, ' ');
  header += '\n';
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  const unsigned char pre[10] = {0x93, 'N', 'U', 'M', 'P', 'Y', 1, 0, static_cast<unsigned char>(header.size() & 0xff),
                                 static_cast<unsigned char>(header.size() >> 8)};
  f.write(reinterpret_cast<const char*>(pre), 10);
  f.write(header.data(), static_cast<std::streamsize>(header.size()));
  f.write(reinterpret_cast<const char*>(v.data()), static_cast<std::streamsize>(v.size() * sizeof(float)));
  return static_cast<bool>(f);
}

struct TrackFrame {
  float pts = 0;
  std::vector<std::uint8_t> pixels;
};

bool writeUsvd(const std::string& path, int w, int h, int origW, int origH, float duration, const std::vector<TrackFrame>& frames) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) return false;
  f.write("USVD0001", 8);
  auto writeU32 = [&](std::uint32_t v) {
    unsigned char b[4] = {static_cast<unsigned char>(v & 0xff), static_cast<unsigned char>((v >> 8) & 0xff),
                          static_cast<unsigned char>((v >> 16) & 0xff), static_cast<unsigned char>((v >> 24) & 0xff)};
    f.write(reinterpret_cast<const char*>(b), 4);
  };
  auto writeF32 = [&](float v) {
    std::uint32_t bits = 0;
    std::memcpy(&bits, &v, 4);
    writeU32(bits);
  };
  writeU32(static_cast<std::uint32_t>(w));
  writeU32(static_cast<std::uint32_t>(h));
  writeU32(static_cast<std::uint32_t>(origW));
  writeU32(static_cast<std::uint32_t>(origH));
  writeU32(static_cast<std::uint32_t>(frames.size()));
  writeF32(duration);
  for (const auto& fr : frames) {
    writeF32(fr.pts);
    f.write(reinterpret_cast<const char*>(fr.pixels.data()), static_cast<std::streamsize>(fr.pixels.size()));
  }
  return static_cast<bool>(f);
}

int runVideoTrack(int argc, char** argv) {
  if (argc < 5 || argc > 7) {
    std::fprintf(stderr, "usage: undershell-depth --video <model.onnx> <video> <out.usvd> [fps] [input_size]\n");
    return 2;
  }
  setpriority(PRIO_PROCESS, 0, 15);
  const auto start = std::chrono::steady_clock::now();
  const std::string model = argv[2], video = argv[3], out = argv[4];
  const double fps = argc >= 6 ? std::clamp(std::atof(argv[5]), 1.0, 24.0) : 6.0;
  const int shortSide = argc >= 7 ? std::clamp(std::atoi(argv[6]), 140, kInput) : kVideoInput;

  int sw = 0, sh = 0;
  double dur = 0;
  if (!undershell::probeVideoSize(video, sw, sh, &dur) || sw <= 0 || sh <= 0) {
    std::fprintf(stderr, "undershell-depth: cannot open video %s\n", video.c_str());
    return 3;
  }
  const auto [mw, mh] = inferenceSize(sw, sh, shortSide);
  const size_t plane = static_cast<size_t>(mw) * static_cast<size_t>(mh);
  const int estTotal = dur > 0 ? std::clamp(static_cast<int>(std::ceil(dur * fps)), 1, kMaxVideoFrames) : 1;

  std::vector<TrackFrame> frames;
  frames.reserve(static_cast<size_t>(estTotal));
  double measuredDur = dur;

  try {
    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "undershell-depth");
    Ort::SessionOptions so;
    so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    const unsigned cores = std::thread::hardware_concurrency();
    so.SetIntraOpNumThreads(static_cast<int>(std::max(1U, cores > 1 ? cores - 1 : 1U)));
    Ort::Session session(env, model.c_str(), so);
    Ort::AllocatorWithDefaultOptions alloc;
    const auto inName = session.GetInputNameAllocated(0, alloc);
    const auto outName = session.GetOutputNameAllocated(0, alloc);
    const char* inNames[] = {inName.get()};
    const char* outNames[] = {outName.get()};
    const int64_t shape[4] = {1, 3, mh, mw};
    const auto mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);

    std::vector<float> input;
    bool haveRange = false;
    float smoothMn = 0, smoothMx = 1;

    const bool ok = undershell::sampleVideoFramesRgb(
        video, mw, mh, fps, kMaxVideoFrames,
        [&](double ptsSec, const std::vector<std::uint8_t>& rgb) -> bool {
          rgbToTensor(rgb.data(), mw, mh, mw * 3, 3, input);
          Ort::Value tensor = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), shape, 4);
          auto result = session.Run(Ort::RunOptions{nullptr}, inNames, &tensor, 1, outNames, 1);
          const auto info = result[0].GetTensorTypeAndShapeInfo();
          if (info.GetElementCount() != plane) return false;
          const float* d = result[0].GetTensorData<float>();
          float mn = d[0], mx = d[0];
          for (size_t i = 1; i < plane; ++i) {
            if (d[i] < mn) mn = d[i];
            if (d[i] > mx) mx = d[i];
          }
          if (!std::isfinite(mn) || !std::isfinite(mx)) return false;
          if (mx <= mn) {
            // Flat frame (e.g. solid black fade): reuse previous frame or neutral flat depth
            TrackFrame tf;
            tf.pts = static_cast<float>(ptsSec);
            if (!frames.empty()) tf.pixels = frames.back().pixels;
            else tf.pixels.assign(plane, 0);
            frames.push_back(std::move(tf));
            std::printf("progress %zu/%d\n", frames.size(), std::max<int>(estTotal, static_cast<int>(frames.size())));
            std::fflush(stdout);
            return true;
          }
          if (!haveRange) {
            smoothMn = mn;
            smoothMx = mx;
            haveRange = true;
          } else {
            // Smooth temporal range to prevent flicker while adapting to scene changes
            smoothMn = smoothMn * 0.75F + mn * 0.25F;
            smoothMx = smoothMx * 0.75F + mx * 0.25F;
          }
          const float span = std::max(1e-5F, smoothMx - smoothMn);
          TrackFrame tf;
          tf.pts = static_cast<float>(ptsSec);
          tf.pixels.resize(plane);
          for (size_t i = 0; i < plane; ++i) {
            const float norm = std::clamp((d[i] - smoothMn) / span, 0.0F, 1.0F);
            tf.pixels[i] = static_cast<std::uint8_t>(std::lround(norm * 255.0F));
          }
          frames.push_back(std::move(tf));
          std::printf("progress %zu/%d\n", frames.size(), std::max<int>(estTotal, static_cast<int>(frames.size())));
          std::fflush(stdout);
          return true;
        },
        nullptr, nullptr, &measuredDur);
    if (!ok || frames.empty()) {
      std::fprintf(stderr, "undershell-depth: failed to decode or infer video %s\n", video.c_str());
      return 4;
    }
  } catch (const Ort::Exception& e) {
    std::fprintf(stderr, "undershell-depth: %s\n", e.what());
    return 4;
  }

  const float finalDur = static_cast<float>(measuredDur > 0 ? measuredDur : (frames.back().pts + 1.0 / fps));
  const std::string tmp = out + ".part";
  std::error_code ec;
  if (!writeUsvd(tmp, mw, mh, sw, sh, finalDur, frames)) {
    std::filesystem::remove(tmp, ec);
    return 5;
  }
  std::filesystem::rename(tmp, out, ec);
  if (ec) {
    std::filesystem::remove(tmp, ec);
    return 5;
  }
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  std::printf("%zu frames %dx%d from %dx%d (%.1f s clip) in %.1f s\n", frames.size(), mw, mh, sw, sh, finalDur, secs);
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  // started at all means ONNX Runtime loaded: the service asks before offering depth
  if (argc == 2 && std::strcmp(argv[1], "--check") == 0) return 0;
  if (argc >= 2 && std::strcmp(argv[1], "--video") == 0) return runVideoTrack(argc, argv);
  // --background: a wallpaper not on screen, computed ahead of time
  const bool background = argc == 5 && std::strcmp(argv[4], "--background") == 0;
  if (argc != 4 && !background) {
    std::fprintf(stderr, "usage: undershell-depth <model.onnx> <wallpaper> <out.npy> [--background]\n");
    return 2;
  }
  setpriority(PRIO_PROCESS, 0, background ? 19 : 10);  // the widgets keep their frames
  const auto start = std::chrono::steady_clock::now();
  const std::string model = argv[1], wallpaper = argv[2], out = argv[3];

  int sw = 0, sh = 0;
  int mw = 0, mh = 0;
  std::vector<float> input;
  if (gdk_pixbuf_get_file_info(wallpaper.c_str(), &sw, &sh) && sw > 0 && sh > 0) {
    std::tie(mw, mh) = inferenceSize(sw, sh);
    // decoded at twice the model's size at most (a JPEG shrinks while it is
    // decoded): an 8K wallpaper no longer needs its full size in memory
    GError* err = nullptr;
    GdkPixbuf* src = sw > 2 * mw ? gdk_pixbuf_new_from_file_at_scale(wallpaper.c_str(), 2 * mw, 2 * mh, FALSE, &err)
                                 : gdk_pixbuf_new_from_file(wallpaper.c_str(), &err);
    if (!src) {
      std::fprintf(stderr, "undershell-depth: cannot read %s: %s\n", wallpaper.c_str(), err ? err->message : "?");
      if (err) g_error_free(err);
      return 3;
    }
    if (GdkPixbuf* rot = gdk_pixbuf_apply_embedded_orientation(src)) {
      g_object_unref(src);
      src = rot;
    }
    GdkPixbuf* small = gdk_pixbuf_scale_simple(src, mw, mh, GDK_INTERP_HYPER);
    g_object_unref(src);
    if (!small) return 3;
    rgbToTensor(gdk_pixbuf_read_pixels(small), mw, mh, gdk_pixbuf_get_rowstride(small), gdk_pixbuf_get_n_channels(small), input);
    g_object_unref(small);
  } else if (undershell::probeVideoSize(wallpaper, sw, sh) && sw > 0 && sh > 0) {
    std::tie(mw, mh) = inferenceSize(sw, sh);
    std::vector<std::uint8_t> rgb;
    int gotW = 0, gotH = 0;
    if (!undershell::decodeVideoFrameRgb(wallpaper, mw, mh, -1.0, rgb, gotW, gotH) || gotW != mw || gotH != mh) {
      std::fprintf(stderr, "undershell-depth: cannot decode frame from %s\n", wallpaper.c_str());
      return 3;
    }
    rgbToTensor(rgb.data(), mw, mh, mw * 3, 3, input);
  } else {
    std::fprintf(stderr, "undershell-depth: cannot read %s\n", wallpaper.c_str());
    return 3;
  }

  const size_t plane = static_cast<size_t>(mw) * static_cast<size_t>(mh);
  std::vector<float> depth;
  try {
    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "undershell-depth");
    Ort::SessionOptions so;
    so.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    // one run: no arena or memory pattern kept for the next
    so.DisableCpuMemArena();
    so.DisableMemPattern();
    // leave a core for the compositor and the widgets (half of them when
    // nobody is waiting for this map)
    const unsigned cores = std::thread::hardware_concurrency();
    so.SetIntraOpNumThreads(static_cast<int>(std::max(1U, background ? cores / 2 : cores - 1)));
    Ort::Session session(env, model.c_str(), so);
    Ort::AllocatorWithDefaultOptions alloc;
    const auto inName = session.GetInputNameAllocated(0, alloc);
    const auto outName = session.GetOutputNameAllocated(0, alloc);
    const int64_t shape[4] = {1, 3, mh, mw};
    const auto mem = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Ort::Value tensor = Ort::Value::CreateTensor<float>(mem, input.data(), input.size(), shape, 4);
    const char* inNames[] = {inName.get()};
    const char* outNames[] = {outName.get()};
    auto result = session.Run(Ort::RunOptions{nullptr}, inNames, &tensor, 1, outNames, 1);
    const auto info = result[0].GetTensorTypeAndShapeInfo();
    if (info.GetElementCount() != plane) {
      std::fprintf(stderr, "undershell-depth: unexpected output of %zu values, expected %dx%d\n", info.GetElementCount(), mw, mh);
      return 4;
    }
    const float* d = result[0].GetTensorData<float>();
    depth.assign(d, d + plane);
  } catch (const Ort::Exception& e) {
    std::fprintf(stderr, "undershell-depth: %s\n", e.what());
    return 4;
  }
  const auto [lo, hi] = std::minmax_element(depth.begin(), depth.end());
  const float mn = *lo, mx = *hi;
  if (!std::isfinite(mn) || !std::isfinite(mx) || mx <= mn) {
    std::fprintf(stderr, "undershell-depth: the model returned an invalid depth map\n");
    return 4;
  }
  for (float& v : depth) v = (v - mn) / (mx - mn);
  const std::string tmp = out + ".part";
  std::error_code ec;
  if (!writeNpy(tmp, depth, mw, mh)) {
    std::filesystem::remove(tmp, ec);
    return 5;
  }
  std::filesystem::rename(tmp, out, ec);
  if (ec) {
    std::filesystem::remove(tmp, ec);
    return 5;
  }
  const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  std::printf("%dx%d from %dx%d in %.1f s\n", mw, mh, sw, sh, secs);
  return 0;
}

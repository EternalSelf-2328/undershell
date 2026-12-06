// SPDX-License-Identifier: GPL-3.0-or-later
#include "videoframe.hpp"

#include <algorithm>
#include <cmath>

#ifdef US_HAVE_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}
#endif

namespace undershell {

#ifdef US_HAVE_FFMPEG
namespace {

AVPixelFormat normPixFmt(AVPixelFormat fmt, int& fullRange) {
  switch (fmt) {
    case AV_PIX_FMT_YUVJ420P: fullRange = 1; return AV_PIX_FMT_YUV420P;
    case AV_PIX_FMT_YUVJ422P: fullRange = 1; return AV_PIX_FMT_YUV422P;
    case AV_PIX_FMT_YUVJ444P: fullRange = 1; return AV_PIX_FMT_YUV444P;
    case AV_PIX_FMT_YUVJ440P: fullRange = 1; return AV_PIX_FMT_YUV440P;
    default: return fmt;
  }
}

struct OpenedVideo {
  AVFormatContext* fmt = nullptr;
  AVCodecContext* ctx = nullptr;
  AVStream* st = nullptr;
  int si = -1;
  int w = 0, h = 0;
  double duration = 0;
  double tb = 0;

  ~OpenedVideo() {
    if (ctx) avcodec_free_context(&ctx);
    if (fmt) avformat_close_input(&fmt);
  }
};

bool openVideo(const std::string& path, OpenedVideo& v, bool needDecoder) {
  AVDictionary* opts = nullptr;
  av_dict_set(&opts, "protocol_whitelist", "file", 0);
  const int opened = avformat_open_input(&v.fmt, path.c_str(), nullptr, &opts);
  av_dict_free(&opts);
  if (opened < 0 || !v.fmt) return false;
  if (avformat_find_stream_info(v.fmt, nullptr) < 0) return false;
  const AVCodec* codec = nullptr;
  v.si = av_find_best_stream(v.fmt, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
  if (v.si < 0 || !codec) return false;
  v.st = v.fmt->streams[v.si];
  v.w = v.st->codecpar->width;
  v.h = v.st->codecpar->height;
  if (v.w <= 0 || v.h <= 0) return false;
  v.tb = av_q2d(v.st->time_base);
  if (v.st->duration != AV_NOPTS_VALUE && v.st->duration > 0)
    v.duration = static_cast<double>(v.st->duration) * v.tb;
  else if (v.fmt->duration != AV_NOPTS_VALUE && v.fmt->duration > 0)
    v.duration = static_cast<double>(v.fmt->duration) / static_cast<double>(AV_TIME_BASE);
  if (!needDecoder) return true;
  v.ctx = avcodec_alloc_context3(codec);
  if (!v.ctx) return false;
  if (avcodec_parameters_to_context(v.ctx, v.st->codecpar) < 0) return false;
  v.ctx->thread_count = 2;
  v.ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
  if (avcodec_open2(v.ctx, codec, nullptr) < 0) return false;
  return true;
}

bool scaleFrameRgb(AVFrame* f, int dstW, int dstH, std::vector<std::uint8_t>& rgb, SwsContext*& sws, int& swsW, int& swsH,
                   AVPixelFormat& swsFmt) {
  int fullRange = f->color_range == AVCOL_RANGE_JPEG ? 1 : 0;
  const AVPixelFormat srcFmt = normPixFmt(static_cast<AVPixelFormat>(f->format), fullRange);
  if (!sws || swsW != f->width || swsH != f->height || swsFmt != srcFmt) {
    if (sws) sws_freeContext(sws);
    sws = sws_getContext(f->width, f->height, srcFmt, dstW, dstH, AV_PIX_FMT_RGB24, SWS_BICUBIC, nullptr, nullptr, nullptr);
    swsW = f->width;
    swsH = f->height;
    swsFmt = srcFmt;
    if (!sws) return false;
    if (fullRange) {
      int* inv = nullptr;
      int* tbl = nullptr;
      int sr = 0, dr = 0, br = 0, ct = 0, sat = 0;
      if (sws_getColorspaceDetails(sws, &inv, &sr, &tbl, &dr, &br, &ct, &sat) >= 0)
        sws_setColorspaceDetails(sws, inv, 1, tbl, 1, br, ct, sat);
    }
  }
  rgb.resize(static_cast<size_t>(dstW) * static_cast<size_t>(dstH) * 3);
  uint8_t* dstData[4] = {rgb.data(), nullptr, nullptr, nullptr};
  int dstLines[4] = {dstW * 3, 0, 0, 0};
  sws_scale(sws, f->data, f->linesize, 0, f->height, dstData, dstLines);
  return true;
}

bool readNextFrame(OpenedVideo& v, AVPacket* pkt, AVFrame* frame, bool& eof) {
  for (;;) {
    int r = avcodec_receive_frame(v.ctx, frame);
    if (r == 0) return true;
    if (r == AVERROR_EOF) return false;
    if (r != AVERROR(EAGAIN)) return false;
    if (eof) return false;
    for (;;) {
      const int pr = av_read_frame(v.fmt, pkt);
      if (pr < 0) {
        eof = true;
        avcodec_send_packet(v.ctx, nullptr);
        break;
      }
      if (pkt->stream_index != v.si) {
        av_packet_unref(pkt);
        continue;
      }
      const int sr = avcodec_send_packet(v.ctx, pkt);
      if (sr == AVERROR(EAGAIN)) {
        // decoder output buffer is full; drain a frame before retrying this packet
        const int dr = avcodec_receive_frame(v.ctx, frame);
        if (dr == 0) {
          avcodec_send_packet(v.ctx, pkt);
          av_packet_unref(pkt);
          return true;
        }
        av_packet_unref(pkt);
        if (dr < 0 && dr != AVERROR(EAGAIN)) return false;
        break;
      }
      av_packet_unref(pkt);
      if (sr < 0) return false;
      break;
    }
  }
}

double framePts(const OpenedVideo& v, const AVFrame* f, double fallback) {
  const int64_t ts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
  if (ts != AV_NOPTS_VALUE && v.tb > 0) {
    const int64_t start = (v.st && v.st->start_time != AV_NOPTS_VALUE) ? v.st->start_time : 0;
    return std::max(0.0, static_cast<double>(ts - start) * v.tb);
  }
  return fallback;
}

}  // namespace

bool probeVideoSize(const std::string& path, int& origW, int& origH, double* durationSec) {
  OpenedVideo v;
  if (!openVideo(path, v, false)) return false;
  origW = v.w;
  origH = v.h;
  if (durationSec) *durationSec = v.duration;
  return true;
}

bool decodeVideoFrameRgb(const std::string& path, int wantW, int wantH, double targetSec, std::vector<std::uint8_t>& rgb,
                         int& outW, int& outH, int* origW, int* origH, double* durationSec) {
  OpenedVideo v;
  if (!openVideo(path, v, true)) return false;
  if (origW) *origW = v.w;
  if (origH) *origH = v.h;
  if (durationSec) *durationSec = v.duration;
  outW = wantW > 0 ? wantW : v.w;
  outH = wantH > 0 ? wantH : v.h;

  double seekSec = targetSec;
  if (seekSec < 0) seekSec = v.duration > 0.5 ? std::min(1.0, v.duration * 0.1) : 0.0;

  AVPacket* pkt = av_packet_alloc();
  AVFrame* frame = av_frame_alloc();
  SwsContext* sws = nullptr;
  int swsW = 0, swsH = 0;
  AVPixelFormat swsFmt = AV_PIX_FMT_NONE;

  auto decodeFromHere = [&](double wantPts) -> bool {
    bool eof = false;
    bool gotAny = false;
    AVFrame* best = av_frame_alloc();
    int limit = 180;
    while (limit-- > 0 && readNextFrame(v, pkt, frame, eof)) {
      const double pts = framePts(v, frame, 0.0);
      av_frame_unref(best);
      av_frame_move_ref(best, frame);
      gotAny = true;
      if (pts + 1e-3 >= wantPts) break;
    }
    const bool ok = gotAny && scaleFrameRgb(best, outW, outH, rgb, sws, swsW, swsH, swsFmt);
    av_frame_free(&best);
    return ok;
  };

  bool ok = false;
  if (seekSec > 0.05 && v.tb > 0) {
    const int64_t start = (v.st && v.st->start_time != AV_NOPTS_VALUE) ? v.st->start_time : 0;
    const int64_t ts = start + static_cast<int64_t>(seekSec / v.tb);
    if (av_seek_frame(v.fmt, v.si, ts, AVSEEK_FLAG_BACKWARD) >= 0) {
      avcodec_flush_buffers(v.ctx);
      ok = decodeFromHere(seekSec);
    }
  }
  if (!ok) {
    av_seek_frame(v.fmt, v.si, 0, AVSEEK_FLAG_BACKWARD);
    avcodec_flush_buffers(v.ctx);
    ok = decodeFromHere(0.0);
  }
  if (sws) sws_freeContext(sws);
  av_frame_free(&frame);
  av_packet_free(&pkt);
  return ok;
}

bool sampleVideoFramesRgb(const std::string& path, int wantW, int wantH, double fps, int maxFrames,
                          const std::function<bool(double ptsSec, const std::vector<std::uint8_t>& rgb)>& onFrame,
                          int* origW, int* origH, double* durationSec) {
  OpenedVideo v;
  if (!openVideo(path, v, true)) return false;
  if (origW) *origW = v.w;
  if (origH) *origH = v.h;
  const int dstW = wantW > 0 ? wantW : v.w;
  const int dstH = wantH > 0 ? wantH : v.h;
  double effFps = std::clamp(fps, 1.0, 30.0);
  if (maxFrames > 1 && v.duration > 0 && v.duration * effFps > static_cast<double>(maxFrames))
    effFps = static_cast<double>(maxFrames) / v.duration;
  const double step = 1.0 / effFps;
  const double rate = v.st->avg_frame_rate.num > 0 ? av_q2d(v.st->avg_frame_rate) : 25.0;
  const double frameDur = 1.0 / std::clamp(rate, 1.0, 120.0);

  AVPacket* pkt = av_packet_alloc();
  AVFrame* frame = av_frame_alloc();
  SwsContext* sws = nullptr;
  int swsW = 0, swsH = 0;
  AVPixelFormat swsFmt = AV_PIX_FMT_NONE;
  std::vector<std::uint8_t> rgb;

  bool eof = false;
  double basePts = -1.0;
  double nextAt = 0.0;
  double lastPts = 0.0;
  int count = 0;
  bool ok = true;
  while (readNextFrame(v, pkt, frame, eof)) {
    double rawPts = framePts(v, frame, count == 0 ? 0.0 : lastPts + frameDur);
    if (basePts < 0.0) basePts = rawPts;
    const double pts = std::max(0.0, rawPts - basePts);
    lastPts = std::max(lastPts, pts);
    if (count > 0 && pts + 1e-4 < nextAt) continue;
    if (maxFrames > 0 && count >= maxFrames) break;
    if (!scaleFrameRgb(frame, dstW, dstH, rgb, sws, swsW, swsH, swsFmt)) {
      ok = false;
      break;
    }
    if (!onFrame(pts, rgb)) {
      ok = false;
      break;
    }
    ++count;
    nextAt = count * step;
  }
  if (durationSec) *durationSec = v.duration > 0 ? v.duration : (lastPts + frameDur);
  if (sws) sws_freeContext(sws);
  av_frame_free(&frame);
  av_packet_free(&pkt);
  return ok && count > 0;
}

#else

bool probeVideoSize(const std::string&, int&, int&, double*) { return false; }

bool decodeVideoFrameRgb(const std::string&, int, int, double, std::vector<std::uint8_t>&, int&, int&, int*, int*, double*) {
  return false;
}

bool sampleVideoFramesRgb(const std::string&, int, int, double, int,
                          const std::function<bool(double, const std::vector<std::uint8_t>&)>&, int*, int*, double*) {
  return false;
}

#endif

}  // namespace undershell

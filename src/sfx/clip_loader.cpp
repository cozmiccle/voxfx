#include "sfx/clip.h"

#include "dsp/time_stretch.h"

#include <algorithm>
#include <cmath>
#include <ebur128.h>
#include <sndfile.h>
#include <soxr.h>

namespace vfx {

namespace {
constexpr size_t kMaxSeconds = 120; // refuse absurdly long "sound effects"

// Resample interleaved stereo; returns false and sets err on failure.
bool resampleStereo(const std::vector<float>& in, double inRate, double outRate,
                    std::vector<float>& out, std::string& err) {
    const size_t frames = in.size() / 2;
    const size_t outFrames = size_t(std::ceil(frames * outRate / inRate)) + 16;
    out.assign(outFrames * 2, 0.f);
    size_t idone = 0, odone = 0;
    soxr_quality_spec_t q = soxr_quality_spec(SOXR_HQ, 0);
    soxr_error_t e = soxr_oneshot(inRate, outRate, 2, in.data(), frames, &idone,
                                  out.data(), outFrames, &odone, nullptr, &q, nullptr);
    if (e) { err = std::string("resample failed: ") + e; return false; }
    out.resize(odone * 2);
    return true;
}
} // namespace

LoadResult decodeAudio(const std::string& path, AudioData& out) {
    LoadResult r;
    SF_INFO info{};
    SNDFILE* f = sf_open(path.c_str(), SFM_READ, &info);
    if (!f) { r.error = std::string("cannot decode: ") + sf_strerror(nullptr); return r; }
    if (info.channels < 1 || info.samplerate < 1000) { sf_close(f); r.error = "bad format"; return r; }
    if (info.frames > sf_count_t(kMaxSeconds) * info.samplerate) {
        sf_close(f); r.error = "clip longer than 2 minutes"; return r;
    }

    // Read interleaved. Some mp3s report frames as unknown, so read in chunks.
    std::vector<float> inter;
    std::vector<float> chunk(4096 * info.channels);
    sf_count_t got;
    while ((got = sf_readf_float(f, chunk.data(), 4096)) > 0) {
        inter.insert(inter.end(), chunk.begin(), chunk.begin() + got * info.channels);
        if (inter.size() > kMaxSeconds * size_t(info.samplerate) * info.channels) break;
    }
    sf_close(f);
    size_t frames = inter.size() / info.channels;
    if (frames == 0) { r.error = "empty file"; return r; }

    std::vector<float> st(frames * 2);
    for (size_t i = 0; i < frames; ++i) {
        const float* s = &inter[i * info.channels];
        st[2 * i] = s[0];
        st[2 * i + 1] = info.channels > 1 ? s[1] : s[0];
    }
    if (info.samplerate != kClipRate) {
        std::vector<float> rs;
        if (!resampleStereo(st, info.samplerate, kClipRate, rs, r.error)) return r;
        st.swap(rs);
        frames = st.size() / 2;
    }
    out.left.resize(frames);
    out.right.resize(frames);
    for (size_t i = 0; i < frames; ++i) { out.left[i] = st[2 * i]; out.right[i] = st[2 * i + 1]; }
    r.ok = true;
    return r;
}

LoadResult renderClip(const AudioData& src, const RenderSettings& s, Clip& out,
                      double targetLufs, double ceilingDbtp) {
    LoadResult r;
    const size_t total = src.frames();
    if (total == 0) { r.error = "empty audio"; return r; }

    // 1. Trim (positions clamped to the file; at least 10 ms kept).
    size_t a = size_t(std::clamp(s.start, 0.0, src.seconds()) * kClipRate);
    size_t b = s.end > s.start ? size_t(std::clamp(s.end, 0.0, src.seconds()) * kClipRate) : total;
    b = std::min(b, total);
    a = std::min(a, total - 1);
    if (b < a + kClipRate / 100) b = std::min(total, a + kClipRate / 100);
    const size_t n = b - a;

    // 2. Speed.
    const double speed = std::clamp(s.speed, kMinSpeed, kMaxSpeed);
    if (double(n) / speed > kMaxRenderedSeconds * kClipRate) {
        r.error = "too long at this speed (over 5 minutes): trim it shorter or speed it up";
        return r;
    }
    if (std::fabs(speed - 1.0) < 1e-6) {
        out.left.assign(src.left.begin() + long(a), src.left.begin() + long(b));
        out.right.assign(src.right.begin() + long(a), src.right.begin() + long(b));
    } else if (s.keepPitch) {
        dsp::timeStretch(src.left.data() + a, src.right.data() + a, n, speed, float(kClipRate),
                         out.left, out.right);
    } else {
        // Tape-style: treat the audio as if recorded at speed*48k and resample to
        // 48k: fewer samples, everything higher (or more samples, lower).
        std::vector<float> st(n * 2), rs;
        for (size_t i = 0; i < n; ++i) { st[2 * i] = src.left[a + i]; st[2 * i + 1] = src.right[a + i]; }
        if (!resampleStereo(st, kClipRate * speed, kClipRate, rs, r.error)) return r;
        const size_t m = rs.size() / 2;
        out.left.resize(m);
        out.right.resize(m);
        for (size_t i = 0; i < m; ++i) { out.left[i] = rs[2 * i]; out.right[i] = rs[2 * i + 1]; }
    }
    const size_t frames = out.left.size();
    if (frames == 0) { r.error = "nothing left after trimming"; return r; }

    // 3. Loudness + true peak of what will actually play.
    std::vector<float> st(frames * 2);
    for (size_t i = 0; i < frames; ++i) { st[2 * i] = out.left[i]; st[2 * i + 1] = out.right[i]; }
    ebur128_state* eb = ebur128_init(2, kClipRate, EBUR128_MODE_I | EBUR128_MODE_TRUE_PEAK);
    ebur128_add_frames_float(eb, st.data(), frames);
    double lufs = -70;
    if (ebur128_loudness_global(eb, &lufs) != EBUR128_SUCCESS || !std::isfinite(lufs)) lufs = -70;
    double tp0 = 0, tp1 = 0;
    ebur128_true_peak(eb, 0, &tp0);
    ebur128_true_peak(eb, 1, &tp1);
    ebur128_destroy(&eb);
    double tpDb = 20.0 * std::log10(std::max(std::max(tp0, tp1), 1e-9));

    // Very short clips (< 400 ms) have no gated integrated loudness; fall back to
    // peak normalisation for those.
    double gainDb = lufs <= -69.0 ? ceilingDbtp - tpDb : std::min(targetLufs - lufs, ceilingDbtp - tpDb);
    gainDb = std::clamp(gainDb, -40.0, 30.0);
    out.loudnessLufs = lufs;
    out.truePeakDb = tpDb;
    out.normGain = float(std::pow(10.0, gainDb / 20.0));
    r.ok = true;
    return r;
}

LoadResult loadClip(const std::string& path, Clip& out, double targetLufs, double ceilingDbtp) {
    AudioData src;
    LoadResult r = decodeAudio(path, src);
    if (!r.ok) return r;
    return renderClip(src, RenderSettings{}, out, targetLufs, ceilingDbtp);
}

} // namespace vfx

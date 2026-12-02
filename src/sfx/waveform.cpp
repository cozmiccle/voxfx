#include "sfx/waveform.h"

#include <algorithm>
#include <cmath>

namespace vfx {

WaveformData::WaveformData(std::shared_ptr<const AudioData> src) : src_(std::move(src)) {
    if (!src_) return;
    const size_t n = src_->frames();
    const size_t blocks = (n + kBlock - 1) / kBlock;
    blkPeak_.assign(blocks, 0.f);
    blkSumSq_.assign(blocks, 0.f);
    for (size_t b = 0; b < blocks; ++b) {
        float pk = 0;
        double ss = 0;
        for (size_t i = b * kBlock; i < std::min(n, (b + 1) * kBlock); ++i) {
            float m = 0.5f * (src_->left[i] + src_->right[i]);
            pk = std::max(pk, std::fabs(m));
            ss += double(m) * m;
        }
        blkPeak_[b] = pk;
        blkSumSq_[b] = float(ss);
        maxPeak_ = std::max(maxPeak_, pk);
    }
}

void WaveformData::levels(double t0, double t1, int buckets, WaveLevels& out) const {
    out.peak.assign(size_t(std::max(buckets, 0)), 0.f);
    out.rms.assign(size_t(std::max(buckets, 0)), 0.f);
    if (!src_ || buckets <= 0 || t1 <= t0) return;
    const double n = double(src_->frames());
    const double f0 = t0 * kClipRate, f1 = t1 * kClipRate;
    const double per = (f1 - f0) / buckets; // frames per column
    for (int c = 0; c < buckets; ++c) {
        long a = long(std::floor(f0 + c * per)), b = long(std::floor(f0 + (c + 1) * per));
        a = std::clamp(a, 0L, long(n));
        b = std::clamp(std::max(b, a + 1), 0L, long(n));
        if (a >= b) continue;
        float pk = 0;
        double ss = 0;
        size_t count = 0;
        if (per >= double(kBlock)) { // zoomed out: use the block summaries
            size_t ba = size_t(a) / kBlock, bb = std::min(blkPeak_.size(), (size_t(b) + kBlock - 1) / kBlock);
            for (size_t k = ba; k < bb; ++k) { pk = std::max(pk, blkPeak_[k]); ss += blkSumSq_[k]; }
            count = (bb - ba) * kBlock;
        } else {                     // zoomed in: read the samples
            for (long i = a; i < b; ++i) {
                float m = 0.5f * (src_->left[size_t(i)] + src_->right[size_t(i)]);
                pk = std::max(pk, std::fabs(m));
                ss += double(m) * m;
            }
            count = size_t(b - a);
        }
        out.peak[size_t(c)] = pk;
        out.rms[size_t(c)] = count ? float(std::sqrt(ss / double(count))) : 0.f;
    }
}

} // namespace vfx

#pragma once
// Waveform levels for drawing: peak and RMS per pixel column for any time range.
// Summaries of 256-frame blocks are computed once, so redraws and zooming stay
// fast even for 2-minute files; zoomed in past the block size, samples are read
// directly.
#include "sfx/clip.h"

#include <memory>
#include <vector>

namespace vfx {

struct WaveLevels {
    std::vector<float> peak; // max |sample| per bucket, linear
    std::vector<float> rms;  // RMS per bucket, linear
};

class WaveformData {
public:
    static constexpr size_t kBlock = 256;
    explicit WaveformData(std::shared_ptr<const AudioData> src);
    double seconds() const { return src_ ? src_->seconds() : 0.0; }
    float maxPeak() const { return maxPeak_; }
    // Levels of [t0, t1) seconds split into `buckets` equal columns (mono mix).
    void levels(double t0, double t1, int buckets, WaveLevels& out) const;

private:
    std::shared_ptr<const AudioData> src_;
    std::vector<float> blkPeak_, blkSumSq_;
    float maxPeak_ = 0;
};

} // namespace vfx

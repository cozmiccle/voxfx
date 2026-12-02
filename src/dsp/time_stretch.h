#pragma once
// Offline time-stretching (change speed, keep pitch) using WSOLA: overlapping
// 40 ms Hann-windowed grains are taken from the input at `speed` times the output
// hop, each one shifted by up to ±10 ms to where it lines up best with the
// previous grain, so the waveform stays continuous. Good for voice and sound
// effects; extreme slow-downs sound grainy, as with any stretcher.
#include <cstddef>
#include <vector>

namespace vfx::dsp {

// Stereo in, stereo out. Output length is about n / speed. speed > 0.
// Inputs shorter than two grains are copied unchanged (too short to stretch).
void timeStretch(const float* inL, const float* inR, size_t n, double speed, float rate,
                 std::vector<float>& outL, std::vector<float>& outR);

} // namespace vfx::dsp

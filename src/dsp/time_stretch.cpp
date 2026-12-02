#include "dsp/time_stretch.h"

#include <algorithm>
#include <cmath>

namespace vfx::dsp {

void timeStretch(const float* inL, const float* inR, size_t n, double speed, float rate,
                 std::vector<float>& outL, std::vector<float>& outR) {
    const size_t N = std::max<size_t>(64, size_t(0.040 * rate)) & ~size_t(1); // grain
    const size_t Hs = N / 2;                                                    // output hop
    const long tol = long(0.010 * rate);                                        // search range
    if (n < 2 * N || std::fabs(speed - 1.0) < 1e-6) {
        outL.assign(inL, inL + n);
        outR.assign(inR, inR + n);
        return;
    }
    const double Ha = Hs * speed; // input hop
    const size_t outLen = size_t(std::llround(double(n) / speed));
    const long maxPos = long(n - N);

    std::vector<float> mono(n);
    for (size_t i = 0; i < n; ++i) mono[i] = 0.5f * (inL[i] + inR[i]);
    std::vector<float> win(N);
    for (size_t i = 0; i < N; ++i) win[i] = 0.5f - 0.5f * std::cos(2.0f * 3.14159265f * float(i) / float(N));

    outL.assign(outLen + N, 0.f);
    outR.assign(outLen + N, 0.f);

    // Correlation of the "natural continuation" of the previous grain with a
    // candidate grain start, over the overlapping half. Coarse pass on every
    // 4th sample / every 4th offset, then a fine pass around the best one.
    auto corr = [&](long a, long b, int step) {
        double s = 0;
        for (size_t i = 0; i < Hs; i += size_t(step)) s += double(mono[size_t(a) + i]) * mono[size_t(b) + i];
        return s;
    };

    long prev = 0; // input position of the previous grain
    for (size_t k = 0;; ++k) {
        const size_t outPos = k * Hs;
        if (outPos >= outLen) break;
        long pos;
        if (k == 0) {
            pos = 0;
        } else {
            const long natural = prev + long(Hs); // where the previous grain would continue
            const long nominal = long(std::llround(double(k) * Ha));
            const long lo = std::max(0L, nominal - tol), hi = std::min(maxPos, nominal + tol);
            if (natural > maxPos || lo > hi) {
                pos = std::clamp(nominal, 0L, maxPos);
            } else {
                long best = std::clamp(nominal, lo, hi);
                double bestC = -1e300;
                for (long c = lo; c <= hi; c += 4) {
                    double v = corr(natural, c, 4);
                    if (v > bestC) { bestC = v; best = c; }
                }
                const long flo = std::max(lo, best - 4), fhi = std::min(hi, best + 4);
                bestC = -1e300;
                for (long c = flo; c <= fhi; ++c) {
                    double v = corr(natural, c, 1);
                    if (v > bestC) { bestC = v; best = c; }
                }
                pos = best;
            }
        }
        pos = std::clamp(pos, 0L, maxPos);
        for (size_t i = 0; i < N; ++i) {
            outL[outPos + i] += inL[size_t(pos) + i] * win[i];
            outR[outPos + i] += inR[size_t(pos) + i] * win[i];
        }
        prev = pos;
    }
    // The first half-grain only got one (rising) window: undo it so the start
    // isn't faded in. Hann overlap at 50% sums to 1 everywhere else.
    for (size_t i = 0; i < Hs && i < outLen; ++i) {
        float w = std::max(win[i], 1e-3f);
        outL[i] /= w;
        outR[i] /= w;
    }
    outL.resize(outLen);
    outR.resize(outLen);
}

} // namespace vfx::dsp

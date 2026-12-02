#include "dsp/time_stretch.h"
#include "sfx/clip.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <memory>

using namespace vfx;

namespace {
AudioData tone(double freq, double secs, float amp = 0.3f) {
    AudioData a;
    size_t n = size_t(secs * kClipRate);
    a.left.resize(n);
    for (size_t i = 0; i < n; ++i) a.left[i] = amp * float(std::sin(2 * M_PI * freq * double(i) / kClipRate));
    a.right = a.left;
    return a;
}
// Frequency estimate from zero crossings, skipping the edges.
double freqOf(const std::vector<float>& v) {
    size_t a = v.size() / 5, b = v.size() - v.size() / 5;
    int z = 0;
    for (size_t i = a + 1; i < b; ++i) z += (v[i - 1] < 0) != (v[i] < 0);
    return z / 2.0 / (double(b - a) / kClipRate);
}
double seconds(const Clip& c) { return double(c.frames()) / kClipRate; }
} // namespace

TEST_CASE("default render plays the whole file unchanged") {
    AudioData src = tone(440, 2.0);
    Clip c;
    REQUIRE(renderClip(src, RenderSettings{}, c).ok);
    REQUIRE(c.frames() == src.frames());
    REQUIRE(c.left[1000] == src.left[1000]);
}

TEST_CASE("trim plays only the chosen part and leaves the source alone") {
    AudioData src = tone(440, 3.0);
    const size_t before = src.frames();
    RenderSettings s;
    s.start = 0.5;
    s.end = 1.75;
    Clip c;
    REQUIRE(renderClip(src, s, c).ok);
    REQUIRE(seconds(c) == Catch::Approx(1.25).margin(0.001));
    REQUIRE(c.left[0] == src.left[size_t(0.5 * kClipRate)]);
    REQUIRE(src.frames() == before); // non-destructive
    // end <= start means "to the end"
    s.end = 0;
    REQUIRE(renderClip(src, s, c).ok);
    REQUIRE(seconds(c) == Catch::Approx(2.5).margin(0.001));
}

TEST_CASE("tape-style speed changes length and pitch together") {
    AudioData src = tone(300, 2.0);
    RenderSettings s;
    s.keepPitch = false;
    Clip c;
    s.speed = 2.0;
    REQUIRE(renderClip(src, s, c).ok);
    REQUIRE(seconds(c) == Catch::Approx(1.0).margin(0.01));
    REQUIRE(freqOf(c.left) == Catch::Approx(600).epsilon(0.02));
    s.speed = 0.5;
    REQUIRE(renderClip(src, s, c).ok);
    REQUIRE(seconds(c) == Catch::Approx(4.0).margin(0.02));
    REQUIRE(freqOf(c.left) == Catch::Approx(150).epsilon(0.02));
}

TEST_CASE("time-stretch changes length but keeps pitch, across the whole range") {
    AudioData src = tone(300, 2.0);
    for (double speed : {0.1, 0.5, 1.5, 2.0, 5.0}) {
        INFO("speed " << speed);
        RenderSettings s;
        s.speed = speed;
        s.keepPitch = true;
        Clip c;
        REQUIRE(renderClip(src, s, c).ok);
        REQUIRE(seconds(c) == Catch::Approx(2.0 / speed).epsilon(0.02));
        REQUIRE(freqOf(c.left) == Catch::Approx(300).epsilon(0.03));
        // No big level jumps or dropouts from the grain overlap.
        float peak = 0;
        for (float v : c.left) peak = std::max(peak, std::fabs(v));
        REQUIRE(peak < 0.45f);
        REQUIRE(peak > 0.2f);
    }
}

TEST_CASE("rendered clips are normalised on what actually plays") {
    // Loud first half, quiet second half: trimming to the quiet part should
    // raise its gain to reach the same loudness target.
    AudioData src = tone(440, 4.0, 0.5f);
    for (size_t i = src.frames() / 2; i < src.frames(); ++i) { src.left[i] *= 0.05f; src.right[i] *= 0.05f; }
    Clip whole, quiet;
    REQUIRE(renderClip(src, RenderSettings{}, whole).ok);
    RenderSettings s;
    s.start = 2.2;
    REQUIRE(renderClip(src, s, quiet).ok);
    REQUIRE(quiet.normGain > whole.normGain * 5);
    double after = quiet.loudnessLufs + 20 * std::log10(quiet.normGain);
    REQUIRE(after == Catch::Approx(-18.0).margin(0.6));
}

TEST_CASE("absurd settings are refused or clamped") {
    AudioData src = tone(440, 100.0);
    RenderSettings s;
    s.speed = 0.1; // 1000 s: over the 5 minute cap
    Clip c;
    LoadResult r = renderClip(src, s, c);
    REQUIRE_FALSE(r.ok);
    REQUIRE_FALSE(r.error.empty());
    s.speed = 99; // clamped to 5x
    s.keepPitch = false;
    REQUIRE(renderClip(src, s, c).ok);
    REQUIRE(seconds(c) == Catch::Approx(20.0).margin(0.05));
    s = RenderSettings{};
    s.start = 50.0;
    s.end = 50.0001; // too short: at least 10 ms kept
    REQUIRE(renderClip(src, s, c).ok);
    REQUIRE(c.frames() >= size_t(kClipRate / 100));
}

#include "sfx/waveform.h"

TEST_CASE("waveform levels show where sound starts, stops and fades") {
    // 0.5 s silence, 1 s loud tone, 0.5 s silence, 1 s tone fading to -40 dB.
    auto src = std::make_shared<AudioData>();
    const size_t R = kClipRate;
    for (size_t i = 0; i < 3 * R; ++i) {
        double t = double(i) / R;
        float env = t < 0.5 ? 0.f : t < 1.5 ? 1.f : t < 2.0 ? 0.f : float(std::pow(10.0, -2.0 * (t - 2.0)));
        src->left.push_back(0.5f * env * float(std::sin(2 * M_PI * 200 * t)));
    }
    src->right = src->left;
    WaveformData w(src);
    REQUIRE(w.seconds() == Catch::Approx(3.0));
    REQUIRE(w.maxPeak() == Catch::Approx(0.5).margin(0.01));

    WaveLevels lv;
    w.levels(0, 3.0, 300, lv); // 10 ms per column (block summaries)
    auto at = [&](double t) { return lv.peak[size_t(t * 100)]; };
    REQUIRE(at(0.25) == 0.f);                                  // leading silence
    REQUIRE(at(1.0) == Catch::Approx(0.5).margin(0.01));       // tone
    REQUIRE(at(1.75) == 0.f);                                  // gap
    REQUIRE(at(2.95) > 0.f);                                   // quiet tail still there...
    REQUIRE(20 * std::log10(at(2.95) / 0.5) == Catch::Approx(-38).margin(2)); // ...at about -38 dB, above the -48 dB display floor
    REQUIRE(lv.rms[100] == Catch::Approx(0.5 / std::sqrt(2.0)).margin(0.02));

    // Zoomed in to 20 ms over 400 columns: reads samples directly, same answer.
    w.levels(1.0, 1.02, 400, lv);
    float pk = *std::max_element(lv.peak.begin(), lv.peak.end());
    REQUIRE(pk == Catch::Approx(0.5).margin(0.01));
}

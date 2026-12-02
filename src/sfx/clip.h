#pragma once
#include "common/types.h"
#include <atomic>
#include <string>
#include <vector>

namespace vfx {

// Decoded audio as it is in the file, at 48 kHz stereo. Never modified; every
// playback version of a sound is rendered from this.
struct AudioData {
    std::vector<float> left, right;
    size_t frames() const { return left.size(); }
    double seconds() const { return double(frames()) / kClipRate; }
};

// How a sound is played. Non-destructive: the file is never changed.
struct RenderSettings {
    double start = 0.0;     // seconds into the file
    double end = 0.0;       // seconds into the file; <= start means "to the end"
    double speed = 1.0;     // 0.1 .. 5.0
    bool keepPitch = true;  // true: time-stretch; false: tape-style (pitch follows speed)
    bool isDefault() const { return start <= 0 && end <= 0 && speed == 1.0; }
};

constexpr double kMinSpeed = 0.1, kMaxSpeed = 5.0;
constexpr double kMaxRenderedSeconds = 300.0; // cap for e.g. a long clip at 0.1x

// Playback version of a sound: rendered, 48 kHz stereo, loudness analysed.
// Immutable once published to the audio thread (except userGain).
struct Clip {
    std::vector<float> left, right;
    float normGain = 1.f;              // brings the clip to the loudness target
    std::atomic<float> userGain{1.f};  // the sound's volume setting (UI may change it live)
    double loudnessLufs = -70;
    double truePeakDb = -70;
    size_t frames() const { return left.size(); }
};

// Fixed table the audio thread reads. The UI owns the Clip objects; the audio
// thread only ever sees raw pointers. To remove a clip: set the entry to nullptr,
// wait until Meters::cycles has advanced by 2 (every voice checks its entry each
// block and stops if the pointer changed), then free it. See App::retire.
struct ClipBank {
    std::atomic<const Clip*> entries[kMaxClipSlots] = {};
    const Clip* get(int i) const {
        return (i >= 0 && i < kMaxClipSlots) ? entries[i].load(std::memory_order_acquire) : nullptr;
    }
};

struct LoadResult {
    bool ok = false;
    std::string error;
};

// Decode any libsndfile-supported file (wav/flac/ogg/mp3) to 48 kHz stereo.
LoadResult decodeAudio(const std::string& path, AudioData& out);

// Trim, change speed, then compute the gain that brings the result to
// targetLufs without exceeding the true-peak ceiling.
LoadResult renderClip(const AudioData& src, const RenderSettings& s, Clip& out,
                      double targetLufs = -18.0, double ceilingDbtp = -1.0);

// decodeAudio + renderClip with default settings.
LoadResult loadClip(const std::string& path, Clip& out,
                    double targetLufs = -18.0, double ceilingDbtp = -1.0);

} // namespace vfx

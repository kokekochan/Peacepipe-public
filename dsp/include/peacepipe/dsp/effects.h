#ifndef PEACEPIPE_DSP_EFFECTS_H
#define PEACEPIPE_DSP_EFFECTS_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <peacepipe/dsp/biquad.h>
#include <peacepipe/dsp/coefficients.h>

namespace peacepipe::dsp {

inline constexpr std::size_t kMaxEffectChannels = 8;

enum class DynamicsMode {
    Compressor,
    Expander,
    Gate,
    DeEsser,
};

struct DynamicsConfig {
    DynamicsMode mode = DynamicsMode::Compressor;
    double thresholdDb = -18.0;
    double ratio = 4.0;
    double attackMs = 10.0;
    double releaseMs = 120.0;
    double kneeDb = 6.0;
    double makeupDb = 0.0;
    double mix = 1.0;
    // De-esser detection high-pass corner. Other modes use full-band RMS-ish
    // peak detection.
    double detectionHz = 6000.0;
};

class Dynamics {
public:
    void prepare(double sampleRate, std::size_t channels = 2);
    void reset() noexcept;
    void setConfig(const DynamicsConfig& config) noexcept;
    void setPreparedConfig(const DynamicsConfig& config,
                           const Coefficients& detectorCoefficients) noexcept;
    const DynamicsConfig& config() const noexcept { return config_; }
    void processBlock(float* const* channelData, std::size_t channels,
                      std::size_t frames) noexcept;
    double gainReductionDb(std::size_t channel) const noexcept;

private:
    double sampleRate_ = 48000.0;
    DynamicsConfig config_{};
    std::vector<double> envelope_;
    std::vector<double> gain_;
    std::vector<double> gainReduction_;
    std::vector<Biquad> detector_;
};

struct LimiterConfig {
    double ceilingDb = -1.0;
    double attackMs = 1.0;
    double releaseMs = 100.0;
    double lookaheadMs = 5.0;
    bool enabled = true;
};

class LookAheadLimiter {
public:
    void prepare(double sampleRate, std::size_t channels = 2,
                 double maxLookaheadMs = 20.0);
    void reset() noexcept;
    void setConfig(const LimiterConfig& config) noexcept;
    const LimiterConfig& config() const noexcept { return config_; }
    void processBlock(float* const* channelData, std::size_t channels,
                      std::size_t frames) noexcept;
    std::size_t latencyFrames() const noexcept { return lookaheadFrames_; }
    double gainReductionDb(std::size_t channel) const noexcept;

private:
    double sampleRate_ = 48000.0;
    LimiterConfig config_{};
    std::size_t lookaheadFrames_ = 0;
    std::vector<std::vector<float>> delay_;
    std::size_t write_ = 0;
    std::vector<double> gain_;
    std::vector<double> gainReduction_;
};

struct ChannelConfig {
    double gainDb[kMaxEffectChannels] = {};
    double delayMs[kMaxEffectChannels] = {};
    bool invert[kMaxEffectChannels] = {};
    bool swapLeftRight = false;
    double balance = 0.0; // -1 left, +1 right
    // Row-major output-by-input matrix. A zero matrix means identity.
    double matrix[kMaxEffectChannels][kMaxEffectChannels] = {};
};

class ChannelProcessor {
public:
    void prepare(double sampleRate, std::size_t channels = 2,
                 double maxDelayMs = 100.0);
    void reset() noexcept;
    void setConfig(const ChannelConfig& config) noexcept;
    const ChannelConfig& config() const noexcept { return config_; }
    void processBlock(float* const* channelData, std::size_t channels,
                      std::size_t frames) noexcept;
    std::size_t maxDelayFrames() const noexcept { return maxDelayFrames_; }

private:
    double sampleRate_ = 48000.0;
    ChannelConfig config_{};
    std::size_t maxDelayFrames_ = 0;
    std::vector<std::vector<float>> delay_;
    std::size_t write_ = 0;
};

struct StereoConfig {
    double width = 1.0;       // 0 mono, 1 unchanged, 2 wide
    double crossfeed = 0.0;   // 0..1
    double crossfeedDelayMs = 0.35;
    double bassDb = 0.0;
    double trebleDb = 0.0;
    double loudnessDb = 0.0; // amount below reference; positive boosts
    double balance = 0.0;
};

class StereoProcessor {
public:
    void prepare(double sampleRate, std::size_t channels = 2);
    void reset() noexcept;
    void setConfig(const StereoConfig& config) noexcept;
    void setPreparedConfig(const StereoConfig& config,
                           const Coefficients& bassCoefficients,
                           const Coefficients& trebleCoefficients,
                           const Coefficients& loudnessLowCoefficients,
                           const Coefficients& loudnessHighCoefficients) noexcept;
    const StereoConfig& config() const noexcept { return config_; }
    void processBlock(float* const* channelData, std::size_t channels,
                      std::size_t frames) noexcept;

private:
    double sampleRate_ = 48000.0;
    StereoConfig config_{};
    std::vector<Biquad> bass_;
    std::vector<Biquad> treble_;
    std::vector<Biquad> loudnessLow_;
    std::vector<Biquad> loudnessHigh_;
    std::vector<std::vector<float>> crossfeedDelay_;
    std::size_t crossfeedWrite_ = 0;
};


struct NoiseSuppressorConfig {
    double reductionDb = 18.0;
    double thresholdDb = -45.0;
    double attackMs = 5.0;
    double releaseMs = 100.0;
    bool enabled = true;
};

// Real spectral noise suppression: STFT analysis with a per-bin noise profile
// and smoothed attenuation. It is a noise reducer, not a noise-shaped gate
// pretending to be one. Latency is reported to the graph.
class SpectralNoiseSuppressor {
public:
    SpectralNoiseSuppressor();
    ~SpectralNoiseSuppressor();

    void prepare(double sampleRate, std::size_t channels = 2,
                 std::size_t fftSize = 512, std::size_t hopSize = 128);
    void reset() noexcept;
    void setConfig(const NoiseSuppressorConfig& config) noexcept;
    const NoiseSuppressorConfig& config() const noexcept { return config_; }
    void processBlock(float* const* channelData, std::size_t channels,
                      std::size_t frames) noexcept;
    std::size_t latencyFrames() const noexcept;

private:
    struct Impl;
    Impl* impl_ = nullptr;
    NoiseSuppressorConfig config_{};
};

// A small, dependency-free multichannel FIR convolver. Partitions are prepared
// off the audio thread; processBlock only performs the partitioned FFT work.
// The IR is stored in the frequency domain and is immutable while active.
class Convolver {
public:
    Convolver();
    ~Convolver();

    void prepare(double sampleRate, std::size_t channels = 2,
                 std::size_t partitionSize = 256, std::size_t maxImpulseFrames = 48000);
    void reset() noexcept;
    bool setImpulseResponse(const float* const* impulse, std::size_t channels,
                            std::size_t frames, double impulseRate,
                            std::string* error = nullptr);
    void clearImpulseResponse() noexcept;
    bool hasImpulseResponse() const noexcept;
    std::size_t latencyFrames() const noexcept;
    void processBlock(float* const* channelData, std::size_t channels,
                      std::size_t frames) noexcept;

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace peacepipe::dsp

#endif // PEACEPIPE_DSP_EFFECTS_H
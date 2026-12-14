#pragma once

#include "peacepipe/models.h"

#include <atomic>
#include <array>
#include <cstdint>
#include <thread>

#include <pipewire/filter.h>
#include <pipewire/main-loop.h>

#include <peacepipe/dsp/biquad.h>
#include <peacepipe/dsp/effects.h>

namespace peacepipe {

class DspEngine {
public:
    static constexpr int kMaxChannels = 8;
    static constexpr int kMaxBands = 64;
    static constexpr int kMaxEffects = 16;
    static constexpr int kSpectrumBands = 24;
    enum class EffectSlotType {
        None = 0,
        Limiter,
        Dynamics,
        Channel,
        Stereo,
        Convolver,
        NoiseSuppression
    };
    struct EffectSlotConfig {
        EffectSlotType type = EffectSlotType::None;
        bool enabled = false;
        dsp::DynamicsConfig dynamics;
        dsp::LimiterConfig limiter;
        dsp::ChannelConfig channel;
        dsp::StereoConfig stereo;
        dsp::NoiseSuppressorConfig noise;
        dsp::Coefficients dynamicsDetector;
        dsp::Coefficients stereoBass;
        dsp::Coefficients stereoTreble;
        dsp::Coefficients stereoLoudnessLow;
        dsp::Coefficients stereoLoudnessHigh;
        bool convolution = false;
    };

    explicit DspEngine(int channels = 2, QString nodeName = QStringLiteral("peacepipe.dsp"));
    ~DspEngine();

    bool start(QString *error = nullptr);
    void stop();
    bool running() const { return m_running.load(std::memory_order_acquire); }
    QString nodeName() const { return m_nodeName; }
    int channels() const { return m_channels; }

    static dsp::Coefficients coefficientsForBand(const EqBand &band, int sampleRate);
    void setEqState(const EqState &state);
    void setSampleRate(int sampleRate);
    void setMeteringActive(bool active);
    void setMonoTarget(bool mono) { m_monoTarget.store(mono, std::memory_order_relaxed); }
    void prepareForSampleRate(int sampleRate);
    int clockRate() const { return m_clockRate.load(std::memory_order_relaxed); }
    int sampleRate() const { return m_sampleRate.load(std::memory_order_acquire); }
    int latencyFrames() const { return m_latencyFrames.load(std::memory_order_acquire); }
    float peak(int channel) const;
    bool clipped(int channel) const;
    double effectGainReductionDb(int effectSlot) const;
    float spectrum(int band) const;
    int spectrumBands() const { return kSpectrumBands; }
    void resetMeters();

    // Test/benchmark entry point for the exact production DSP path. It does
    // not touch PipeWire and must not run concurrently with the filter.
    void processBlockForBenchmark(float *const *buffers, int channels,
                                  uint32_t samples);

    // Impulse responses are loaded on the control thread. The returned error
    // is user-facing and covers sample-rate/channel/format validation.
    bool setConvolutionImpulse(int effectSlot, const float *const *channels,
                               int channelCount, int frames, double impulseRate,
                               QString *error = nullptr);
    void clearConvolutionImpulse(int effectSlot);
    void clearConvolutionImpulses();

private:
    struct Config {
        uint64_t generation = 0;
        bool bypass = true;
        double preamp = 1.0;
        int channels = 2;
        int bands = 0;
        int effectCount = 0;
        int orderCount = 0;
        int latencyFrames = 0;
        std::array<std::array<dsp::Coefficients, kMaxBands>, kMaxChannels> coefficients{};
        std::array<EffectSlotConfig, kMaxEffects> effects{};
        std::array<int, kMaxEffects + 1> order{};
        // order entry 0 is the EQ stage; effects entries are slot + 1.
    };

    static void onProcess(void *userdata, spa_io_position *position);
    void process(spa_io_position *position);
    void processBuffers(float *const *buffers, uint32_t samples);
    void prepareConfig(const EqState &state, Config &config, uint64_t generation);
    void prepareEffects(Config &config);
    bool waitForCallback();
    bool pauseForReconfigure();
    void resumeFromReconfigure();
    void applyEffectConfigs(const Config &config);
    void publishLatency();
    static int latencyCallback(spa_loop *, bool, uint32_t, const void *, size_t,
                               void *userdata);

    int m_channels;
    QString m_nodeName;
    pw_main_loop *m_loop = nullptr;
    pw_filter *m_filter = nullptr;
    std::array<void *, kMaxChannels> m_inputPorts{};
    std::array<void *, kMaxChannels> m_outputPorts{};
    std::thread m_thread;
    std::atomic<bool> m_running{false};
    std::atomic<bool> m_quit{false};
    std::atomic<bool> m_pause{false};
    std::atomic<bool> m_meteringActive{false};
    std::atomic<bool> m_monoTarget{false};
    std::atomic<int> m_latencyFrames{0};

    std::array<Config, 3> m_configs;
    std::atomic<int> m_activeConfig{0};
    std::atomic<int> m_callbackActive{0};
    std::atomic<int> m_clockRate{0};
    std::atomic<int> m_sampleRate{48000};
    int m_nextConfig = 1;
    uint64_t m_generation = 0;
    uint64_t m_runtimeGeneration = 0;
    int m_transitionFrames = 0;
    bool m_transitionSettled = true;
    std::atomic<int> m_transitionLength{480};
    double m_previousPreamp = 1.0;
    double m_runtimePreamp = 1.0;
    double m_previousBypass = 1.0;
    double m_runtimeBypass = 1.0;
    std::array<std::array<dsp::Coefficients, kMaxBands>, kMaxChannels> m_previousCoefficients{};
    std::array<std::array<dsp::Coefficients, kMaxBands>, kMaxChannels> m_runtimeCoefficients{};

    std::array<std::array<dsp::Biquad, kMaxBands>, kMaxChannels> m_filters;
    std::array<dsp::Dynamics, kMaxEffects> m_dynamics;
    std::array<dsp::LookAheadLimiter, kMaxEffects> m_limiters;
    std::array<dsp::ChannelProcessor, kMaxEffects> m_channelsFx;
    std::array<dsp::StereoProcessor, kMaxEffects> m_stereoFx;
    std::array<dsp::SpectralNoiseSuppressor, kMaxEffects> m_noiseSuppressors;
    std::array<dsp::Convolver, kMaxEffects> m_convolvers;
    std::array<dsp::Convolver, kMaxEffects> m_convolversB;
    std::array<std::atomic<int>, kMaxEffects> m_convolverActive{};
    std::array<std::atomic<double>, kMaxEffects> m_effectGainReduction{};
    std::array<std::atomic<float>, kSpectrumBands> m_spectrum{};
    std::array<double, kSpectrumBands> m_spectrumFrequencies{};
    std::array<double, kSpectrumBands> m_spectrumCoefficients{};
    std::array<std::vector<float>, kMaxChannels> m_dry;
    int m_preparedRate = 0;
    std::array<std::atomic<float>, kMaxChannels> m_peaks{};
    std::array<std::atomic<bool>, kMaxChannels> m_clipped{};
};

} // namespace peacepipe

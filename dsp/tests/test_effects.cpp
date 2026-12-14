#include <gtest/gtest.h>

#include <peacepipe/dsp/effects.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace peacepipe::dsp {
namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kRate = 48000.0;

std::vector<float> sine(double frequency, double amplitude, std::size_t frames,
                        double rate = kRate) {
    std::vector<float> result(frames);
    for (std::size_t i = 0; i < frames; ++i)
        result[i] = static_cast<float>(amplitude * std::sin(2.0 * kPi * frequency * i / rate));
    return result;
}

double rms(const std::vector<float>& samples, std::size_t begin = 0) {
    double sum = 0.0;
    for (std::size_t i = begin; i < samples.size(); ++i)
        sum += samples[i] * samples[i];
    return std::sqrt(sum / std::max<std::size_t>(1, samples.size() - begin));
}

void process(Dynamics& effect, std::vector<float>& left, std::vector<float>& right) {
    float* channels[] = {left.data(), right.data()};
    effect.processBlock(channels, 2, left.size());
}

void process(LookAheadLimiter& effect, std::vector<float>& left,
             std::vector<float>& right) {
    float* channels[] = {left.data(), right.data()};
    effect.processBlock(channels, 2, left.size());
}

TEST(DynamicsTest, CompressorAttenuatesLoudSignalAndPassesQuietSignal) {
    Dynamics effect;
    effect.prepare(kRate, 2);
    DynamicsConfig config;
    config.mode = DynamicsMode::Compressor;
    config.thresholdDb = -24.0;
    config.ratio = 6.0;
    config.attackMs = 0.5;
    config.releaseMs = 30.0;
    config.kneeDb = 0.0;
    effect.setConfig(config);

    auto loudLeft = sine(1000.0, 0.9, 24000);
    auto loudRight = loudLeft;
    const double loudBefore = rms(loudLeft, 4800);
    process(effect, loudLeft, loudRight);
    const double loudAfter = rms(loudLeft, 4800);
    EXPECT_LT(loudAfter, loudBefore * 0.55);
    EXPECT_GT(effect.gainReductionDb(0), 6.0);
    for (float sample : loudLeft)
        ASSERT_TRUE(std::isfinite(sample));

    effect.reset();
    auto quietLeft = sine(1000.0, 0.02, 12000);
    auto quietRight = quietLeft;
    const double quietBefore = rms(quietLeft, 2400);
    process(effect, quietLeft, quietRight);
    EXPECT_NEAR(rms(quietLeft, 2400), quietBefore, quietBefore * 0.05);
}

TEST(DynamicsTest, GateAndExpanderReduceSignalsBelowThreshold) {
    for (const DynamicsMode mode : {DynamicsMode::Gate, DynamicsMode::Expander}) {
        Dynamics effect;
        effect.prepare(kRate, 2);
        DynamicsConfig config;
        config.mode = mode;
        config.thresholdDb = -30.0;
        config.ratio = 4.0;
        config.attackMs = 0.2;
        config.releaseMs = 20.0;
        effect.setConfig(config);
        auto left = sine(440.0, 0.05, 12000);
        auto right = left;
        process(effect, left, right);
        EXPECT_LT(rms(left, 4800), 0.02);
        EXPECT_GT(effect.gainReductionDb(0), 10.0);
    }
}

TEST(DynamicsTest, DeEsserAttenuatesHighFrequencyMoreThanLowFrequency) {
    Dynamics effect;
    effect.prepare(kRate, 2);
    DynamicsConfig config;
    config.mode = DynamicsMode::DeEsser;
    config.thresholdDb = -35.0;
    config.ratio = 8.0;
    config.detectionHz = 4000.0;
    config.attackMs = 0.2;
    config.releaseMs = 30.0;
    effect.setConfig(config);

    auto lowLeft = sine(250.0, 0.6, 16000);
    auto lowRight = lowLeft;
    auto highLeft = sine(9000.0, 0.6, 16000);
    auto highRight = highLeft;
    process(effect, lowLeft, lowRight);
    const double lowRms = rms(lowLeft, 4800);
    effect.reset();
    process(effect, highLeft, highRight);
    EXPECT_LT(rms(highLeft, 4800), lowRms * 0.8);
}

TEST(LimiterTest, LookAheadLimiterBoundsSineAndSquareWaves) {
    for (const bool square : {false, true}) {
        LookAheadLimiter limiter;
        limiter.prepare(kRate, 2, 20.0);
        LimiterConfig config;
        config.ceilingDb = -6.0;
        config.attackMs = 0.1;
        config.releaseMs = 50.0;
        config.lookaheadMs = 5.0;
        limiter.setConfig(config);
        EXPECT_EQ(limiter.latencyFrames(), static_cast<std::size_t>(240));

        std::vector<float> left(48000);
        for (std::size_t i = 0; i < left.size(); ++i) {
            const double phase = 2.0 * kPi * 220.0 * i / kRate;
            left[i] = static_cast<float>(square ? (std::sin(phase) >= 0 ? 0.95 : -0.95)
                                                : 0.95 * std::sin(phase));
        }
        auto right = left;
        process(limiter, left, right);
        float peak = 0.0F;
        for (std::size_t i = 4800; i < left.size(); ++i)
            peak = std::max(peak, std::fabs(left[i]));
        EXPECT_LE(peak, 0.52) << "square=" << square;
        EXPECT_GT(limiter.gainReductionDb(0), 1.0);
        for (float sample : left)
            ASSERT_TRUE(std::isfinite(sample));
    }
}

TEST(LimiterTest, DisabledLimiterIsBitTransparent) {
    LookAheadLimiter limiter;
    limiter.prepare(kRate, 2);
    LimiterConfig config;
    config.enabled = false;
    limiter.setConfig(config);
    auto left = sine(1000.0, 0.8, 2000);
    auto right = left;
    const auto expected = left;
    process(limiter, left, right);
    EXPECT_EQ(left, expected);
}

TEST(LimiterTest, SingleSampleImpulseNeverExceedsCeiling) {
    LookAheadLimiter limiter;
    limiter.prepare(kRate, 2, 20.0);
    LimiterConfig config;
    config.ceilingDb = -6.0;
    config.attackMs = 1.0;
    config.releaseMs = 50.0;
    config.lookaheadMs = 5.0;
    limiter.setConfig(config);

    std::vector<float> left(2048, 0.0F);
    std::vector<float> right(2048, 0.0F);
    left[100] = 2.5F;
    right[100] = -2.5F;
    process(limiter, left, right);
    const double ceiling = std::pow(10.0, -6.0 / 20.0);
    for (std::size_t i = 0; i < left.size(); ++i) {
        ASSERT_LE(std::fabs(left[i]), ceiling + 1e-5);
        ASSERT_LE(std::fabs(right[i]), ceiling + 1e-5);
    }
}

TEST(ChannelProcessorTest, DelayPolarityBalanceAndSwapAreReal) {
    ChannelProcessor processor;
    processor.prepare(kRate, 2, 10.0);
    ChannelConfig config;
    config.invert[0] = true;
    config.swapLeftRight = true;
    config.gainDb[1] = -6.0;
    config.delayMs[0] = 1.0;
    processor.setConfig(config);

    std::vector<float> left(480, 0.0F);
    std::vector<float> right(480, 0.0F);
    left[0] = 1.0F;
    right[0] = 0.5F;
    float* channels[] = {left.data(), right.data()};
    processor.processBlock(channels, 2, left.size());

    const std::size_t delay = 48;
    // Output left comes from right, is inverted and delayed.
    EXPECT_NEAR(left[delay], -0.5F, 1.0e-5F);
    // Output right comes from left and has -6 dB gain.
    EXPECT_NEAR(right[0], 0.501187F, 1.0e-4F);
}

TEST(ChannelProcessorTest, MatrixCanDownmixToMono) {
    ChannelProcessor processor;
    processor.prepare(kRate, 2);
    ChannelConfig config;
    config.matrix[0][0] = 0.5;
    config.matrix[0][1] = 0.5;
    config.matrix[1][0] = 0.5;
    config.matrix[1][1] = 0.5;
    processor.setConfig(config);
    std::vector<float> left{1.0F, 0.0F, -1.0F};
    std::vector<float> right{0.0F, 1.0F, -1.0F};
    float* channels[] = {left.data(), right.data()};
    processor.processBlock(channels, 2, left.size());
    EXPECT_NEAR(left[0], 0.5F, 1.0e-6F);
    EXPECT_NEAR(right[1], 0.5F, 1.0e-6F);
    EXPECT_NEAR(left[2], -1.0F, 1.0e-6F);
}

TEST(StereoProcessorTest, WidthZeroProducesMonoAndCrossfeedMixesChannels) {
    StereoProcessor stereo;
    stereo.prepare(kRate, 2);
    StereoConfig config;
    config.width = 0.0;
    stereo.setConfig(config);
    std::vector<float> left{1.0F, -0.5F, 0.25F};
    std::vector<float> right{-1.0F, 0.5F, 0.75F};
    float* channels[] = {left.data(), right.data()};
    stereo.processBlock(channels, 2, left.size());
    for (std::size_t i = 0; i < left.size(); ++i)
        EXPECT_NEAR(left[i], right[i], 1.0e-6F);

    stereo.reset();
    config = StereoConfig{};
    config.crossfeed = 1.0;
    config.crossfeedDelayMs = 1.0;
    stereo.setConfig(config);
    left.assign(256, 0.0F);
    right.assign(256, 0.0F);
    left[0] = 1.0F;
    float* crossChannels[] = {left.data(), right.data()};
    stereo.processBlock(crossChannels, 2, left.size());
    EXPECT_GT(std::fabs(right[48]), 0.0F);
}

TEST(StereoProcessorTest, LoudnessAndToneAreFiniteAndAudible) {
    StereoProcessor stereo;
    stereo.prepare(kRate, 2);
    StereoConfig config;
    config.bassDb = 6.0;
    config.trebleDb = -3.0;
    config.loudnessDb = 12.0;
    stereo.setConfig(config);
    auto left = sine(80.0, 0.2, 8000);
    auto right = left;
    const double before = rms(left, 2000);
    float* channels[] = {left.data(), right.data()};
    stereo.processBlock(channels, 2, left.size());
    EXPECT_GT(rms(left, 2000), before * 1.2);
    for (float sample : left)
        ASSERT_TRUE(std::isfinite(sample));
}


TEST(NoiseSuppressorTest, ReducesSteadyNoiseAndKeepsToneFinite) {
    SpectralNoiseSuppressor suppressor;
    suppressor.prepare(kRate, 2, 512, 128);
    NoiseSuppressorConfig config;
    config.reductionDb = 24.0;
    config.attackMs = 1.0;
    config.releaseMs = 50.0;
    suppressor.setConfig(config);
    EXPECT_EQ(suppressor.latencyFrames(), 512u);

    std::vector<float> left(48000, 0.0F);
    std::vector<float> right(48000, 0.0F);
    uint32_t state = 1;
    auto random = [&state] {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>((state >> 8) / 8388608.0 - 1.0);
    };
    for (std::size_t i = 0; i < left.size(); ++i) {
        const double noise = random() * 0.12;
        const double tone = 0.2 * std::sin(2.0 * kPi * 1000.0 * i / kRate);
        left[i] = static_cast<float>(noise + tone);
        right[i] = left[i];
    }
    float* channels[] = {left.data(), right.data()};
    suppressor.processBlock(channels, 2, left.size());
    const double inputRms = 0.12 / std::sqrt(3.0);
    const double outputRms = rms(left, 24000);
    // The noise dominates the input RMS; the suppressor must remove a
    // substantial part of it while leaving a finite tone behind.
    EXPECT_LT(outputRms, inputRms * 0.75);
    for (float sample : left)
        ASSERT_TRUE(std::isfinite(sample));
}

TEST(NoiseSuppressorTest, ZeroReductionIsTransparentAfterLatency) {
    SpectralNoiseSuppressor suppressor;
    suppressor.prepare(kRate, 2, 512, 128);
    NoiseSuppressorConfig config;
    config.reductionDb = 0.0;
    suppressor.setConfig(config);
    auto left = sine(500.0, 0.3, 4096);
    auto right = left;
    const auto input = left;
    float* channels[] = {left.data(), right.data()};
    suppressor.processBlock(channels, 2, left.size());
    double error = 0.0;
    for (std::size_t i = 1024; i < left.size(); ++i)
        error = std::max(error, static_cast<double>(std::fabs(left[i] - input[i - 511])));
    EXPECT_LT(error, 0.02);
}

TEST(ConvolverTest, ShortImpulseProducesExpectedTapsWithoutAllocationInProcess) {
    Convolver convolver;
    convolver.prepare(kRate, 2, 256, 48000);
    const std::array<float, 2> taps{1.0F, 0.5F};
    const float* impulse[] = {taps.data(), taps.data()};
    std::string error;
    ASSERT_TRUE(convolver.setImpulseResponse(impulse, 2, taps.size(), kRate, &error))
        << error;
    EXPECT_TRUE(convolver.hasImpulseResponse());
    EXPECT_EQ(convolver.latencyFrames(), 256u);

    std::vector<float> left(1024, 0.0F);
    std::vector<float> right(1024, 0.0F);
    left[0] = 1.0F;
    right[0] = 1.0F;
    float* channels[] = {left.data(), right.data()};
    convolver.processBlock(channels, 2, left.size());
    EXPECT_NEAR(left[255], 1.0F, 1.0e-4F);
    EXPECT_NEAR(left[256], 0.5F, 1.0e-4F);
    EXPECT_NEAR(right[255], 1.0F, 1.0e-4F);
    for (float sample : left)
        ASSERT_TRUE(std::isfinite(sample));
}

TEST(ConvolverTest, RejectsTooLongOrMissingChannelsAndClears) {
    Convolver convolver;
    convolver.prepare(kRate, 2, 64, 128);
    std::vector<float> impulse(1000, 0.1F);
    const float* channels[] = {impulse.data(), impulse.data()};
    std::string error;
    EXPECT_FALSE(convolver.setImpulseResponse(channels, 2, impulse.size(), kRate, &error));
    EXPECT_FALSE(error.empty());
    const float* missing[] = {impulse.data(), nullptr};
    EXPECT_FALSE(convolver.setImpulseResponse(missing, 2, 64, kRate, &error));
    convolver.clearImpulseResponse();
    EXPECT_FALSE(convolver.hasImpulseResponse());
}

} // namespace
} // namespace peacepipe::dsp
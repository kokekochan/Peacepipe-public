#include <gtest/gtest.h>

#include <peacepipe/dsp/biquad.h>
#include <peacepipe/dsp/filter.h>
#include <peacepipe/dsp/response.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace peacepipe::dsp {
namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;

TEST(BiquadTest, DefaultAndExplicitBypassPassAudioUnchanged) {
    Biquad biquad;
    biquad.prepare(2);

    std::array<float, 8> left = {0.0f, 0.25f, -0.5f, 1.0f,
                                 0.1f, -0.9f, 0.75f, 0.0f};
    std::array<float, 8> right = {1.0f, -1.0f, 0.5f, -0.25f,
                                  0.0f, 0.125f, -0.75f, 0.875f};
    const auto expectedLeft = left;
    const auto expectedRight = right;
    float* channels[] = {left.data(), right.data()};

    biquad.processBlock(channels, 2, left.size());
    EXPECT_EQ(left, expectedLeft);
    EXPECT_EQ(right, expectedRight);

    biquad.setCoefficients(Coefficients{});
    biquad.processBlock(channels, 2, left.size());
    EXPECT_EQ(left, expectedLeft);
    EXPECT_EQ(right, expectedRight);
}

TEST(BiquadTest, FirImpulseResponseMatchesAnalyticSequence) {
    Biquad biquad;
    biquad.prepare(1);
    biquad.setCoefficients(Coefficients{0.5, 0.25, -0.125, 0.0, 0.0});

    std::array<float, 6> output = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    float* channels[] = {output.data()};
    biquad.processBlock(channels, 1, output.size());

    // H(z) = 0.5 + 0.25*z^-1 - 0.125*z^-2, so this is its impulse response.
    const std::array<float, 6> expected = {0.5f, 0.25f, -0.125f,
                                           0.0f, 0.0f, 0.0f};
    for (std::size_t i = 0; i < output.size(); ++i) {
        EXPECT_NEAR(output[i], expected[i], 1.0e-7f);
    }
}

TEST(BiquadTest, RecursiveImpulseResponseMatchesGeometricDecay) {
    Biquad biquad;
    biquad.prepare(1);
    biquad.setCoefficients(Coefficients{1.0, 0.0, 0.0, -0.5, 0.0});

    float impulse[] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    float* channels[] = {impulse};
    biquad.processBlock(channels, 1, 5);

    // y[n] = x[n] + 0.5*y[n-1]. The 1e-7 tolerance is float round-off only.
    const std::array<float, 5> expected = {1.0f, 0.5f, 0.25f, 0.125f, 0.0625f};
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_NEAR(impulse[i], expected[i], 1.0e-7f);
    }
}

TEST(BiquadTest, SineProcessingMatchesComplexSteadyStateResponse) {
    constexpr double sampleRate = 48000.0;
    constexpr double frequency = 1000.0;
    constexpr std::size_t frames = 12000;
    constexpr std::size_t comparisonStart = 8000;

    const FilterDesignResult design =
        designFilter({FilterType::Peak, frequency, 12.0, 1.0}, sampleRate);
    ASSERT_TRUE(design.ok());
    const std::complex<double> h =
        frequencyResponse(design.coefficients, frequency, sampleRate);

    Biquad biquad;
    biquad.prepare(1);
    biquad.setCoefficients(design.coefficients);

    std::vector<float> samples(frames);
    for (std::size_t n = 0; n < frames; ++n) {
        samples[n] = static_cast<float>(
            0.5 * std::sin(2.0 * kPi * frequency * static_cast<double>(n) /
                           sampleRate));
    }
    float* channels[] = {samples.data()};
    biquad.processBlock(channels, 1, frames);

    // For x[n] = A*sin(w*n), steady-state y[n] = A*|H|*sin(w*n+arg(H)).
    // Starting 8000 samples in makes the stable pole transient negligible.
    // Input samples and output are float, so a 2e-6 absolute tolerance covers
    // float quantization while still checking amplitude and phase to ~1e-6.
    for (std::size_t n = comparisonStart; n < frames; ++n) {
        const double phase = 2.0 * kPi * frequency *
                             static_cast<double>(n) / sampleRate;
        const double expected =
            0.5 * (h.real() * std::sin(phase) + h.imag() * std::cos(phase));
        ASSERT_NEAR(samples[n], expected, 2.0e-6) << "sample " << n;
    }
}

TEST(BiquadTest, EveryChannelHasIndependentState) {
    constexpr double sampleRate = 48000.0;
    const FilterDesignResult design = designFilter(
        {FilterType::BandPass, 750.0, 0.0, 2.0}, sampleRate);
    ASSERT_TRUE(design.ok());

    Biquad multi;
    Biquad reference0;
    Biquad reference1;
    Biquad reference2;
    multi.prepare(3);
    reference0.prepare(1);
    reference1.prepare(1);
    reference2.prepare(1);
    multi.setCoefficients(design.coefficients);
    reference0.setCoefficients(design.coefficients);
    reference1.setCoefficients(design.coefficients);
    reference2.setCoefficients(design.coefficients);

    for (int n = 0; n < 1024; ++n) {
        const float x0 = n == 0 ? 1.0f : 0.01f * static_cast<float>(n % 17);
        const float x1 = 0.2f * std::sin(0.031f * static_cast<float>(n));
        const float x2 = 0.0f;

        const float actual0 = multi.processSample(0, x0);
        const float actual1 = multi.processSample(1, x1);
        const float actual2 = multi.processSample(2, x2);
        EXPECT_FLOAT_EQ(actual0, reference0.processSample(0, x0));
        EXPECT_FLOAT_EQ(actual1, reference1.processSample(0, x1));
        EXPECT_FLOAT_EQ(actual2, reference2.processSample(0, x2));
    }
}

TEST(BiquadTest, ResetRestoresFreshFilterState) {
    const FilterDesignResult design =
        designFilter({FilterType::LowPass, 2000.0, 0.0, 0.8}, 48000.0);
    ASSERT_TRUE(design.ok());

    Biquad biquad;
    Biquad fresh;
    biquad.prepare(1);
    fresh.prepare(1);
    biquad.setCoefficients(design.coefficients);
    fresh.setCoefficients(design.coefficients);

    for (int n = 0; n < 256; ++n) {
        biquad.processSample(0, n == 0 ? 1.0f : 0.0f);
    }
    biquad.reset();

    // A zero input immediately after reset must produce exact silence, and a
    // subsequent impulse must match a never-used filter sample for sample.
    EXPECT_FLOAT_EQ(biquad.processSample(0, 0.0f), 0.0f);
    for (int n = 0; n < 512; ++n) {
        const float x = n == 0 ? 1.0f : 0.0f;
        EXPECT_FLOAT_EQ(biquad.processSample(0, x), fresh.processSample(0, x));
    }
}

TEST(BiquadTest, BlockProcessingMatchesSampleProcessingAcrossBlockBoundaries) {
    const FilterDesignResult design =
        designFilter({FilterType::HighShelf, 4000.0, -6.0, 0.7}, 96000.0);
    ASSERT_TRUE(design.ok());

    Biquad byBlock;
    Biquad bySample;
    byBlock.prepare(2);
    bySample.prepare(2);
    byBlock.setCoefficients(design.coefficients);
    bySample.setCoefficients(design.coefficients);

    std::array<float, 1000> left{};
    std::array<float, 1000> right{};
    for (std::size_t n = 0; n < left.size(); ++n) {
        left[n] = std::sin(0.017f * static_cast<float>(n));
        right[n] = n == 300 ? 1.0f : 0.0f;
    }

    std::array<float, 1000> blockLeft = left;
    std::array<float, 1000> blockRight = right;
    float* blockChannels[] = {blockLeft.data(), blockRight.data()};
    byBlock.processBlock(blockChannels, 2, 128);
    float* remainingChannels[] = {blockLeft.data() + 128, blockRight.data() + 128};
    byBlock.processBlock(remainingChannels, 2, 872);

    for (std::size_t n = 0; n < left.size(); ++n) {
        left[n] = bySample.processSample(0, left[n]);
        right[n] = bySample.processSample(1, right[n]);
    }

    EXPECT_EQ(blockLeft, left);
    EXPECT_EQ(blockRight, right);
}

TEST(BiquadTest, TinyInputsAndRecursiveTailsAreFlushedFromDenormalRange) {
    Biquad biquad;
    biquad.prepare(2);

    const float smallestSubnormal = std::numeric_limits<float>::denorm_min();
    EXPECT_FLOAT_EQ(biquad.processSample(0, smallestSubnormal), 0.0f);
    EXPECT_FLOAT_EQ(biquad.processSample(1, 1.0e-30f), 0.0f);

    const FilterDesignResult design =
        designFilter({FilterType::LowPass, 1000.0, 0.0, 10.0}, 48000.0);
    ASSERT_TRUE(design.ok());
    biquad.setCoefficients(design.coefficients);
    biquad.processSample(0, 1.0e-30f);
    for (int n = 0; n < 128; ++n) {
        EXPECT_FLOAT_EQ(biquad.processSample(0, 0.0f), 0.0f);
    }
}

TEST(BiquadTest, UnpreparedChannelsReturnInputWithoutTouchingState) {
    Biquad biquad;
    EXPECT_FLOAT_EQ(biquad.processSample(0, 0.25f), 0.25f);

    biquad.prepare(1);
    EXPECT_FLOAT_EQ(biquad.processSample(1, -0.5f), -0.5f);

    float samples[] = {1.0f, 2.0f, 3.0f};
    float* channels[] = {samples};
    biquad.processBlock(channels, 1, 0);
    EXPECT_EQ(samples[0], 1.0f);
    biquad.processBlock(nullptr, 0, 0);
}

} // namespace
} // namespace peacepipe::dsp
#include <gtest/gtest.h>

#include <peacepipe/dsp/response.h>

#include <peacepipe/dsp/filter.h>

#include <cmath>
#include <complex>
#include <limits>
#include <vector>

namespace peacepipe::dsp {
namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;

TEST(ResponseTest, ComplexBiquadResponseMatchesDirectEvaluation) {
    const Coefficients c{0.2, 0.1, 0.05, -0.3, 0.1};
    constexpr double sampleRate = 48000.0;
    constexpr double frequency = 1234.0;
    const double omega = 2.0 * kPi * frequency / sampleRate;

    const std::complex<double> z1(std::cos(omega), -std::sin(omega));
    const std::complex<double> z2(std::cos(2.0 * omega),
                                  -std::sin(2.0 * omega));
    const std::complex<double> expected =
        (c.b0 + c.b1 * z1 + c.b2 * z2) /
        (1.0 + c.a1 * z1 + c.a2 * z2);
    const std::complex<double> actual =
        frequencyResponse(c, frequency, sampleRate);

    // Same closed-form expression; 1e-14 catches coefficient/sign mistakes
    // while allowing for different operation ordering in the standard library.
    EXPECT_NEAR(actual.real(), expected.real(), 1.0e-14);
    EXPECT_NEAR(actual.imag(), expected.imag(), 1.0e-14);
}

TEST(ResponseTest, PureDelayHasUnityMagnitude) {
    const Coefficients delay{0.0, 1.0, 0.0, 0.0, 0.0};
    for (const double frequency : {0.0, 100.0, 1000.0, 12000.0, 24000.0}) {
        EXPECT_NEAR(responseDb(delay, frequency, 48000.0), 0.0, 1.0e-12);
    }
}

TEST(ResponseTest, SimpleMovingAverageHasKnownCornerMagnitudes) {
    const Coefficients averaging{0.5, 0.5, 0.0, 0.0, 0.0};

    // H(e^jw) = (1 + e^-jw)/2 = cos(w/2)*e^-jw/2.
    EXPECT_NEAR(responseDb(averaging, 0.0, 48000.0), 0.0, 1.0e-12);
    EXPECT_NEAR(responseDb(averaging, 12000.0, 48000.0), -3.010299956639812,
                1.0e-12);
    EXPECT_LT(responseDb(averaging, 24000.0, 48000.0), -300.0);
}

TEST(ResponseTest, OnePoleLowPassMatchesAnalyticFormula) {
    const Coefficients onePole{0.1, 0.0, 0.0, -0.9, 0.0};

    EXPECT_NEAR(responseDb(onePole, 0.0, 48000.0), 0.0, 1.0e-12);

    const double nyquistMagnitude = 0.1 / 1.9;
    EXPECT_NEAR(responseDb(onePole, 24000.0, 48000.0),
                20.0 * std::log10(nyquistMagnitude), 1.0e-12);
}

TEST(ResponseTest, VectorAndBiquadChainResponsesEqualDbSum) {
    const FilterDesignResult peak =
        designFilter({FilterType::Peak, 500.0, 6.0, 1.0}, 48000.0);
    const FilterDesignResult lowPass =
        designFilter({FilterType::LowPass, 4000.0, 0.0, 0.7071}, 48000.0);
    const FilterDesignResult highShelf =
        designFilter({FilterType::HighShelf, 8000.0, -3.0, 0.7071}, 48000.0);
    ASSERT_TRUE(peak.ok());
    ASSERT_TRUE(lowPass.ok());
    ASSERT_TRUE(highShelf.ok());

    const std::vector<Coefficients> coefficients = {
        peak.coefficients, lowPass.coefficients, highShelf.coefficients};
    std::vector<Biquad> biquads(3);
    for (std::size_t i = 0; i < biquads.size(); ++i) {
        biquads[i].setCoefficients(coefficients[i]);
    }

    for (const double frequency : {20.0, 500.0, 1000.0, 4000.0, 8000.0,
                                   16000.0}) {
        const double expected =
            responseDb(peak.coefficients, frequency, 48000.0) +
            responseDb(lowPass.coefficients, frequency, 48000.0) +
            responseDb(highShelf.coefficients, frequency, 48000.0);
        // The implementation multiplies complex H values and converts once;
        // summing dB is equivalent. 1e-12 dB allows for reordered operations.
        EXPECT_NEAR(responseDb(coefficients, frequency, 48000.0), expected,
                    1.0e-12);
        EXPECT_NEAR(responseDb(biquads, frequency, 48000.0), expected, 1.0e-12);
        EXPECT_NEAR(responseDb(coefficients.data(), coefficients.size(),
                               frequency, 48000.0),
                    expected, 1.0e-12);
    }

    EXPECT_DOUBLE_EQ(biquads[0].responseDb(500.0, 48000.0),
                     responseDb(peak.coefficients, 500.0, 48000.0));
}

TEST(ResponseTest, EmptyChainHasUnityResponse) {
    const std::vector<Coefficients> coefficients;
    const std::vector<Biquad> biquads;
    EXPECT_DOUBLE_EQ(responseDb(coefficients, 1000.0, 48000.0), 0.0);
    EXPECT_DOUBLE_EQ(responseDb(biquads, 1000.0, 48000.0), 0.0);
}

TEST(ResponseTest, InvalidResponsePointsReturnNaN) {
    const Coefficients c{};
    const double nan = std::numeric_limits<double>::quiet_NaN();

    EXPECT_TRUE(std::isnan(responseDb(c, -1.0, 48000.0)));
    EXPECT_TRUE(std::isnan(responseDb(c, 1000.0, 0.0)));
    EXPECT_TRUE(std::isnan(responseDb(c, 1000.0, -48000.0)));
    EXPECT_TRUE(std::isnan(responseDb(c, nan, 48000.0)));
    EXPECT_TRUE(std::isnan(responseDb(c, 1000.0, nan)));
    EXPECT_TRUE(std::isnan(responseDb(static_cast<const Coefficients*>(nullptr),
                                       1, 1000.0, 48000.0)));

    const std::complex<double> invalid = frequencyResponse(c, -1.0, 48000.0);
    EXPECT_TRUE(std::isnan(invalid.real()));
    EXPECT_TRUE(std::isnan(invalid.imag()));
}

} // namespace
} // namespace peacepipe::dsp
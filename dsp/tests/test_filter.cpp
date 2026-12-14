#include <gtest/gtest.h>

#include <peacepipe/dsp/filter.h>
#include <peacepipe/dsp/response.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace peacepipe::dsp {
namespace {

constexpr std::array<FilterType, 8> kAllFilterTypes = {
    FilterType::Peak,     FilterType::LowShelf, FilterType::HighShelf,
    FilterType::LowPass,  FilterType::HighPass, FilterType::Notch,
    FilterType::BandPass, FilterType::AllPass,
};

constexpr std::array<double, 5> kSampleRates = {
    8000.0, 44100.0, 48000.0, 96000.0, 192000.0,
};

TEST(FilterDesignTest, ProducesFiniteStableCoefficientsForAllTypesAndRates) {
    for (const double sampleRate : kSampleRates) {
        for (const FilterType type : kAllFilterTypes) {
            const FilterSpec spec{type, sampleRate * 0.25, 6.0, 0.7071};
            const FilterDesignResult result = designFilter(spec, sampleRate);

            ASSERT_TRUE(result.ok()) << "type=" << static_cast<int>(type)
                                     << " sampleRate=" << sampleRate << " "
                                     << toString(result.status);
            EXPECT_TRUE(isFinite(result.coefficients));
            EXPECT_TRUE(isStable(result.coefficients));
        }
    }
}

TEST(FilterDesignTest, RemainsFiniteAndStableAtParameterExtremes) {
    for (const double sampleRate : kSampleRates) {
        const std::array<double, 4> frequencies = {
            1.0, sampleRate * 0.1, sampleRate * 0.49,
            sampleRate * 0.5 - 1.0,
        };
        for (const FilterType type : kAllFilterTypes) {
            for (const double frequency : frequencies) {
                for (const double gain : {-60.0, 0.0, 60.0}) {
                    for (const double q : {0.01, 1.0, 100.0}) {
                        const FilterDesignResult result =
                            designFilter({type, frequency, gain, q}, sampleRate);
                        ASSERT_TRUE(result.ok())
                            << "type=" << static_cast<int>(type)
                            << " sampleRate=" << sampleRate
                            << " frequency=" << frequency << " gain=" << gain
                            << " q=" << q << " " << toString(result.status);
                        EXPECT_TRUE(isFinite(result.coefficients));
                        EXPECT_TRUE(isStable(result.coefficients));
                    }
                }
            }
        }
    }
}

TEST(FilterDesignTest, PeakHasExactRequestedGainAtCenter) {
    for (const double gain : {-60.0, -18.0, -6.0, 6.0, 18.0, 60.0}) {
        const FilterDesignResult result = designFilter(
            {FilterType::Peak, 1000.0, gain, 0.7071}, 48000.0);
        ASSERT_TRUE(result.ok());

        // The RBJ peaking transfer function has exactly gainDb at its center.
        // A 1e-8 dB bound leaves ample room for libm and floating-point error.
        EXPECT_NEAR(responseDb(result.coefficients, 1000.0, 48000.0), gain,
                    1.0e-8);
    }
}

TEST(FilterDesignTest, ZeroDbPeakIsNumeratorDenominatorIdentity) {
    const FilterDesignResult result = designFilter(
        {FilterType::Peak, 1000.0, 0.0, 0.7071}, 48000.0);
    ASSERT_TRUE(result.ok());

    const Coefficients& c = result.coefficients;
    EXPECT_EQ(c, Coefficients{});
    EXPECT_DOUBLE_EQ(c.b0, 1.0);
    EXPECT_DOUBLE_EQ(c.b1, c.a1);
    EXPECT_DOUBLE_EQ(c.b2, c.a2);

    // With b == a, H(z) is mathematically one, not merely a gain at one point.
    for (const double frequency : {0.0, 20.0, 1000.0, 12000.0, 24000.0}) {
        EXPECT_NEAR(responseDb(c, frequency, 48000.0), 0.0, 1.0e-12);
    }
}

TEST(FilterDesignTest, ZeroDbShelvesAreAlsoNeutral) {
    for (const FilterType type : {FilterType::LowShelf, FilterType::HighShelf}) {
        const FilterDesignResult result =
            designFilter({type, 1000.0, 0.0, 0.7071}, 48000.0);
        ASSERT_TRUE(result.ok());
        for (const double frequency : {0.0, 20.0, 1000.0, 12000.0, 24000.0}) {
            EXPECT_NEAR(responseDb(result.coefficients, frequency, 48000.0),
                        0.0, 1.0e-12);
        }
    }
}

TEST(FilterDesignTest, ButterworthPassFiltersAreThreeDbDownAtCorner) {
    constexpr double q = 0.70710678118654752440;
    constexpr double expectedDb = -3.01029995663981195213;

    const FilterDesignResult lowPass =
        designFilter({FilterType::LowPass, 1000.0, 0.0, q}, 48000.0);
    const FilterDesignResult highPass =
        designFilter({FilterType::HighPass, 1000.0, 0.0, q}, 48000.0);
    ASSERT_TRUE(lowPass.ok());
    ASSERT_TRUE(highPass.ok());

    // For a Butterworth (Q = 1/sqrt(2)) RBJ pass filter, |H(f_c)|^2 = 1/2.
    // The 1e-9 tolerance covers only double-precision trigonometric evaluation.
    EXPECT_NEAR(responseDb(lowPass.coefficients, 1000.0, 48000.0), expectedDb,
                1.0e-9);
    EXPECT_NEAR(responseDb(highPass.coefficients, 1000.0, 48000.0), expectedDb,
                1.0e-9);
}

TEST(FilterDesignTest, ShelvesHaveAnalyticDcAndNyquistGain) {
    const FilterDesignResult lowShelf =
        designFilter({FilterType::LowShelf, 1000.0, 12.0, 0.7071}, 48000.0);
    const FilterDesignResult highShelf =
        designFilter({FilterType::HighShelf, 1000.0, 12.0, 0.7071}, 48000.0);
    ASSERT_TRUE(lowShelf.ok());
    ASSERT_TRUE(highShelf.ok());

    // Shelves have unity transmission in their unboosted asymptotic band.
    EXPECT_NEAR(responseDb(lowShelf.coefficients, 0.0, 48000.0), 12.0, 1.0e-9);
    EXPECT_NEAR(responseDb(lowShelf.coefficients, 24000.0, 48000.0), 0.0,
                1.0e-9);
    EXPECT_NEAR(responseDb(highShelf.coefficients, 0.0, 48000.0), 0.0,
                1.0e-9);
    EXPECT_NEAR(responseDb(highShelf.coefficients, 24000.0, 48000.0), 12.0,
                1.0e-9);
}

TEST(FilterDesignTest, NotchBandPassAndAllPassHaveAnalyticCenterBehavior) {
    const FilterDesignResult notch =
        designFilter({FilterType::Notch, 1000.0, 0.0, 1.0}, 48000.0);
    const FilterDesignResult bandPass =
        designFilter({FilterType::BandPass, 1000.0, 0.0, 1.0}, 48000.0);
    const FilterDesignResult allPass =
        designFilter({FilterType::AllPass, 1000.0, 0.0, 1.0}, 48000.0);
    ASSERT_TRUE(notch.ok());
    ASSERT_TRUE(bandPass.ok());
    ASSERT_TRUE(allPass.ok());

    // The exact mathematical notch is -infinity; finite double precision
    // leaves only a tiny residual at the evaluated bin.
    EXPECT_LT(responseDb(notch.coefficients, 1000.0, 48000.0), -150.0);

    // This BandPass implementation is RBJ's constant-0-dB-peak-gain form.
    EXPECT_NEAR(responseDb(bandPass.coefficients, 1000.0, 48000.0), 0.0,
                1.0e-9);

    // AllPass has b = reverse(a), hence |H(e^jw)| = 1 at every frequency.
    for (const double frequency : {0.0, 100.0, 1000.0, 12000.0, 24000.0}) {
        EXPECT_NEAR(responseDb(allPass.coefficients, frequency, 48000.0), 0.0,
                    1.0e-12);
    }
}

TEST(FilterDesignTest, RejectsInvalidRatesFrequenciesAndNonFiniteParameters) {
    const FilterSpec valid{FilterType::Peak, 1000.0, 0.0, 0.7071};

    for (const double sampleRate :
         {0.0, -48000.0, 7999.999, std::numeric_limits<double>::infinity(),
          std::numeric_limits<double>::quiet_NaN()}) {
        const FilterDesignResult result = designFilter(valid, sampleRate);
        EXPECT_EQ(result.status, FilterDesignStatus::InvalidSampleRate);
        EXPECT_TRUE(isFinite(result.coefficients));
        EXPECT_DOUBLE_EQ(result.coefficients.b0, 1.0);
    }

    for (const double frequency :
         {0.0, -1.0, 24000.0, 24001.0,
          std::numeric_limits<double>::infinity(),
          std::numeric_limits<double>::quiet_NaN()}) {
        const FilterSpec spec{FilterType::Peak, frequency, 0.0, 0.7071};
        EXPECT_EQ(designFilter(spec, 48000.0).status,
                  FilterDesignStatus::InvalidFrequency);
    }

    FilterSpec badGain = valid;
    badGain.gainDb = std::numeric_limits<double>::quiet_NaN();
    EXPECT_EQ(designFilter(badGain, 48000.0).status,
              FilterDesignStatus::InvalidGain);
    badGain.gainDb = std::numeric_limits<double>::infinity();
    EXPECT_EQ(designFilter(badGain, 48000.0).status,
              FilterDesignStatus::InvalidGain);

    FilterSpec badQ = valid;
    badQ.q = std::numeric_limits<double>::quiet_NaN();
    EXPECT_EQ(designFilter(badQ, 48000.0).status,
              FilterDesignStatus::InvalidQ);
    badQ.q = std::numeric_limits<double>::infinity();
    EXPECT_EQ(designFilter(badQ, 48000.0).status,
              FilterDesignStatus::InvalidQ);

    const FilterSpec badType{static_cast<FilterType>(255), 1000.0, 0.0, 1.0};
    EXPECT_EQ(designFilter(badType, 48000.0).status,
              FilterDesignStatus::InvalidFilterType);
}

TEST(FilterDesignTest, ClampsFiniteGainAndQToSupportedRanges) {
    FilterDesignResult result =
        designFilter({FilterType::Peak, 1000.0, -120.0, 0.001}, 48000.0);
    ASSERT_TRUE(result.ok());
    EXPECT_DOUBLE_EQ(result.spec.gainDb, -60.0);
    EXPECT_DOUBLE_EQ(result.spec.q, 0.01);
    EXPECT_TRUE(isFinite(result.coefficients));

    result = designFilter({FilterType::Peak, 1000.0, 120.0, 1000.0}, 48000.0);
    ASSERT_TRUE(result.ok());
    EXPECT_DOUBLE_EQ(result.spec.gainDb, 60.0);
    EXPECT_DOUBLE_EQ(result.spec.q, 100.0);
    EXPECT_TRUE(isFinite(result.coefficients));
}

TEST(FilterDesignTest, BoundaryFrequenciesUseStableInteriorValues) {
    for (const double sampleRate : {8000.0, 48000.0, 192000.0}) {
        const double nyquist = sampleRate * 0.5;
        const std::array<double, 4> frequencies = {
            std::nextafter(0.0, 1.0),
            1.0e-12,
            std::nextafter(nyquist, 0.0),
            nyquist - 1.0e-9,
        };

        for (const FilterType type : kAllFilterTypes) {
            for (const double frequency : frequencies) {
                const FilterDesignResult result = designFilter(
                    {type, frequency, 60.0, 100.0}, sampleRate);
                ASSERT_TRUE(result.ok())
                    << "type=" << static_cast<int>(type)
                    << " sampleRate=" << sampleRate << " frequency="
                    << frequency << " " << toString(result.status);
                EXPECT_TRUE(isFinite(result.coefficients));
                EXPECT_TRUE(isStable(result.coefficients));
                EXPECT_GT(result.spec.frequencyHz, 0.0);
                EXPECT_LT(result.spec.frequencyHz, nyquist);
            }
        }
    }
}

} // namespace
} // namespace peacepipe::dsp
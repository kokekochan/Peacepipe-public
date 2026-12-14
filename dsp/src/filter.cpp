#include <peacepipe/dsp/filter.h>

#include <algorithm>
#include <cmath>

namespace peacepipe::dsp {
namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kMinSampleRate = 8000.0;
constexpr double kMinGainDb = -60.0;
constexpr double kMaxGainDb = 60.0;
constexpr double kMinQ = 0.01;
constexpr double kMaxQ = 100.0;
// Keep the denominator far enough from the unit-circle boundary that its
// normalized coefficients retain a strictly stable double-precision form.
constexpr double kMinOmega = 1.0e-7;
constexpr double kMaxOmega = kPi - 1.0e-7;

struct RawCoefficients {
    double b0;
    double b1;
    double b2;
    double a0;
    double a1;
    double a2;
};

bool isFinite(double value) noexcept {
    return std::isfinite(value);
}

} // namespace

bool isStable(const Coefficients& c) noexcept {
    if (!isFinite(c)) {
        return false;
    }

    // Jury stability criteria for z^2 + a1*z + a2. All three quantities
    // must be strictly positive for both poles to lie inside the unit circle.
    const double dAtPlusOne = 1.0 + c.a1 + c.a2;
    const double dAtMinusOne = 1.0 - c.a1 + c.a2;
    const double oneMinusA2 = 1.0 - c.a2;
    return dAtPlusOne > 0.0 && dAtMinusOne > 0.0 && oneMinusA2 > 0.0;
}

FilterDesignResult designFilter(const FilterSpec& input, double sampleRate) noexcept {
    FilterDesignResult result;
    result.spec = input;

    if (!isFinite(sampleRate) || sampleRate < kMinSampleRate) {
        result.status = FilterDesignStatus::InvalidSampleRate;
        return result;
    }

    const double nyquist = sampleRate * 0.5;
    if (!isFinite(input.frequencyHz) || input.frequencyHz <= 0.0 ||
        input.frequencyHz >= nyquist) {
        result.status = FilterDesignStatus::InvalidFrequency;
        return result;
    }

    if (std::isnan(input.gainDb) || !isFinite(input.gainDb)) {
        result.status = FilterDesignStatus::InvalidGain;
        return result;
    }
    if (std::isnan(input.q) || !isFinite(input.q)) {
        result.status = FilterDesignStatus::InvalidQ;
        return result;
    }

    const double gainDb = std::clamp(input.gainDb, kMinGainDb, kMaxGainDb);
    const double q = std::clamp(input.q, kMinQ, kMaxQ);
    result.spec.gainDb = gainDb;
    result.spec.q = q;

    // At zero gain these filters are exactly unity. Returning the normalized
    // identity avoids unnecessary trigonometry and makes 0 dB peak neutral.
    if (gainDb == 0.0 &&
        (input.type == FilterType::Peak || input.type == FilterType::LowShelf ||
         input.type == FilterType::HighShelf)) {
        result.coefficients = Coefficients{};
        result.status = FilterDesignStatus::Ok;
        return result;
    }

    double omega = 2.0 * kPi * input.frequencyHz / sampleRate;
    if (omega < kMinOmega) {
        omega = kMinOmega;
        result.spec.frequencyHz = omega * sampleRate / (2.0 * kPi);
    } else if (omega > kMaxOmega) {
        omega = kMaxOmega;
        result.spec.frequencyHz = omega * sampleRate / (2.0 * kPi);
    }
    const double sinOmega = std::sin(omega);
    const double cosOmega = std::cos(omega);
    const double alpha = sinOmega / (2.0 * q);
    const double a = std::pow(10.0, gainDb / 40.0);
    const double sqrtA = std::sqrt(a);

    RawCoefficients raw{1.0, 0.0, 0.0, 1.0, 0.0, 0.0};

    switch (input.type) {
    case FilterType::Peak:
        raw.b0 = 1.0 + alpha * a;
        raw.b1 = -2.0 * cosOmega;
        raw.b2 = 1.0 - alpha * a;
        raw.a0 = 1.0 + alpha / a;
        raw.a1 = -2.0 * cosOmega;
        raw.a2 = 1.0 - alpha / a;
        break;

    case FilterType::LowShelf:
        raw.b0 = a * ((a + 1.0) - (a - 1.0) * cosOmega +
                      2.0 * sqrtA * alpha);
        raw.b1 = 2.0 * a * ((a - 1.0) - (a + 1.0) * cosOmega);
        raw.b2 = a * ((a + 1.0) - (a - 1.0) * cosOmega -
                      2.0 * sqrtA * alpha);
        raw.a0 = (a + 1.0) + (a - 1.0) * cosOmega + 2.0 * sqrtA * alpha;
        raw.a1 = -2.0 * ((a - 1.0) + (a + 1.0) * cosOmega);
        raw.a2 = (a + 1.0) + (a - 1.0) * cosOmega - 2.0 * sqrtA * alpha;
        break;

    case FilterType::HighShelf:
        raw.b0 = a * ((a + 1.0) + (a - 1.0) * cosOmega +
                      2.0 * sqrtA * alpha);
        raw.b1 = -2.0 * a * ((a - 1.0) + (a + 1.0) * cosOmega);
        raw.b2 = a * ((a + 1.0) + (a - 1.0) * cosOmega -
                      2.0 * sqrtA * alpha);
        raw.a0 = (a + 1.0) - (a - 1.0) * cosOmega + 2.0 * sqrtA * alpha;
        raw.a1 = 2.0 * ((a - 1.0) - (a + 1.0) * cosOmega);
        raw.a2 = (a + 1.0) - (a - 1.0) * cosOmega - 2.0 * sqrtA * alpha;
        break;

    case FilterType::LowPass:
        raw.b0 = (1.0 - cosOmega) * 0.5;
        raw.b1 = 1.0 - cosOmega;
        raw.b2 = (1.0 - cosOmega) * 0.5;
        raw.a0 = 1.0 + alpha;
        raw.a1 = -2.0 * cosOmega;
        raw.a2 = 1.0 - alpha;
        break;

    case FilterType::HighPass:
        raw.b0 = (1.0 + cosOmega) * 0.5;
        raw.b1 = -(1.0 + cosOmega);
        raw.b2 = (1.0 + cosOmega) * 0.5;
        raw.a0 = 1.0 + alpha;
        raw.a1 = -2.0 * cosOmega;
        raw.a2 = 1.0 - alpha;
        break;

    case FilterType::Notch:
        raw.b0 = 1.0;
        raw.b1 = -2.0 * cosOmega;
        raw.b2 = 1.0;
        raw.a0 = 1.0 + alpha;
        raw.a1 = -2.0 * cosOmega;
        raw.a2 = 1.0 - alpha;
        break;

    case FilterType::BandPass:
        raw.b0 = alpha;
        raw.b1 = 0.0;
        raw.b2 = -alpha;
        raw.a0 = 1.0 + alpha;
        raw.a1 = -2.0 * cosOmega;
        raw.a2 = 1.0 - alpha;
        break;

    case FilterType::AllPass:
        raw.b0 = 1.0 - alpha;
        raw.b1 = -2.0 * cosOmega;
        raw.b2 = 1.0 + alpha;
        raw.a0 = 1.0 + alpha;
        raw.a1 = -2.0 * cosOmega;
        raw.a2 = 1.0 - alpha;
        break;

    default:
        result.status = FilterDesignStatus::InvalidFilterType;
        return result;
    }

    if (!isFinite(raw.b0) || !isFinite(raw.b1) || !isFinite(raw.b2) ||
        !isFinite(raw.a0) || !isFinite(raw.a1) || !isFinite(raw.a2) ||
        raw.a0 == 0.0) {
        result.status = FilterDesignStatus::NonFiniteCoefficients;
        return result;
    }

    Coefficients normalized{raw.b0 / raw.a0, raw.b1 / raw.a0, raw.b2 / raw.a0,
                            raw.a1 / raw.a0, raw.a2 / raw.a0};

    if (!isFinite(normalized)) {
        result.status = FilterDesignStatus::NonFiniteCoefficients;
        return result;
    }
    if (!isStable(normalized)) {
        result.status = FilterDesignStatus::UnstableCoefficients;
        return result;
    }

    result.coefficients = normalized;
    result.status = FilterDesignStatus::Ok;
    return result;
}

const char* toString(FilterDesignStatus status) noexcept {
    switch (status) {
    case FilterDesignStatus::Ok:
        return "Ok";
    case FilterDesignStatus::InvalidSampleRate:
        return "Invalid sample rate";
    case FilterDesignStatus::InvalidFrequency:
        return "Invalid frequency";
    case FilterDesignStatus::InvalidGain:
        return "Invalid gain";
    case FilterDesignStatus::InvalidQ:
        return "Invalid Q";
    case FilterDesignStatus::InvalidFilterType:
        return "Invalid filter type";
    case FilterDesignStatus::NonFiniteCoefficients:
        return "Non-finite coefficients";
    case FilterDesignStatus::UnstableCoefficients:
        return "Unstable coefficients";
    }
    return "Unknown filter design status";
}

} // namespace peacepipe::dsp
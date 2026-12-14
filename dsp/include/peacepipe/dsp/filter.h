#ifndef PEACEPIPE_DSP_FILTER_H
#define PEACEPIPE_DSP_FILTER_H

#include <peacepipe/dsp/coefficients.h>

namespace peacepipe::dsp {

enum class FilterType {
    Peak,
    Peaking = Peak,
    LowShelf,
    HighShelf,
    LowPass,
    HighPass,
    Notch,
    BandPass,
    AllPass
};

struct FilterSpec {
    FilterType type = FilterType::Peak;
    double frequencyHz = 1000.0;
    double gainDb = 0.0;
    double q = 0.70710678118654752440;
};

enum class FilterDesignStatus {
    Ok,
    InvalidSampleRate,
    InvalidFrequency,
    InvalidGain,
    InvalidQ,
    InvalidFilterType,
    NonFiniteCoefficients,
    UnstableCoefficients
};

struct FilterDesignResult {
    // Safe bypass coefficients are returned whenever design fails.
    Coefficients coefficients{};
    // Input spec with gainDb/q clamped to their supported ranges. For
    // frequencies too close to DC/Nyquist for a stable double-precision
    // denominator, frequencyHz is clamped to a safe interior value.
    FilterSpec spec{};
    FilterDesignStatus status = FilterDesignStatus::Ok;

    bool ok() const noexcept { return status == FilterDesignStatus::Ok; }
};

// RBJ-style biquad design.
//
// sampleRate must be finite and at least 8000 Hz. Frequency must be finite,
// strictly greater than zero, and strictly below Nyquist. Gain and Q are
// clamped to [-60, 60] dB and [0.01, 100], respectively; non-finite gain/Q
// values are rejected. FilterDesignResult::spec contains the clamped values.
// Frequencies within about 1e-7 radians of DC or Nyquist are clamped to a
// nearby representable interior value to keep the discrete-time poles stable.
//
// BandPass uses RBJ's constant-0-dB-peak-gain form. AllPass has unity
// magnitude at every frequency.
FilterDesignResult designFilter(const FilterSpec& spec, double sampleRate) noexcept;

// Jury stability test for a normalized second-order denominator.
bool isStable(const Coefficients& c) noexcept;

const char* toString(FilterDesignStatus status) noexcept;

} // namespace peacepipe::dsp

#endif // PEACEPIPE_DSP_FILTER_H
#ifndef PEACEPIPE_DSP_COEFFICIENTS_H
#define PEACEPIPE_DSP_COEFFICIENTS_H

#include <cmath>

namespace peacepipe::dsp {

// Transposed-direct-form-II coefficients, normalized so that a0 is 1.
//
// H(z) = (b0 + b1*z^-1 + b2*z^-2) / (1 + a1*z^-1 + a2*z^-2)
struct Coefficients {
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
};

inline bool operator==(const Coefficients& lhs, const Coefficients& rhs) noexcept {
    return lhs.b0 == rhs.b0 && lhs.b1 == rhs.b1 && lhs.b2 == rhs.b2 &&
           lhs.a1 == rhs.a1 && lhs.a2 == rhs.a2;
}

inline bool operator!=(const Coefficients& lhs, const Coefficients& rhs) noexcept {
    return !(lhs == rhs);
}

inline bool isFinite(const Coefficients& c) noexcept {
    return std::isfinite(c.b0) && std::isfinite(c.b1) && std::isfinite(c.b2) &&
           std::isfinite(c.a1) && std::isfinite(c.a2);
}

} // namespace peacepipe::dsp

#endif // PEACEPIPE_DSP_COEFFICIENTS_H
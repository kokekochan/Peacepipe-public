#ifndef PEACEPIPE_DSP_RESPONSE_H
#define PEACEPIPE_DSP_RESPONSE_H

#include <complex>
#include <cstddef>
#include <vector>

#include <peacepipe/dsp/biquad.h>
#include <peacepipe/dsp/coefficients.h>

namespace peacepipe::dsp {

// Evaluates H(e^jw) for one normalized biquad. frequencyHz may be zero or at
// Nyquist for response analysis; sampleRate must be finite and positive.
// Invalid response points return a complex NaN.
std::complex<double> frequencyResponse(const Coefficients& coefficients,
                                       double frequencyHz,
                                       double sampleRate) noexcept;

// Magnitude response in dB. Invalid response points return NaN. A response
// with exactly zero magnitude returns -infinity.
double responseDb(const Coefficients& coefficients, double frequencyHz,
                  double sampleRate) noexcept;
double responseDb(const Biquad& biquad, double frequencyHz,
                  double sampleRate) noexcept;

// Combined response of a cascade. The individual complex responses are
// multiplied before conversion to dB, so the result also equals the dB sum.
double responseDb(const Coefficients* coefficients, std::size_t count,
                  double frequencyHz, double sampleRate) noexcept;
double responseDb(const std::vector<Coefficients>& coefficients,
                  double frequencyHz, double sampleRate) noexcept;
double responseDb(const std::vector<Biquad>& biquads, double frequencyHz,
                  double sampleRate) noexcept;

} // namespace peacepipe::dsp

#endif // PEACEPIPE_DSP_RESPONSE_H
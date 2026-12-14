#include <peacepipe/dsp/response.h>

#include <cmath>
#include <limits>

namespace peacepipe::dsp {
namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;

bool isValidResponsePoint(double frequencyHz, double sampleRate) noexcept {
    return std::isfinite(frequencyHz) && frequencyHz >= 0.0 &&
           std::isfinite(sampleRate) && sampleRate > 0.0;
}

std::complex<double> evaluateResponse(const Coefficients& c, double frequencyHz,
                                      double sampleRate) noexcept {
    const double omega = 2.0 * kPi * frequencyHz / sampleRate;
    const std::complex<double> z1(std::cos(omega), -std::sin(omega));
    const std::complex<double> z2 = z1 * z1;

    const std::complex<double> numerator =
        c.b0 + c.b1 * z1 + c.b2 * z2;
    const std::complex<double> denominator =
        1.0 + c.a1 * z1 + c.a2 * z2;
    return numerator / denominator;
}

double responseMagnitudeDb(const std::complex<double>& response) noexcept {
    const double magnitude = std::abs(response);
    if (std::isnan(magnitude)) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    if (magnitude == 0.0) {
        return -std::numeric_limits<double>::infinity();
    }
    return 20.0 * std::log10(magnitude);
}

} // namespace

std::complex<double> frequencyResponse(const Coefficients& coefficients,
                                       double frequencyHz,
                                       double sampleRate) noexcept {
    if (!isValidResponsePoint(frequencyHz, sampleRate)) {
        const double nan = std::numeric_limits<double>::quiet_NaN();
        return {nan, nan};
    }
    return evaluateResponse(coefficients, frequencyHz, sampleRate);
}

double responseDb(const Coefficients& coefficients, double frequencyHz,
                  double sampleRate) noexcept {
    if (!isValidResponsePoint(frequencyHz, sampleRate)) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    return responseMagnitudeDb(evaluateResponse(coefficients, frequencyHz,
                                                sampleRate));
}

double responseDb(const Biquad& biquad, double frequencyHz,
                  double sampleRate) noexcept {
    return responseDb(biquad.coefficients(), frequencyHz, sampleRate);
}

double responseDb(const Coefficients* coefficients, std::size_t count,
                  double frequencyHz, double sampleRate) noexcept {
    if (!isValidResponsePoint(frequencyHz, sampleRate) ||
        (count > 0 && coefficients == nullptr)) {
        return std::numeric_limits<double>::quiet_NaN();
    }

    std::complex<double> combined(1.0, 0.0);
    for (std::size_t i = 0; i < count; ++i) {
        combined *= evaluateResponse(coefficients[i], frequencyHz, sampleRate);
    }
    return responseMagnitudeDb(combined);
}

double responseDb(const std::vector<Coefficients>& coefficients,
                  double frequencyHz, double sampleRate) noexcept {
    return responseDb(coefficients.data(), coefficients.size(), frequencyHz,
                      sampleRate);
}

double responseDb(const std::vector<Biquad>& biquads, double frequencyHz,
                  double sampleRate) noexcept {
    if (!isValidResponsePoint(frequencyHz, sampleRate)) {
        return std::numeric_limits<double>::quiet_NaN();
    }

    std::complex<double> combined(1.0, 0.0);
    for (const Biquad& biquad : biquads) {
        combined *= evaluateResponse(biquad.coefficients(), frequencyHz,
                                     sampleRate);
    }
    return responseMagnitudeDb(combined);
}

} // namespace peacepipe::dsp
#include <peacepipe/dsp/biquad.h>

#include <algorithm>
#include <cmath>

#include <peacepipe/dsp/response.h>

namespace peacepipe::dsp {
namespace {

// Values far below the audible/float-precision floor are flushed instead of
// allowing recursive filter tails to decay into subnormal numbers.
constexpr double kDenormalThreshold = 1.0e-20;

inline double flushDenormal(double value) noexcept {
    return std::fabs(value) < kDenormalThreshold ? 0.0 : value;
}

} // namespace

void Biquad::prepare(std::size_t numChannels) {
    if (states_.size() != numChannels) {
        states_.resize(numChannels);
    } else {
        std::fill(states_.begin(), states_.end(), ChannelState{});
    }
    reset();
}

void Biquad::reset() noexcept {
    std::fill(states_.begin(), states_.end(), ChannelState{});
}

void Biquad::setCoefficients(const Coefficients& coefficients) noexcept {
    coefficients_ = coefficients;
}

float Biquad::processSample(std::size_t channel, float input) noexcept {
    if (channel >= states_.size()) {
        return input;
    }

    const double x = flushDenormal(static_cast<double>(input));
    ChannelState& state = states_[channel];

    const double y = flushDenormal(coefficients_.b0 * x + state.z1);
    state.z1 = flushDenormal(coefficients_.b1 * x -
                             coefficients_.a1 * y + state.z2);
    state.z2 = flushDenormal(coefficients_.b2 * x - coefficients_.a2 * y);

    return static_cast<float>(y);
}

void Biquad::processBlock(float* const* channelData, std::size_t channels,
                          std::size_t frames) noexcept {
    if (channelData == nullptr || frames == 0) {
        return;
    }

    const std::size_t channelsToProcess = std::min(channels, states_.size());
    for (std::size_t channel = 0; channel < channelsToProcess; ++channel) {
        float* samples = channelData[channel];
        if (samples == nullptr) {
            continue;
        }
        for (std::size_t frame = 0; frame < frames; ++frame) {
            samples[frame] = processSample(channel, samples[frame]);
        }
    }
}

double Biquad::responseDb(double frequencyHz, double sampleRate) const noexcept {
    return peacepipe::dsp::responseDb(coefficients_, frequencyHz, sampleRate);
}

} // namespace peacepipe::dsp
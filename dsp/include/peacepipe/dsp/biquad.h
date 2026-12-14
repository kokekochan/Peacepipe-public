#ifndef PEACEPIPE_DSP_BIQUAD_H
#define PEACEPIPE_DSP_BIQUAD_H

#include <cstddef>
#include <vector>

#include <peacepipe/dsp/coefficients.h>

namespace peacepipe::dsp {

class Biquad {
public:
    Biquad() = default;

    // Allocates independent filter state for each channel. This is an audio
    // setup operation and must not be called from the real-time process path.
    void prepare(std::size_t numChannels);

    // Clears all channel histories without changing coefficients.
    void reset() noexcept;

    // Coefficients are shared by all channels; channel histories are unchanged.
    void setCoefficients(const Coefficients& coefficients) noexcept;

    // Returns the input unchanged for a channel that has not been prepared.
    float processSample(std::size_t channel, float input) noexcept;

    // Processes up to min(channels, preparedChannels) channels in place.
    // Null channel pointers are skipped. No allocation or I/O occurs here.
    void processBlock(float* const* channelData, std::size_t channels,
                      std::size_t frames) noexcept;

    std::size_t numChannels() const noexcept { return states_.size(); }
    const Coefficients& coefficients() const noexcept { return coefficients_; }

    double responseDb(double frequencyHz, double sampleRate) const noexcept;

private:
    struct ChannelState {
        double z1 = 0.0;
        double z2 = 0.0;
    };

    Coefficients coefficients_{};
    std::vector<ChannelState> states_;
};

} // namespace peacepipe::dsp

#endif // PEACEPIPE_DSP_BIQUAD_H
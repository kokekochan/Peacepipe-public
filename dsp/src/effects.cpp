#include <peacepipe/dsp/effects.h>
#include <peacepipe/dsp/filter.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>
#include <numeric>

namespace peacepipe::dsp {
namespace {
constexpr double kPi = 3.141592653589793238462643383279502884;

inline double dbToGain(double db) noexcept {
    return std::pow(10.0, db / 20.0);
}

inline double gainToDb(double gain) noexcept {
    return 20.0 * std::log10(std::max(1.0e-12, gain));
}

inline double timeCoefficient(double milliseconds, double sampleRate) noexcept {
    if (!std::isfinite(milliseconds) || !std::isfinite(sampleRate)
        || milliseconds <= 0.0 || sampleRate <= 0.0)
        return 0.0;
    const double coefficient = std::exp(-1.0 / (sampleRate * milliseconds * 0.001));
    return std::clamp(coefficient, 0.0, 1.0);
}

inline float flush(float value) noexcept {
    return std::fabs(value) < 1.0e-20F ? 0.0F : value;
}

struct FftPlan {
    int size = 0;
    std::vector<int> reverse;
    std::vector<std::vector<std::complex<float>>> roots;
};

void prepareFft(FftPlan& plan, int size) {
    plan.size = size;
    plan.reverse.resize(size);
    int bits = 0;
    while ((1 << bits) < size)
        ++bits;
    for (int i = 0; i < size; ++i) {
        int x = i;
        int reversed = 0;
        for (int b = 0; b < bits; ++b) {
            reversed = (reversed << 1) | (x & 1);
            x >>= 1;
        }
        plan.reverse[i] = reversed;
    }
    plan.roots.clear();
    for (int length = 2; length <= size; length <<= 1) {
        std::vector<std::complex<float>> stage(length / 2);
        for (int j = 0; j < length / 2; ++j) {
            const double angle = -2.0 * kPi * static_cast<double>(j) / length;
            stage[j] = std::complex<float>(static_cast<float>(std::cos(angle)),
                                           static_cast<float>(std::sin(angle)));
        }
        plan.roots.push_back(std::move(stage));
    }
}

void fft(std::vector<std::complex<float>>& data, const FftPlan& plan,
         bool inverse) noexcept {
    const int n = plan.size;
    for (int i = 0; i < n; ++i) {
        const int j = plan.reverse[i];
        if (i < j)
            std::swap(data[i], data[j]);
    }
    for (std::size_t stage = 0; stage < plan.roots.size(); ++stage) {
        const int length = 2 << stage;
        const int half = length >> 1;
        const auto& roots = plan.roots[stage];
        for (int i = 0; i < n; i += length) {
            for (int j = 0; j < half; ++j) {
                const std::complex<float> root =
                    inverse ? std::conj(roots[j]) : roots[j];
                const std::complex<float> even = data[i + j];
                const std::complex<float> odd = data[i + j + half] * root;
                data[i + j] = even + odd;
                data[i + j + half] = even - odd;
            }
        }
    }
    if (inverse) {
        const float scale = 1.0F / static_cast<float>(n);
        for (auto& value : data)
            value *= scale;
    }
}

} // namespace

struct Convolver::Impl {
    double sampleRate = 48000.0;
    std::size_t channels = 2;
    std::size_t partitionSize = 256;
    std::size_t fftSize = 512;
    std::size_t maxPartitions = 0;
    std::size_t partitions = 0;
    std::size_t hop = 0;
    std::size_t outputIndex = 0;
    std::size_t fdlPosition = 0;
    bool outputValid = false;

    FftPlan fftPlan;
    std::vector<std::vector<std::vector<std::complex<float>>>> impulse;
    std::vector<std::vector<std::vector<std::complex<float>>>> fdl;
    std::vector<std::vector<std::complex<float>>> spectrum;
    std::vector<std::vector<std::complex<float>>> sum;
    std::vector<std::vector<float>> time;
    std::vector<std::vector<float>> output;
};

struct SpectralNoiseSuppressor::Impl {
    double sampleRate = 48000.0;
    std::size_t channels = 2;
    std::size_t fftSize = 512;
    std::size_t hop = 128;
    std::size_t bins = 257;
    std::size_t samplesSeen = 0;
    std::size_t inputWrite = 0;
    std::size_t outputRead = 0;
    std::size_t outputWrite = 0;
    std::size_t queued = 0;
    bool noiseInitialized = false;
    bool streaming = false;
    std::size_t noiseFrames = 0;

    FftPlan fftPlan;
    std::vector<float> window;
    std::vector<std::vector<float>> input;
    std::vector<std::vector<float>> outputQueue;
    std::vector<std::vector<std::complex<float>>> spectra;
    std::vector<std::vector<std::complex<float>>> work;
    std::vector<double> noiseMagnitude;
    std::vector<double> gain;
    std::vector<double> averageMagnitude;
};

SpectralNoiseSuppressor::SpectralNoiseSuppressor()
    : impl_(new Impl) {
}

SpectralNoiseSuppressor::~SpectralNoiseSuppressor() {
    delete impl_;
}

void SpectralNoiseSuppressor::prepare(double sampleRate, std::size_t channels,
                                      std::size_t fftSize, std::size_t hopSize) {
    if (!impl_)
        impl_ = new Impl;
    impl_->sampleRate = sampleRate;
    impl_->channels = std::max<std::size_t>(1, std::min(channels, kMaxEffectChannels));
    impl_->fftSize = std::max<std::size_t>(128, fftSize);
    impl_->hop = std::max<std::size_t>(1, std::min(hopSize, impl_->fftSize / 2));
    impl_->bins = impl_->fftSize / 2 + 1;
    impl_->window.resize(impl_->fftSize);
    for (std::size_t i = 0; i < impl_->fftSize; ++i) {
        impl_->window[i] = static_cast<float>(
            0.5 - 0.5 * std::cos(2.0 * kPi * static_cast<double>(i)
                                 / static_cast<double>(impl_->fftSize)));
    }
    prepareFft(impl_->fftPlan, static_cast<int>(impl_->fftSize));
    impl_->input.assign(impl_->channels, std::vector<float>(impl_->fftSize, 0.0F));
    impl_->outputQueue.assign(impl_->channels,
                              std::vector<float>(impl_->fftSize * 4, 0.0F));
    impl_->spectra.assign(impl_->channels,
                          std::vector<std::complex<float>>(impl_->fftSize));
    impl_->work.assign(impl_->channels,
                       std::vector<std::complex<float>>(impl_->fftSize));
    impl_->noiseMagnitude.assign(impl_->bins, 0.0);
    impl_->gain.assign(impl_->bins, 1.0);
    impl_->averageMagnitude.assign(impl_->bins, 0.0);
    reset();
}

void SpectralNoiseSuppressor::reset() noexcept {
    if (!impl_)
        return;
    impl_->samplesSeen = 0;
    impl_->inputWrite = 0;
    impl_->outputRead = 0;
    impl_->outputWrite = 0;
    impl_->queued = 0;
    impl_->noiseInitialized = false;
    impl_->streaming = false;
    impl_->noiseFrames = 0;
    for (auto& channel : impl_->input)
        std::fill(channel.begin(), channel.end(), 0.0F);
    for (auto& channel : impl_->outputQueue)
        std::fill(channel.begin(), channel.end(), 0.0F);
    std::fill(impl_->noiseMagnitude.begin(), impl_->noiseMagnitude.end(), 0.0);
    std::fill(impl_->gain.begin(), impl_->gain.end(), 1.0);
}

void SpectralNoiseSuppressor::setConfig(const NoiseSuppressorConfig& config) noexcept {
    config_ = config;
    config_.reductionDb = std::clamp(std::isfinite(config_.reductionDb) ? config_.reductionDb : 18.0,
                                     0.0, 60.0);
    config_.thresholdDb = std::clamp(std::isfinite(config_.thresholdDb) ? config_.thresholdDb : -45.0,
                                     -90.0, 0.0);
    config_.attackMs = std::clamp(std::isfinite(config_.attackMs) ? config_.attackMs : 5.0,
                                  0.01, 5000.0);
    config_.releaseMs = std::clamp(std::isfinite(config_.releaseMs) ? config_.releaseMs : 100.0,
                                   0.01, 5000.0);
}

std::size_t SpectralNoiseSuppressor::latencyFrames() const noexcept {
    return impl_ ? impl_->fftSize : 0;
}

void SpectralNoiseSuppressor::processBlock(float* const* channelData,
                                           std::size_t channels,
                                           std::size_t frames) noexcept {
    if (!impl_ || !channelData || channels == 0 || frames == 0)
        return;
    channels = std::min(channels, impl_->channels);
    const std::size_t n = impl_->fftSize;
    const std::size_t hop = impl_->hop;
    const std::size_t bins = impl_->bins;
    const std::size_t queueSize = impl_->outputQueue.front().size();
    const double attack = timeCoefficient(config_.attackMs, impl_->sampleRate);
    const double release = timeCoefficient(config_.releaseMs, impl_->sampleRate);
    const double reduction = dbToGain(-config_.reductionDb);
    const double thresholdScale = std::clamp(
        std::pow(10.0, (config_.thresholdDb + 45.0) / 20.0), 0.25, 4.0);

    for (std::size_t frame = 0; frame < frames; ++frame) {
        for (std::size_t channel = 0; channel < channels; ++channel) {
            if (channelData[channel])
                impl_->input[channel][impl_->inputWrite] = channelData[channel][frame];
        }
        impl_->inputWrite = (impl_->inputWrite + 1) % n;
        ++impl_->samplesSeen;

        const bool processFrame = impl_->samplesSeen >= n
                                  && ((impl_->samplesSeen - n) % hop == 0);
        if (processFrame) {
            std::fill(impl_->averageMagnitude.begin(), impl_->averageMagnitude.end(), 0.0);
            for (std::size_t channel = 0; channel < channels; ++channel) {
                for (std::size_t i = 0; i < n; ++i) {
                    const std::size_t index = (impl_->inputWrite + i) % n;
                    impl_->work[channel][i] = std::complex<float>(
                        impl_->input[channel][index] * impl_->window[i], 0.0F);
                }
                fft(impl_->work[channel], impl_->fftPlan, false);
                impl_->spectra[channel] = impl_->work[channel];
            }
            for (std::size_t bin = 0; bin < bins; ++bin) {
                double average = 0.0;
                for (std::size_t channel = 0; channel < channels; ++channel)
                    average += std::abs(impl_->spectra[channel][bin]);
                average /= std::max<std::size_t>(1, channels);
                impl_->averageMagnitude[bin] = average;
            }
            if (!impl_->noiseInitialized) {
                impl_->noiseMagnitude = impl_->averageMagnitude;
                impl_->noiseInitialized = true;
                impl_->noiseFrames = 1;
            } else {
                ++impl_->noiseFrames;
            }
            for (std::size_t bin = 0; bin < bins; ++bin) {
                const double average = impl_->averageMagnitude[bin];
                double noise = std::max(1.0e-12, impl_->noiseMagnitude[bin]);
                const double ratio = average / noise;
                // Adapt only bins that look like the existing noise floor.
                if (ratio < 1.5 && impl_->noiseFrames > 4) {
                    noise = noise * 0.98 + average * 0.02;
                    impl_->noiseMagnitude[bin] = noise;
                }
                const double snr = average / noise;
                const double gate = std::clamp((snr - 1.0) * 0.5, 0.0, 1.0);
                const double target = ratio < 2.0 * thresholdScale
                                          ? reduction + (1.0 - reduction) * gate
                                          : 1.0;
                const double coefficient = target < impl_->gain[bin] ? attack : release;
                impl_->gain[bin] = coefficient * impl_->gain[bin]
                                   + (1.0 - coefficient) * target;
            }
            for (std::size_t channel = 0; channel < channels; ++channel) {
                for (std::size_t bin = 0; bin < bins; ++bin) {
                    const float gain = static_cast<float>(impl_->gain[bin]);
                    impl_->spectra[channel][bin] *= gain;
                    if (bin > 0 && bin < bins - 1) {
                        // Preserve Hermitian symmetry for a real IFFT.
                        impl_->spectra[channel][n - bin] = std::conj(impl_->spectra[channel][bin]);
                    }
                }
                fft(impl_->spectra[channel], impl_->fftPlan, true);
                for (std::size_t i = 0; i < n; ++i) {
                    const std::size_t index = (impl_->outputWrite + i) % queueSize;
                    impl_->outputQueue[channel][index] +=
                        impl_->spectra[channel][i].real() * impl_->window[i] / 1.5F;
                }
            }
            impl_->outputWrite = (impl_->outputWrite + hop) % queueSize;
            impl_->streaming = true;
        }

        for (std::size_t channel = 0; channel < channels; ++channel) {
            float output = 0.0F;
            if (impl_->streaming) {
                output = impl_->outputQueue[channel][impl_->outputRead];
                impl_->outputQueue[channel][impl_->outputRead] = 0.0F;
            }
            if (channelData[channel])
                channelData[channel][frame] = flush(output);
        }
        if (impl_->streaming)
            impl_->outputRead = (impl_->outputRead + 1) % queueSize;
    }
}

void Dynamics::prepare(double sampleRate, std::size_t channels) {
    sampleRate_ = sampleRate;
    channels = std::max<std::size_t>(1, std::min(channels, kMaxEffectChannels));
    envelope_.assign(channels, 0.0);
    gain_.assign(channels, 1.0);
    gainReduction_.assign(channels, 0.0);
    detector_.resize(channels);
    for (auto& filter : detector_) {
        filter.prepare(1);
        const FilterSpec spec{FilterType::HighPass, 6000.0, 0.0, 0.7071};
        filter.setCoefficients(designFilter(spec, sampleRate).coefficients);
    }
}

void Dynamics::reset() noexcept {
    std::fill(envelope_.begin(), envelope_.end(), 0.0);
    std::fill(gain_.begin(), gain_.end(), 1.0);
    std::fill(gainReduction_.begin(), gainReduction_.end(), 0.0);
    for (auto& filter : detector_)
        filter.reset();
}

void Dynamics::setPreparedConfig(const DynamicsConfig& config,
                                 const Coefficients& detectorCoefficients) noexcept {
    config_ = config;
    config_.ratio = std::clamp(std::isfinite(config_.ratio) ? config_.ratio : 1.0, 1.0, 100.0);
    config_.mix = std::clamp(std::isfinite(config_.mix) ? config_.mix : 1.0, 0.0, 1.0);
    config_.thresholdDb = std::clamp(std::isfinite(config_.thresholdDb) ? config_.thresholdDb : -18.0,
                                    -120.0, 20.0);
    config_.attackMs = std::clamp(std::isfinite(config_.attackMs) ? config_.attackMs : 10.0,
                                 0.01, 5000.0);
    config_.releaseMs = std::clamp(std::isfinite(config_.releaseMs) ? config_.releaseMs : 120.0,
                                  0.01, 5000.0);
    config_.kneeDb = std::clamp(std::isfinite(config_.kneeDb) ? config_.kneeDb : 6.0, 0.0, 48.0);
    config_.makeupDb = std::clamp(std::isfinite(config_.makeupDb) ? config_.makeupDb : 0.0,
                                 -24.0, 48.0);
    config_.detectionHz = std::clamp(std::isfinite(config_.detectionHz) ? config_.detectionHz : 6000.0,
                                    20.0, std::max(20.0, sampleRate_ * 0.49));
    for (auto& filter : detector_)
        filter.setCoefficients(detectorCoefficients);
}

void Dynamics::setConfig(const DynamicsConfig& config) noexcept {
    const double detectionHz = std::clamp(std::isfinite(config.detectionHz) ? config.detectionHz
                                                                            : 6000.0,
                                          20.0, std::max(20.0, sampleRate_ * 0.49));
    const FilterSpec spec{FilterType::HighPass, detectionHz, 0.0, 0.7071};
    setPreparedConfig(config, designFilter(spec, sampleRate_).coefficients);
}

double Dynamics::gainReductionDb(std::size_t channel) const noexcept {
    return channel < gainReduction_.size() ? gainReduction_[channel] : 0.0;
}

void Dynamics::processBlock(float* const* channelData, std::size_t channels,
                            std::size_t frames) noexcept {
    if (!channelData || channels == 0 || frames == 0)
        return;
    channels = std::min(channels, envelope_.size());
    const double attack = timeCoefficient(config_.attackMs, sampleRate_);
    const double release = timeCoefficient(config_.releaseMs, sampleRate_);
    const double ratio = std::max(1.0, config_.ratio);
    const double threshold = config_.thresholdDb;
    const double knee = std::max(0.0, config_.kneeDb);
    const double makeup = dbToGain(config_.makeupDb);
    const double mix = std::clamp(config_.mix, 0.0, 1.0);

    for (std::size_t frame = 0; frame < frames; ++frame) {
        // One detector drives all channels, preserving the stereo image.
        double detectorSample = 0.0;
        for (std::size_t channel = 0; channel < channels; ++channel) {
            if (!channelData[channel])
                continue;
            double sample = channelData[channel][frame];
            if (config_.mode == DynamicsMode::DeEsser && channel < detector_.size())
                sample = detector_[channel].processSample(0, static_cast<float>(sample));
            detectorSample = std::max(detectorSample, std::fabs(sample));
        }
        const double levelDb = gainToDb(detectorSample);
        double targetGain = 1.0;
        if (config_.mode == DynamicsMode::Compressor || config_.mode == DynamicsMode::DeEsser) {
            if (levelDb > threshold + knee * 0.5) {
                const double over = levelDb - threshold;
                const double reduction = over * (1.0 - 1.0 / ratio);
                targetGain = dbToGain(-std::max(0.0, reduction));
            } else if (knee > 0.0 && levelDb > threshold - knee * 0.5) {
                const double x = levelDb - threshold + knee * 0.5;
                const double reduction = (1.0 - 1.0 / ratio) * x * x / (2.0 * knee);
                targetGain = dbToGain(-std::max(0.0, reduction));
            }
        } else if (config_.mode == DynamicsMode::Expander) {
            if (levelDb < threshold) {
                const double under = threshold - levelDb;
                targetGain = dbToGain(-under * (ratio - 1.0));
            }
        } else if (config_.mode == DynamicsMode::Gate) {
            if (levelDb < threshold)
                targetGain = 0.0;
        }
        targetGain = std::clamp(targetGain, 0.0, 1.0);
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const double coefficient = targetGain < gain_[channel] ? attack : release;
            gain_[channel] = coefficient * gain_[channel]
                             + (1.0 - coefficient) * targetGain;
            gainReduction_[channel] = -gainToDb(gain_[channel]);
            if (!channelData[channel])
                continue;
            const double dry = channelData[channel][frame];
            channelData[channel][frame] = flush(static_cast<float>(
                dry * (1.0 - mix + mix * gain_[channel] * makeup)));
        }
    }
}

void LookAheadLimiter::prepare(double sampleRate, std::size_t channels,
                               double maxLookaheadMs) {
    sampleRate_ = sampleRate;
    channels = std::max<std::size_t>(1, std::min(channels, kMaxEffectChannels));
    const std::size_t maxFrames = static_cast<std::size_t>(
        std::ceil(std::max(0.1, maxLookaheadMs) * 0.001 * sampleRate));
    delay_.assign(channels, std::vector<float>(std::max<std::size_t>(1, maxFrames), 0.0F));
    gain_.assign(channels, 1.0);
    gainReduction_.assign(channels, 0.0);
    setConfig(config_);
}

void LookAheadLimiter::reset() noexcept {
    for (auto& line : delay_)
        std::fill(line.begin(), line.end(), 0.0F);
    write_ = 0;
    std::fill(gain_.begin(), gain_.end(), 1.0);
    std::fill(gainReduction_.begin(), gainReduction_.end(), 0.0);
}

void LookAheadLimiter::setConfig(const LimiterConfig& config) noexcept {
    config_ = config;
    config_.ceilingDb = std::clamp(std::isfinite(config_.ceilingDb) ? config_.ceilingDb : -1.0,
                                  -60.0, 0.0);
    config_.attackMs = std::clamp(std::isfinite(config_.attackMs) ? config_.attackMs : 1.0,
                                 0.01, 1000.0);
    config_.releaseMs = std::clamp(std::isfinite(config_.releaseMs) ? config_.releaseMs : 100.0,
                                  0.01, 5000.0);
    config_.lookaheadMs = std::clamp(std::isfinite(config_.lookaheadMs) ? config_.lookaheadMs : 5.0,
                                    0.0, 50.0);
    const std::size_t maxFrames = delay_.empty() ? 1 : delay_.front().size();
    lookaheadFrames_ = std::min<std::size_t>(
        maxFrames - 1,
        static_cast<std::size_t>(std::llround(config_.lookaheadMs * 0.001 * sampleRate_)));
}

double LookAheadLimiter::gainReductionDb(std::size_t channel) const noexcept {
    return channel < gainReduction_.size() ? gainReduction_[channel] : 0.0;
}

void LookAheadLimiter::processBlock(float* const* channelData, std::size_t channels,
                                    std::size_t frames) noexcept {
    if (!channelData || channels == 0 || frames == 0 || delay_.empty())
        return;
    channels = std::min(channels, delay_.size());
    if (!config_.enabled) {
        return;
    }
    const double ceiling = dbToGain(std::min(0.0, config_.ceilingDb));
    const double attack = timeCoefficient(config_.attackMs, sampleRate_);
    const double release = timeCoefficient(config_.releaseMs, sampleRate_);
    const std::size_t delayFrames = std::min(lookaheadFrames_, delay_.front().size() - 1);
    const std::size_t size = delay_.front().size();

    for (std::size_t frame = 0; frame < frames; ++frame) {
        double peak = 0.0;
        for (std::size_t channel = 0; channel < channels; ++channel) {
            if (!channelData[channel])
                continue;
            const double input = channelData[channel][frame];
            delay_[channel][write_] = static_cast<float>(input);
            peak = std::max(peak, std::fabs(input));
        }
        const double target = peak > ceiling && peak > 0.0
                                  ? std::clamp(ceiling / peak, 0.0, 1.0)
                                  : 1.0;
        const std::size_t read = (write_ + size - delayFrames) % size;
        for (std::size_t channel = 0; channel < channels; ++channel) {
            const double coefficient = target < gain_[channel] ? attack : release;
            gain_[channel] = coefficient * gain_[channel]
                             + (1.0 - coefficient) * target;
            gainReduction_[channel] = -gainToDb(gain_[channel]);
            if (!channelData[channel])
                continue;
            const float limited = static_cast<float>(std::clamp(
                static_cast<double>(delay_[channel][read]) * gain_[channel],
                -ceiling, ceiling));
            channelData[channel][frame] = flush(limited);
        }
        write_ = (write_ + 1) % size;
    }
}

void ChannelProcessor::prepare(double sampleRate, std::size_t channels,
                               double maxDelayMs) {
    sampleRate_ = sampleRate;
    channels = std::max<std::size_t>(1, std::min(channels, kMaxEffectChannels));
    maxDelayFrames_ = static_cast<std::size_t>(
        std::ceil(std::max(0.0, maxDelayMs) * 0.001 * sampleRate));
    delay_.assign(channels, std::vector<float>(std::max<std::size_t>(1, maxDelayFrames_ + 1), 0.0F));
    write_ = 0;
}

void ChannelProcessor::reset() noexcept {
    for (auto& line : delay_)
        std::fill(line.begin(), line.end(), 0.0F);
    write_ = 0;
}

void ChannelProcessor::setConfig(const ChannelConfig& config) noexcept {
    config_ = config;
    config_.balance = std::clamp(std::isfinite(config_.balance) ? config_.balance : 0.0, -1.0, 1.0);
    for (std::size_t channel = 0; channel < kMaxEffectChannels; ++channel) {
        config_.gainDb[channel] = std::clamp(std::isfinite(config_.gainDb[channel])
                                                 ? config_.gainDb[channel]
                                                 : 0.0,
                                             -60.0, 60.0);
        config_.delayMs[channel] = std::clamp(std::isfinite(config_.delayMs[channel])
                                                  ? config_.delayMs[channel]
                                                  : 0.0,
                                              0.0, 250.0);
        for (std::size_t column = 0; column < kMaxEffectChannels; ++column) {
            double& value = config_.matrix[channel][column];
            value = std::clamp(std::isfinite(value) ? value : 0.0, -4.0, 4.0);
        }
    }
}

void ChannelProcessor::processBlock(float* const* channelData, std::size_t channels,
                                    std::size_t frames) noexcept {
    if (!channelData || channels == 0 || frames == 0 || delay_.empty())
        return;
    channels = std::min({channels, delay_.size(), static_cast<std::size_t>(kMaxEffectChannels)});
    bool hasMatrix = false;
    for (std::size_t row = 0; row < channels && !hasMatrix; ++row)
        for (std::size_t column = 0; column < channels; ++column)
            if (config_.matrix[row][column] != 0.0)
                hasMatrix = true;

    for (std::size_t frame = 0; frame < frames; ++frame) {
        double input[kMaxEffectChannels] = {};
        double output[kMaxEffectChannels] = {};
        for (std::size_t channel = 0; channel < channels; ++channel) {
            if (!channelData[channel])
                continue;
            input[channel] = channelData[channel][frame];
            delay_[channel][write_] = static_cast<float>(input[channel]);
        }
        for (std::size_t channel = 0; channel < channels; ++channel) {
            std::size_t source = channel;
            if (config_.swapLeftRight && channels >= 2) {
                if (channel == 0)
                    source = 1;
                else if (channel == 1)
                    source = 0;
            }
            const double delayFrames = std::clamp(
                config_.delayMs[channel] * 0.001 * sampleRate_, 0.0,
                static_cast<double>(maxDelayFrames_));
            const std::size_t whole = static_cast<std::size_t>(delayFrames);
            const double fraction = delayFrames - whole;
            const std::size_t size = delay_.front().size();
            const std::size_t readA = (write_ + size - whole) % size;
            const std::size_t readB = (write_ + size - whole - 1) % size;
            output[channel] = delay_[source][readA] * (1.0 - fraction)
                              + delay_[source][readB] * fraction;
        }
        for (std::size_t row = 0; row < channels; ++row) {
            double mixed = output[row];
            if (hasMatrix) {
                mixed = 0.0;
                for (std::size_t column = 0; column < channels; ++column)
                    mixed += config_.matrix[row][column] * output[column];
            }
            if (config_.invert[row])
                mixed = -mixed;
            mixed *= dbToGain(config_.gainDb[row]);
            if (channels >= 2 && config_.balance != 0.0) {
                if (row == 0)
                    mixed *= std::min(1.0, 1.0 - config_.balance);
                else if (row == 1)
                    mixed *= std::min(1.0, 1.0 + config_.balance);
            }
            if (channelData[row])
                channelData[row][frame] = flush(static_cast<float>(mixed));
        }
        write_ = (write_ + 1) % delay_.front().size();
    }
}

void StereoProcessor::prepare(double sampleRate, std::size_t channels) {
    sampleRate_ = sampleRate;
    channels = std::max<std::size_t>(1, std::min(channels, kMaxEffectChannels));
    bass_.resize(channels);
    treble_.resize(channels);
    loudnessLow_.resize(channels);
    loudnessHigh_.resize(channels);
    for (auto& filter : bass_) filter.prepare(1);
    for (auto& filter : treble_) filter.prepare(1);
    for (auto& filter : loudnessLow_) filter.prepare(1);
    for (auto& filter : loudnessHigh_) filter.prepare(1);
    crossfeedDelay_.assign(channels,
        std::vector<float>(std::max<std::size_t>(1,
            static_cast<std::size_t>(std::ceil(sampleRate * 0.02))), 0.0F));
    crossfeedWrite_ = 0;
    setConfig(config_);
}

void StereoProcessor::reset() noexcept {
    for (auto& filter : bass_) filter.reset();
    for (auto& filter : treble_) filter.reset();
    for (auto& filter : loudnessLow_) filter.reset();
    for (auto& filter : loudnessHigh_) filter.reset();
    for (auto& line : crossfeedDelay_)
        std::fill(line.begin(), line.end(), 0.0F);
    crossfeedWrite_ = 0;
}

void StereoProcessor::setPreparedConfig(const StereoConfig& config,
                                        const Coefficients& bassCoefficients,
                                        const Coefficients& trebleCoefficients,
                                        const Coefficients& loudnessLowCoefficients,
                                        const Coefficients& loudnessHighCoefficients) noexcept {
    config_ = config;
    config_.width = std::clamp(std::isfinite(config_.width) ? config_.width : 1.0, 0.0, 2.0);
    config_.crossfeed = std::clamp(std::isfinite(config_.crossfeed) ? config_.crossfeed : 0.0,
                                  0.0, 1.0);
    config_.crossfeedDelayMs = std::clamp(std::isfinite(config_.crossfeedDelayMs)
                                              ? config_.crossfeedDelayMs
                                              : 0.35,
                                          0.0, 20.0);
    config_.bassDb = std::clamp(std::isfinite(config_.bassDb) ? config_.bassDb : 0.0,
                                -24.0, 24.0);
    config_.trebleDb = std::clamp(std::isfinite(config_.trebleDb) ? config_.trebleDb : 0.0,
                                  -24.0, 24.0);
    config_.loudnessDb = std::clamp(std::isfinite(config_.loudnessDb) ? config_.loudnessDb : 0.0,
                                    0.0, 24.0);
    config_.balance = std::clamp(std::isfinite(config_.balance) ? config_.balance : 0.0,
                                 -1.0, 1.0);
    for (auto& filter : bass_) filter.setCoefficients(bassCoefficients);
    for (auto& filter : treble_) filter.setCoefficients(trebleCoefficients);
    for (auto& filter : loudnessLow_) filter.setCoefficients(loudnessLowCoefficients);
    for (auto& filter : loudnessHigh_) filter.setCoefficients(loudnessHighCoefficients);
}

void StereoProcessor::setConfig(const StereoConfig& config) noexcept {
    const auto design = [this](FilterType type, double frequency, double gainDb) {
        const FilterSpec spec{type, frequency, gainDb, 0.7071};
        return designFilter(spec, sampleRate_).coefficients;
    };
    const double amount = std::clamp(std::isfinite(config.loudnessDb) ? config.loudnessDb : 0.0,
                                     0.0, 24.0);
    setPreparedConfig(config,
                      design(FilterType::LowShelf, 160.0, config.bassDb),
                      design(FilterType::HighShelf, 5000.0, config.trebleDb),
                      design(FilterType::LowShelf, 180.0, amount * 0.65),
                      design(FilterType::HighShelf, 7000.0, amount * 0.25));
}

void StereoProcessor::processBlock(float* const* channelData, std::size_t channels,
                                   std::size_t frames) noexcept {
    if (!channelData || channels == 0 || frames == 0)
        return;
    channels = std::min({channels, bass_.size(), static_cast<std::size_t>(kMaxEffectChannels)});
    const std::size_t delaySize = crossfeedDelay_.empty()
                                      ? 1
                                      : crossfeedDelay_.front().size();
    const std::size_t crossDelay = std::min(
        delaySize - 1,
        static_cast<std::size_t>(std::llround(
            std::clamp(config_.crossfeedDelayMs, 0.0, 20.0) * 0.001 * sampleRate_)));
    const double width = std::clamp(config_.width, 0.0, 2.0);
    const double crossfeed = std::clamp(config_.crossfeed, 0.0, 1.0);
    const double balance = std::clamp(config_.balance, -1.0, 1.0);

    for (std::size_t frame = 0; frame < frames; ++frame) {
        double left = channelData[0] ? channelData[0][frame] : 0.0;
        double right = channels > 1 && channelData[1] ? channelData[1][frame] : left;
        const double mid = (left + right) * 0.5;
        const double side = (left - right) * 0.5 * width;
        left = mid + side;
        right = mid - side;

        if (crossfeed > 0.0 && channels > 1) {
            crossfeedDelay_[0][crossfeedWrite_] = static_cast<float>(left);
            crossfeedDelay_[1][crossfeedWrite_] = static_cast<float>(right);
            const std::size_t read = (crossfeedWrite_ + delaySize - crossDelay) % delaySize;
            const double delayedLeft = crossfeedDelay_[0][read];
            const double delayedRight = crossfeedDelay_[1][read];
            left = left * (1.0 - crossfeed * 0.5) + delayedRight * crossfeed * 0.5;
            right = right * (1.0 - crossfeed * 0.5) + delayedLeft * crossfeed * 0.5;
            crossfeedWrite_ = (crossfeedWrite_ + 1) % delaySize;
        }

        if (balance != 0.0) {
            left *= std::min(1.0, 1.0 - balance);
            right *= std::min(1.0, 1.0 + balance);
        }

        double samples[kMaxEffectChannels] = {};
        samples[0] = left;
        if (channels > 1)
            samples[1] = right;
        for (std::size_t channel = 2; channel < channels; ++channel)
            samples[channel] = channelData[channel] ? channelData[channel][frame] : 0.0;
        for (std::size_t channel = 0; channel < channels; ++channel) {
            double sample = samples[channel];
            if (channel < bass_.size()) {
                sample = bass_[channel].processSample(0, static_cast<float>(sample));
                sample = treble_[channel].processSample(0, static_cast<float>(sample));
                sample = loudnessLow_[channel].processSample(0, static_cast<float>(sample));
                sample = loudnessHigh_[channel].processSample(0, static_cast<float>(sample));
            }
            if (channelData[channel])
                channelData[channel][frame] = flush(static_cast<float>(sample));
        }
    }
}

Convolver::Convolver()
    : impl_(new Impl) {
}

Convolver::~Convolver() {
    delete impl_;
}

void Convolver::prepare(double sampleRate, std::size_t channels, std::size_t partitionSize,
                        std::size_t maxImpulseFrames) {
    if (!impl_)
        impl_ = new Impl;
    impl_->sampleRate = sampleRate;
    impl_->channels = std::max<std::size_t>(1, std::min(channels, kMaxEffectChannels));
    impl_->partitionSize = std::max<std::size_t>(16, partitionSize);
    impl_->fftSize = impl_->partitionSize * 2;
    impl_->maxPartitions = std::max<std::size_t>(
        1, (maxImpulseFrames + impl_->partitionSize - 1) / impl_->partitionSize);
    prepareFft(impl_->fftPlan, static_cast<int>(impl_->fftSize));
    const std::size_t partitions = impl_->maxPartitions;
    const std::size_t bins = impl_->fftSize;
    impl_->impulse.assign(impl_->channels,
        std::vector<std::vector<std::complex<float>>>(partitions,
            std::vector<std::complex<float>>(bins)));
    impl_->fdl.assign(impl_->channels,
        std::vector<std::vector<std::complex<float>>>(partitions,
            std::vector<std::complex<float>>(bins)));
    impl_->spectrum.assign(impl_->channels,
        std::vector<std::complex<float>>(bins));
    impl_->sum.assign(impl_->channels, std::vector<std::complex<float>>(bins));
    impl_->time.assign(impl_->channels, std::vector<float>(impl_->fftSize, 0.0F));
    impl_->output.assign(impl_->channels, std::vector<float>(impl_->partitionSize, 0.0F));
    impl_->partitions = 0;
    reset();
}

void Convolver::reset() noexcept {
    if (!impl_)
        return;
    impl_->hop = 0;
    impl_->outputIndex = 0;
    impl_->fdlPosition = 0;
    impl_->outputValid = false;
    for (auto& channel : impl_->time)
        std::fill(channel.begin(), channel.end(), 0.0F);
    for (auto& channel : impl_->output)
        std::fill(channel.begin(), channel.end(), 0.0F);
    for (auto& channel : impl_->fdl)
        for (auto& partition : channel)
            std::fill(partition.begin(), partition.end(), std::complex<float>(0.0F, 0.0F));
}

void Convolver::clearImpulseResponse() noexcept {
    if (!impl_)
        return;
    impl_->partitions = 0;
    reset();
}

bool Convolver::setImpulseResponse(const float* const* impulse, std::size_t channels,
                                   std::size_t frames, double impulseRate,
                                   std::string* error) {
    if (!impl_)
        return false;
    if (!impulse || channels == 0 || frames == 0 || impulseRate <= 0.0) {
        if (error)
            *error = "invalid impulse response";
        return false;
    }
    if (frames > impl_->partitionSize * impl_->maxPartitions) {
        if (error)
            *error = "impulse response exceeds the configured maximum length";
        return false;
    }
    const double ratio = impl_->sampleRate / impulseRate;
    const std::size_t resampledFrames = std::max<std::size_t>(
        1, static_cast<std::size_t>(std::ceil(frames * ratio)));
    if (resampledFrames > impl_->partitionSize * impl_->maxPartitions) {
        if (error)
            *error = "resampled impulse response is too long";
        return false;
    }
    const std::size_t partitions = (resampledFrames + impl_->partitionSize - 1)
                                   / impl_->partitionSize;
    impl_->partitions = partitions;
    std::vector<float> resampled(resampledFrames, 0.0F);
    std::vector<std::complex<float>> work(impl_->fftSize);
    for (std::size_t channel = 0; channel < impl_->channels; ++channel) {
        const std::size_t sourceChannel = channel < channels ? channel : 0;
        if (!impulse[sourceChannel]) {
            if (error)
                *error = "missing impulse response channel data";
            impl_->partitions = 0;
            return false;
        }
        for (std::size_t i = 0; i < resampledFrames; ++i) {
            const double source = static_cast<double>(i) / ratio;
            const std::size_t index = static_cast<std::size_t>(source);
            const double fraction = source - index;
            const float a = index < frames ? impulse[sourceChannel][index] : 0.0F;
            const float b = index + 1 < frames ? impulse[sourceChannel][index + 1] : 0.0F;
            resampled[i] = static_cast<float>(a * (1.0 - fraction) + b * fraction);
        }
        for (std::size_t partition = 0; partition < partitions; ++partition) {
            std::fill(work.begin(), work.end(), std::complex<float>(0.0F, 0.0F));
            const std::size_t offset = partition * impl_->partitionSize;
            const std::size_t count = std::min(impl_->partitionSize,
                                               resampledFrames - offset);
            for (std::size_t i = 0; i < count; ++i)
                work[i] = std::complex<float>(resampled[offset + i], 0.0F);
            fft(work, impl_->fftPlan, false);
            impl_->impulse[channel][partition] = work;
        }
    }
    reset();
    return true;
}

bool Convolver::hasImpulseResponse() const noexcept {
    return impl_ && impl_->partitions > 0;
}

std::size_t Convolver::latencyFrames() const noexcept {
    return impl_ ? impl_->partitionSize : 0;
}

void Convolver::processBlock(float* const* channelData, std::size_t channels,
                             std::size_t frames) noexcept {
    if (!impl_ || !channelData || channels == 0 || frames == 0)
        return;
    channels = std::min(channels, impl_->channels);
    if (impl_->partitions == 0) {
        return;
    }
    const std::size_t p = impl_->partitionSize;
    const std::size_t n = impl_->fftSize;
    const std::size_t partitions = impl_->partitions;

    for (std::size_t frame = 0; frame < frames; ++frame) {
        for (std::size_t channel = 0; channel < channels; ++channel) {
            impl_->time[channel][p + impl_->hop] =
                channelData[channel] ? channelData[channel][frame] : 0.0F;
        }
        if (impl_->hop + 1 == p) {
            for (std::size_t channel = 0; channel < channels; ++channel) {
                auto &spectrum = impl_->spectrum[channel];
                for (std::size_t i = 0; i < n; ++i)
                    spectrum[i] = std::complex<float>(impl_->time[channel][i], 0.0F);
                fft(spectrum, impl_->fftPlan, false);
                impl_->fdl[channel][impl_->fdlPosition] = impl_->spectrum[channel];
                std::fill(impl_->sum[channel].begin(), impl_->sum[channel].end(),
                          std::complex<float>(0.0F, 0.0F));
                for (std::size_t partition = 0; partition < partitions; ++partition) {
                    const std::size_t index = (impl_->fdlPosition + partitions - partition)
                                              % partitions;
                    const auto& ir = impl_->impulse[channel][partition];
                    const auto& spectrum = impl_->fdl[channel][index];
                    for (std::size_t bin = 0; bin < n; ++bin)
                        impl_->sum[channel][bin] += spectrum[bin] * ir[bin];
                }
                fft(impl_->sum[channel], impl_->fftPlan, true);
                for (std::size_t i = 0; i < p; ++i)
                    impl_->output[channel][i] = impl_->sum[channel][p + i].real();
                std::memmove(impl_->time[channel].data(),
                             impl_->time[channel].data() + p,
                             p * sizeof(float));
                std::fill(impl_->time[channel].begin() + p,
                          impl_->time[channel].end(), 0.0F);
            }
            impl_->fdlPosition = (impl_->fdlPosition + 1) % partitions;
            impl_->outputIndex = 0;
            impl_->outputValid = true;
            impl_->hop = 0;
        } else {
            ++impl_->hop;
        }

        for (std::size_t channel = 0; channel < channels; ++channel) {
            if (!channelData[channel])
                continue;
            channelData[channel][frame] = impl_->outputValid
                ? flush(impl_->output[channel][impl_->outputIndex])
                : 0.0F;
        }
        if (impl_->outputValid)
            ++impl_->outputIndex;
    }
}

} // namespace peacepipe::dsp
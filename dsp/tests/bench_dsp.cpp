#include <peacepipe/dsp.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <vector>

namespace {
std::atomic<std::size_t> allocations{0};
std::atomic<bool> counting{false};
}

void* operator new(std::size_t size) {
    if (counting.load(std::memory_order_relaxed))
        allocations.fetch_add(1, std::memory_order_relaxed);
    if (void* pointer = std::malloc(size))
        return pointer;
    throw std::bad_alloc();
}

void operator delete(void* pointer) noexcept {
    std::free(pointer);
}

void operator delete(void* pointer, std::size_t) noexcept {
    std::free(pointer);
}

int main() {
    constexpr double rate = 48000.0;
    constexpr std::size_t channels = 2;
    constexpr std::size_t block = 256;
    constexpr std::size_t seconds = 20;
    constexpr std::size_t totalFrames = static_cast<std::size_t>(rate) * seconds;

    peacepipe::dsp::Biquad eq[2][64];
    for (auto& channel : eq)
        for (auto& band : channel)
            band.prepare(1);
    for (std::size_t band = 0; band < 64; ++band) {
        const peacepipe::dsp::FilterSpec spec{
            peacepipe::dsp::FilterType::Peak,
            20.0 + band * 300.0,
            (band % 7 == 0) ? 3.0 : -0.2,
            1.41};
        const auto coefficients = peacepipe::dsp::designFilter(spec, rate).coefficients;
        for (auto& channel : eq)
            channel[band].setCoefficients(coefficients);
    }

    peacepipe::dsp::Dynamics compressor;
    compressor.prepare(rate, channels);
    peacepipe::dsp::DynamicsConfig dynamics;
    dynamics.mode = peacepipe::dsp::DynamicsMode::Compressor;
    dynamics.thresholdDb = -18.0;
    dynamics.ratio = 4.0;
    compressor.setConfig(dynamics);

    peacepipe::dsp::LookAheadLimiter limiter;
    limiter.prepare(rate, channels, 20.0);
    peacepipe::dsp::LimiterConfig limiterConfig;
    limiterConfig.ceilingDb = -1.0;
    limiter.setConfig(limiterConfig);

    peacepipe::dsp::ChannelProcessor channel;
    channel.prepare(rate, channels);
    peacepipe::dsp::ChannelConfig channelConfig;
    channelConfig.gainDb[0] = -0.5;
    channelConfig.gainDb[1] = 0.5;
    channel.setConfig(channelConfig);

    peacepipe::dsp::StereoProcessor stereo;
    stereo.prepare(rate, channels);
    peacepipe::dsp::StereoConfig stereoConfig;
    stereoConfig.width = 1.1;
    stereoConfig.crossfeed = 0.1;
    stereo.setConfig(stereoConfig);

    peacepipe::dsp::SpectralNoiseSuppressor noise;
    noise.prepare(rate, channels);
    peacepipe::dsp::NoiseSuppressorConfig noiseConfig;
    noise.setConfig(noiseConfig);

    peacepipe::dsp::Convolver convolver;
    convolver.prepare(rate, channels, 256, 48000);
    const float tap = 1.0F;
    const float* impulse[] = {&tap, &tap};
    std::string error;
    if (!convolver.setImpulseResponse(impulse, channels, 1, rate, &error)) {
        std::fprintf(stderr, "IR setup failed: %s\n", error.c_str());
        return 1;
    }

    std::vector<float> left(block);
    std::vector<float> right(block);
    float* outputs[] = {left.data(), right.data()};
    const std::size_t blocks = totalFrames / block;
    allocations.store(0, std::memory_order_relaxed);
    counting.store(true, std::memory_order_relaxed);
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t b = 0; b < blocks; ++b) {
        for (std::size_t i = 0; i < block; ++i) {
            const double t = static_cast<double>(b * block + i) / rate;
            left[i] = static_cast<float>(0.25 * std::sin(2.0 * 3.141592653589793 * 997.0 * t));
            right[i] = static_cast<float>(0.25 * std::sin(2.0 * 3.141592653589793 * 997.0 * t + 0.1));
        }
        for (std::size_t band = 0; band < 64; ++band) {
            for (std::size_t i = 0; i < block; ++i) {
                left[i] = eq[0][band].processSample(0, left[i]);
                right[i] = eq[1][band].processSample(0, right[i]);
            }
        }
        compressor.processBlock(outputs, channels, block);
        limiter.processBlock(outputs, channels, block);
        channel.processBlock(outputs, channels, block);
        stereo.processBlock(outputs, channels, block);
        noise.processBlock(outputs, channels, block);
        convolver.processBlock(outputs, channels, block);
    }
    const auto end = std::chrono::steady_clock::now();
    counting.store(false, std::memory_order_relaxed);

    const double elapsed = std::chrono::duration<double>(end - start).count();
    const double audioSeconds = static_cast<double>(blocks * block) / rate;
    const double cpuPercent = elapsed / audioSeconds * 100.0;
    std::printf("DSP benchmark: %.1f audio seconds in %.3f s, %.3f%% of one core, %.1f ns/frame, allocations=%zu\n",
                audioSeconds, elapsed, cpuPercent,
                elapsed * 1.0e9 / static_cast<double>(blocks * block),
                allocations.load(std::memory_order_relaxed));
    if (allocations.load(std::memory_order_relaxed) != 0) {
        std::fprintf(stderr, "audio-thread path allocated memory\n");
        return 2;
    }
    return 0;
}
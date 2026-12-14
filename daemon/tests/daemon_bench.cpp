#include "dsp_engine.h"

#include <algorithm>
#include <execinfo.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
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

namespace {
double elapsedSeconds(std::chrono::steady_clock::time_point start,
                       std::chrono::steady_clock::time_point end) {
    return std::chrono::duration<double>(end - start).count();
}
}

int main() {
    using namespace peacepipe;
    constexpr double rate = 48000.0;
    constexpr int channels = 2;
    constexpr std::size_t seconds = 10;

    EqState state = EqState::flat(64);
    state.enabled = true;
    state.ensureEqEffect();
    state.effects.append(Effect::create(QStringLiteral("limiter")));
    state.effects.append(Effect::create(QStringLiteral("compressor")));
    state.effects.append(Effect::create(QStringLiteral("channel")));
    state.effects.append(Effect::create(QStringLiteral("stereo")));
    state.effects.append(Effect::create(QStringLiteral("noiseSuppression")));
    state.effects.append(Effect::create(QStringLiteral("convolution")));
    for (int i = 0; i < state.bands.size(); ++i) {
        state.bands[i].gainDb = (i % 5 == 0) ? 2.0 : -0.1;
        state.bands[i].frequencyHz = 20.0 + i * 300.0;
    }

    DspEngine engine(channels, QStringLiteral("peacepipe.bench"));
    engine.setEqState(state);
    engine.setMeteringActive(true);
    const float tap = 1.0F;
    const float* impulse[] = {&tap, &tap};
    QString error;
    if (!engine.setConvolutionImpulse(5, impulse, channels, 1, rate, &error)) {
        std::fprintf(stderr, "IR setup failed: %s\n", qPrintable(error));
        return 1;
    }

    const std::vector<std::size_t> blockSizes{64, 256, 1024};
    std::vector<float> source(48000 * 2);
    for (std::size_t i = 0; i < source.size(); ++i) {
        const double t = static_cast<double>(i) / rate;
        source[i] = static_cast<float>(0.25 * std::sin(2.0 * 3.141592653589793 * 997.0 * t));
    }

    std::size_t totalFrames = 0;
    std::vector<float> left(1024);
    std::vector<float> right(1024);
    allocations.store(0, std::memory_order_relaxed);
    counting.store(true, std::memory_order_relaxed);
    const auto start = std::chrono::steady_clock::now();
    for (const std::size_t block : blockSizes) {
        float* outputs[] = {left.data(), right.data()};
        const std::size_t blocks = (static_cast<std::size_t>(rate) * seconds) / block / blockSizes.size();
        for (std::size_t b = 0; b < blocks; ++b) {
            std::memcpy(left.data(), source.data() + (b * block) % (source.size() - block),
                        block * sizeof(float));
            std::memcpy(right.data(), source.data() + (b * block) % (source.size() - block),
                        block * sizeof(float));
            engine.processBlockForBenchmark(outputs, channels, static_cast<uint32_t>(block));
            totalFrames += block;
        }
    }
    const auto end = std::chrono::steady_clock::now();
    counting.store(false, std::memory_order_relaxed);
    const std::size_t audioAllocations = allocations.load(std::memory_order_relaxed);
    const double audioSeconds = static_cast<double>(totalFrames) / rate;
    const double cpuPercent = elapsedSeconds(start, end) / audioSeconds * 100.0;

    // Exercise the control-to-RT handoff separately. The audio callback path
    // above must remain allocation-free; control setup may allocate.
    const auto updateStart = std::chrono::steady_clock::now();
    for (int i = 0; i < 200; ++i) {
        EqState changed = state;
        changed.bands[0].gainDb = (i % 2) ? 3.0 : 0.0;
        engine.setEqState(changed);
        std::vector<float> left(256, 0.1F);
        std::vector<float> right(256, 0.1F);
        float* outputs[] = {left.data(), right.data()};
        engine.processBlockForBenchmark(outputs, channels, 256);
    }
    const double updateMs = elapsedSeconds(updateStart, std::chrono::steady_clock::now()) * 1000.0;

    std::printf("Daemon DSP benchmark: %.1f audio seconds in %.3f s, %.3f%% of one core, "
                "%.1f ns/frame, audio allocations=%zu, 200 updates=%.3f ms\n",
                audioSeconds, elapsedSeconds(start, end), cpuPercent,
                elapsedSeconds(start, end) * 1.0e9 / static_cast<double>(totalFrames),
                audioAllocations, updateMs);
    if (audioAllocations != 0) {
        std::fprintf(stderr, "daemon DSP path allocated memory\n");
        return 2;
    }
    if (cpuPercent > 60.0) {
        std::fprintf(stderr, "daemon DSP path exceeded the 60%% CPU budget\n");
        return 3;
    }
    return 0;
}
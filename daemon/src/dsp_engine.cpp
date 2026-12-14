#include "dsp_engine.h"
#include "channel_layout.h"

#include <QVector>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include <spa/pod/builder.h>
#include <spa/param/latency-utils.h>

#include <pipewire/keys.h>

#include <peacepipe/dsp.h>

namespace peacepipe {
namespace {
constexpr int kConfigSlots = 3;
constexpr int kMaxBlockSize = 65536;

int quitCallback(spa_loop *, bool, uint32_t, const void *, size_t, void *userdata) {
    pw_main_loop_quit(static_cast<pw_main_loop *>(userdata));
    return 0;
}

dsp::FilterSpec specForBand(const EqBand &band) {
    dsp::FilterSpec spec;
    spec.frequencyHz = band.frequencyHz;
    spec.gainDb = band.gainDb;
    spec.q = band.q;
    if (band.type == QStringLiteral("lowShelf"))
        spec.type = dsp::FilterType::LowShelf;
    else if (band.type == QStringLiteral("highShelf"))
        spec.type = dsp::FilterType::HighShelf;
    else if (band.type == QStringLiteral("lowPass"))
        spec.type = dsp::FilterType::LowPass;
    else if (band.type == QStringLiteral("highPass"))
        spec.type = dsp::FilterType::HighPass;
    else if (band.type == QStringLiteral("notch"))
        spec.type = dsp::FilterType::Notch;
    else if (band.type == QStringLiteral("bandPass"))
        spec.type = dsp::FilterType::BandPass;
    else if (band.type == QStringLiteral("allPass"))
        spec.type = dsp::FilterType::AllPass;
    else
        spec.type = dsp::FilterType::Peak;
    return spec;
}

double param(const QJsonObject &params, const char *key, double fallback) {
    const QJsonValue value = params.value(QLatin1String(key));
    return value.isDouble() && std::isfinite(value.toDouble()) ? value.toDouble() : fallback;
}

QJsonArray arrayParam(const QJsonObject &params, const char *key) {
    return params.value(QLatin1String(key)).toArray();
}
} // namespace

DspEngine::DspEngine(int channels, QString nodeName)
    : m_channels(std::clamp(channels, 1, kMaxChannels)), m_nodeName(std::move(nodeName)) {
    for (int channel = 0; channel < kMaxChannels; ++channel) {
        m_peaks[channel].store(0.0F, std::memory_order_relaxed);
        m_clipped[channel].store(false, std::memory_order_relaxed);
        m_dry[channel].assign(kMaxBlockSize, 0.0F);
        for (int band = 0; band < kMaxBands; ++band)
            m_filters[channel][band].prepare(1);
    }
    for (int slot = 0; slot < kMaxEffects; ++slot) {
        m_effectGainReduction[slot].store(0.0, std::memory_order_relaxed);
        m_convolverActive[slot].store(0, std::memory_order_relaxed);
    }
    for (int band = 0; band < kSpectrumBands; ++band)
        m_spectrum[band].store(-90.0F, std::memory_order_relaxed);
    prepareForSampleRate(m_sampleRate.load(std::memory_order_acquire));
    m_transitionLength.store(std::max(1, m_sampleRate.load() / 100), std::memory_order_release);
}

DspEngine::~DspEngine() {
    stop();
}

void DspEngine::prepareForSampleRate(int sampleRate) {
    sampleRate = std::clamp(sampleRate, 8000, 384000);
    for (int slot = 0; slot < kMaxEffects; ++slot) {
        m_dynamics[slot].prepare(sampleRate, m_channels);
        m_limiters[slot].prepare(sampleRate, m_channels, 50.0);
        m_channelsFx[slot].prepare(sampleRate, m_channels, 250.0);
        m_stereoFx[slot].prepare(sampleRate, m_channels);
        m_noiseSuppressors[slot].prepare(sampleRate, m_channels);
        m_convolvers[slot].clearImpulseResponse();
        m_convolversB[slot].clearImpulseResponse();
    }
    for (int band = 0; band < kSpectrumBands; ++band) {
        const double t = band / static_cast<double>(kSpectrumBands - 1);
        m_spectrumFrequencies[band] = 40.0 * std::pow(400.0, t);
        m_spectrumCoefficients[band] = 2.0 * std::cos(
            2.0 * 3.141592653589793 * m_spectrumFrequencies[band] / sampleRate);
    }
    m_preparedRate = sampleRate;
}

void DspEngine::setSampleRate(int sampleRate) {
    if (sampleRate < 8000)
        return;
    m_sampleRate.store(sampleRate, std::memory_order_release);
    m_transitionLength.store(std::max(1, sampleRate / 100), std::memory_order_release);
}

void DspEngine::setMeteringActive(bool active) {
    m_meteringActive.store(active, std::memory_order_release);
    if (!active) {
        for (int band = 0; band < kSpectrumBands; ++band)
            m_spectrum[band].store(-90.0F, std::memory_order_relaxed);
        for (int channel = 0; channel < kMaxChannels; ++channel)
            m_peaks[channel].store(0.0F, std::memory_order_relaxed);
    }
}

bool DspEngine::start(QString *error) {
    if (m_running.load(std::memory_order_acquire))
        return true;
    m_quit.store(false, std::memory_order_release);
    m_loop = pw_main_loop_new(nullptr);
    if (!m_loop) {
        if (error)
            *error = QStringLiteral("could not create DSP main loop");
        return false;
    }

    pw_properties *properties = pw_properties_new(
        PW_KEY_NODE_NAME, m_nodeName.toUtf8().constData(),
        PW_KEY_NODE_DESCRIPTION, "Peacepipe DSP",
        PW_KEY_MEDIA_TYPE, "Audio",
        PW_KEY_MEDIA_CLASS, "Audio/Filter",
        PW_KEY_MEDIA_CATEGORY, "Filter",
        PW_KEY_MEDIA_ROLE, "DSP",
        PW_KEY_NODE_PASSIVE, "follow-suspend",
        PW_KEY_NODE_VIRTUAL, "true",
        "peacepipe.owner", "true",
        nullptr);
    static const pw_filter_events events = [] {
        pw_filter_events e{};
        e.version = PW_VERSION_FILTER_EVENTS;
        e.process = &DspEngine::onProcess;
        return e;
    }();
    m_filter = pw_filter_new_simple(pw_main_loop_get_loop(m_loop), "peacepipe-dsp", properties,
                                    &events, this);
    if (!m_filter) {
        if (error)
            *error = QStringLiteral("could not create DSP filter");
        pw_main_loop_destroy(m_loop);
        m_loop = nullptr;
        return false;
    }

    const auto positions = channelLayout(m_channels);
    for (int channel = 0; channel < m_channels; ++channel) {
        const QByteArray &channelName = positions[channel];
        pw_properties *input = pw_properties_new(
            PW_KEY_FORMAT_DSP, "32 bit float mono audio",
            PW_KEY_PORT_NAME, QByteArray("input_" + channelName).constData(),
            PW_KEY_AUDIO_CHANNEL, channelName.constData(),
            nullptr);
        pw_properties *output = pw_properties_new(
            PW_KEY_FORMAT_DSP, "32 bit float mono audio",
            PW_KEY_PORT_NAME, QByteArray("output_" + channelName).constData(),
            PW_KEY_AUDIO_CHANNEL, channelName.constData(),
            nullptr);
        m_inputPorts[channel] = pw_filter_add_port(m_filter, PW_DIRECTION_INPUT,
                                                   PW_FILTER_PORT_FLAG_MAP_BUFFERS,
                                                   sizeof(void *), input, nullptr, 0);
        m_outputPorts[channel] = pw_filter_add_port(m_filter, PW_DIRECTION_OUTPUT,
                                                    PW_FILTER_PORT_FLAG_MAP_BUFFERS,
                                                    sizeof(void *), output, nullptr, 0);
        if (!m_inputPorts[channel] || !m_outputPorts[channel]) {
            if (error)
                *error = QStringLiteral("could not create DSP ports");
            stop();
            return false;
        }
    }

    const spa_pod *params[1];
    uint8_t buffer[256];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    spa_process_latency_info latencyInfo = SPA_PROCESS_LATENCY_INFO_INIT(.ns = 0);
    params[0] = spa_process_latency_build(&builder, SPA_PARAM_ProcessLatency, &latencyInfo);
    if (pw_filter_connect(m_filter, PW_FILTER_FLAG_RT_PROCESS, params, 1) < 0) {
        if (error)
            *error = QStringLiteral("could not connect DSP filter");
        stop();
        return false;
    }

    m_running.store(true, std::memory_order_release);
    publishLatency();
    m_thread = std::thread([this] {
        pw_main_loop_run(m_loop);
        if (m_filter) {
            pw_filter_destroy(m_filter);
            m_filter = nullptr;
        }
        m_running.store(false, std::memory_order_release);
    });
    return true;
}

void DspEngine::stop() {
    if (m_loop && m_running.load(std::memory_order_acquire)) {
        pw_loop_invoke(pw_main_loop_get_loop(m_loop), &quitCallback, 0, nullptr, 0, false, m_loop);
    }
    if (m_thread.joinable())
        m_thread.join();
    if (m_filter) {
        pw_filter_destroy(m_filter);
        m_filter = nullptr;
    }
    if (m_loop) {
        pw_main_loop_destroy(m_loop);
        m_loop = nullptr;
    }
    m_running.store(false, std::memory_order_release);
    m_clockRate.store(0, std::memory_order_relaxed);
}

bool DspEngine::waitForCallback() {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
    while (m_callbackActive.load(std::memory_order_acquire) != 0) {
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::yield();
    }
    return true;
}

bool DspEngine::pauseForReconfigure() {
    m_pause.store(true, std::memory_order_release);
    return waitForCallback();
}

void DspEngine::resumeFromReconfigure() {
    m_pause.store(false, std::memory_order_release);
}

int DspEngine::latencyCallback(spa_loop *, bool, uint32_t, const void *, size_t,
                               void *userdata) {
    static_cast<DspEngine *>(userdata)->publishLatency();
    return 0;
}

void DspEngine::publishLatency() {
    if (!m_filter)
        return;
    uint8_t buffer[256];
    spa_pod_builder builder = SPA_POD_BUILDER_INIT(buffer, sizeof(buffer));
    const int frames = m_latencyFrames.load(std::memory_order_acquire);
    const int rate = m_sampleRate.load(std::memory_order_acquire);
    const int64_t ns = rate > 0
        ? static_cast<uint64_t>(frames) * 1000000000ULL / static_cast<uint32_t>(rate)
        : 0;
    spa_process_latency_info info = SPA_PROCESS_LATENCY_INFO_INIT(.ns = ns);
    const spa_pod *params[1];
    params[0] = spa_process_latency_build(&builder, SPA_PARAM_ProcessLatency, &info);
    pw_filter_update_params(m_filter, nullptr, params, 1);
}

dsp::Coefficients DspEngine::coefficientsForBand(const EqBand &band, int sampleRate) {
    return band.enabled ? dsp::designFilter(specForBand(band), sampleRate).coefficients
                        : dsp::Coefficients{};
}

void DspEngine::prepareConfig(const EqState &state, Config &config, uint64_t generation) {
    config = Config{};
    config.generation = generation;
    config.bypass = !state.enabled;
    config.preamp = std::pow(10.0, state.effectivePreampDb() / 20.0);
    config.channels = m_channels;
    config.bands = std::min<int>(state.bands.size(), kMaxBands);
    const double sampleRate = m_sampleRate.load(std::memory_order_acquire);
    for (int band = 0; band < config.bands; ++band) {
        const EqBand &source = state.bands[band];
        const auto coefficients = coefficientsForBand(source, sampleRate);
        for (int channel = 0; channel < m_channels; ++channel) {
            const bool applies = source.channel < 0 || source.channel == speakerIndex(m_channels, channel);
            config.coefficients[channel][band] = applies ? coefficients : dsp::Coefficients{};
        }
    }
    for (int channel = m_channels; channel < kMaxChannels; ++channel)
        for (int band = 0; band < kMaxBands; ++band)
            config.coefficients[channel][band] = dsp::Coefficients{};

    const QVector<Effect> effects = state.effectiveEffects();
    int slot = 0;
    bool explicitEq = false;
    for (const Effect &effect : effects) {
        if (effect.type == QStringLiteral("eq")) {
            explicitEq = true;
            if (effect.enabled && config.orderCount < static_cast<int>(config.order.size()))
                config.order[config.orderCount++] = 0;
            continue;
        }
        if (slot >= kMaxEffects)
            break;
        EffectSlotConfig &out = config.effects[slot];
        out.enabled = effect.enabled;
        const QJsonObject p = effect.params;
        if (effect.type == QStringLiteral("limiter")) {
            out.type = EffectSlotType::Limiter;
            out.limiter.ceilingDb = param(p, "ceilingDb", -1.0);
            out.limiter.attackMs = param(p, "attackMs", 1.0);
            out.limiter.releaseMs = param(p, "releaseMs", 100.0);
            out.limiter.lookaheadMs = param(p, "lookaheadMs", 5.0);
            out.limiter.enabled = effect.enabled;
        } else if (effect.type == QStringLiteral("noiseSuppression")) {
            out.type = EffectSlotType::NoiseSuppression;
            out.noise.reductionDb = param(p, "reductionDb", 18.0);
            out.noise.thresholdDb = param(p, "thresholdDb", -45.0);
            out.noise.attackMs = param(p, "attackMs", 5.0);
            out.noise.releaseMs = param(p, "releaseMs", 100.0);
            out.noise.enabled = effect.enabled;
        } else if (effect.type == QStringLiteral("compressor")
                   || effect.type == QStringLiteral("expander")
                   || effect.type == QStringLiteral("gate")
                   || effect.type == QStringLiteral("deesser")) {
            out.type = EffectSlotType::Dynamics;
            if (effect.type == QStringLiteral("compressor"))
                out.dynamics.mode = dsp::DynamicsMode::Compressor;
            else if (effect.type == QStringLiteral("expander"))
                out.dynamics.mode = dsp::DynamicsMode::Expander;
            else if (effect.type == QStringLiteral("gate"))
                out.dynamics.mode = dsp::DynamicsMode::Gate;
            else
                out.dynamics.mode = dsp::DynamicsMode::DeEsser;
            out.dynamics.thresholdDb = param(p, "thresholdDb", -18.0);
            out.dynamics.ratio = param(p, "ratio", 4.0);
            out.dynamics.attackMs = param(p, "attackMs", 10.0);
            out.dynamics.releaseMs = param(p, "releaseMs", 120.0);
            out.dynamics.kneeDb = param(p, "kneeDb", 6.0);
            out.dynamics.makeupDb = param(p, "makeupDb", 0.0);
            out.dynamics.mix = param(p, "mix", 1.0);
            out.dynamics.detectionHz = param(p, "detectionHz", 6000.0);
            const dsp::FilterSpec detector{dsp::FilterType::HighPass,
                                           std::clamp(out.dynamics.detectionHz, 20.0,
                                                      std::max(20.0, sampleRate * 0.49)),
                                           0.0, 0.7071};
            out.dynamicsDetector = dsp::designFilter(detector, sampleRate).coefficients;
        } else if (effect.type == QStringLiteral("channel")) {
            out.type = EffectSlotType::Channel;
            out.channel = dsp::ChannelConfig{};
            const QJsonArray gains = arrayParam(p, "gainsDb");
            const QJsonArray delays = arrayParam(p, "delayMs");
            const QJsonArray invert = arrayParam(p, "invert");
            for (int channel = 0; channel < m_channels; ++channel) {
                const int speaker = speakerIndex(m_channels, channel);
                out.channel.gainDb[channel] = gains.at(speaker).toDouble(0.0);
                out.channel.delayMs[channel] = delays.at(speaker).toDouble(0.0);
                out.channel.invert[channel] = invert.at(speaker).toBool(false);
            }
            out.channel.swapLeftRight = p.value(QStringLiteral("swap")).toBool();
            out.channel.balance = param(p, "balance", 0.0);
            const QJsonArray matrix = arrayParam(p, "matrix");
            if (!matrix.isEmpty()) {
                for (int row = 0; row < m_channels; ++row) {
                    const int offset = speakerIndex(m_channels, row) * kMaxChannels;
                    for (int column = 0; column < m_channels; ++column)
                        out.channel.matrix[row][column] = matrix.at(
                            offset + speakerIndex(m_channels, column)).toDouble(0.0);
                }
            }
        } else if (effect.type == QStringLiteral("stereo")) {
            out.type = EffectSlotType::Stereo;
            out.stereo.width = param(p, "width", 1.0);
            out.stereo.crossfeed = param(p, "crossfeed", 0.0);
            out.stereo.crossfeedDelayMs = param(p, "crossfeedDelayMs", 0.35);
            out.stereo.bassDb = param(p, "bassDb", 0.0);
            out.stereo.trebleDb = param(p, "trebleDb", 0.0);
            out.stereo.loudnessDb = param(p, "loudnessDb", 0.0);
            out.stereo.balance = param(p, "balance", 0.0);
            const auto design = [sampleRate](dsp::FilterType type, double frequency,
                                             double gainDb) {
                const dsp::FilterSpec spec{type, frequency, gainDb, 0.7071};
                return dsp::designFilter(spec, sampleRate).coefficients;
            };
            const double loudness = std::clamp(out.stereo.loudnessDb, 0.0, 24.0);
            out.stereoBass = design(dsp::FilterType::LowShelf, 160.0, out.stereo.bassDb);
            out.stereoTreble = design(dsp::FilterType::HighShelf, 5000.0, out.stereo.trebleDb);
            out.stereoLoudnessLow = design(dsp::FilterType::LowShelf, 180.0, loudness * 0.65);
            out.stereoLoudnessHigh = design(dsp::FilterType::HighShelf, 7000.0, loudness * 0.25);
        } else if (effect.type == QStringLiteral("convolution")) {
            out.type = EffectSlotType::Convolver;
            out.convolution = true;
        } else {
            out.type = EffectSlotType::None;
        }
        if (config.orderCount < static_cast<int>(config.order.size()))
            config.order[config.orderCount++] = slot + 1;
        ++slot;
    }
    config.effectCount = slot;
    if (config.orderCount == 0 && !explicitEq
        && config.orderCount < static_cast<int>(config.order.size()))
        config.order[config.orderCount++] = 0;
    if (!config.bypass) {
        for (int effect = 0; effect < config.effectCount; ++effect) {
            const EffectSlotConfig &cfg = config.effects[effect];
            if (!cfg.enabled)
                continue;
            if (cfg.type == EffectSlotType::Limiter)
                config.latencyFrames += static_cast<int>(std::llround(
                    cfg.limiter.lookaheadMs * 0.001 * sampleRate));
            else if (cfg.type == EffectSlotType::Convolver)
                config.latencyFrames += 256;
            else if (cfg.type == EffectSlotType::NoiseSuppression)
                config.latencyFrames += 512;
        }
    }
}

void DspEngine::prepareEffects(Config &config) {
    for (int slot = 0; slot < config.effectCount; ++slot)
        m_effectGainReduction[slot].store(0.0, std::memory_order_relaxed);
}

void DspEngine::applyEffectConfigs(const Config &config) {
    for (int slot = 0; slot < config.effectCount; ++slot) {
        const EffectSlotConfig &effect = config.effects[slot];
        switch (effect.type) {
        case EffectSlotType::Dynamics:
            m_dynamics[slot].setPreparedConfig(effect.dynamics, effect.dynamicsDetector);
            break;
        case EffectSlotType::Limiter:
            m_limiters[slot].setConfig(effect.limiter);
            break;
        case EffectSlotType::Channel:
            m_channelsFx[slot].setConfig(effect.channel);
            break;
        case EffectSlotType::Stereo:
            m_stereoFx[slot].setPreparedConfig(effect.stereo, effect.stereoBass,
                                               effect.stereoTreble,
                                               effect.stereoLoudnessLow,
                                               effect.stereoLoudnessHigh);
            break;
        case EffectSlotType::NoiseSuppression:
            m_noiseSuppressors[slot].setConfig(effect.noise);
            break;
        default:
            break;
        }
    }
}

void DspEngine::setEqState(const EqState &state) {
    if (!waitForCallback())
        return;
    const int rate = m_sampleRate.load(std::memory_order_acquire);
    if (rate != m_preparedRate) {
        // Pause the audio callback before reallocating effect state for the
        // new graph rate. The callback stays alive and passes audio through.
        if (!pauseForReconfigure()) {
            resumeFromReconfigure();
            return;
        }
        prepareForSampleRate(rate);
        resumeFromReconfigure();
    }
    const int active = m_activeConfig.load(std::memory_order_acquire);
    int slot = m_nextConfig % kConfigSlots;
    if (slot == active)
        slot = (slot + 1) % kConfigSlots;
    m_nextConfig = (slot + 1) % kConfigSlots;
    prepareConfig(state, m_configs[slot], ++m_generation);
    prepareEffects(m_configs[slot]);
    m_activeConfig.store(slot, std::memory_order_release);
    const int latency = m_configs[slot].latencyFrames;
    if (m_latencyFrames.exchange(latency, std::memory_order_acq_rel) != latency && m_loop) {
        pw_loop_invoke(pw_main_loop_get_loop(m_loop), &DspEngine::latencyCallback,
                       0, nullptr, 0, false, this);
    }
}

float DspEngine::peak(int channel) const {
    if (channel < 0 || channel >= kMaxChannels)
        return 0.0F;
    return m_peaks[channel].load(std::memory_order_relaxed);
}

bool DspEngine::clipped(int channel) const {
    if (channel < 0 || channel >= kMaxChannels)
        return false;
    return m_clipped[channel].load(std::memory_order_relaxed);
}

double DspEngine::effectGainReductionDb(int effectSlot) const {
    if (effectSlot < 0 || effectSlot >= kMaxEffects)
        return 0.0;
    return m_effectGainReduction[effectSlot].load(std::memory_order_relaxed);
}

float DspEngine::spectrum(int band) const {
    if (band < 0 || band >= kSpectrumBands)
        return -90.0F;
    return m_spectrum[band].load(std::memory_order_relaxed);
}

void DspEngine::resetMeters() {
    for (int channel = 0; channel < kMaxChannels; ++channel) {
        m_peaks[channel].store(0.0F, std::memory_order_relaxed);
        m_clipped[channel].store(false, std::memory_order_relaxed);
    }
}

bool DspEngine::setConvolutionImpulse(int effectSlot, const float *const *channels,
                                      int channelCount, int frames, double impulseRate,
                                      QString *error) {
    if (effectSlot < 0 || effectSlot >= kMaxEffects)
        return false;
    if (!pauseForReconfigure()) {
        resumeFromReconfigure();
        if (error)
            *error = QStringLiteral("DSP callback did not pause for impulse response update");
        return false;
    }
    const int active = m_convolverActive[effectSlot].load(std::memory_order_acquire);
    dsp::Convolver &target = active == 0 ? m_convolversB[effectSlot] : m_convolvers[effectSlot];
    target.prepare(m_sampleRate.load(std::memory_order_acquire), m_channels, 256,
                   std::max<std::size_t>(1, static_cast<std::size_t>(frames)));
    std::string failure;
    if (!target.setImpulseResponse(channels, channelCount, frames, impulseRate, &failure)) {
        resumeFromReconfigure();
        if (error)
            *error = QString::fromStdString(failure);
        return false;
    }
    m_convolverActive[effectSlot].store(active == 0 ? 1 : 0, std::memory_order_release);
    resumeFromReconfigure();
    return true;
}

void DspEngine::clearConvolutionImpulse(int effectSlot) {
    if (effectSlot < 0 || effectSlot >= kMaxEffects)
        return;
    if (!pauseForReconfigure()) {
        resumeFromReconfigure();
        return;
    }
    const int active = m_convolverActive[effectSlot].load(std::memory_order_acquire);
    dsp::Convolver &target = active == 0 ? m_convolversB[effectSlot] : m_convolvers[effectSlot];
    target.clearImpulseResponse();
    m_convolverActive[effectSlot].store(active == 0 ? 1 : 0, std::memory_order_release);
    resumeFromReconfigure();
}

void DspEngine::clearConvolutionImpulses() {
    if (!pauseForReconfigure()) {
        resumeFromReconfigure();
        return;
    }
    for (int effectSlot = 0; effectSlot < kMaxEffects; ++effectSlot) {
        const int active = m_convolverActive[effectSlot].load(std::memory_order_acquire);
        dsp::Convolver &target = active == 0 ? m_convolversB[effectSlot]
                                             : m_convolvers[effectSlot];
        target.clearImpulseResponse();
        m_convolverActive[effectSlot].store(active == 0 ? 1 : 0,
                                            std::memory_order_release);
    }
    resumeFromReconfigure();
}

void DspEngine::onProcess(void *userdata, spa_io_position *position) {
    static_cast<DspEngine *>(userdata)->process(position);
}

void DspEngine::process(spa_io_position *position) {
    m_callbackActive.fetch_add(1, std::memory_order_acquire);
    const uint32_t samples = position ? position->clock.duration : 0;
    if (samples > 0 && samples <= kMaxBlockSize) {
        // A sink may be resampled. The filter runs on the driver's clock.
        const auto rate = position->clock.rate;
        if (rate.num && rate.denom / rate.num >= 8000 && rate.denom / rate.num <= 384000)
            m_clockRate.store(static_cast<int>(rate.denom / rate.num), std::memory_order_relaxed);

        float *outputs[kMaxChannels] = {};
        bool hasInput = false;
        for (int channel = 0; channel < m_channels; ++channel) {
            float *input = static_cast<float *>(
                pw_filter_get_dsp_buffer(m_inputPorts[channel], samples));
            float *output = static_cast<float *>(
                pw_filter_get_dsp_buffer(m_outputPorts[channel], samples));
            if (!output)
                continue;
            // A port can disappear one cycle before its peer. Never replay
            // stale samples from a recycled output buffer on the missing leg.
            if (input) {
                std::memcpy(output, input, samples * sizeof(float));
                hasInput = true;
            } else {
                std::fill_n(output, samples, 0.0F);
            }
            outputs[channel] = output;
        }
        if (hasInput && !m_pause.load(std::memory_order_acquire))
            processBuffers(outputs, samples);
    }
    m_callbackActive.fetch_sub(1, std::memory_order_release);
}

void DspEngine::processBuffers(float *const *outputs, uint32_t samples) {
    for (int channel = 0; channel < m_channels; ++channel) {
        if (outputs[channel])
            std::memcpy(m_dry[channel].data(), outputs[channel], samples * sizeof(float));
    }
    // The configuration handoff is shared with the production filter callback
    // so benchmarks and tests exercise exactly the same DSP path.
        const Config *current = &m_configs[m_activeConfig.load(std::memory_order_acquire)];
        if (m_runtimeGeneration != current->generation) {
            m_previousCoefficients = m_runtimeCoefficients;
            m_runtimeCoefficients = current->coefficients;
            m_previousPreamp = m_runtimePreamp;
            m_runtimePreamp = current->preamp;
            m_previousBypass = m_runtimeBypass;
            m_runtimeBypass = current->bypass ? 1.0 : 0.0;
            m_transitionFrames = 0;
            m_transitionSettled = m_transitionLength.load(std::memory_order_acquire) <= 1;
            applyEffectConfigs(*current);
            m_runtimeGeneration = current->generation;
            if (m_transitionSettled) {
                for (int channel = 0; channel < m_channels; ++channel)
                    for (int band = 0; band < current->bands; ++band)
                        m_filters[channel][band].setCoefficients(
                            current->coefficients[channel][band]);
            }
        }

            const int transitionLength = m_transitionLength.load(std::memory_order_acquire);
            const bool smoothing = !m_transitionSettled;
            const int blockStartFrame = m_transitionFrames;
            const bool finishes = smoothing
                && (samples >= static_cast<uint32_t>(transitionLength)
                    || blockStartFrame + static_cast<int>(samples) >= transitionLength);
            if (smoothing) {
                const double t = finishes ? 1.0
                    : std::min(1.0, static_cast<double>(blockStartFrame)
                                        / std::max(1, transitionLength));
                for (int channel = 0; channel < m_channels; ++channel) {
                    for (int band = 0; band < current->bands; ++band) {
                        const dsp::Coefficients &from = m_previousCoefficients[channel][band];
                        const dsp::Coefficients &to = m_runtimeCoefficients[channel][band];
                        dsp::Coefficients mixed;
                        mixed.b0 = from.b0 + (to.b0 - from.b0) * t;
                        mixed.b1 = from.b1 + (to.b1 - from.b1) * t;
                        mixed.b2 = from.b2 + (to.b2 - from.b2) * t;
                        mixed.a1 = from.a1 + (to.a1 - from.a1) * t;
                        mixed.a2 = from.a2 + (to.a2 - from.a2) * t;
                        m_filters[channel][band].setCoefficients(mixed);
                    }
                }
            }

            const bool fullBypass = !smoothing && m_runtimeBypass >= 1.0;
            if (!fullBypass) {
                // Apply input preamp before EQ and dynamics/limiter so headroom
                // and ceiling thresholds operate on the true pre-gained signal.
                for (int channel = 0; channel < m_channels; ++channel) {
                    if (!outputs[channel])
                        continue;
                    for (uint32_t i = 0; i < samples; ++i) {
                        double preamp = m_runtimePreamp;
                        if (smoothing) {
                            const double position = transitionLength > 0
                                ? std::min(1.0, static_cast<double>(blockStartFrame + i)
                                                     / transitionLength)
                                : 1.0;
                            preamp = m_previousPreamp
                                     + (m_runtimePreamp - m_previousPreamp) * position;
                        }
                        outputs[channel][i] = static_cast<float>(outputs[channel][i] * preamp);
                    }
                }

                for (int order = 0; order < current->orderCount; ++order) {
                    const int entry = current->order[order];
                    if (entry == 0) {
                        for (int channel = 0; channel < m_channels; ++channel) {
                            if (!outputs[channel])
                                continue;
                            for (uint32_t i = 0; i < samples; ++i) {
                                float value = outputs[channel][i];
                                for (int band = 0; band < current->bands; ++band)
                                    value = m_filters[channel][band].processSample(0, value);
                                outputs[channel][i] = value;
                            }
                        }
                        continue;
                    }
                    const int slot = entry - 1;
                    if (slot < 0 || slot >= current->effectCount)
                        continue;
                    const EffectSlotConfig &effect = current->effects[slot];
                    if (!effect.enabled)
                        continue;
                    switch (effect.type) {
                    case EffectSlotType::Limiter:
                        m_limiters[slot].processBlock(outputs, m_channels, samples);
                        m_effectGainReduction[slot].store(
                            m_limiters[slot].gainReductionDb(0), std::memory_order_relaxed);
                        break;
                    case EffectSlotType::Dynamics:
                        m_dynamics[slot].processBlock(outputs, m_channels, samples);
                        m_effectGainReduction[slot].store(
                            m_dynamics[slot].gainReductionDb(0), std::memory_order_relaxed);
                        break;
                    case EffectSlotType::Channel:
                        m_channelsFx[slot].processBlock(outputs, m_channels, samples);
                        break;
                    case EffectSlotType::Stereo:
                        m_stereoFx[slot].processBlock(outputs, m_channels, samples);
                        break;
                    case EffectSlotType::NoiseSuppression:
                        m_noiseSuppressors[slot].processBlock(outputs, m_channels, samples);
                        break;
                    case EffectSlotType::Convolver: {
                        const int active = m_convolverActive[slot].load(std::memory_order_acquire);
                        dsp::Convolver &convolver = active == 0 ? m_convolvers[slot]
                                                                : m_convolversB[slot];
                        if (convolver.hasImpulseResponse())
                            convolver.processBlock(outputs, m_channels, samples);
                        break;
                    }
                    default:
                        break;
                    }
                }
            }

            // PipeWire sums both front links into a real mono port. Give
            // each half gain, including in bypass, without touching the card.
            const bool monoTarget = m_monoTarget.load(std::memory_order_relaxed);
            for (int channel = 0; channel < m_channels; ++channel) {
                if (!outputs[channel])
                    continue;
                const double outputScale = monoTarget && channel < 2 ? 0.5 : 1.0;
                const bool metering = m_meteringActive.load(std::memory_order_acquire);
                float peak = 0.0F;
                for (uint32_t i = 0; i < samples; ++i) {
                    double bypass = m_runtimeBypass;
                    if (smoothing) {
                        const double position = transitionLength > 0
                            ? std::min(1.0, static_cast<double>(blockStartFrame + i)
                                                 / transitionLength)
                            : 1.0;
                        bypass = m_previousBypass
                                 + (m_runtimeBypass - m_previousBypass) * position;
                    }
                    const double mixed = fullBypass
                        ? static_cast<double>(m_dry[channel][i])
                        : (m_dry[channel][i] * bypass + outputs[channel][i] * (1.0 - bypass));
                    const float value = std::fabs(mixed) < 1.0e-20F
                                            ? 0.0F
                                            : static_cast<float>(mixed * outputScale);
                    outputs[channel][i] = value;
                    if (metering)
                        peak = std::max(peak, std::fabs(value));
                }
                if (metering) {
                    m_peaks[channel].store(peak, std::memory_order_relaxed);
                    if (peak >= 1.0F)
                        m_clipped[channel].store(true, std::memory_order_relaxed);
                }
            }

            if (smoothing) {
                if (finishes)
                    m_transitionSettled = true;
                else
                    m_transitionFrames = blockStartFrame + static_cast<int>(samples);
            }
            if (m_meteringActive.load(std::memory_order_acquire)) {
                // A small Goertzel bank is cheaper than a full FFT and keeps
                // the spectrum path allocation-free. It is used for metering.
                for (int band = 0; band < kSpectrumBands; ++band) {
                    const double coefficient = m_spectrumCoefficients[band];
                    double power = 0.0;
                    for (int channel = 0; channel < m_channels; ++channel) {
                        if (!outputs[channel])
                            continue;
                        double s1 = 0.0;
                        double s2 = 0.0;
                        for (uint32_t i = 0; i < samples; ++i) {
                            const double s0 = outputs[channel][i] + coefficient * s1 - s2;
                            s2 = s1;
                            s1 = s0;
                        }
                        const double magnitude = s1 * s1 + s2 * s2 - coefficient * s1 * s2;
                        power += std::max(0.0, magnitude);
                    }
                    const double normalized = power
                        / std::max(1.0, static_cast<double>(samples) * samples * m_channels);
                    const double db = std::clamp(10.0 * std::log10(normalized + 1.0e-12),
                                                 -90.0, 0.0);
                    m_spectrum[band].store(static_cast<float>(db), std::memory_order_relaxed);
                }
            }
}

void DspEngine::processBlockForBenchmark(float *const *buffers, int channels,
                                         uint32_t samples) {
    if (!buffers || channels != m_channels || samples == 0
        || samples > kMaxBlockSize || m_pause.load(std::memory_order_acquire))
        return;
    processBuffers(buffers, samples);
}
} // namespace peacepipe

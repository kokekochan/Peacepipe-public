#include "peacepipe/models.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>

namespace peacepipe {
namespace {
const QJsonArray &builtinPresets() {
    static const auto presets = [] {
        QFile catalog(":/peacepipe/builtin-presets.json");
        if (!catalog.open(QIODevice::ReadOnly))
            return QJsonArray{};
        return QJsonDocument::fromJson(catalog.readAll()).array();
    }();
    return presets;
}

const QSet<QString> &bandKeys() {
    static const QSet<QString> keys{QStringLiteral("freq"), QStringLiteral("frequencyHz"),
                                    QStringLiteral("gain"), QStringLiteral("gainDb"),
                                    QStringLiteral("q"), QStringLiteral("enabled"),
                                    QStringLiteral("type"), QStringLiteral("channel")};
    return keys;
}

const QSet<QString> &stateKeys() {
    static const QSet<QString> keys{
        QStringLiteral("schemaVersion"), QStringLiteral("enabled"), QStringLiteral("preset"),
        QStringLiteral("preamp"), QStringLiteral("preampDb"), QStringLiteral("preventClipping"),
        QStringLiteral("headroomMode"), QStringLiteral("combinedHeadroomDb"),
        QStringLiteral("bands"), QStringLiteral("effects"), QStringLiteral("customPresets"),
        QStringLiteral("slots"), QStringLiteral("routing"), QStringLiteral("settings"),
        QStringLiteral("snapshots"), QStringLiteral("presetMetadata")};
    return keys;
}

QJsonObject withoutKeys(const QJsonObject &object, const QSet<QString> &keys) {
    QJsonObject result;
    for (auto it = object.constBegin(); it != object.constEnd(); ++it)
        if (!keys.contains(it.key()))
            result.insert(it.key(), it.value());
    return result;
}

QJsonArray bandsToJson(const QVector<EqBand> &bands) {
    QJsonArray array;
    for (const EqBand &band : bands)
        array.append(band.toJson());
    return array;
}
} // namespace

bool finite(double value) {
    return std::isfinite(value);
}

double clampFinite(double value, double low, double high, bool *ok) {
    if (!std::isfinite(value)) {
        if (ok)
            *ok = false;
        return low;
    }
    if (ok)
        *ok = true;
    return std::max(low, std::min(high, value));
}

QJsonObject EqBand::toJson() const {
    QJsonObject object = extra;
    object.insert(QStringLiteral("freq"), frequencyHz);
    object.insert(QStringLiteral("gain"), gainDb);
    object.insert(QStringLiteral("q"), q);
    object.insert(QStringLiteral("enabled"), enabled);
    object.insert(QStringLiteral("type"), type);
    if (channel >= 0)
        object.insert(QStringLiteral("channel"), channel);
    else
        object.remove(QStringLiteral("channel"));
    return object;
}

EqBand EqBand::fromJson(const QJsonObject &object, bool *ok, QString *error) {
    EqBand band;
    band.extra = withoutKeys(object, bandKeys());
    const QJsonValue frequency = object.contains(QStringLiteral("freq"))
                                     ? object.value(QStringLiteral("freq"))
                                     : object.value(QStringLiteral("frequencyHz"));
    const QJsonValue gain = object.contains(QStringLiteral("gain"))
                                ? object.value(QStringLiteral("gain"))
                                : object.value(QStringLiteral("gainDb"));
    bool valid = frequency.isDouble() && gain.isDouble() && object.value(QStringLiteral("q")).isDouble();
    if (valid) {
        band.frequencyHz = frequency.toDouble();
        band.gainDb = gain.toDouble();
        band.q = object.value(QStringLiteral("q")).toDouble();
        valid = std::isfinite(band.frequencyHz) && std::isfinite(band.gainDb) && std::isfinite(band.q)
                && band.frequencyHz >= 1.0 && band.frequencyHz <= 384000.0
                && band.gainDb >= -60.0 && band.gainDb <= 60.0
                && band.q >= 0.01 && band.q <= 100.0;
    }
    if (!valid && error)
        *error = QStringLiteral("invalid EQ band");
    if (ok)
        *ok = valid;
    if (object.contains(QStringLiteral("enabled")))
        band.enabled = object.value(QStringLiteral("enabled")).toBool(true);
    band.type = object.value(QStringLiteral("type")).toString(QStringLiteral("peak"));
    band.channel = object.value(QStringLiteral("channel")).toInt(-1);
    if (band.channel < -1 || band.channel > 7) {
        valid = false;
        if (ok)
            *ok = false;
        if (error)
            *error = QStringLiteral("invalid EQ channel");
    }
    return band;
}

QJsonObject Effect::toJson() const {
    QJsonObject object = extra;
    object.insert(QStringLiteral("id"), id);
    object.insert(QStringLiteral("type"), type);
    object.insert(QStringLiteral("enabled"), enabled);
    object.insert(QStringLiteral("params"), params);
    return object;
}

Effect Effect::fromJson(const QJsonObject &object, bool *ok, QString *error) {
    Effect effect;
    static const QSet<QString> keys{QStringLiteral("id"), QStringLiteral("type"),
                                    QStringLiteral("enabled"), QStringLiteral("params")};
    effect.extra = withoutKeys(object, keys);
    effect.id = object.value(QStringLiteral("id")).toString();
    effect.type = object.value(QStringLiteral("type")).toString();
    effect.enabled = object.value(QStringLiteral("enabled")).toBool(true);
    effect.params = object.value(QStringLiteral("params")).toObject();
    bool valid = !effect.type.isEmpty();
    if (effect.id.isEmpty())
        effect.id = effect.type;
    if (!valid && error)
        *error = QStringLiteral("effect has no type");
    if (ok)
        *ok = valid;
    return effect;
}

Effect Effect::create(const QString &type) {
    Effect effect;
    effect.type = type;
    effect.id = type;
    if (type == QStringLiteral("limiter")) {
        effect.params = QJsonObject{{QStringLiteral("ceilingDb"), -1.0},
                                    {QStringLiteral("attackMs"), 1.0},
                                    {QStringLiteral("releaseMs"), 100.0},
                                    {QStringLiteral("lookaheadMs"), 5.0}};
    } else if (type == QStringLiteral("compressor") || type == QStringLiteral("expander")
               || type == QStringLiteral("gate") || type == QStringLiteral("deesser")) {
        effect.params = QJsonObject{{QStringLiteral("thresholdDb"), type == QStringLiteral("gate") ? -45.0 : -18.0},
                                    {QStringLiteral("ratio"), type == QStringLiteral("gate") ? 20.0 : 4.0},
                                    {QStringLiteral("attackMs"), type == QStringLiteral("gate") ? 1.0 : 10.0},
                                    {QStringLiteral("releaseMs"), 120.0},
                                    {QStringLiteral("kneeDb"), 6.0},
                                    {QStringLiteral("makeupDb"), 0.0},
                                    {QStringLiteral("mix"), 1.0},
                                    {QStringLiteral("detectionHz"), 6000.0}};
    } else if (type == QStringLiteral("channel")) {
        effect.params = QJsonObject{{QStringLiteral("swap"), false},
                                    {QStringLiteral("balance"), 0.0},
                                    {QStringLiteral("gainsDb"), QJsonArray{0.0, 0.0}},
                                    {QStringLiteral("delayMs"), QJsonArray{0.0, 0.0}},
                                    {QStringLiteral("invert"), QJsonArray{false, false}},
                                    {QStringLiteral("matrix"), QJsonArray{}}};
    } else if (type == QStringLiteral("stereo")) {
        effect.params = QJsonObject{{QStringLiteral("width"), 1.0},
                                    {QStringLiteral("crossfeed"), 0.0},
                                    {QStringLiteral("crossfeedDelayMs"), 0.35},
                                    {QStringLiteral("bassDb"), 0.0},
                                    {QStringLiteral("trebleDb"), 0.0},
                                    {QStringLiteral("loudnessDb"), 0.0},
                                    {QStringLiteral("balance"), 0.0}};
    } else if (type == QStringLiteral("convolution")) {
        // A convolution effect without an IR is not processed. Keep it
        // disabled until a valid IR is loaded.
        effect.enabled = false;
        effect.params = QJsonObject{{QStringLiteral("irPath"), QString()},
                                    {QStringLiteral("irRate"), 0},
                                    {QStringLiteral("irChannels"), 0},
                                    {QStringLiteral("irFrames"), 0},
                                    {QStringLiteral("latencyFrames"), 0},
                                    {QStringLiteral("wet"), 1.0}};
    } else if (type == QStringLiteral("noiseSuppression")) {
        effect.params = QJsonObject{{QStringLiteral("thresholdDb"), -50.0},
                                    {QStringLiteral("reductionDb"), 24.0},
                                    {QStringLiteral("attackMs"), 5.0},
                                    {QStringLiteral("releaseMs"), 100.0}};
    } else if (type == QStringLiteral("eq")) {
        effect.params = QJsonObject{};
    } else {
        effect.params = QJsonObject{};
    }
    return effect;
}

QJsonObject EqState::toJson() const {
    QJsonObject object = extra;
    object.insert(QStringLiteral("schemaVersion"), schemaVersion);
    object.insert(QStringLiteral("enabled"), enabled);
    object.insert(QStringLiteral("preset"), preset);
    object.insert(QStringLiteral("preamp"), preampDb);
    object.insert(QStringLiteral("preventClipping"), preventClipping);
    object.insert(QStringLiteral("headroomMode"), headroomMode);
    object.insert(QStringLiteral("combinedHeadroomDb"), combinedHeadroomDb);
    object.insert(QStringLiteral("bands"), bandsToJson(bands));
    QJsonArray effectArray;
    for (const Effect &effect : effects)
        effectArray.append(effect.toJson());
    object.insert(QStringLiteral("effects"), effectArray);
    object.insert(QStringLiteral("customPresets"), customPresets);
    object.insert(QStringLiteral("slots"), comparisonSlots);
    object.insert(QStringLiteral("routing"), routing);
    object.insert(QStringLiteral("settings"), settings);
    object.insert(QStringLiteral("snapshots"), snapshots);
    object.insert(QStringLiteral("presetMetadata"), presetMetadata);
    return object;
}

QVector<double> EqState::defaultFrequencies(int bandCount) {
    static const QVector<double> standard{32, 64, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
    if (bandCount == 10)
        return standard;
    QVector<double> result;
    result.reserve(bandCount);
    if (bandCount <= 0)
        return result;
    const double low = std::log10(20.0);
    const double high = std::log10(20000.0);
    for (int i = 0; i < bandCount; ++i) {
        const double t = bandCount == 1 ? 0.5 : static_cast<double>(i) / (bandCount - 1);
        result.append(std::round(std::pow(10.0, low + t * (high - low))));
    }
    return result;
}

QVector<double> EqState::standardFrequencies(int bandCount) {
    // ISO-style 1/3-octave centers for the common graphic EQ layouts.
    static const QVector<double> centers{20, 25, 31.5, 40, 50, 63, 80, 100, 125, 160,
        200, 250, 315, 400, 500, 630, 800, 1000, 1250, 1600, 2000, 2500, 3150, 4000,
        5000, 6300, 8000, 10000, 12500, 16000, 20000};
    if (bandCount == 31)
        return centers;
    if (bandCount == 15) {
        QVector<double> result;
        for (int i = 1; i < centers.size(); i += 2)
            result.append(centers[i]);
        return result;
    }
    if (bandCount == 10) {
        const QVector<double> values{31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
        return values;
    }
    return defaultFrequencies(bandCount);
}

EqState EqState::flat(int bandCount) {
    EqState state;
    state.settings.insert(QStringLiteral("mode"), QStringLiteral("normal"));
    state.preventClipping = true;
    state.headroomMode = QStringLiteral("combined");
    const QVector<double> frequencies = defaultFrequencies(bandCount);
    for (double frequency : frequencies) {
        EqBand band;
        band.frequencyHz = frequency;
        state.bands.append(band);
    }
    return state;
}

EqState EqState::safeInitial() {
    EqState state = flat();
    const auto gains = builtinPreset("Rock").value("gains").toArray();
    state.preset = QStringLiteral("Custom");
    state.preampDb = -4.5;
    state.preventClipping = true;
    for (int i = 0; i < state.bands.size() && i < gains.size(); ++i)
        state.bands[i].gainDb = gains[i].toDouble();
    return state;
}

EqState EqState::fromJson(const QJsonObject &object, ValidationResult *validation) {
    EqState state;
    state.extra = withoutKeys(object, stateKeys());
    state.schemaVersion = object.value(QStringLiteral("schemaVersion")).toInt(kStateSchemaVersion);
    state.enabled = object.value(QStringLiteral("enabled")).toBool(true);
    state.preset = object.value(QStringLiteral("preset")).toString(QStringLiteral("Custom"));
    state.preampDb = object.value(QStringLiteral("preamp")).toDouble(
        object.value(QStringLiteral("preampDb")).toDouble(0.0));
    state.preventClipping = object.value(QStringLiteral("preventClipping")).toBool(false);
    state.headroomMode = object.value(QStringLiteral("headroomMode")).toString(QStringLiteral("legacy"));
    if (state.headroomMode != QStringLiteral("legacy")
        && state.headroomMode != QStringLiteral("combined")) {
        if (validation) {
            validation->ok = false;
            validation->errors.append(QStringLiteral("invalid headroom mode"));
        }
        state.headroomMode = QStringLiteral("legacy");
    }
    state.combinedHeadroomDb = object.value(QStringLiteral("combinedHeadroomDb")).toDouble(0.0);
    state.customPresets = object.value(QStringLiteral("customPresets")).toObject();
    state.comparisonSlots = object.value(QStringLiteral("slots")).toObject();
    state.routing = object.value(QStringLiteral("routing")).toObject();
    state.settings = object.value(QStringLiteral("settings")).toObject();
    if (state.settings.value(QStringLiteral("mode")).toString() != QStringLiteral("advanced"))
        state.settings.insert(QStringLiteral("mode"), QStringLiteral("normal"));
    state.snapshots = object.value(QStringLiteral("snapshots")).toObject();
    state.presetMetadata = object.value(QStringLiteral("presetMetadata")).toObject();

    const QJsonValue bandsValue = object.value(QStringLiteral("bands"));
    if (bandsValue.isArray()) {
        const QJsonArray array = bandsValue.toArray();
        for (const QJsonValue &value : array) {
            bool bandOk = false;
            QString error;
            const EqBand band = EqBand::fromJson(value.toObject(), &bandOk, &error);
            if (!bandOk) {
                if (validation) {
                    validation->ok = false;
                    validation->errors.append(error);
                }
                continue;
            }
            state.bands.append(band);
        }
    } else if (validation) {
        validation->ok = false;
        validation->errors.append(QStringLiteral("missing bands array"));
    }

    const QJsonValue effectsValue = object.value(QStringLiteral("effects"));
    if (effectsValue.isArray()) {
        const QJsonArray array = effectsValue.toArray();
        for (const QJsonValue &value : array) {
            bool effectOk = false;
            QString error;
            const Effect effect = Effect::fromJson(value.toObject(), &effectOk, &error);
            if (!effectOk) {
                if (validation) {
                    validation->ok = false;
                    validation->errors.append(error);
                }
                continue;
            }
            state.effects.append(effect);
        }
    } else if (!effectsValue.isUndefined() && !effectsValue.isNull() && validation) {
        validation->ok = false;
        validation->errors.append(QStringLiteral("effects must be an array"));
    }

    const ValidationResult own = state.validate();
    if (validation) {
        validation->ok = validation->ok && own.ok;
        validation->errors.append(own.errors);
    }
    return state;
}

ValidationResult EqState::validate() const {
    ValidationResult result;
    if (schemaVersion < 1 || schemaVersion > kStateSchemaVersion) {
        result.ok = false;
        result.errors.append(QStringLiteral("unsupported state schema version"));
    }
    if (!std::isfinite(preampDb) || preampDb < -60.0 || preampDb > 60.0) {
        result.ok = false;
        result.errors.append(QStringLiteral("preamp outside -60..60 dB"));
    }
    if (bands.isEmpty()) {
        result.ok = false;
        result.errors.append(QStringLiteral("state contains no EQ bands"));
    }
    if (bands.size() > kMaximumBands) {
        result.ok = false;
        result.errors.append(QStringLiteral("too many EQ bands (maximum is %1)")
                                 .arg(kMaximumBands));
    }
    QSet<QString> effectIds;
    int effectSlots = 0;
    int eqStages = 0;
    for (const Effect &effect : effects) {
        if (effect.type == QStringLiteral("eq"))
            ++eqStages;
        else
            ++effectSlots;
        if (effect.type.isEmpty()) {
            result.ok = false;
            result.errors.append(QStringLiteral("effect with empty type"));
        }
        if (effectIds.contains(effect.id)) {
            result.ok = false;
            result.errors.append(QStringLiteral("duplicate effect id %1").arg(effect.id));
        }
        effectIds.insert(effect.id);
    }
    if (effectSlots > kMaxEffectSlots) {
        result.ok = false;
        result.errors.append(QStringLiteral("too many effect slots (maximum is %1)")
                                 .arg(kMaxEffectSlots));
    }
    if (eqStages > 1) {
        result.ok = false;
        result.errors.append(QStringLiteral("state contains more than one EQ stage"));
    }
    if (snapshots.size() > 64) {
        result.ok = false;
        result.errors.append(QStringLiteral("too many snapshots"));
    }
    if (customPresets.size() > 256) {
        result.ok = false;
        result.errors.append(QStringLiteral("too many custom presets"));
    }
    if (presetMetadata.size() > 512) {
        result.ok = false;
        result.errors.append(QStringLiteral("too much preset metadata"));
    }
    for (const Effect &effect : effects) {
        if (effect.params.size() > 64) {
            result.ok = false;
            result.errors.append(QStringLiteral("too many parameters on effect %1").arg(effect.id));
        }
    }
    const QJsonArray autoProfiles = routing.value(QStringLiteral("autoProfiles")).toArray();
    const QJsonArray links = routing.value(QStringLiteral("links")).toArray();
    const QJsonArray virtualNodes = routing.value(QStringLiteral("virtualNodes")).toArray();
    if (autoProfiles.size() > 128 || links.size() > 512 || virtualNodes.size() > 64) {
        result.ok = false;
        result.errors.append(QStringLiteral("too many routing intent entries"));
    }
    return result;
}

bool EqState::eqStageEnabled() const {
    // Older files omit the stage, which implies an enabled EQ at the front.
    return std::none_of(effects.cbegin(), effects.cend(), [](const Effect &effect) {
        return effect.type == QStringLiteral("eq") && !effect.enabled;
    });
}

double EqState::effectivePreampDb() const {
    const double preamp = clampFinite(preampDb, -60.0, 60.0);
    if (!preventClipping)
        return preamp;
    if (!eqStageEnabled())
        return std::min(preamp, 0.0);
    // A preamp cut already contributes headroom. Reserve only the extra
    // attenuation the cascade needs, rounding towards the safe side. Legacy
    // sessions also retain their individual-band minimum attenuation.
    double boost = clampFinite(combinedHeadroomDb, 0.0, 60.0);
    if (headroomMode == QStringLiteral("legacy")) {
        for (const EqBand &band : bands)
            if (band.enabled && (band.channel < 0 ||
                                 (band.channel < 8 && (activeChannelMask & (1u << band.channel)))))
                boost = std::max(boost, clampFinite(band.gainDb, -60.0, 60.0));
    }
    const double reserve = std::ceil(boost * 10.0 - 1e-8) / 10.0;
    return std::min(preamp, -reserve);
}

QVector<Effect> EqState::effectiveEffects() const {
    QVector<Effect> result = effects;
    for (const Effect &effect : result)
        if (effect.type == QStringLiteral("eq"))
            return result;
    Effect eq = Effect::create(QStringLiteral("eq"));
    eq.id = QStringLiteral("eq");
    result.prepend(eq);
    return result;
}

void EqState::ensureEqEffect() {
    effects = effectiveEffects();
}

QJsonObject EqState::snapshotState() const {
    QJsonObject object = toJson();
    object.remove(QStringLiteral("snapshots"));
    object.remove(QStringLiteral("routing"));
    auto preferences = object.value("settings").toObject();
    preferences.remove("recordingFolder");
    preferences.remove("mode");
    object.insert("settings", preferences);
    return object;
}

QJsonObject EqState::builtinPreset(const QString &name) {
    for (const auto &preset : builtinPresets())
        if (preset.toObject().value("name").toString() == name)
            return preset.toObject();
    return {};
}

QJsonArray EqState::legacyPresetNames() const {
    QJsonArray names;
    for (const auto &preset : builtinPresets())
        names.append(preset.toObject().value("name"));
    for (auto it = customPresets.constBegin(); it != customPresets.constEnd(); ++it)
        names.append(it.key());
    return names;
}

QJsonObject EqState::toLegacyJson() const {
    QJsonObject object = toJson();
    object.remove(QStringLiteral("schemaVersion"));
    object.insert(QStringLiteral("preamp"), preampDb);
    object.insert(QStringLiteral("presetNames"), legacyPresetNames());
    object.insert(QStringLiteral("effectivePreamp"), effectivePreampDb());
    QJsonArray metadata;
    for (auto it = presetMetadata.constBegin(); it != presetMetadata.constEnd(); ++it)
        metadata.append(QJsonObject{{QStringLiteral("name"), it.key()},
                                    {QStringLiteral("favorite"),
                                     it.value().toObject().value(QStringLiteral("favorite")).toBool()},
                                    {QStringLiteral("tags"),
                                     it.value().toObject().value(QStringLiteral("tags")).toArray()}});
    object.insert(QStringLiteral("presetMetadata"), metadata);
    return object;
}

QString defaultConfigDirectory() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    return QDir(base).filePath(QStringLiteral("peacepipe"));
}

QString legacyConfigDirectory() {
    const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    return QDir(base).filePath(QStringLiteral("equalizerapo"));
}

QString stateFilePath(const QString &configDirectory) {
    return QDir(configDirectory).filePath(QStringLiteral("state.json"));
}

QString legacyStateFilePath() {
    return QDir(legacyConfigDirectory()).filePath(QStringLiteral("state.json"));
}
} // namespace peacepipe

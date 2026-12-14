#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <cmath>

namespace peacepipe {

inline constexpr int kStateSchemaVersion = 4;
inline constexpr int kLegacyBandCount = 10;
inline constexpr int kMaximumBands = 64;
inline constexpr int kMaxEffectSlots = 16;

struct EqBand {
    double frequencyHz = 1000.0;
    double gainDb = 0.0;
    double q = 1.41;
    bool enabled = true;
    QString type = QStringLiteral("peak");
    // -1 applies to every channel; 0..7 selects one channel. This preserves
    // the master band while allowing per-channel PEQ/AutoEq imports.
    int channel = -1;
    QJsonObject extra;

    QJsonObject toJson() const;
    static EqBand fromJson(const QJsonObject &object, bool *ok = nullptr, QString *error = nullptr);
};

struct Effect {
    QString id;
    QString type;
    bool enabled = true;
    QJsonObject params;
    QJsonObject extra;

    QJsonObject toJson() const;
    static Effect fromJson(const QJsonObject &object, bool *ok = nullptr, QString *error = nullptr);
    static Effect create(const QString &type);
};

struct ValidationResult {
    bool ok = true;
    QStringList errors;
};

struct EqState {
    int schemaVersion = kStateSchemaVersion;
    bool enabled = true;
    QString preset = QStringLiteral("Flat");
    double preampDb = 0.0;
    bool preventClipping = false;
    QString headroomMode = QStringLiteral("legacy");
    double combinedHeadroomDb = 0.0;
    quint8 activeChannelMask = 0xff; // Derived from the DSP layout, never saved in a preset.
    QVector<EqBand> bands;
    QVector<Effect> effects;
    QJsonObject customPresets;
    QJsonObject comparisonSlots;
    QJsonObject routing;
    QJsonObject settings;
    QJsonObject snapshots;
    QJsonObject presetMetadata;
    QJsonObject extra;

    static EqState flat(int bandCount = kLegacyBandCount);
    static EqState safeInitial();
    static QJsonObject builtinPreset(const QString &name);
    static QVector<double> defaultFrequencies(int bandCount);
    static QVector<double> standardFrequencies(int bandCount);

    QJsonObject toJson() const;
    static EqState fromJson(const QJsonObject &object, ValidationResult *validation = nullptr);
    ValidationResult validate() const;

    bool eqStageEnabled() const;
    double effectivePreampDb() const;
    QJsonArray legacyPresetNames() const;
    QJsonObject toLegacyJson() const;
    QVector<Effect> effectiveEffects() const;
    void ensureEqEffect();
    QJsonObject snapshotState() const;
};

QString defaultConfigDirectory();
QString legacyConfigDirectory();
QString stateFilePath(const QString &configDirectory);
QString legacyStateFilePath();

bool finite(double value);
double clampFinite(double value, double low, double high, bool *ok = nullptr);

} // namespace peacepipe

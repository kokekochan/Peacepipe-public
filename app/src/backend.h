#pragma once

#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QVariantList>

#include "peacepipe/ipc_client.h"

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool daemonConnected READ daemonConnected NOTIFY daemonConnectedChanged)
    Q_PROPERTY(bool graphConnected READ graphConnected NOTIFY graphChanged)
    Q_PROPERTY(bool controlEq READ controlEq NOTIFY stateChanged)
    Q_PROPERTY(bool advancedMode READ advancedMode NOTIFY stateChanged)
    Q_PROPERTY(bool eqEnabled READ eqEnabled NOTIFY stateChanged)
    Q_PROPERTY(bool preventClipping READ preventClipping NOTIFY stateChanged)
    Q_PROPERTY(double preampDb READ preampDb NOTIFY stateChanged)
    Q_PROPERTY(double effectivePreampDb READ effectivePreampDb NOTIFY stateChanged)
    Q_PROPERTY(QString activePreset READ activePreset NOTIFY stateChanged)
    Q_PROPERTY(QStringList presetNames READ presetNames NOTIFY stateChanged)
    Q_PROPERTY(QJsonObject state READ state NOTIFY stateChanged)
    Q_PROPERTY(QVariantList bands READ bands NOTIFY stateChanged)
    Q_PROPERTY(QVariantList effects READ effects NOTIFY stateChanged)
    Q_PROPERTY(QVariantList response READ response NOTIFY stateChanged)
    Q_PROPERTY(int sampleRate READ sampleRate NOTIFY stateChanged)
    Q_PROPERTY(QVariantList nodes READ nodes NOTIFY graphChanged)
    Q_PROPERTY(QJsonObject routing READ routing NOTIFY routingChanged)
    Q_PROPERTY(QString defaultSinkName READ defaultSinkName NOTIFY graphChanged)
    Q_PROPERTY(QString defaultSourceName READ defaultSourceName NOTIFY graphChanged)
    Q_PROPERTY(int targetSinkId READ targetSinkId NOTIFY routingChanged)
    Q_PROPERTY(int targetSourceId READ targetSourceId NOTIFY routingChanged)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY graphChanged)
    Q_PROPERTY(QVariantList ports READ ports NOTIFY graphChanged)
    Q_PROPERTY(QVariantList links READ links NOTIFY graphChanged)
    Q_PROPERTY(QVariantMap snapshots READ snapshots NOTIFY stateChanged)
    Q_PROPERTY(QVariantList presetSearchResults READ presetSearchResults NOTIFY presetSearchChanged)
    Q_PROPERTY(QString lastImportReport READ lastImportReport NOTIFY stateChanged)
    Q_PROPERTY(QVariantList meters READ meters NOTIFY metersChanged)
    Q_PROPERTY(QVariantList spectrum READ spectrum NOTIFY metersChanged)
    Q_PROPERTY(int revision READ revision NOTIFY stateChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY errorChanged)

public:
    explicit Backend(QObject *parent = nullptr, bool autoConnect = true);

    int count() const { return m_count; }
    bool daemonConnected() const { return m_ipc.connected(); }
    bool graphConnected() const { return m_graph.value(QStringLiteral("connected")).toBool(); }
    bool controlEq() const { return m_state.value(QStringLiteral("controlEq")).toBool(); }
    bool advancedMode() const {
        return m_state.value(QStringLiteral("settings")).toObject()
                   .value(QStringLiteral("mode")).toString() == QStringLiteral("advanced");
    }
    bool eqEnabled() const { return m_state.value(QStringLiteral("enabled")).toBool(true); }
    bool preventClipping() const { return m_state.value(QStringLiteral("preventClipping")).toBool(); }
    double preampDb() const { return m_state.value(QStringLiteral("preamp")).toDouble(); }
    double effectivePreampDb() const {
        return m_state.value(QStringLiteral("effectivePreamp")).toDouble(preampDb());
    }
    QString activePreset() const { return m_state.value(QStringLiteral("preset")).toString(); }
    QJsonObject state() const { return m_state; }
    QStringList presetNames() const;
    QVariantList bands() const;
    QVariantList effects() const;
    QVariantList response() const;
    int sampleRate() const;
    QVariantList nodes() const;
    QVariantList devices() const;
    QVariantList ports() const;
    QVariantList links() const;
    QVariantMap snapshots() const;
    QVariantList presetSearchResults() const { return m_presetSearchResults; }
    QString lastImportReport() const;
    QJsonObject routing() const { return m_routing; }
    QString defaultSinkName() const { return m_graph.value(QStringLiteral("defaultSink")).toString(); }
    QString defaultSourceName() const { return m_graph.value(QStringLiteral("defaultSource")).toString(); }
    int targetSinkId() const { return m_routing.value(QStringLiteral("targetSink")).toInt(); }
    int targetSourceId() const { return m_routing.value(QStringLiteral("targetSource")).toInt(); }
    QVariantList meters() const { return m_meters; }
    QVariantList spectrum() const { return m_spectrum; }
    QString lastError() const { return m_lastError; }
    int revision() const { return m_revision; }

    Q_INVOKABLE void primaryAction();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void startService();
    Q_INVOKABLE void applyEq();
    Q_INVOKABLE void resetMeters();
    Q_INVOKABLE void setBand(int index, double gainDb);
    Q_INVOKABLE void setBandPoint(int index, double frequencyHz, double gainDb);
    Q_INVOKABLE void setFrequency(int index, double frequencyHz);
    Q_INVOKABLE void setQ(int index, double q);
    Q_INVOKABLE void setBandType(int index, const QString &type);
    Q_INVOKABLE void setBandEnabled(int index, bool enabled);
    Q_INVOKABLE void setBandChannel(int index, int channel);
    Q_INVOKABLE void addBand(int index, double frequencyHz, double gainDb, double q, const QString &type);
    Q_INVOKABLE void removeBand(int index);
    Q_INVOKABLE void setBandLayout(int count);
    Q_INVOKABLE void setHeadroomMode(const QString &mode);
    Q_INVOKABLE void addEffect(const QString &type);
    Q_INVOKABLE void removeEffect(const QString &id);
    Q_INVOKABLE void moveEffect(const QString &id, int index);
    Q_INVOKABLE void setEffectEnabled(const QString &id, bool enabled);
    Q_INVOKABLE void setEffectParam(const QString &id, const QString &key, const QVariant &value);
    Q_INVOKABLE void setEffectParams(const QString &id, const QVariantMap &params);
    Q_INVOKABLE void setConvolutionIr(const QString &id, const QString &path);
    Q_INVOKABLE void saveSnapshot(const QString &name);
    Q_INVOKABLE void recallSnapshot(const QString &name);
    Q_INVOKABLE void deleteSnapshot(const QString &name);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void setPresetFavorite(const QString &name, bool favorite);
    Q_INVOKABLE void setPresetTags(const QString &name, const QStringList &tags);
    Q_INVOKABLE void searchPresets(const QString &query, const QString &tag = {});
    Q_INVOKABLE void importFile(const QString &path, bool allowPartial = false);
    Q_INVOKABLE void importText(const QString &name, const QString &text, bool allowPartial = false);
    Q_INVOKABLE void exportApo(const QString &path);
    Q_INVOKABLE void importEasyEffects(const QString &path, bool apply = true);
    Q_INVOKABLE void importPeaceAutomation(const QString &path, bool apply = true);
    Q_INVOKABLE void setDeviceProfile(int deviceId, int index, bool save = true);
    Q_INVOKABLE void setDeviceRoute(int deviceId, int index, const QString &direction, bool save = true, int node = 0);
    Q_INVOKABLE void connectLink(int outputNode, int inputNode, const QString &outputPort = {}, const QString &inputPort = {});
    Q_INVOKABLE void connectLinkWithFlags(int outputNode, int inputNode, const QString &outputPort,
                                          const QString &inputPort, bool exclusive, bool pin,
                                          bool active = true);
    Q_INVOKABLE void setAutoProfiles(const QVariantList &rules);
    Q_INVOKABLE void disconnectLink(int linkId);
    Q_INVOKABLE void disconnectNode(int nodeId);
    Q_INVOKABLE void createVirtualSink(const QString &name, const QString &description, int channels = 2);
    Q_INVOKABLE void createVirtualSource(const QString &name, const QString &description, int channels = 2);
    Q_INVOKABLE void destroyVirtualNode(int nodeId);
    Q_INVOKABLE void setClock(int rate, int quantum, int minQuantum = 0, int maxQuantum = 0);
    Q_INVOKABLE void setNodeLatency(int nodeId, int latencyNs);
    Q_INVOKABLE void setRoutingIntent(const QVariantMap &intent);
    Q_INVOKABLE void setPreamp(double preampDb);
    Q_INVOKABLE void startRecording(const QString &folder);
    Q_INVOKABLE void stopRecording();
    Q_INVOKABLE void setAdvancedMode(bool advanced);
    Q_INVOKABLE void setEqEnabled(bool enabled);
    Q_INVOKABLE void setPreventClipping(bool enabled);
    Q_INVOKABLE void selectPreset(const QString &name);
    Q_INVOKABLE void savePreset(const QString &name);
    Q_INVOKABLE void deletePreset(const QString &name);
    Q_INVOKABLE void storeSlot(int slot);
    Q_INVOKABLE void recallSlot(int slot);
    Q_INVOKABLE void scaleBands(double factor);
    Q_INVOKABLE void resetFlat();
    Q_INVOKABLE void setNodeVolume(int nodeId, double volume);
    Q_INVOKABLE void setNodeChannelVolumes(int nodeId, const QVariantList &volumes);
    Q_INVOKABLE void setNodeMuted(int nodeId, bool muted);
    Q_INVOKABLE void setDefaultSink(int nodeId);
    Q_INVOKABLE void setDefaultSource(int nodeId);
    Q_INVOKABLE void moveStream(int streamNodeId, int targetNodeId);
    Q_INVOKABLE void setRoutingEnabled(bool enabled);

signals:
    void countChanged();
    void daemonConnectedChanged();
    void stateChanged();
    void graphChanged();
    void routingChanged();
    void presetSearchChanged();
    void metersChanged();
    void errorChanged();

private:
    void updateState(const QJsonObject &state);
    void setError(const QString &error);

    peacepipe::IpcClient m_ipc;
    QJsonObject m_state;
    QJsonObject m_graph;
    QJsonObject m_routing;
    QVariantList m_meters;
    QVariantList m_spectrum;
    QVariantList m_presetSearchResults;
    QString m_lastError;
    int m_revision = 0;
    int m_count = 0;
};
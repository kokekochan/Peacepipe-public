#pragma once

#include "peacepipe/models.h"
#include "peacepipe/state_store.h"
#include "pipewire_graph.h"
#include "playback_recorder.h"

#include <QJsonObject>
#include <QLockFile>

#include <memory>

#include <QHash>
#include <QSet>
#include <QLocalServer>
#include <QLocalSocket>
#include <QObject>
#include <QTimer>

namespace peacepipe {

class AudioRouter;
class DspEngine;

class ControlServer : public QObject {
    Q_OBJECT

public:
    ControlServer(StateStore *store, PipeWireGraph *graph, DspEngine *engine = nullptr,
                   AudioRouter *router = nullptr, DspEngine *captureEngine = nullptr,
                   QObject *parent = nullptr);
    ~ControlServer() override;

    bool listen(const QString &path, QString *error = nullptr);
    void setControlEq(bool enabled) { m_controlEq = enabled; }
    bool controlEq() const { return m_controlEq; }

    EqState state() const { return m_state; }
    int revision() const { return m_revision; }
    void applyCurrentState(bool persist = true);
    void restoreConvolutionIrs();
    void flush();
    void broadcastMeters();

signals:
    void stateChanged();
    void errorOccurred(const QString &message);

private:
    struct Client {
        QLocalSocket *socket = nullptr;
        QByteArray buffer;
    };

    void acceptConnection();
    void readClient(QLocalSocket *socket);
    void removeClient(QLocalSocket *socket);
    QJsonObject handleRequest(const QJsonObject &request, QString *error);
    QJsonObject legacyResponse();
    QJsonArray meterData() const;
    QJsonArray spectrumData() const;
    QJsonObject routingStatus() const;
    QString playbackMonitor() const;
    void selectDefault(uint32_t node, bool playback, QString *error);
    void commit(bool persist = true);
    void broadcastState();
    void broadcastGraph();
    void broadcastGraphParameters();
    void processGraphStructure();
    void applyEqToGraph();

    bool setBand(const QJsonObject &request, QString *error);
    bool setBands(const QJsonObject &request, QString *error);
    bool addBand(const QJsonObject &request, QString *error);
    bool removeBand(const QJsonObject &request, QString *error);
    bool setBandLayout(const QJsonObject &request, QString *error);
    bool setHeadroomMode(const QJsonObject &request, QString *error);
    bool addEffect(const QJsonObject &request, QString *error);
    bool removeEffect(const QJsonObject &request, QString *error);
    bool moveEffect(const QJsonObject &request, QString *error);
    bool setEffectEnabled(const QJsonObject &request, QString *error);
    bool setEffectParam(const QJsonObject &request, QString *error);
    bool setEffectParams(const QJsonObject &request, QString *error);
    bool setConvolutionIr(const QJsonObject &request, QString *error);
    bool saveSnapshot(const QJsonObject &request, QString *error);
    bool recallSnapshot(const QJsonObject &request, QString *error);
    bool deleteSnapshot(const QJsonObject &request, QString *error);
    bool setPresetFavorite(const QJsonObject &request, QString *error);
    bool setPresetTags(const QJsonObject &request, QString *error);
    bool undo(QString *error);
    bool redo(QString *error);
    bool importFile(const QJsonObject &request, QString *error);
    bool importEasyEffects(const QJsonObject &request, QString *error);
    bool importPeaceAutomation(const QJsonObject &request, QString *error);
    bool exportApo(const QJsonObject &request, QString *error);
    bool setRoutingIntent(const QJsonObject &request, QString *error);
    int effectSlotForId(const QString &id) const;
    void updateResponse();
    void applyAutoProfiles();
    void reconcileRoutingIntent();
    void rememberForUndo(const QJsonObject &before);
    void restoreStateObject(const QJsonObject &object, bool preserveCollections);
    bool setPreamp(const QJsonObject &request, QString *error);
    bool setEnabled(const QJsonObject &request, QString *error);
    bool setPreventClipping(const QJsonObject &request, QString *error);
    bool scale(const QJsonObject &request, QString *error);
    bool storeSlot(const QJsonObject &request, QString *error);
    bool recallSlot(const QJsonObject &request, QString *error);
    bool setPreset(const QJsonObject &request, QString *error);
    bool savePreset(const QJsonObject &request, QString *error);
    bool deletePreset(const QJsonObject &request, QString *error);
    bool reset(const QJsonObject &request, QString *error);

    StateStore *m_store;
    PipeWireGraph *m_graph;
    DspEngine *m_engine = nullptr;
    DspEngine *m_captureEngine = nullptr;
    AudioRouter *m_router = nullptr;
    PlaybackRecorder m_recorder;
    QLocalServer m_server;
    QHash<QLocalSocket *, Client> m_clients;
    QTimer m_saveTimer;
    QTimer m_graphStructureTimer;
    QTimer m_graphParameterTimer;
    QSet<uint32_t> m_pendingParameterNodes;
    QTimer m_meterTimer;
    QTimer m_rateTimer;
    EqState m_state;
    QJsonArray m_response;
    QString m_saveError;
    int m_revision = 0;
    bool m_lastPlaybackReady = false;
    uint32_t m_lastTargetSink = 0;
    uint32_t m_lastTargetSource = 0;
    bool m_controlEq = false;
    uint32_t m_lastEqNodeId = 0;
    QHash<QString, QString> m_autoProfileApplied;
    QVector<QJsonObject> m_undo;
    QVector<QJsonObject> m_redo;
    QJsonObject m_auxiliary;
    std::unique_ptr<QLockFile> m_instanceLock;
    bool m_listened = false;
};

} // namespace peacepipe
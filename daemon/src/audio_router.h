#pragma once

#include "pipewire_graph.h"

#include <QDateTime>
#include <QJsonObject>
#include <QObject>
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>

namespace peacepipe {

class DspEngine;

// Owns the small, explicitly tagged routing graph that makes the DSP sink
// available to normal applications:
//
//   application -> peacepipe.sink (monitor) -> DSP -> physical sink
//
// WirePlumber continues to own hardware defaults and saved stream policy.
// Peacepipe only changes the session default to its own virtual sink while
// routing is enabled, and remembers the physical target separately.
class AudioRouter : public QObject {
    Q_OBJECT
public:
    AudioRouter(PipeWireGraph *graph, DspEngine *playbackEngine,
                DspEngine *captureEngine = nullptr, QObject *parent = nullptr);

    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled);
    // Drop routing ownership without touching the (possibly dead) graph.
    // Used by the reconnect supervisor before recreating engines/graph.
    void suspendForReconnect();
    void setPlaybackTargetName(const QString &name);
    void setCaptureTargetName(const QString &name);
    QString playbackTargetName() const { return m_playbackTargetName; }
    QString captureTargetName() const { return m_captureTargetName; }
    uint32_t playbackTargetId() const;
    uint32_t captureTargetId() const;
    uint32_t virtualSinkId() const;
    uint32_t virtualSourceId() const;
    QJsonObject statusJson() const;
    static QHash<QString, uint32_t> hardwareChannels(const QList<GraphPort> &ports,
                                                    int declaredChannels);

    // Called by the control server before shutdown so the next session does
    // not inherit a default pointing at a node that is about to disappear.
    void restorePhysicalDefault();
    void reconcile();

    std::function<void(const QString &sinkName, const QString &sourceName)> onTargetChanged;
    std::function<void(const QString &message)> onDiagnostic;

private:
    void report(const QString &message);
    QStringList m_diagnostics;

signals:
    void statusChanged();

private:
    void scheduleReconcile(int delayMs = 60);
    void ensureVirtualDevices();
    using PortPair = QPair<uint32_t, uint32_t>; // output port, input port
    using Path = QSet<PortPair>;
    Path pathFor(bool playback, bool *monoTarget = nullptr) const;
    bool pathReady(const Path &path) const;
    void ensurePaths(const Path &wanted);
    void releasePlayback();
    void ensureLink(uint32_t outputNode, uint32_t outputPort,
                    uint32_t inputNode, uint32_t inputPort);
    uint32_t physicalDefaultSinkId() const;
    uint32_t physicalDefaultSourceId() const;

    PipeWireGraph *m_graph;
    DspEngine *m_playbackEngine;
    DspEngine *m_captureEngine = nullptr;
    QTimer m_reconcileTimer;
    int m_reconcileCount = 0;
    qint64 m_lastReconcileMs = 0;
    qint64 m_lastLinkAttemptMs = 0;
    bool m_enabled = false;
    bool m_settingDefault = false;
    qint64 m_sinkRequestedAt = 0;
    qint64 m_sourceRequestedAt = 0;
    qint64 m_playbackLostAt = 0;
    QString m_playbackTargetName;
    QString m_captureTargetName;
    QHash<PortPair, qint64> m_pendingLinks;
    QSet<uint32_t> m_destroyingLinks;
};

} // namespace peacepipe
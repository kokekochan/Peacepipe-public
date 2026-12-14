#include "audio_router.h"

#include "channel_layout.h"
#include "dsp_engine.h"

#include <QJsonArray>
#include <QSet>

#include <algorithm>

namespace peacepipe {
namespace {
bool automaticLink(const GraphLink &link) {
    return link.peacepipeOwned && link.properties.value("peacepipe.automatic").toString() == "true";
}
} // namespace

AudioRouter::AudioRouter(PipeWireGraph *graph, DspEngine *playbackEngine,
                         DspEngine *captureEngine, QObject *parent)
    : QObject(parent), m_graph(graph), m_playbackEngine(playbackEngine),
      m_captureEngine(captureEngine) {
    m_reconcileTimer.setSingleShot(true);
    connect(&m_reconcileTimer, &QTimer::timeout, this, &AudioRouter::reconcile);
    connect(m_graph, &PipeWireGraph::graphStructureChanged, this, [this] {
        // Coalesce a registry burst. Ports and links can disappear just
        // before their node, particularly on a profile or device switch.
        if (m_enabled)
            scheduleReconcile(10);
    });
    connect(m_graph, &PipeWireGraph::nodeRemoved, this, [this](uint32_t, const QString &name) {
        if (name == QStringLiteral("peacepipe.sink")) {
            m_sinkRequestedAt = 0;
        } else if (name == QStringLiteral("peacepipe.source")) {
            m_sourceRequestedAt = 0;
        }
    });
}

uint32_t AudioRouter::virtualSinkId() const {
    return m_graph->findNodeByName(QStringLiteral("peacepipe.sink"));
}

uint32_t AudioRouter::virtualSourceId() const {
    return m_graph->findNodeByName(QStringLiteral("peacepipe.source"));
}

uint32_t AudioRouter::playbackTargetId() const {
    uint32_t id = 0;
    if (!m_playbackTargetName.isEmpty())
        id = m_graph->findNodeByName(m_playbackTargetName);
    const GraphNode named = m_graph->nodes().value(id);
    if (!named.canRoute(true))
        id = 0;
    if (id == 0)
        id = physicalDefaultSinkId();
    return id;
}

uint32_t AudioRouter::captureTargetId() const {
    uint32_t id = 0;
    if (!m_captureTargetName.isEmpty())
        id = m_graph->findNodeByName(m_captureTargetName);
    if (!m_graph->nodes().value(id).canRoute(false))
        id = 0;
    if (id == 0)
        id = physicalDefaultSourceId();
    return id;
}

uint32_t AudioRouter::physicalDefaultSinkId() const {
    const QString name = m_graph->defaultSinkName();
    if (!name.isEmpty() && name != QStringLiteral("peacepipe.sink")) {
        const uint32_t id = m_graph->findNodeByName(name);
        const GraphNode node = m_graph->nodes().value(id);
        if (node.canRoute(true))
            return id;
    }
    // After a crash the saved default may still name our vanished sink (or a
    // foreign processor). Prefer a real, non-virtual hardware sink.
    uint32_t fallback = 0;
    uint32_t virtualFallback = 0;
    const auto nodes = m_graph->nodes();
    for (const GraphNode &node : nodes) {
        if (!node.canRoute(true))
            continue;
        if (node.isVirtual) {
            if (virtualFallback == 0 || node.id < virtualFallback)
                virtualFallback = node.id;
            continue;
        }
        if (fallback == 0 || node.id < fallback)
            fallback = node.id;
    }
    return fallback != 0 ? fallback : virtualFallback;
}

uint32_t AudioRouter::physicalDefaultSourceId() const {
    const QString name = m_graph->defaultSourceName();
    if (!name.isEmpty() && name != QStringLiteral("peacepipe.source")) {
        const uint32_t id = m_graph->findNodeByName(name);
        if (m_graph->nodes().value(id).canRoute(false))
            return id;
    }
    // Once Peacepipe owns the session source, the metadata names our virtual
    // source. Fall back to a real capture device just as playback does for
    // sinks; otherwise the microphone path silently has no target.
    uint32_t fallback = 0;
    uint32_t virtualFallback = 0;
    const auto nodes = m_graph->nodes();
    for (const GraphNode &node : nodes) {
        if (!node.canRoute(false))
            continue;
        if (node.isVirtual) {
            if (virtualFallback == 0 || node.id < virtualFallback)
                virtualFallback = node.id;
            continue;
        }
        if (fallback == 0 || node.id < fallback)
            fallback = node.id;
    }
    return fallback != 0 ? fallback : virtualFallback;
}

void AudioRouter::setEnabled(bool enabled) {
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    if (m_enabled) {
        m_sinkRequestedAt = 0;
        m_sourceRequestedAt = 0;
        const GraphNode oldDefault = m_graph->nodes().value(physicalDefaultSinkId());
        if (m_playbackTargetName.isEmpty())
            m_playbackTargetName = oldDefault.name;
        if (m_captureTargetName.isEmpty())
            m_captureTargetName = m_graph->nodes().value(physicalDefaultSourceId()).name;
        ensureVirtualDevices();
        reconcile();
    } else {
        // Removing the virtual endpoints alone leaves the hardware side of
        // both filters running, including a live link from the microphone.
        ensurePaths({});
        restorePhysicalDefault();
        m_playbackLostAt = 0;
        m_destroyingLinks.clear();
        m_reconcileTimer.stop();
    }
    emit statusChanged();
}

void AudioRouter::suspendForReconnect() {
    m_enabled = false;
    m_reconcileTimer.stop();
    m_sinkRequestedAt = 0;
    m_sourceRequestedAt = 0;
    m_playbackLostAt = 0;
    m_pendingLinks.clear();
    m_destroyingLinks.clear();
    m_diagnostics.clear();
    emit statusChanged();
}

void AudioRouter::setPlaybackTargetName(const QString &name) {
    if (name == m_playbackTargetName)
        return;
    m_playbackTargetName = name;
    if (onTargetChanged)
        onTargetChanged(m_playbackTargetName, m_captureTargetName);
    if (m_enabled)
        reconcile();
    emit statusChanged();
}

void AudioRouter::setCaptureTargetName(const QString &name) {
    if (name == m_captureTargetName)
        return;
    m_captureTargetName = name;
    if (onTargetChanged)
        onTargetChanged(m_playbackTargetName, m_captureTargetName);
    if (m_enabled)
        reconcile();
    emit statusChanged();
}

void AudioRouter::report(const QString &message) {
    if (message.isEmpty())
        return;
    if (!m_diagnostics.contains(message))
        m_diagnostics.append(message);
    if (onDiagnostic)
        onDiagnostic(message);
}

void AudioRouter::ensureVirtualDevices() {
    if (!m_graph->connected())
        return;
    // A successful factory request is asynchronous. Retry an unfulfilled
    // request, and clear the pending flag once the registry reports the node.
    const auto now = QDateTime::currentMSecsSinceEpoch();
    if (virtualSinkId()) {
        m_sinkRequestedAt = 0;
    } else if (now - m_sinkRequestedAt >= 2000) {
        m_sinkRequestedAt = now;
        QString error;
        m_graph->createVirtualSink(QStringLiteral("peacepipe.sink"), QStringLiteral("Peacepipe"),
                                   m_playbackEngine ? m_playbackEngine->channels() : 2, &error);
        report(error);
    }
    if (m_sinkRequestedAt)
        scheduleReconcile(2100);
    if (!m_captureEngine || !m_captureEngine->running())
        return;
    if (virtualSourceId()) {
        m_sourceRequestedAt = 0;
    } else if (now - m_sourceRequestedAt >= 2000) {
        m_sourceRequestedAt = now;
        QString error;
        m_graph->createVirtualSource(QStringLiteral("peacepipe.source"),
                                     QStringLiteral("Peacepipe Microphone"),
                                     m_captureEngine->channels(), &error);
        report(error);
    }
    if (m_sourceRequestedAt)
        scheduleReconcile(2100);
}

void AudioRouter::ensureLink(uint32_t outputNode, uint32_t outputPort,
                             uint32_t inputNode, uint32_t inputPort) {
    if (outputNode == 0 || inputNode == 0 || outputPort == 0 || inputPort == 0)
        return;
    const PortPair key{outputPort, inputPort};
    const auto links = m_graph->links();
    for (const GraphLink &link : links) {
        if (link.outputPort == outputPort && link.inputPort == inputPort) {
            m_pendingLinks.remove(key);
            if (link.state == QStringLiteral("error") && automaticLink(link)) {
                QString error;
                if (!m_graph->destroyLink(link.id, true, &error))
                    report(error);
                scheduleReconcile(500);
            } else {
                m_destroyingLinks.remove(link.id);
            }
            return;
        }
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const auto pending = m_pendingLinks.constFind(key);
    if (pending != m_pendingLinks.constEnd() && now - pending.value() < 2000)
        return;
    m_pendingLinks.insert(key, now);
    QString error;
    m_graph->createLink(outputNode, inputNode,
                        m_graph->ports().value(outputPort).name,
                        m_graph->ports().value(inputPort).name, true, &error, false, true);
    if (!error.isEmpty()) {
        m_pendingLinks.remove(key);
        report(error);
    }
}

// A device may publish FL a full graph update before FR, or vice versa.
// One visible port is not evidence of mono. Honor explicit channel names
// first. Only use port order when the whole stereo pair lacks channel names.
QHash<QString, uint32_t> AudioRouter::hardwareChannels(const QList<GraphPort> &ports,
                                                       int declaredChannels) {
    QHash<QString, uint32_t> result;
    QList<GraphPort> unnamed;
    for (const auto &port : ports) {
        QString channel = port.channel;
        if (channel.isEmpty() || channel == "UNK" || channel.startsWith("AUX")) {
            const auto suffix = port.name.section('_', -1);
            if (suffix == "MONO" || channelLayout(8).contains(suffix.toLatin1()))
                channel = suffix;
            else {
                unnamed.append(port);
                continue;
            }
        }
        result.insert(channel, port.id);
    }
    if (ports.size() == 1 && declaredChannels == 1)
        result["MONO"] = ports.first().id;
    if (result.contains("MONO")) {
        result["FL"] = result["FR"] = result.value("MONO");
    } else if (result.isEmpty() && unnamed.size() >= 2) {
        // Global registry IDs can be recycled in any order.
        std::sort(unnamed.begin(), unnamed.end(), [](const auto &left, const auto &right) {
            const int a = left.properties.value("port.id").toVariant().toInt();
            const int b = right.properties.value("port.id").toVariant().toInt();
            return a == b ? left.id < right.id : a < b;
        });
        result["FL"] = unnamed[0].id;
        result["FR"] = unnamed[1].id;
    }
    return result;
}

AudioRouter::Path AudioRouter::pathFor(bool playback, bool *monoTarget) const {
    const auto *engine = playback ? m_playbackEngine : m_captureEngine;
    if (!m_enabled || !engine || !engine->running())
        return {};
    const auto device = playback ? virtualSinkId() : virtualSourceId();
    const auto target = playback ? playbackTargetId() : captureTargetId();
    const auto dsp = m_graph->findNodeByName(engine->nodeName());
    if (!device || !target || !dsp)
        return {};

    const auto ports = m_graph->ports();
    QList<GraphPort> hardware;
    for (const auto &port : ports)
        if (port.nodeId == target && port.direction == (playback ? "in" : "out")
            && !port.format.contains("midi", Qt::CaseInsensitive))
            hardware.append(port);
    const auto mapped = hardwareChannels(hardware, m_graph->nodes().value(target).channels);
    if (!mapped.value("FL") || !mapped.value("FR"))
        return {};

    if (monoTarget)
        *monoTarget = mapped.contains("MONO") && engine->channels() > 1;
    Path path;
    for (const auto &position : channelLayout(engine->channels())) {
        const auto channel = QString::fromLatin1(position);
        const auto input = m_graph->findPort(dsp, "input_" + channel);
        const auto output = m_graph->findPort(dsp, "output_" + channel);
        auto local = m_graph->findPort(device, (playback ? "monitor_" : "input_") + channel);
        if (!playback && !local)
            local = m_graph->findPort(device, "playback_" + channel);
        if (!input || !output || !local)
            return {};
        path.insert(playback ? PortPair{local, input} : PortPair{output, local});
        // A mono playback engine feeds both fronts. A two-channel engine
        // feeding a true mono sink is normalized before PipeWire sums it.
        if (channel == "MONO" && playback) {
            path.insert({output, mapped.value("FL")});
            path.insert({output, mapped.value("FR")});
        } else if (const auto port = mapped.value(channel == "MONO" ? "FL" : channel)) {
            path.insert(playback ? PortPair{output, port} : PortPair{port, input});
        }
    }
    return path;
}

bool AudioRouter::pathReady(const Path &path) const {
    if (path.isEmpty())
        return false;
    auto missing = path;
    const auto links = m_graph->links();
    for (const auto &link : links)
        if (link.state == "paused" || link.state == "active")
            missing.remove({link.outputPort, link.inputPort});
    return missing.isEmpty();
}

void AudioRouter::ensurePaths(const Path &wanted) {
    m_lastLinkAttemptMs = QDateTime::currentMSecsSinceEpoch();
    const auto links = m_graph->links();
    m_destroyingLinks.removeIf([&](uint32_t id) { return !links.contains(id); });
    m_pendingLinks.removeIf([&](auto it) { return !wanted.contains(it.key()); });
    // Retire stale endpoints even if the device ID did not change.
    // Leave patchbay and manually pinned links alone.
    for (const auto &link : links) {
        if (!automaticLink(link) || wanted.contains({link.outputPort, link.inputPort})
            || m_destroyingLinks.contains(link.id))
            continue;
        QString error;
        if (m_graph->destroyLink(link.id, true, &error))
            m_destroyingLinks.insert(link.id);
        else
            report(error);
        scheduleReconcile(120);
    }
    const auto ports = m_graph->ports();
    for (const auto &pair : wanted)
        ensureLink(ports.value(pair.first).nodeId, pair.first, ports.value(pair.second).nodeId, pair.second);
}

void AudioRouter::reconcile() {
    if (!m_enabled || !m_graph->connected())
        return;
    ++m_reconcileCount;
    m_lastReconcileMs = QDateTime::currentMSecsSinceEpoch();
    m_diagnostics.clear();
    ensureVirtualDevices();
    const uint32_t sink = virtualSinkId();
    if (sink == 0)
        return;
    bool targetChanged = false;
    // Fill in an unset target once; a previously selected target may be
    // temporarily absent while PipeWire recreates it and must remain the
    // persisted choice.
    if (m_playbackTargetName.isEmpty()) {
        const GraphNode target = m_graph->nodes().value(physicalDefaultSinkId());
        if (target.id != 0) {
            m_playbackTargetName = target.name;
            targetChanged = true;
        }
    }
    if (m_captureEngine && m_captureTargetName.isEmpty()) {
        const GraphNode target = m_graph->nodes().value(physicalDefaultSourceId());
        if (target.id != 0) {
            m_captureTargetName = target.name;
            targetChanged = true;
        }
    }
    if (targetChanged && onTargetChanged)
        onTargetChanged(m_playbackTargetName, m_captureTargetName);
    // Never replace the session default before the physical target is known:
    // doing so would lose the device the user was listening to.
    if (m_playbackTargetName.isEmpty())
        return;
    bool monoTarget = false;
    const Path playback = pathFor(true, &monoTarget);
    if (m_playbackEngine)
        m_playbackEngine->setMonoTarget(monoTarget);
    const Path capture = pathFor(false);
    ensurePaths(playback | capture);
    const bool ready = pathReady(playback);
    const GraphNode sinkNode = m_graph->nodes().value(sink);
    // Let WirePlumber move ordinary playback streams with the default.
    // Writing target.object for each new stream persists a pin per media
    // role and overrides explicit app or mixer output selections.
    if (ready && !sinkNode.serial.isEmpty() && !m_settingDefault
        && m_graph->defaultSinkName() != sinkNode.name) {
        m_settingDefault = true;
        m_graph->setDefaultSink(sink);
        m_settingDefault = false;
    }
    if (pathReady(capture)) {
        const uint32_t source = virtualSourceId();
        const GraphNode sourceNode = m_graph->nodes().value(source);
        if (source != 0 && !sourceNode.serial.isEmpty()
            && m_graph->defaultSourceName() != sourceNode.name) {
            m_graph->setDefaultSource(source);
        }
    }
    if (ready) {
        m_playbackLostAt = 0;
    } else if (playbackTargetId()) {
        // Allow ports to negotiate without flapping the default. If a
        // previously active path stays broken, keep sound going directly.
        if (!m_playbackLostAt)
            m_playbackLostAt = m_lastReconcileMs;
        if (m_lastReconcileMs - m_playbackLostAt >= 200) {
            if (m_graph->defaultSinkName() == sinkNode.name)
                releasePlayback();
            scheduleReconcile(2100);
        } else {
            scheduleReconcile(220);
        }
    }
    emit statusChanged();
}

void AudioRouter::scheduleReconcile(int delayMs) {
    if (!m_reconcileTimer.isActive() || m_reconcileTimer.remainingTime() > delayMs)
        m_reconcileTimer.start(delayMs);
}

void AudioRouter::releasePlayback() {
    const auto target = playbackTargetId();
    if (target)
        m_graph->setDefaultSink(target);
    // WirePlumber can restore a stream's target even when it did not
    // originate in this process. Withdraw our endpoint on hand-off so
    // these streams also follow the physical default.
    if (const auto sink = virtualSinkId())
        m_graph->destroyVirtualNode(sink);
}

void AudioRouter::restorePhysicalDefault() {
    if (!m_graph->connected())
        return;
    releasePlayback();
    if (m_captureEngine) {
        const uint32_t sourceId = captureTargetId();
        const GraphNode source = m_graph->nodes().value(sourceId);
        if (source.canRoute(false))
            m_graph->setDefaultSource(sourceId);
        if (const auto virtualSource = virtualSourceId())
            m_graph->destroyVirtualNode(virtualSource);
    }
}

QJsonObject AudioRouter::statusJson() const {
    QJsonArray errors;
    for (const QString &diagnostic : m_diagnostics)
        errors.append(diagnostic);
    const uint32_t sinkId = virtualSinkId();
    const uint32_t sourceId = virtualSourceId();
    const uint32_t targetSink = playbackTargetId();
    const uint32_t targetSource = captureTargetId();
    if (!m_enabled)
        errors.append(QStringLiteral("routing disabled"));
    if (m_enabled && sinkId == 0)
        errors.append(QStringLiteral("Peacepipe virtual sink is not in the graph"));
    if (m_enabled && m_captureEngine && sourceId == 0)
        errors.append(QStringLiteral("Peacepipe virtual source is not in the graph"));
    if (m_playbackEngine && m_playbackEngine->running()
        && m_graph->findNodeByName(m_playbackEngine->nodeName()) == 0)
        errors.append(QStringLiteral("Peacepipe DSP node is not in the graph"));
    if (m_captureEngine && m_captureEngine->running()
        && m_graph->findNodeByName(m_captureEngine->nodeName()) == 0)
        errors.append(QStringLiteral("Peacepipe capture DSP node is not in the graph"));
    const GraphNode sink = m_graph->nodes().value(sinkId);
    const GraphNode target = m_graph->nodes().value(targetSink);
    const GraphNode captureTarget = m_graph->nodes().value(targetSource);
    if (m_enabled && targetSink == 0)
        errors.append(QStringLiteral("no playback target sink is available"));
    if (m_enabled && m_captureEngine && targetSource == 0)
        errors.append(QStringLiteral("no capture target source is available"));
    int ownedLinks = 0;
    const auto links = m_graph->links();
    for (const GraphLink &link : links)
        if (link.peacepipeOwned)
            ++ownedLinks;
    return {{QStringLiteral("enabled"), m_enabled},
            {QStringLiteral("playbackReady"), pathReady(pathFor(true))},
            {QStringLiteral("virtualSink"), static_cast<qint64>(sinkId)},
            {QStringLiteral("virtualSinkSerial"), sink.serial},
            {QStringLiteral("virtualSinkVolume"), sink.volume},
            {QStringLiteral("virtualSinkOverdriven"), sinkId != 0 && sink.volume > 1.02},
            {QStringLiteral("virtualSource"), static_cast<qint64>(sourceId)},
            {QStringLiteral("targetSink"), static_cast<qint64>(targetSink)},
            {QStringLiteral("targetSinkName"), target.name},
            {QStringLiteral("targetSource"), static_cast<qint64>(targetSource)},
            {QStringLiteral("targetSourceName"), captureTarget.name},
            {QStringLiteral("ownedLinks"), ownedLinks},
            {QStringLiteral("reconcileCount"), m_reconcileCount},
            {QStringLiteral("lastReconcileMs"), static_cast<qint64>(m_lastReconcileMs)},
            {QStringLiteral("lastLinkAttemptMs"), static_cast<qint64>(m_lastLinkAttemptMs)},
            {QStringLiteral("diagnostics"), errors},
            {QStringLiteral("graph"), QJsonArray::fromStringList(m_graph->foreignProcessors())}};
}

} // namespace peacepipe